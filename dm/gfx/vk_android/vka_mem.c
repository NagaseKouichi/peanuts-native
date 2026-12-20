// NVN memory pools as placed Vulkan memory (peanuts-docs/development/android/PORTING.md "NVN → Vulkan replay", Guest memory).
// Guest RAM stays anonymous memory, committed when touched. Only what the GPU can reach becomes Vulkan memory: when the GPU is first given an address in a memory pool (mtl_pool_need; see Pools
// below), its pages are swapped for one VkDeviceMemory of the guest type (DEVICE_LOCAL | HOST_VISIBLE | HOST_COHERENT | HOST_CACHED on the Adreno 840) mapped with VK_EXT_map_memory_placed at the pool's
// own address, with the bytes the pages held; finalizing the pool (mtl_pool_del) swaps anonymous memory back in, with the bytes and the protection. Driver memory is committed
// when it is allocated, so placing the whole 9 GiB heap of Donkey Kong Bananza (the earlier design: 1 GiB chunks of every opened region) made the low-memory killer end the game.
// Each placed range is a segment: one VkDeviceMemory, one VkBuffer over it, its device address. A pool is normally one segment; parts of a pool another pool's segment already covers
// are shared (counted), and a pool the driver cannot allocate in one piece is split at maxMemoryAllocationSize. Lookups (vka_addr, vka_addr_run) answer for one segment.
// The swap. A pool's pages may hold data (the game fills storage before it makes the pool) and other threads may touch them meanwhile, so neither copy may lose a write or show
// a reader zeros: placing, the range is made read-only, the new memory is mapped where the driver likes and filled from the range, unmapped, then mapped placed over the range in one
// mmap (readers see the old pages or the new ones, both with the bytes); giving back, the bytes go to fresh anonymous pages elsewhere (zero pages skipped, so they stay uncommitted)
// and those are moved over the range with mremap. A thread that writes during a swap faults, waits in the fault hook (or, for the host's own writes, in the pre-write hook) and retries
// Locks. g_pl (a mutex) is held by whoever changes the segment table: placing (mtl_pool_need), dropping references (mtl_pool_del, vka_mem_release); one placement at a time.
// g_rw (a reader-writer lock) guards the table against the lookups (vka_addr, vka_addr_run, vka_mem_chunks: the replay thread and the game's NVN calls); its write side is
// taken only for the table's own edits (an insert, a reference count, a removal), never across the work of a placement. A placement's Vulkan allocation, copy, placed map
// and prefault take about 0.7 ms a MiB on the Adreno 840, and they ran under the write lock: every lookup that missed its cache meanwhile waited (DKB's level load places
// pools of 100-500 MiB; the replay thread stood 300-500 ms in one submission, the game waited that long on its GPU fences with 3-4 ms of GPU work, and its render thread
// that long in its own NVN calls). A lookup misses no segment by this: a pool's range is not in the table until its placement ends, and no command can use the pool before
// mtl_pool_need returns.
#if defined(__ANDROID__)
#include "vka.h"
#include "../nvn/nvn_mtl.h"
#include "../nvn/nvn_dirty.h"
#include "vka_place.h"
#include "vka_gmem.h"
#include "../../host/dm.h"
#include <errno.h>
#include <stddef.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <stdarg.h>
// PEANUTS begin: lines logged while unplace holds the dirty tracker are kept and printed after the hold. A log line takes stderr's lock, which another thread may hold
// while it waits for the tracker (the reason prefault_line logs after the swap): unplace's seg_free, sw_hole_check and give-back lines ran inside the hold since #1444
static __thread int t_logq_on; static __thread char t_logq[4096]; static __thread size_t t_logq_n;
static void logq_add(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void logq_add(const char *fmt, ...) {
    size_t room = sizeof t_logq - t_logq_n; if (room < 2) return;
    va_list ap; va_start(ap, fmt); int k = vsnprintf(t_logq + t_logq_n, room - 1, fmt, ap); va_end(ap);
    if (k < 0) return;
    t_logq_n += (size_t)k < room - 2 ? (size_t)k : room - 2;
    t_logq[t_logq_n++] = '\n'; t_logq[t_logq_n] = 0;
}
static void logq_flush(void) {
    t_logq_on = 0; if (!t_logq_n) return;
    flockfile(stderr);
    for (char *l = t_logq, *e; *l; l = e + 1) { e = strchr(l, '\n'); if (!e) break; fprintf(stderr, "[dm] %.*s\n", (int)(e - l), l); }
    funlockfile(stderr); t_logq_n = 0; t_logq[0] = 0;
}
#undef VLOG
#undef VRED
#define VLOG(...) do { if (t_logq_on) logq_add("[vk] " __VA_ARGS__); else LOG("[vk] " __VA_ARGS__); } while (0)
#define VRED(...) do { if (t_logq_on) logq_add("[RED] vk: " __VA_ARGS__); else LOG("[RED] vk: " __VA_ARGS__); } while (0)
// PEANUTS end
#include <unistd.h>
#include <time.h>
#include <fcntl.h>
#include "vka_mapbudget.h"
#include "vka_fd_alias.h"
#include "vka_fileback.h"
#include "vka_holes.h"   // PEANUTS: ranges given back inside a placed segment
#include "vka_pend.h"
#include "../../host/plat/plat_guestmap.h"

static void fb_placed(uintptr_t lo, uintptr_t hi);           // File-backed pools (below): a placement took [lo, hi) from the file
static void fb_gone(uintptr_t lo, uintptr_t hi, int back);   // a pool's range finalized (back 1: its pieces go back to anonymous memory) or released (0: dropped)
typedef struct { uintptr_t lo, hi; VkDeviceMemory mem; VkBuffer buf; VkDeviceAddress bda; int refs, fd_alias;
                 VkDeviceSize boff; } seg_t;   // PEANUTS: boff, the offset of lo in buf: 0 in the table; a lookup's answer for a segment with holes is the part between two holes (lookup)
static seg_t *g_sg; static int g_nsg, g_sgcap;   // sorted by lo, disjoint
// Bumped (under g_rw for writing) whenever a segment comes or goes: the replay's per-thread lookup cache (vka_addr, vka_addr_run) holds while it stands
static _Atomic uint64_t g_sg_gen = 1;
uint64_t vka_mem_gen(void) { return atomic_load_explicit(&g_sg_gen, memory_order_acquire); }
// PEANUTS begin: sparse pool helpers and pair generation (segments + virtual-pool mappings)
int nvn_sparse_has(void);
uint64_t nvn_sparse_gen(void);
int nvn_sparse_runs(uint64_t *vlo, uint64_t *vhi, uint64_t *plo, int max);
vka_gmem_gen_t vka_gmem_gen(void) { return (vka_gmem_gen_t){atomic_load_explicit(&g_sg_gen, memory_order_acquire), nvn_sparse_gen()}; }
// PEANUTS end
static pthread_rwlock_t g_rw = PTHREAD_RWLOCK_INITIALIZER;
static pthread_mutex_t g_pl = PTHREAD_MUTEX_INITIALIZER;   // table changes and placements, one at a time (see Locks above)
// Attribution ([longframe], vka_perf.c): time in placements and give-backs (any thread), and lookups that waited for the table's lock (the replay thread's and the others')
static _Atomic uint64_t g_place_ns, g_place_bytes, g_place_n, g_give_ns, g_lkw_rec_ns, g_lkw_oth_ns;
void vka_mem_waits(uint64_t *place_ns, uint64_t *place_bytes, uint64_t *place_n, uint64_t *give_ns, uint64_t *wait_rec_ns, uint64_t *wait_other_ns) {
    *place_ns = atomic_load(&g_place_ns); *place_bytes = atomic_load(&g_place_bytes); *place_n = atomic_load(&g_place_n); *give_ns = atomic_load(&g_give_ns);
    *wait_rec_ns = atomic_load(&g_lkw_rec_ns); *wait_other_ns = atomic_load(&g_lkw_oth_ns);
}
static uint64_t g_placed_bytes, g_placed_peak, g_placed_logged;
static _Atomic int g_maps_n = -1, g_maps_max;   // the process's memory maps at the last count (maps_tick, below) and vm.max_map_count

static int placed_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("DM_VK_PLACED"); v = !(e && !strcmp(e, "0")); if (!v) VLOG("DM_VK_PLACED=0: memory pools stay anonymous memory (the GPU sees none)"); } return v; }
static uintptr_t pg_align(void) { return V.placed_align > 4096 ? (uintptr_t)V.placed_align : 4096; }

static int sg_find(uintptr_t a) {   // the last segment with lo <= a, or -1; caller holds g_rw
    int lo = 0, hi = g_nsg - 1, hit = -1;
    while (lo <= hi) { int m = (lo + hi) / 2; if (g_sg[m].lo <= a) { hit = m; lo = m + 1; } else hi = m - 1; }
    return hit;
}
static void sg_insert(const seg_t *s) {   // caller holds g_rw for writing
    atomic_fetch_add(&g_sg_gen, 1);
    if (g_nsg == g_sgcap) { g_sgcap = g_sgcap ? g_sgcap * 2 : 64; g_sg = realloc(g_sg, (size_t)g_sgcap * sizeof *g_sg); }
    int i = sg_find(s->lo) + 1; memmove(&g_sg[i + 1], &g_sg[i], (size_t)(g_nsg - i) * sizeof *g_sg); g_sg[i] = *s; g_nsg++;
}

// ---------- Swaps and the threads that meet them ----------
// The range being swapped (lo < hi while one runs) and the last few finished ones with their end times. Read in the fault handler: atomics, clock_gettime and sched_yield only.
// A fault taken during a swap can reach the hook just after the swap ended; a fault in a range that finished less than RECENT_NS ago is retried. The cost of a wrong claim
// (a page another hook owns, a real bad access) is at most RECENT_NS of retrying before that hook or the crash report sees it
enum { NRECENT = 8 };
static const uint64_t RECENT_NS = 50000000ull;
static _Atomic uintptr_t g_sw_lo, g_sw_hi;
static struct { _Atomic uintptr_t lo, hi; _Atomic uint64_t end; } g_recent[NRECENT];
static _Atomic unsigned g_nrecent;
static pthread_mutex_t g_swmu = PTHREAD_MUTEX_INITIALIZER;   // one swap at a time
static uint64_t mono_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec; }
static int in_swap(uintptr_t a, uintptr_t b) { uintptr_t lo = atomic_load(&g_sw_lo), hi = atomic_load(&g_sw_hi); return lo < hi && a < hi && b > lo; }
static _Atomic long g_sw_owner;   // the thread that runs the swap (gettid), 0 when none
// A fault the swap's own thread takes in its range is not a writer to hold back: nothing would end the swap, and the thread (with g_pl, the dirty tracker's hold and the swap's
// lock) would spin here for ever while every other thread that needs them stops too. It goes to the next hook and, unhandled, is a crash with a backtrace
static int swap_fault(void *addr, int is_write, void *uc) {
    (void)is_write; (void)uc; uintptr_t a = (uintptr_t)addr;
    if (in_swap(a, a + 1)) { if (atomic_load(&g_sw_owner) == (long)gettid()) return 0; while (in_swap(a, a + 1)) sched_yield(); return 1; }
    uint64_t t = mono_ns();
    for (int i = 0; i < NRECENT; i++) { uint64_t e = atomic_load(&g_recent[i].end); if (e && t - e < RECENT_NS && a >= atomic_load(&g_recent[i].lo) && a < atomic_load(&g_recent[i].hi)) return 1; }
    return 0;
}
static void swap_prep(void *addr, size_t len) { uintptr_t a = (uintptr_t)addr; if (atomic_load(&g_sw_owner) == (long)gettid()) return; while (len && in_swap(a, a + len)) sched_yield(); }
static uint64_t g_sw_reads;   // g_snap_reads at the swap's start (under g_swmu)
static void swap_nomark_begin(void);
// The swap's hooks go in before nvn_dirty's (hooks run in the order they were registered): mtl_pool_add registers them, and hle_nvn.c tracks a pool only after mtl_pool_add.
// A pool is no longer placed at mtl_pool_add, so the first swap can come long after the tracker's hooks
// The last swaps for the crash report (fault_explain): range, end time and the function that ran it (under g_swmu; read without a lock by the crash report only)
enum { NHIST = 64 };
static struct { uintptr_t lo, hi; uint64_t end; void *by; } g_swhist[NHIST]; static unsigned g_nswhist; static void *g_sw_by;
static void fault_explain(void *addr);
static void swap_hooks_once(void) { dm_fault_hook_register(swap_fault); dm_guest_write_prep_register(swap_prep); dm_fault_explain_register(fault_explain); }
static void swap_hooks(void) { static pthread_once_t o = PTHREAD_ONCE_INIT; pthread_once(&o, swap_hooks_once); }   // (every caller returns after they are in)
static __attribute__((noinline)) void swap_begin(uintptr_t lo, uintptr_t hi) {
    swap_hooks();
    pthread_mutex_lock(&g_swmu); atomic_store(&g_sw_hi, 0); atomic_store(&g_sw_lo, lo); atomic_store(&g_sw_owner, (long)gettid()); atomic_store(&g_sw_hi, hi);
    g_sw_by = __builtin_return_address(0);
    swap_nomark_begin();
}
static void swap_nomark_end(uintptr_t lo, uintptr_t hi, int exact);
static void swap_end_ok(int exact) { swap_nomark_end(atomic_load(&g_sw_lo), atomic_load(&g_sw_hi), exact); }
static void swap_end(void) {
    unsigned k = atomic_fetch_add(&g_nrecent, 1) % NRECENT;
    atomic_store(&g_recent[k].end, 0); atomic_store(&g_recent[k].lo, atomic_load(&g_sw_lo)); atomic_store(&g_recent[k].hi, atomic_load(&g_sw_hi)); atomic_store(&g_recent[k].end, mono_ns());
    { unsigned h = g_nswhist++ % NHIST; g_swhist[h].lo = atomic_load(&g_sw_lo); g_swhist[h].hi = atomic_load(&g_sw_hi); g_swhist[h].end = mono_ns(); g_swhist[h].by = g_sw_by; }
    atomic_store(&g_sw_hi, 0); atomic_store(&g_sw_lo, 0); atomic_store(&g_sw_owner, 0);
    pthread_mutex_unlock(&g_swmu);
}
// For the crash report: the placed segment holding the address, and the recorded swaps over it (newest first), each with the function that ran it as an offset in this
// library (llvm-addr2line on libnxhost_<title ID>.so names it). Read without locks: the process is ending
#include <dlfcn.h>
static void fault_explain(void *addr) {
    uintptr_t a = (uintptr_t)addr; int k = sg_find(a);
    if (k >= 0 && a < g_sg[k].hi) fprintf(stderr, "[dm] fault placed: segment %#lx-%#lx (%.1f MiB), %d references%s; %d segments\n", (unsigned long)g_sg[k].lo, (unsigned long)g_sg[k].hi,
                                          (g_sg[k].hi - g_sg[k].lo) / 1048576.0, g_sg[k].refs, g_sg[k].fd_alias ? ", exported alias" : "", g_nsg);
    else fprintf(stderr, "[dm] fault placed: in no placed segment (%d segments)\n", g_nsg);
    uint64_t now = mono_ns(); unsigned n = g_nswhist, shown = 0;
    for (unsigned i = 0; i < NHIST && i < n; i++) {
        unsigned h = (n - 1 - i) % NHIST;
        if (a < g_swhist[h].lo || a >= g_swhist[h].hi) continue;
        Dl_info di; uintptr_t off = 0; if (g_swhist[h].by && dladdr(g_swhist[h].by, &di) && di.dli_fbase) off = (uintptr_t)g_swhist[h].by - (uintptr_t)di.dli_fbase;
        fprintf(stderr, "[dm] fault placed: swap %u of the last %u over it: %#lx-%#lx, %.1f s ago, run from libnxhost+%#lx\n", i + 1, n < NHIST ? n : NHIST,
                (unsigned long)g_swhist[h].lo, (unsigned long)g_swhist[h].hi, (now - g_swhist[h].end) / 1e9, (unsigned long)off);
        if (++shown >= 6) break;
    }
    if (!shown) fprintf(stderr, "[dm] fault placed: none of the last %u swaps (of %u) covered it\n", n < NHIST ? n : NHIST, n);
}

// The protection of [lo, hi) page by page as /proc/self/maps has it: runs of one protection, -1 for unmapped. 0 = could not read it.
// The text is generated from the first mapping on, and the process has thousands (the dirty tracker's write protections split the pools' mappings): one read took
// 1-5 ms, which was 75 % of all placement time on the phone (2026-11-03, `placed memory: 2048 placements: … protections read 7525 ms (5691 lines … a read)`), and the
// game's loading threads place hundreds of small pools in one go (231 pools of 7.9 MB took 1,281 ms on DKB's StageScene threads while its main thread waited: a 1.7 s
// frame). The kernel's PROCMAP_QUERY ioctl would answer per address, but SELinux refuses it to apps (EACCES).
// So the text is read once into a snapshot of the guest address space's runs, and a read answers from it while no protection in its range changed since. Changes are
// seen where they are made: this library's mmap, munmap, mprotect and mremap (defined below over the system calls, so every caller in the host binds to them) mark the
// 256 KiB blocks (PBLK_SHIFT) they touch with a new generation after the call. A range any of whose blocks changed after the snapshot began is read again (the whole text,
// once). Nothing else maps into the guest block (it is one reservation the kernel never places other mappings in). A swap (place / unplace) is the one exception: its calls
// and the Vulkan driver's placed map (made and taken down by the driver's own mmap, which this library does not see) leave the range with the protections it had, so the swap
// makes them through sw_* (the system calls, unmarked) and marks its range at its end only when the end state may differ from what a snapshot holds (swap_end_ok).
// Hits (answers from a snapshot that was not read again for them) are checked against the text: the first 16, then every 64th; a difference turns the snapshot off for
// the run ([RED], with the range and the first run that differs). DM_VK_MAPS=1,cache=0: the text each time
typedef struct { uintptr_t lo, hi; int prot; } prun;
enum { MAXRUN = 64, MAXRUN_ = MAXRUN, PBLK_SHIFT = 18 };
static _Atomic uint64_t g_pgen = 1;
static _Atomic(_Atomic uint64_t *) g_pblk; static uintptr_t g_pg_lo, g_pg_hi;   // the guest block's generation per 256 KiB block (allocated at the first read)
// Snapshot reads begun and ended (+1 each: odd while one runs)
static _Atomic uint64_t g_snap_reads;
static void prot_mark(uintptr_t a, size_t n) {   // async-signal-safe (the dirty tracker unprotects in its fault handler): atomics only
    uint64_t g = atomic_fetch_add_explicit(&g_pgen, 1, memory_order_acq_rel) + 1;
    _Atomic uint64_t *b = atomic_load_explicit(&g_pblk, memory_order_acquire);
    if (!b || !n) return;
    uintptr_t lo = a > g_pg_lo ? a : g_pg_lo, hi = a + n < g_pg_hi ? a + n : g_pg_hi;
    for (uintptr_t x = lo; x < hi; x = ((x >> PBLK_SHIFT) + 1) << PBLK_SHIFT) {   // the block's generation only rises: a thread that took an older one and stores late must not hide a newer change
        _Atomic uint64_t *e = &b[(x - g_pg_lo) >> PBLK_SHIFT]; uint64_t o = atomic_load_explicit(e, memory_order_relaxed);
        while (o < g && !atomic_compare_exchange_weak_explicit(e, &o, g, memory_order_release, memory_order_relaxed)) {}
    }
}
// The swap's own memory calls (under g_swmu): the system calls without the mark. A failed one (a protection not put back, a range not mapped) sets g_sw_fail, and the swap
// marks its range at its end
static int g_sw_fail;
static long sw_mprotect(uintptr_t a, size_t n, int prot) { long r = syscall(__NR_mprotect, a, n, prot); if (r) g_sw_fail = 1; return r; }
// Anonymous pages over [a, a + n) of the guest block with the block's flags and name (plat_guestmap.h): they merge with their neighbours. Without MAP_NORESERVE the map had
// VM_ACCOUNT and no VM_NORESERVE, so every give-back left a mapping of its own for the process's life
static void *sw_mmap_fixed(uintptr_t a, size_t n) { long r = syscall(__NR_mmap, a, n, PROT_READ | PROT_WRITE, PLAT_GUEST_MAP | MAP_FIXED, -1, 0); if (r == -1 || r != (long)a) { g_sw_fail = 1; return MAP_FAILED; } plat_mem_name_guest((void *)r, n); return (void *)r; }
static int prot_runs_text(uintptr_t lo, uintptr_t hi, prun *out, int max);
#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif
// Before a swap maps its range again where the driver may have taken it down (unplace; place after a failed placed map): the range is reserved with MAP_FIXED_NOREPLACE,
// which the caller's fixed map then replaces. A free range takes the reservation. An occupied one (EEXIST):
// - freed = the Vulkan memory was freed (unplace): only the driver's reservation may be there, all of the range and PROT_NONE (a driver that keeps the range after an unmap
//   with VK_MEMORY_UNMAP_RESERVE_BIT_EXT). Anything else (a mapping with access, a part unmapped: another thread's mmap(NULL), the driver's or libc's, which this library
//   does not see, given all or part of the hole) is [RED]. The text read costs 1-5 ms, under g_swmu, and a driver that keeps its reservations (Turnip) answers EEXIST
//   on every give-back (some 200 pools at a level's end: up to a second). So the driver is learned (g_resv): when the first RESV_LEARN freed give-backs all find the
//   whole range PROT_NONE, the driver keeps its reservations, no hole can open, and the rest of the run takes the msync shortcut below; a probe that finds the range
//   free (the driver took it down: the Adreno driver), or a [RED] after a free while learning, keeps the text check for the run. Decided once, logged with the reservation's line of the text. The check does not
//   look at the line's name (whether Turnip's reservation is unnamed is not known here; the logged line shows it), so another PROT_NONE mapping filling the whole hole
//   (a scudo or ART reservation) would pass
// - not freed (place's failure path, the remap experiment): the range may still hold the old pages or the driver's map; all of it mapped (msync answers ENOMEM for any
//   unmapped page) is taken as that, a part unmapped is [RED].
// The fixed map then replaces what is there (the guest's range), but not silently. (The window itself stays open, see unplace)
static int maps_line(FILE *f, char *ln, int n, int *err);
static void maps_line_of(uintptr_t a, char *out, int n) {   // the line of the text that holds a, or ""
    out[0] = 0; FILE *f = fopen("/proc/self/maps", "re"); if (!f) return;
    char ln[512]; int err = 0;
    while (maps_line(f, ln, sizeof ln, &err)) { unsigned long x, y; if (sscanf(ln, "%lx-%lx", &x, &y) == 2 && a >= x && a < y) { snprintf(out, (size_t)n, "%s", ln); break; } }
    fclose(f); char *nl = strchr(out, '\n'); if (nl) *nl = 0;
}
enum { RESV_LEARN = 4 };
static int g_resv = -1, g_resv_n;   // the driver after a free: -1 not known yet, 0 takes the range down, 1 keeps its reservation (under g_swmu)
static void sw_hole_check(uintptr_t lo, size_t n, int freed, const char *what) {
    const int freed_in = freed;   // the caller's: the Vulkan memory was freed (freed is cleared below once the driver is known to keep its reservations)
    long r = syscall(__NR_mmap, lo, n, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED_NOREPLACE, -1, 0);
    if (r == (long)lo) {
        if (freed && g_resv < 0) { g_resv = 0; VLOG("placed memory: the driver's vkFreeMemory takes a pool's range down: each give-back checks the range against the text when it finds it occupied"); }
        return;
    }
    if (r != -1) { syscall(__NR_munmap, r, n); return; }   // a kernel before 4.17 took the flag as a hint
    if (freed && g_resv == 1) freed = 0;   // the driver keeps its reservations: no hole after a free
    if (errno != EEXIST || (!freed && !msync((void *)lo, n, MS_ASYNC))) return;
    prun pr[MAXRUN]; int k = prot_runs_text(lo, lo + n, pr, MAXRUN), i = 0;
    while (i < k && pr[i].prot == (freed ? PROT_NONE : pr[i].prot) && pr[i].prot >= 0) i++;   // the first piece that is not the expected mapping
    if (k && i == k) {
        if (freed && g_resv < 0 && k == 1 && ++g_resv_n >= RESV_LEARN) {
            char ln[512]; maps_line_of(lo, ln, sizeof ln); g_resv = 1;
            VLOG("placed memory: the driver keeps a pool's range reserved after vkFreeMemory (%d give-backs; its line: %s): no hole can open, the range is no longer checked against the text", RESV_LEARN, ln);
        }
        return;
    }
    g_sw_fail = 1;
    // An intruder after a free, seen while still learning the driver: the run keeps the text check (a later run of whole-range reservations must not turn it off).
    // Only a give-back after vkFreeMemory whose text read gave the range's pieces (k > 0) counts: the not-freed paths (place's failure path, a give-back whose wait
    // failed, DM_VK_UNPLACE_REMAP) and a failed text read say nothing about what the driver leaves after a free
    if (freed_in && k > 0 && g_resv < 0) {
        g_resv = 0; VLOG("placed memory: another mapping was found in a pool's range after vkFreeMemory while learning the driver: each give-back keeps checking the range against the text");
    }
    static _Atomic int nr; if (atomic_fetch_add(&nr, 1) < 8)
        VRED("%s %#lx+%#zx: the range is not as the driver left it (another mapping took all or part of it while it was not mapped; first odd piece %#lx-%#lx prot %d, %d pieces): the guest's pages replace it",
             what, (unsigned long)lo, n, i < k ? (unsigned long)pr[i].lo : 0ul, i < k ? (unsigned long)pr[i].hi : 0ul, i < k ? pr[i].prot : -2, k);
}
static void swap_nomark_begin(void) { g_sw_reads = atomic_load(&g_snap_reads); g_sw_fail = 0; }
// exact = the swap knows the range's protections and put them all back. Marked otherwise, when a call failed, or when a snapshot read ran during any part of the swap
// (it may hold the swap's passing read-only state): one began or ended meanwhile (the count moved), or one runs now (odd: it began before the swap and is still reading)
static void swap_nomark_end(uintptr_t lo, uintptr_t hi, int exact) {
    uint64_t r = atomic_load(&g_snap_reads);
    if (!exact || g_sw_fail || r != g_sw_reads || (r & 1)) prot_mark(lo, hi - lo);
}
// The memory calls of this library: the system call, then the mark (after it, so a snapshot read meanwhile is older than the mark)
// (A failed MAP_FIXED mmap or MREMAP_FIXED mremap may have unmapped its target already: marked too)
void *mmap(void *a, size_t n, int prot, int fl, int fd, off_t off) {
    long r = syscall(__NR_mmap, a, n, prot, fl, fd, off);
    if (r == -1) { if (fl & MAP_FIXED) prot_mark((uintptr_t)a, n); return MAP_FAILED; }
    prot_mark((uintptr_t)r, n); return (void *)r;
}
void *mmap64(void *a, size_t n, int prot, int fl, int fd, off64_t off) { return mmap(a, n, prot, fl, fd, (off_t)off); }
int munmap(void *a, size_t n) { long r = syscall(__NR_munmap, a, n); prot_mark((uintptr_t)a, n); return (int)r; }
int mprotect(void *a, size_t n, int prot) { long r = syscall(__NR_mprotect, a, n, prot); prot_mark((uintptr_t)a, n); return (int)r; }
void *mremap(void *a, size_t n, size_t nn, int fl, ...) {
    void *to = NULL; if (fl & MREMAP_FIXED) { va_list ap; va_start(ap, fl); to = va_arg(ap, void *); va_end(ap); }
    long r = syscall(__NR_mremap, a, n, nn, fl, to); prot_mark((uintptr_t)a, n);
    if (r == -1) { if (to) prot_mark((uintptr_t)to, nn); return MAP_FAILED; }
    prot_mark((uintptr_t)r, nn); return (void *)r;
}
static int prot_runs_text(uintptr_t lo, uintptr_t hi, prun *out, int max);
static uint64_t g_maps_lines;   // lines of /proc/self/maps read (placement phases, below)
static struct { prun *r; int n, cap; uint64_t gen; int ok, off; } g_snap;   // under g_snapmu
static pthread_mutex_t g_snapmu = PTHREAD_MUTEX_INITIALIZER;
// One line of /proc/self/maps into ln (a line longer than ln: its start, the rest skipped); 0 at the end or on an error (*err)
static int maps_line(FILE *f, char *ln, int n, int *err) {
    if (!fgets(ln, n, f)) { *err = ferror(f) != 0; return 0; }
    if (!strchr(ln, '\n')) { int c; while ((c = getc(f)) != EOF && c != '\n') {} if (ferror(f)) { *err = 1; return 0; } }
    return 1;
}
static int snap_read(void) {   // the guest block's runs from the text; caller holds g_snapmu. 0 = no snapshot (none is used until a read succeeds)
    g_snap.ok = 0;
    if (!atomic_load(&g_pblk)) {
        uint8_t *gb; size_t gs; void svc_guest_range(uint8_t **base, size_t *size); svc_guest_range(&gb, &gs);
        if (!gb || !gs) return 0;
        g_pg_lo = (uintptr_t)gb & ~(((uintptr_t)1 << PBLK_SHIFT) - 1); g_pg_hi = (uintptr_t)gb + gs;
        _Atomic uint64_t *b = calloc(((g_pg_hi - g_pg_lo) >> PBLK_SHIFT) + 1, sizeof *b); if (!b) return 0;
        atomic_store_explicit(&g_pblk, b, memory_order_release);
    }
    atomic_fetch_add(&g_snap_reads, 1);
    uint64_t g0 = atomic_load_explicit(&g_pgen, memory_order_acquire);
    FILE *f = fopen("/proc/self/maps", "re"); if (!f) { atomic_fetch_add(&g_snap_reads, 1); return 0; }
    char ln[512]; int err = 0, ok = 1; g_snap.n = 0;
    while (maps_line(f, ln, sizeof ln, &err)) {
        unsigned long a, b; char pm[8];
        if (sscanf(ln, "%lx-%lx %7s", &a, &b, pm) != 3 || b <= g_pg_lo) continue;
        if (a >= g_pg_hi) break;
        int p = (pm[0] == 'r' ? PROT_READ : 0) | (pm[1] == 'w' ? PROT_WRITE : 0) | (pm[2] == 'x' ? PROT_EXEC : 0);
        if (g_snap.n && g_snap.r[g_snap.n - 1].prot == p && g_snap.r[g_snap.n - 1].hi == a) { g_snap.r[g_snap.n - 1].hi = b; continue; }
        if (g_snap.n == g_snap.cap) { int nc = g_snap.cap ? 2 * g_snap.cap : 4096; prun *nr = realloc(g_snap.r, (size_t)nc * sizeof *nr); if (!nr) { ok = 0; break; } g_snap.r = nr; g_snap.cap = nc; }
        g_snap.r[g_snap.n++] = (prun){a, b, p};
    }
    fclose(f);
    atomic_fetch_add(&g_snap_reads, 1);
    if (!ok || err) { g_snap.n = 0; return 0; }   // a truncated snapshot would answer "unmapped" for the rest (and the copy would zero those bytes)
    // A mark of generation g <= g0 took its number before g0 was loaded, after its call (prot_mark runs after the system call; the fetch_add and this acquire load are
    // ordered on g_pgen), so the text read after the load already shows that change: only marks above g0 make the snapshot stale. (With g0 itself the bound, the mark
    // that took g0 made every snapshot read right after it stale: a second read for nothing.)
    g_snap.gen = g0 + 1; g_snap.ok = 1;
    return 1;
}
static int snap_valid(uintptr_t lo, uintptr_t hi) {   // no block of [lo, hi) changed since the snapshot began (marked g_snap.gen or later)
    _Atomic uint64_t *b = atomic_load_explicit(&g_pblk, memory_order_acquire);
    if (!g_snap.ok || !b || lo < g_pg_lo || hi > g_pg_hi) return 0;
    for (uintptr_t x = lo; x < hi; x = ((x >> PBLK_SHIFT) + 1) << PBLK_SHIFT) if (atomic_load_explicit(&b[(x - g_pg_lo) >> PBLK_SHIFT], memory_order_acquire) >= g_snap.gen) return 0;
    return 1;
}
static int snap_runs(uintptr_t lo, uintptr_t hi, prun *out, int max) {   // [lo, hi) from the snapshot; 0 = more than max runs
    int a = 0, z = g_snap.n;   // the first run ending after lo
    while (a < z) { int m = (a + z) / 2; if (g_snap.r[m].hi <= lo) a = m + 1; else z = m; }
    int n = 0; uintptr_t at = lo;
    for (int i = a; i < g_snap.n && at < hi; i++) {
        const prun *r = &g_snap.r[i]; if (r->lo >= hi) break;
        if (r->lo > at) { if (n == max) return 0; out[n++] = (prun){at, r->lo, -1}; at = r->lo; }
        uintptr_t e = r->hi < hi ? r->hi : hi;
        if (n && out[n - 1].prot == r->prot && out[n - 1].hi == at) out[n - 1].hi = e; else { if (n == max) return 0; out[n++] = (prun){at, e, r->prot}; }
        at = e;
    }
    if (at < hi) { if (n == max) return 0; out[n++] = (prun){at, hi, -1}; }
    return n;
}
static int prot_runs(uintptr_t lo, uintptr_t hi, prun *out, int max) {
    if (!VKA_ENV_OPT("DM_VK_MAPS", "cache", 1)) return prot_runs_text(lo, hi, out, max);
    pthread_mutex_lock(&g_snapmu);
    static uint64_t nuse, nread, nhit; static int nfail;
    if (g_snap.off) { pthread_mutex_unlock(&g_snapmu); return prot_runs_text(lo, hi, out, max); }
    int hit = 1;
    if (!snap_valid(lo, hi)) {
        int rd = snap_read();
        if (rd) nfail = 0;
        else if (++nfail >= 8) { g_snap.off = 1; VRED("placed memory: the protections snapshot could not be read 8 times in a row: read from the text from now on"); }   // (else every answer reads the text twice)
        if (!rd || !snap_valid(lo, hi)) { pthread_mutex_unlock(&g_snapmu); return prot_runs_text(lo, hi, out, max); }
        nread++; hit = 0;
    }
    int n = snap_runs(lo, hi, out, max); nuse++;
    // The check against the text, on hits only (a fresh read cannot be stale): the first 16, then every 64th. A difference is looked at up to 3 more times, 50 us apart:
    // another thread's call can be in the text before its mark (nvn_dirty's mprotect, then prot_mark); a later look finds it marked (snap_valid fails), which is no fault
    if (hit && (++nhit <= 16 || !(nhit & 63))) {
        prun o2[MAXRUN_]; int n2 = 0, d = 0, differs = 0;
        for (int pass = 0; pass < 4; pass++) {
            if (pass) { struct timespec ts = {0, 50000}; nanosleep(&ts, NULL); }
            n2 = prot_runs_text(lo, hi, o2, MAXRUN_);
            d = 0; while (d < n && d < n2 && out[d].lo == o2[d].lo && out[d].hi == o2[d].hi && out[d].prot == o2[d].prot) d++;   // the first run that differs (by field: prun has padding)
            differs = n2 && (d < n || d < n2);
            if (!differs || !snap_valid(lo, hi)) break;
        }
        if (differs && !snap_valid(lo, hi)) { memcpy(out, o2, (size_t)n2 * sizeof *out); n = n2; }   // changed meanwhile: the text's answer
        else if (differs) {
            g_snap.off = 1;
            VRED("placed memory: the protections snapshot of %#lx-%#lx (%d runs) differs from /proc/self/maps (%d runs) from run %d on: snapshot %#lx-%#lx prot %d, text %#lx-%#lx prot %d; read from the text from now on",
                 (unsigned long)lo, (unsigned long)hi, n, n2, d, d < n ? (unsigned long)out[d].lo : 0ul, d < n ? (unsigned long)out[d].hi : 0ul, d < n ? out[d].prot : -2,
                 d < n2 ? (unsigned long)o2[d].lo : 0ul, d < n2 ? (unsigned long)o2[d].hi : 0ul, d < n2 ? o2[d].prot : -2);
            memcpy(out, o2, (size_t)n2 * sizeof *out); n = n2;
        }
    }
    if (nuse == 64 || !(nuse & 4095)) VLOG("placed memory: protections from the snapshot, %llu reads of the text for %llu answers (%llu hits)", (unsigned long long)nread, (unsigned long long)nuse, (unsigned long long)nhit);
    pthread_mutex_unlock(&g_snapmu);
    return n;
}
static int prot_runs_text(uintptr_t lo, uintptr_t hi, prun *out, int max) {
    FILE *f = fopen("/proc/self/maps", "re"); if (!f) return 0;
    char ln[512]; int n = 0, err = 0; uintptr_t at = lo;
    while (at < hi && maps_line(f, ln, sizeof ln, &err)) {
        g_maps_lines++;
        unsigned long a, b; char pm[8];
        if (sscanf(ln, "%lx-%lx %7s", &a, &b, pm) != 3 || b <= at) continue;
        if (a >= hi) break;
        if (a > at) { if (n == max) break; out[n++] = (prun){at, a, -1}; at = a; }
        int p = (pm[0] == 'r' ? PROT_READ : 0) | (pm[1] == 'w' ? PROT_WRITE : 0) | (pm[2] == 'x' ? PROT_EXEC : 0);
        uintptr_t e = b < hi ? b : hi;
        if (n && out[n - 1].prot == p && out[n - 1].hi == at) out[n - 1].hi = e; else { if (n == max) break; out[n++] = (prun){at, e, p}; }
        at = e;
    }
    fclose(f);
    if (err) return 0;
    if (at < hi && n < max) out[n++] = (prun){at, hi, -1};
    return at >= hi || (n && out[n - 1].hi == hi) ? n : 0;
}

// The swap's protection changes (sw_mprotect: unmarked, failures noted). A swap maps its whole range read-write, so it leaves the range as a snapshot has it only when every
// run was mapped (no -1 run, which the new map fills) and the runs were read at all (prot_known)
static void prot_apply(const prun *r, int n) { for (int i = 0; i < n; i++) if (r[i].prot >= 0 && r[i].prot != (PROT_READ | PROT_WRITE)) sw_mprotect(r[i].lo, r[i].hi - r[i].lo, r[i].prot); }
static void prot_readonly(const prun *r, int n) { for (int i = 0; i < n; i++) if (r[i].prot >= 0 && (r[i].prot & PROT_WRITE)) sw_mprotect(r[i].lo, r[i].hi - r[i].lo, r[i].prot & ~PROT_WRITE); }
// Place and unplace read the runs before swap_begin and put them back at the end, so a protection the dirty tracker (nvn_dirty.c) changed in the range in between would be
// undone (a page it unprotected made read-only again: state NONE, read-only, a writer spins; one it protected made writable: its writes missed). Placing, the tracker is
// held over the range (nvn_dirty_hold: its protected pages released, none protected until the swap ends), since a pool is placed when the GPU first gets an address in it
// (mtl_pool_need), and its textures may be tracked by then. Unplace waits for fences before holding the tracker (the replay thread protects pages while advancing fences),
// then holds nvn_dirty_hold across prot_runs..swap_end so a concurrent unprotect or pool reuse cannot be overwritten with a stale PROT_READ (#1444).
// Open (narrow): the guest's permission SVCs on pool memory (vka_mem_release over a live pool no longer unplaces: the segment stays as a hole, and the release waits for a give-back already running over its range)
static int prot_known(prun *r, int *n, uintptr_t lo, uintptr_t hi) {   // 1 = the runs were read and all are mapped; with none read, [lo, hi) read-write is assumed (0)
    if (!*n) { r[0] = (prun){lo, hi, PROT_READ | PROT_WRITE}; *n = 1; return 0; }
    for (int i = 0; i < *n; i++) if (r[i].prot < 0) return 0;
    return 1;
}

// ---------- Placing and giving back ----------
static VkBuffer seg_buffer(VkDeviceSize n) {
    VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = n,
        .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                 VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT |
                 VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_TEXEL_BUFFER_BIT | (V.bda ? VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT : 0)};
    VkBuffer b = VK_NULL_HANDLE; VkResult r = vk.vkCreateBuffer(V.dev, &bi, NULL, &b);
    return r ? VK_NULL_HANDLE : b;
}
static void unmap_placed(VkDeviceMemory m) { VkMemoryUnmapInfoKHR ui = {VK_STRUCTURE_TYPE_MEMORY_UNMAP_INFO_KHR, .flags = V.unmap_reserve ? VK_MEMORY_UNMAP_RESERVE_BIT_EXT : 0, .memory = m}; vk.vkUnmapMemory2KHR(V.dev, &ui); }
// Diagnostic for the maps outside the guest block (issue #265: on Qualcomm's driver its /dev/kgsl maps there grew to 16,700, about what placed memory holds in bytes,
// several times its segments in count): whether the driver keeps the CPU map of a memory (the one a placement or a join copies through, made where the driver likes)
// after vkUnmapMemory. Its first page still mapped (msync answers 0, ENOMEM when nothing is mapped there) counts as kept. Counted, never changed: a map the driver keeps
// is the driver's to reuse. Reported in the maps thread's line ("CPU maps kept after vkUnmapMemory K of N")
static _Atomic uint64_t g_um_n, g_um_kept;
static void unmap_note(const void *p) { if (!p) return; atomic_fetch_add(&g_um_n, 1); if (!msync((void *)((uintptr_t)p & ~(uintptr_t)4095), 4096, MS_ASYNC)) atomic_fetch_add(&g_um_kept, 1); }
static void copy_readable(uint8_t *to, uintptr_t lo, const prun *r, int n) {   // the readable runs of [lo, ...) into to; the rest zero
    for (int i = 0; i < n; i++) { uint8_t *d = to + (r[i].lo - lo); size_t k = r[i].hi - r[i].lo; if (r[i].prot >= 0 && (r[i].prot & PROT_READ)) memcpy(d, (const void *)r[i].lo, k); else memset(d, 0, k); }
}

// Every page of a new placed map is faulted in at once, while the map is still one mapping. The Adreno 840's kernel driver (kgsl) fills a page of its mapping on the first
// touch, and in a mapping that mprotect has split it takes the page at the touch's distance from the start of that piece, not from the start of the allocation: after the dirty
// tracker had write-protected a texture's pages (nvn_dirty.c; each protection splits the mapping), the first touch of a page past such a split read and wrote the allocation's
// first pages instead of its own. The game's writes went to the wrong memory, the GPU read zeros where the CPU had written, and the CPU read another texture's bytes: Donkey Kong
// Bananza's textures uploaded with blocks of other textures (ASTC 5x4 storage holding 8x8 blocks, which the Adreno decodes to NaN: black cores with white bloom on lamps, rocks
// and signs; magenta and wrong colours elsewhere). A page already in the page table keeps its page through any split, so none is left to be filled later (measured with
// DM_VK_NANSCAN's placed memory test, vka_tex.c ptest). The driver's memory is committed when allocated, so this commits nothing more
// No log line here: it runs inside the swap, with the dirty tracker held (nvn_dirty_hold), and a log line takes stderr's lock, which another thread may hold while it waits
// for the tracker: the game thread's frame statistics hold it while their arguments are read (the texture counts wait for the replay's texture lock), and the replay thread
// holds that lock while it waits for the tracker (nvn_dirty_protect). Pokemon Pokopia stopped there, every thread and the log with it. prefault_line logs after the swap
static uint64_t g_pf_ns, g_pf_bytes; static int g_pf_nlog, g_pf_refused;
static void prefault_line(void) {
    static int nr; if (g_pf_refused && !nr++) VLOG("placed memory: MADV_POPULATE_READ refused (errno %d): pages touched one by one", g_pf_refused);
    if (g_pf_nlog < 4 || !(g_pf_nlog & 255)) VLOG("placed memory: %.1f MiB faulted in so far, %.1f ms", g_pf_bytes / 1048576.0, g_pf_ns / 1e6); }   // (caller holds g_pl)
static void prefault(uintptr_t lo, uintptr_t hi) {
    uint64_t t0 = mono_ns();
#ifndef MADV_POPULATE_READ
#define MADV_POPULATE_READ 22
#endif
    if (madvise((void *)lo, hi - lo, MADV_POPULATE_READ)) { g_pf_refused = errno ? errno : -1;
        for (uintptr_t a = lo; a < hi; a += 4096) (void)*(volatile const uint8_t *)a; }
    g_pf_ns += mono_ns() - t0; g_pf_bytes += hi - lo; g_pf_nlog++;
}

// The exported alias's GPU coherence, once at the first exported-alias placement (logged): vka_fd_probe checks only that the CPU sees the same bytes through the driver's
// map and the host's alias. Here the GPU fills a 64 KiB exported buffer and the CPU reads it through an alias, then the CPU writes through the alias and the GPU copies
// it into a host-visible buffer of the guest kind. A count under 16384 on either side means the alias does not see the GPU's writes (or the GPU the CPU's) without more:
// Kirby and the Forgotten Land on the Adreno 740's system driver never builds its title background (954 pipelines and 11 compute on Turnip at the title, 140 and 0
// there), as if a value the GPU writes and the game polls for never arrives (2026-11-13; open)
static void fd_alias_gpu_probe(void) {
    static int done; if (done) return; done = 1;
    const size_t n = 65536, nw = n / 4; vka_fd_memory ex; VkResult r = vka_fd_create(&vk, V.pd, V.dev, &V.memp, n, V.bda, &ex);
    if (r) { VLOG("exported alias GPU probe: no allocation (%d)", r); return; }
    volatile uint32_t *al = mmap(NULL, n, PROT_READ | PROT_WRITE, MAP_SHARED, ex.fd, 0);
    VkBuffer sb = VK_NULL_HANDLE; VkDeviceMemory sm = VK_NULL_HANDLE; volatile uint32_t *sp = NULL; VkCommandPool cp = VK_NULL_HANDLE; VkCommandBuffer cb = VK_NULL_HANDLE; VkFence fe = VK_NULL_HANDLE;
    int gpu_seen = -1, drv_seen = -1, cpu_seen = -1;
    if (al == MAP_FAILED) { VLOG("exported alias GPU probe: alias mmap failed (errno %d)", errno); vka_fd_destroy(&vk, V.dev, &ex); return; }
    VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = n, .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT};
    r = vk.vkCreateBuffer(V.dev, &bi, NULL, &sb);
    VkMemoryRequirements mr = {0}; if (!r) vk.vkGetBufferMemoryRequirements(V.dev, sb, &mr);
    uint32_t t = vka_mem_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, 0);
    VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size, .memoryTypeIndex = t};
    if (!r && t == UINT32_MAX) r = VK_ERROR_FEATURE_NOT_PRESENT;
    if (!r) r = vk.vkAllocateMemory(V.dev, &ai, NULL, &sm);
    if (!r) r = vk.vkBindBufferMemory(V.dev, sb, sm, 0);
    void *spv = NULL; if (!r) r = vk.vkMapMemory(V.dev, sm, 0, VK_WHOLE_SIZE, 0, &spv); sp = spv;
    VkCommandPoolCreateInfo pi = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, .queueFamilyIndex = V.qf};
    if (!r) r = vk.vkCreateCommandPool(V.dev, &pi, NULL, &cp);
    VkCommandBufferAllocateInfo ca = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = cp, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
    if (!r) r = vk.vkAllocateCommandBuffers(V.dev, &ca, &cb);
    VkFenceCreateInfo fi = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    if (!r) r = vk.vkCreateFence(V.dev, &fi, NULL, &fe);
    for (int pass = 0; pass < 2 && !r; pass++) {   // 0: the GPU fills, the CPU reads through the alias; 1: the CPU writes through the alias, the GPU copies
        if (pass == 0) for (size_t i = 0; i < nw; i++) al[i] = 0;
        else for (size_t i = 0; i < nw; i++) { al[i] = (uint32_t)i ^ 0x3c3c5a5au; sp[i] = 0; }
        VkCommandBufferBeginInfo cbi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
        vk.vkResetCommandBuffer(cb, 0); vk.vkBeginCommandBuffer(cb, &cbi);
        if (pass == 0) vk.vkCmdFillBuffer(cb, ex.buf, 0, n, 0xa5a5a5a5u);
        else { VkBufferCopy c = {0, 0, n}; vk.vkCmdCopyBuffer(cb, ex.buf, sb, 1, &c); }
        VkMemoryBarrier mb = {VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT};
        vk.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
        vk.vkEndCommandBuffer(cb);
        VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb};
        vk.vkResetFences(V.dev, 1, &fe);
        pthread_mutex_lock(&V.qmu); r = vk.vkQueueSubmit(V.q, 1, &si, fe); pthread_mutex_unlock(&V.qmu);
        if (!r) r = vk.vkWaitForFences(V.dev, 1, &fe, VK_TRUE, 2000000000ull);
        if (r) break;
        if (pass == 0) { gpu_seen = drv_seen = 0; const volatile uint32_t *dm = ex.mapped; for (size_t i = 0; i < nw; i++) { gpu_seen += al[i] == 0xa5a5a5a5u; drv_seen += dm[i] == 0xa5a5a5a5u; } }
        else { cpu_seen = 0; for (size_t i = 0; i < nw; i++) cpu_seen += sp[i] == ((uint32_t)i ^ 0x3c3c5a5au); }
    }
    if (r) VLOG("exported alias GPU probe: failed (%d)", r);
    else if (gpu_seen == (int)nw && cpu_seen == (int)nw) VLOG("exported alias GPU probe: coherent both ways (the GPU's writes seen through the alias, the CPU's through the alias seen by the GPU; %zu words)", nw);
    else VRED("exported alias GPU probe: NOT coherent: the GPU's writes seen through the alias in %d of %zu words (through the driver's own map %d), the CPU's writes through the alias seen by the GPU in %d",
              gpu_seen, nw, drv_seen, cpu_seen);
    if (fe) vk.vkDestroyFence(V.dev, fe, NULL);
    if (sb) vk.vkDestroyBuffer(V.dev, sb, NULL);
    if (sm) vk.vkFreeMemory(V.dev, sm, NULL);
    munmap((void *)al, n); vka_fd_destroy(&vk, V.dev, &ex);   // (the pool and its command buffer stay: one of each for the run)
}
// Place [lo, hi) (no segment overlaps it; caller holds g_pl). 1 = placed, 0 = failed with the range as it was; *grow = the size the driver wants when it is larger than the range
// Where a placement's time goes (logged every 256 placements): buffer and allocation, the protections read, the copy, the maps, the prefault, the protections put back
static uint64_t g_ph[6], g_ph_n;
static __thread uint64_t t_place_bytes, t_pend_ns;   // this thread's bytes placed and time in pend_wait (mtl_pool_add's attribution: other threads place while it waits)
static int place(uintptr_t lo, uintptr_t hi, VkDeviceSize *grow) {
    VkDeviceSize n = hi - lo; seg_t s = {lo, hi, .refs = 1}; VkResult r; uint64_t p0 = mono_ns(), p1, p2, p3, p4, p5;
    vka_fd_memory exported = {.fd = -1};
    if (V.fd_alias) {
        fd_alias_gpu_probe();
        r = vka_fd_create(&vk, V.pd, V.dev, &V.memp, n, V.bda, &exported);
        if (r) { VRED("pool memory %#lx+%#llx: exported allocation %d", (unsigned long)lo, (unsigned long long)n, r); return 0; }
        s.buf = exported.buf; s.mem = exported.mem; s.fd_alias = 1;
    } else {
        if (!(s.buf = seg_buffer(n))) { VRED("pool memory %#lx+%#llx: vkCreateBuffer failed", (unsigned long)lo, (unsigned long long)n); return 0; }
        VkMemoryRequirements mr; vk.vkGetBufferMemoryRequirements(V.dev, s.buf, &mr);
        if (V.guest_type == UINT32_MAX || !(mr.memoryTypeBits >> V.guest_type & 1)) {
            VRED("pool memory %#lx+%#llx: the buffer takes types %#x, not the guest type %u", (unsigned long)lo, (unsigned long long)n, mr.memoryTypeBits, V.guest_type);
            vk.vkDestroyBuffer(V.dev, s.buf, NULL); return 0;
        }
        if (mr.size > n && !V.placed_range) { if (grow) *grow = mr.size; vk.vkDestroyBuffer(V.dev, s.buf, NULL); return 0; }   // a whole-memory map would cover bytes past the range
        VkMemoryAllocateFlagsInfo af = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO, .flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT};
        VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .pNext = V.bda ? &af : NULL, .allocationSize = mr.size, .memoryTypeIndex = V.guest_type};
        if ((r = vk.vkAllocateMemory(V.dev, &ai, NULL, &s.mem))) {
            if (n <= V.max_alloc || !V.max_alloc) VRED("pool memory %#lx+%#llx: vkAllocateMemory %d (%.2f GiB placed so far)", (unsigned long)lo, (unsigned long long)n, r, g_placed_bytes / 1073741824.0);
            vk.vkDestroyBuffer(V.dev, s.buf, NULL); return 0;
        }
        vk.vkBindBufferMemory(V.dev, s.buf, s.mem, 0);
    }
    p1 = mono_ns(); g_ph[0] += p1 - p0;
    nvn_dirty_hold((const void *)lo, n);   // (see the note above prot_known; released after swap_end)
    prun pr[MAXRUN]; int npr = prot_runs(lo, hi, pr, MAXRUN), exact = prot_known(pr, &npr, lo, hi);
    p2 = mono_ns(); g_ph[1] += p2 - p1; p1 = p2;
    void *p = NULL; int ok = 0, replaced = 0;
    swap_begin(lo, hi);
    prot_readonly(pr, npr);   // writers wait in the fault hook from here
    if ((s.fd_alias ? (p = exported.mapped, 0) : vk.vkMapMemory(V.dev, s.mem, 0, VK_WHOLE_SIZE, 0, &p)) == 0 && p) {
        copy_readable(p, lo, pr, npr);
        p3 = mono_ns(); g_ph[2] += p3 - p2; p2 = p3;
        replaced = 1;   // (from here the range's pages are replaced: the placed map, or anonymous pages with the bytes after a failed one)
        if (s.fd_alias) {
            void *q = (void *)syscall(__NR_mmap, lo, (size_t)n, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, exported.fd, 0);
            ok = q == (void *)lo; r = ok ? VK_SUCCESS : VK_ERROR_MEMORY_MAP_FAILED;
            if (!ok) { sw_hole_check(lo, n, 0, "exported pool memory"); if (sw_mmap_fixed(lo, n) != MAP_FAILED) memcpy((void *)lo, p, n); }
        } else {
            vk.vkUnmapMemory(V.dev, s.mem); unmap_note(p);
            VkMemoryMapPlacedInfoEXT pi = {VK_STRUCTURE_TYPE_MEMORY_MAP_PLACED_INFO_EXT, .pPlacedAddress = (void *)lo};
            VkMemoryMapInfoKHR mi = {VK_STRUCTURE_TYPE_MEMORY_MAP_INFO_KHR, .pNext = &pi, .flags = VK_MEMORY_MAP_PLACED_BIT_EXT, .memory = s.mem, .offset = 0, .size = V.placed_range ? n : VK_WHOLE_SIZE};
            void *q = NULL;
            if (!(r = vk.vkMapMemory2KHR(V.dev, &mi, &q)) && q == (void *)lo) ok = 1;   // (the driver's own mmap: not marked, see swap_end_ok below)
            else {   // the range may be gone now: put anonymous pages back with the bytes, which the memory still holds
                if (!r) unmap_placed(s.mem);
                sw_hole_check(lo, n, 0, "pool memory");
                void *a = sw_mmap_fixed(lo, n);
                if (a != MAP_FAILED && !vk.vkMapMemory(V.dev, s.mem, 0, VK_WHOLE_SIZE, 0, &p)) { memcpy((void *)lo, p, n); vk.vkUnmapMemory(V.dev, s.mem); }
            }
        }
    }
    if (exported.fd >= 0) close(exported.fd);
    static int pf = -1; if (pf < 0) { const char *e = getenv("DM_VK_PREFAULT"); pf = !(e && !strcmp(e, "0")); if (!pf) VLOG("DM_VK_PREFAULT=0: placed maps are not faulted in (a diagnostic: DM_VK_NANSCAN's placed memory test shows whether the driver needs it)"); }
    p3 = mono_ns();
    if (ok && pf) prefault(lo, hi);   // before any mprotect splits the mapping (see prefault)
    p4 = mono_ns();
    if (!ok) { for (int i = 0; i < npr; i++) if (pr[i].prot >= 0) sw_mprotect(pr[i].lo, pr[i].hi - pr[i].lo, pr[i].prot); }
    else prot_apply(pr, npr);   // the placed map is read-write: the protections the range had
    swap_end_ok(ok && exact);   // (marked if it failed, a call failed, the runs were not all known or a snapshot was read meanwhile)
    swap_end();
    nvn_dirty_unhold();
    if (ok && pf) prefault_line();
    if (replaced) fb_placed(lo, hi);   // (a file-backed piece under it: its pages were replaced with its bytes; its file range is punched)
    p5 = mono_ns();
    g_ph[3] += p3 - p2; g_ph[4] += p4 - p3; g_ph[5] += p5 - p4;
    if (!(++g_ph_n & 255)) VLOG("placed memory: %llu placements: allocation %.0f ms, protections read %.0f ms (%.0f lines of /proc/self/maps a read), copy %.0f ms, maps %.0f ms, prefault %.0f ms, protections back %.0f ms; %d memory maps of %d at the last count",
                               (unsigned long long)g_ph_n, g_ph[0] / 1e6, g_ph[1] / 1e6, (double)g_maps_lines / g_ph_n, g_ph[2] / 1e6, g_ph[3] / 1e6, g_ph[4] / 1e6, g_ph[5] / 1e6, atomic_load(&g_maps_n), atomic_load(&g_maps_max));
    if (!ok) { VRED("pool memory %#lx+%#llx: placed map %d at %p", (unsigned long)lo, (unsigned long long)n, r, p); if (s.fd_alias) vk.vkUnmapMemory(V.dev, s.mem); vk.vkDestroyBuffer(V.dev, s.buf, NULL); vk.vkFreeMemory(V.dev, s.mem, NULL); return 0; }
    if (V.bda) { VkBufferDeviceAddressInfo bai = {VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, .buffer = s.buf}; s.bda = vk.vkGetBufferDeviceAddress(V.dev, &bai); }
    pthread_rwlock_wrlock(&g_rw);
    sg_insert(&s);
    g_placed_bytes += n; if (g_placed_bytes > g_placed_peak) g_placed_peak = g_placed_bytes; t_place_bytes += n;
    pthread_rwlock_unlock(&g_rw);
    vka_mem_grew(n);   // (its log line outside the table's lock: no log line under a lock another logging thread may wait for)
    return 1;
}

// Segments taken out of the table, to be given back once the lock is dropped
typedef struct { seg_t *s; int n, cap; } segvec;
// Ranges detached and not yet given back (unplace_all runs without g_pl; the list is vka_pend.h). A placement over one of them (a pool sharing an alignment granule with a finalized one, the
// grow path) would put new memory there that the pending give-back then copies from, unmaps and frees (the free takes the new placed range down). cover waits until the
// give-backs over its range end (pend_wait). It drops g_pl while it waits (a give-back waits for fences: other placements must not stall behind it) and cover looks at
// the table again afterwards. vka_mem_release waits the same way (#1334). Lock order g_pl, g_rw, g_pend.mu
static vkpd_tab g_pend = VKPD_INIT;
// Caller holds g_pl; 1 = it waited, with it dropped meanwhile and taken again: the table may have changed
static int pend_wait_as(uintptr_t lo, uintptr_t hi, const char *what) {
    if (!vkpd_busy(&g_pend, lo, hi)) return 0;
    uint64_t t0 = mono_ns();
    pthread_mutex_unlock(&g_pl);
    vkpd_wait(&g_pend, lo, hi);
    pthread_mutex_lock(&g_pl);
    uint64_t dt = mono_ns() - t0; t_pend_ns += dt;
    static _Atomic int nl; if (atomic_fetch_add(&nl, 1) < 8) VLOG("pool memory %#lx+%#lx: waited %.1f ms for the give-back of an overlapping segment %s", (unsigned long)lo, (unsigned long)(hi - lo), dt / 1e6, what);
    return 1;
}
static int pend_wait(uintptr_t lo, uintptr_t hi) { return pend_wait_as(lo, hi, "before placing"); }
static void pend_done(uintptr_t lo, uintptr_t hi) { vkpd_done(&g_pend, lo, hi); }
static int pend_add(uintptr_t lo, uintptr_t hi) { return vkpd_add(&g_pend, lo, hi); }   // caller holds g_pl: a range becomes pending only under it; 0 = no memory to note it
static void detach(int i, segvec *v) {   // caller holds g_pl, and g_rw for writing
    if (!vkpd_add(&g_pend, g_sg[i].lo, g_sg[i].hi)) VRED_ONCE("pool memory %#lx+%#lx: no memory to note its give-back: a placement or a release over it does not wait for it", (unsigned long)g_sg[i].lo, (unsigned long)(g_sg[i].hi - g_sg[i].lo));
    if (v->n == v->cap) { v->cap = v->cap ? v->cap * 2 : 8; v->s = realloc(v->s, (size_t)v->cap * sizeof *v->s); }
    v->s[v->n++] = g_sg[i]; g_placed_bytes -= g_sg[i].hi - g_sg[i].lo;
    atomic_fetch_add(&g_sg_gen, 1);
    memmove(&g_sg[i], &g_sg[i + 1], (size_t)(g_nsg - i - 1) * sizeof *g_sg); g_nsg--;
}
// Give a detached segment back: anonymous memory with its bytes and protection over its range. Called without g_rw (a submission being recorded may hold it while its fence
// is reserved). The Vulkan memory is freed before the anonymous pages move in: the Adreno driver's vkFreeMemory takes the placed range down even after an unmap with
// VK_MEMORY_UNMAP_RESERVE_BIT_EXT, so freeing it later (once the GPU was past it) unmapped the game's heap pages there and the next access faulted (DKB, after its
// accessibility screen). So the GPU is waited for first; the game finalizes a pool only once its GPU work is done, so the wait is short. It comes before the range turns
// read-only: the completion thread writes events and counter reports into pools, and one that faults on this range would wait for the swap while the swap waits for it.
// Memory the GPU is not known to be done with (the wait ran into the hang time, or a GPU hang was declared) is never freed: it stays allocated (leaked) behind the anonymous pages,
// since a free under work the GPU still runs faults the GPU (freed anyway after 2 s before, on the way to a system restart on the phone)
_Atomic uint32_t vka_seg_gen;   // bumped whenever a segment's buffer is destroyed: views made over segment buffers (vka_tbuf.c) are made again
static void seg_free(const seg_t *s, int waited, uint64_t fence) {
    atomic_fetch_add(&vka_seg_gen, 1);
    if (waited) { if (s->fd_alias) vk.vkUnmapMemory(V.dev, s->mem); vk.vkDestroyBuffer(V.dev, s->buf, NULL); vk.vkFreeMemory(V.dev, s->mem, NULL); return; }
    static _Atomic int nk; if (atomic_fetch_add(&nk, 1) < 8) VRED("giving back pool memory %#lx+%#zx: the GPU is not known to be done with it (fence %llu%s): its Vulkan memory is kept, not freed",
                                                               (unsigned long)s->lo, (size_t)(s->hi - s->lo), (unsigned long long)fence, vka_hung() ? ", GPU hang" : " not reached in the hang time");
}
// PEANUTS begin: Ranges given back inside placed memory (holes; the arithmetic is vka_holes.h).
// The replay joins segments that lie end to end into one (vka_mem_join_due, "placed memory coalesced"), and a joined segment stays while any of its pools lives: it
// still covers the range of a pool the game has finalized. The game then frees that memory and its allocator hands the pages back to the system (UnmapPhysicalMemory:
// Pokemon Brilliant Diamond does when a MapPhysicalMemory is refused with the application pool full), and vka_mem_release gave back every segment the range touched,
// whole: 256 KiB given back under a 208 MiB joined segment took all of it from the GPU, and nothing placed it again (its pools count as placed, mtl_pool_need skips
// them): vertex streams read zeros, storage buffers were not bound, draws were skipped for their index buffers, and models were missing for the rest of the session.
// Now only the range given back leaves: it is noted as a hole (g_hole) and the segment stays as it is, with its Vulkan memory, its buffer and its device address. So
// nothing the GPU or a command buffer being recorded uses is freed or made again (a split into two segments would need new buffers, and with them the replay thread
// and an idle queue, as a join does), and the release waits for no fence. The host then maps fresh inaccessible pages over the hole (hle_svc.c guest_release), which
// replaces that part of the driver's placed map; the Vulkan memory under it stays allocated until the segment goes or is joined. What a hole changes:
// - lookups (vka_addr, vka_addr_run, vka_mem_chunks) answer for the part of the segment between two holes, and "not placed" for an address in one: its CPU pages are
//   no longer the GPU's, whatever the game writes there after it maps the range again;
// - the hole is placed again (compact: the segment's CPU map taken down and mapped placed again in one piece, the hole filled with the bytes the CPU had there, zeros
//   where it was not mapped, which is what the host promises for pages it gave back) when the GPU is given an address in it (cover, from mtl_pool_need: a new pool at
//   that address), when the host maps the range again under a pool that is still live (dm_gfx_guest_open), or when the maps thread compacts the segment;
// - a join over it (join copies the CPU's bytes into the new memory) and the segment's own give-back (unplace copies the readable pages) end it too.
// A segment whose every byte was given back, or one the range covers whole, stays too, all holes, until the pools that reference it are finalized (vka_mem_release,
// below). DM_VK_RELEASE_PART=0: every segment the range touches goes, as before.
// Not done: the Vulkan memory under a hole is not freed (a 16 MiB hole keeps 16 MiB of driver memory until its segment goes or is joined again), and a segment of an
// exported alias (V.fd_alias; never joined) cannot map its hole again: the hole stays unplaced there ([RED] when the GPU is given an address in it).
// g_hole is changed under g_pl and g_rw for writing, read under either; g_nhole is its count for the checks without a lock
static vkh_tab g_hole; static _Atomic int g_nhole;
static int release_part(void) { static int v = -1; if (v < 0) { v = VKA_ENV("DM_VK_RELEASE_PART", 1) != 0; if (!v) VLOG("DM_VK_RELEASE_PART=0: guest memory given back under part of a placed segment takes the whole segment from the GPU"); } return v; }
static int holes_copy(uintptr_t lo, uintptr_t hi, vkh_range **out) {   // the holes in [lo, hi), clipped (caller holds g_pl or g_rw; frees *out); the count, -1 = no memory for them
    *out = NULL; int n = 0, i = vkh_find(&g_hole, lo), j = i; uint64_t a, e;
    while (j < g_hole.n && g_hole.r[j].lo < hi) j++;
    if (j == i) return 0;
    if (!(*out = malloc((size_t)(j - i) * sizeof **out))) return -1;
    while (vkh_next_hole(&g_hole, lo, hi, &i, &a, &e)) (*out)[n++] = (vkh_range){a, e};
    return n;
}
// The protections of the nh holes h in [lo, hi), each read on its own (a hole is the host's anonymous memory, a few runs; the segment around it is split by the dirty
// tracker into more runs than one read takes), into a list the caller frees; gaps: with the placed parts between them as one read-write run each (what an unread
// range is taken as, prot_known). *bad: a hole's runs could not be read, it is taken as inaccessible. NULL = no memory
enum { HOLERUN = 256 };
static prun *hole_runs(const vkh_range *h, int nh, uintptr_t lo, uintptr_t hi, int gaps, int *n_out, int *bad) {
    prun *out = NULL, tmp[HOLERUN]; int n = 0, cap = 0; uintptr_t at = lo; *bad = 0;
    for (int i = 0; i <= nh; i++) {
        uintptr_t gl = at, ge = i < nh ? (uintptr_t)h[i].lo : hi;   // the placed part before hole i (or after the last)
        int k = 0;
        if (i < nh && !(k = prot_runs((uintptr_t)h[i].lo, (uintptr_t)h[i].hi, tmp, HOLERUN))) { tmp[0] = (prun){(uintptr_t)h[i].lo, (uintptr_t)h[i].hi, PROT_NONE}; k = 1; *bad = 1; }
        if (n + k + 1 > cap) { cap = 2 * cap + k + 16; prun *nr = realloc(out, (size_t)cap * sizeof *nr); if (!nr) { free(out); return NULL; } out = nr; }
        if (gaps && ge > gl) out[n++] = (prun){gl, ge, PROT_READ | PROT_WRITE};
        memcpy(out + n, tmp, (size_t)k * sizeof *out); n += k;
        if (i < nh) at = (uintptr_t)h[i].hi;
    }
    *n_out = n;
    return out;
}
static void holes_cut(uintptr_t lo, uintptr_t hi) {   // no address of [lo, hi) is a hole any more; caller holds g_pl
    if (!g_hole.n) return;
    pthread_rwlock_wrlock(&g_rw);
    if (!vkh_cut(&g_hole, lo, hi)) VRED_ONCE("placed memory %#lx+%#lx: no memory to take its ranges given back out of the table: lookups there keep answering not placed", (unsigned long)lo, (unsigned long)(hi - lo));
    atomic_store(&g_nhole, g_hole.n); atomic_fetch_add(&g_sg_gen, 1);   // (the lookup caches hold parts between holes)
    pthread_rwlock_unlock(&g_rw);
}
static int compact(uintptr_t lo, uintptr_t hi);
// PEANUTS end
// DM_VK_DEFER_FREE=1 (off by default): a give-back frees the pool's buffer and memory once the GPU is past the last fence (vka_after) instead of waiting for it first. The game
// finalizes a pool only once its own GPU work is done, so the wait is for later work (What Remains of Edith Finch: 20-35 ms a frame). Only on a driver learned to keep the
// range reserved after vkFreeMemory (g_resv 1, Turnip), where a late free leaves the guest's pages alone; the Adreno driver's free takes them down (seg_free, above)
static int defer_free_on(void) {
    static int v = -1;
    if (v < 0) {
        v = VKA_ENV("DM_VK_DEFER_FREE", 0) != 0;
        if (v) VLOG("DM_VK_DEFER_FREE=1: pool give-backs free their Vulkan memory once the GPU is past the last fence, without waiting, on a driver that keeps a pool's range reserved after vkFreeMemory");
    }
    return v;
}
typedef struct { VkBuffer buf; VkDeviceMemory mem; } seg_defer_t;
static void seg_free_defer_cb(void *arg) {
    seg_defer_t *d = arg;
    if (d->buf) vk.vkDestroyBuffer(V.dev, d->buf, NULL);
    if (d->mem) vk.vkFreeMemory(V.dev, d->mem, NULL);
    free(d);
}
static void unplace(const seg_t *sp) {
    seg_t s = *sp; size_t n = s.hi - s.lo;
    uint64_t fence = vka_fence_last();
    int defer = !s.fd_alias && defer_free_on() && __atomic_load_n(&g_resv, __ATOMIC_ACQUIRE) == 1 && !vka_hung();
    int waited = defer ? 0 : (vka_wait_done(fence, vka_hang_ns()) && !vka_hung());
    // PEANUTS begin: copy overlapping holes before nvn_dirty_hold (avoid g_rw under g_slot_mu), then hold the dirty tracker after vka_wait_done so unplace cannot snapshot or restore a stale PROT_READ (#1444)
    vkh_range *h = NULL; int nh = 0;
    if (atomic_load(&g_nhole)) { pthread_rwlock_rdlock(&g_rw); nh = holes_copy(s.lo, s.hi, &h); pthread_rwlock_unlock(&g_rw); }
    nvn_dirty_hold((const void *)s.lo, n);
    t_logq_on = 1;   // lines from here to the unhold are printed after it (logq_flush)
    // PEANUTS end
    prun pr0[MAXRUN], *pr = pr0; int npr = prot_runs(s.lo, s.hi, pr, MAXRUN), nread = npr, exact = prot_known(pr, &npr, s.lo, s.hi);   // PEANUTS: pr may be the list below
    // PEANUTS begin: runs that were not read are taken as readable, and the copy below would fault on a hole the host holds inaccessible (a segment split by the
    // tracker and by holes has more runs than one read takes): then each hole's own runs, the placed parts between them read-write as before
    prun *hpr = NULL; int hbad = 0;
    if (!nread && nh > 0) {
        int k = 0; if ((hpr = hole_runs(h, nh, s.lo, s.hi, 1, &k, &hbad))) { pr = hpr; npr = k; }
    }
    free(h);
    // PEANUTS end
    // PEANUTS begin: unplace sparse copy-back + single-pass read from placed memory
    uint64_t unp_t0 = mono_ns();
    size_t npages = n >> 12, nbm = (npages + 63) >> 6, nz_cnt = 0;
    uint64_t nz0[128], *nz = nbm <= 128 ? nz0 : calloc(nbm, sizeof *nz);
    if (nz == nz0) memset(nz0, 0, nbm * sizeof *nz0);
    // PEANUTS end
    swap_begin(s.lo, s.hi);
    prot_readonly(pr, npr);
    uint8_t *t = mmap(NULL, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (t != MAP_FAILED)
        for (int k = 0; k < npr; k++) {
            if (pr[k].prot < 0 || !(pr[k].prot & PROT_READ)) continue;
            for (uintptr_t a = pr[k].lo; a < pr[k].hi; a += 4096) {   // PEANUTS: single-pass read + non-zero bitmap
                uint64_t pg[512], o = 0; memcpy(pg, (const void *)a, 4096);
                for (int j = 0; j < 512 && !o; j++) o |= pg[j];
                if (o) {
                    size_t idx = (a - s.lo) >> 12;
                    memcpy(t + (a - s.lo), pg, 4096);
                    if (nz) nz[idx >> 6] |= 1ull << (idx & 63);
                    nz_cnt++;
                }
            }
        }
    if (!s.fd_alias) unmap_placed(s.mem);   // the exported alias is replaced below before its independent driver map is freed
    // DM_VK_UNPLACE_REMAP=1 (experiment, off): map the memory again where the driver likes, so that the address the driver keeps is outside the guest range, then move the
    // pages in before the free (no hole, if the driver's free takes down only its last map). Checked after the free: a range the free took down anyway is [RED]
    void *elsewhere = NULL;
    if (!s.fd_alias && waited && t != MAP_FAILED && VKA_ENV("DM_VK_UNPLACE_REMAP", 0) && (vk.vkMapMemory(V.dev, s.mem, 0, VK_WHOLE_SIZE, 0, &elsewhere) || !elsewhere)) elsewhere = NULL;
    if (!s.fd_alias && !elsewhere) {
        if (defer) {
            atomic_fetch_add(&vka_seg_gen, 1);
            seg_defer_t *d = malloc(sizeof *d);
            if (d) { *d = (seg_defer_t){s.buf, s.mem}; vka_after(fence, seg_free_defer_cb, d); }
            else seg_free(&s, vka_wait_done(fence, vka_hang_ns()) && !vka_hung(), fence);
        } else {
            seg_free(&s, waited, fence);
        }
    }
    // Open: from the driver's vkFreeMemory, which takes the range down (above), to this mremap the guest range has a hole, and another thread's mmap(NULL) (the driver's,
    // libc's malloc: calls this library does not see) could be given part of it. The window is the few microseconds between the two calls, and it cannot be closed here:
    // anything mapped into the range before the free (a reservation, these pages) is taken down by the free, and the free cannot wait until after (the bug above). What
    // is done: sw_hole_check reserves the range and says so ([RED]) when another mapping took part of it, which the mremap then replaces. A driver that keeps the range
    // reserved after an unmap with VK_MEMORY_UNMAP_RESERVE_BIT_EXT, as the extension specifies (the application owns the range from the unmap on), has no hole: the
    // mremap replaces that reservation. DM_VK_UNPLACE_REMAP is the experiment for a driver that does not (not yet tried on the phone)
    if (!s.fd_alias && t != MAP_FAILED) sw_hole_check(s.lo, n, waited && !elsewhere, "giving back pool memory");
    if (t == MAP_FAILED) {
        VRED_ONCE("giving back pool memory %#lx+%#zx: no anonymous pages with its bytes: they are lost", (unsigned long)s.lo, n);
        sw_mmap_fixed(s.lo, n);
    } else {
        void *dst = sw_mmap_fixed(s.lo, n);
        if (dst == MAP_FAILED) {
            VRED_ONCE("giving back pool memory %#lx+%#zx: fixed map failed (errno %d)", (unsigned long)s.lo, n, errno);
        } else if (nz_cnt) {   // PEANUTS begin: copy only non-zero pages back into fresh anonymous memory
            if (!nz || nz_cnt == npages) memcpy(dst, t, n);
            else for (size_t w = 0; w < nbm; w++) {
                uint64_t bits = nz[w];
                while (bits) {
                    int b = __builtin_ctzll(bits); bits &= bits - 1;
                    size_t off = ((w << 6) + (size_t)b) << 12;
                    memcpy((uint8_t *)dst + off, t + off, 4096);
                }
            }
        }   // PEANUTS end
        munmap(t, n);
    }
    if (s.fd_alias) seg_free(&s, waited, fence);
    if (elsewhere) {
        vk.vkUnmapMemory(V.dev, s.mem); seg_free(&s, waited, fence);
        if (msync((void *)s.lo, n, MS_ASYNC)) {   // the free took the range down after all: the bytes are lost
            static int nr; if (nr++ < 4) VRED("DM_VK_UNPLACE_REMAP: the driver's vkFreeMemory took down pool memory %#lx+%#zx after the anonymous pages moved in: the experiment fails on this driver (the bytes are lost)", (unsigned long)s.lo, n);
            sw_mmap_fixed(s.lo, n);
        } else { static int nl; if (!nl++) VLOG("DM_VK_UNPLACE_REMAP: pool memory %#lx+%#zx freed after the anonymous pages moved in, and the range stayed mapped", (unsigned long)s.lo, n); }
    }
    for (int k = 0; k < npr; k++) if (pr[k].prot >= 0 && pr[k].prot != (PROT_READ | PROT_WRITE)) sw_mprotect(pr[k].lo, pr[k].hi - pr[k].lo, pr[k].prot);
    swap_end_ok(t != MAP_FAILED && exact);   // (marked as well when a call failed, e.g. the mremap and its fallback map)
    swap_end();
    // PEANUTS begin: release dirty-page hold after swap_end and log any hole-read warning outside the hold (#1444)
    nvn_dirty_unhold();
    logq_flush();
    if (!nread && nh > 0 && (hbad || !hpr)) VRED("giving back pool memory %#lx+%#zx: the protections of the ranges given back inside it (%d) could not be read: %s", (unsigned long)s.lo, n, nh,
                                                 hpr ? "they are taken as inaccessible (bytes the game wrote there since are lost)" : "the whole range is taken as readable");
    // PEANUTS end
    // PEANUTS begin: free bitmap and log sparse give-back stats outside swap
    if (nz && nz != nz0) free(nz);
    static _Atomic uint64_t g_unp_n, g_unp_pg, g_unp_nz, g_unp_ns;
    uint64_t unp_n = atomic_fetch_add(&g_unp_n, 1) + 1;
    uint64_t unp_pg = atomic_fetch_add(&g_unp_pg, npages) + npages;
    uint64_t unp_nz = atomic_fetch_add(&g_unp_nz, nz_cnt) + nz_cnt;
    uint64_t unp_dt = mono_ns() - unp_t0;
    uint64_t unp_ns = atomic_fetch_add(&g_unp_ns, unp_dt) + unp_dt;
    if (unp_n <= 4 || !(unp_n & 31))
        VLOG("placed memory: %llu give-backs: %.1f MiB non-zero of %.1f MiB (%.0f%% skipped), %.0f ms",
             (unsigned long long)unp_n, unp_nz / 256.0, unp_pg / 256.0,
             unp_pg ? 100.0 * (double)(unp_pg - unp_nz) / (double)unp_pg : 0.0, unp_ns / 1e6);
    // PEANUTS end
    free(hpr);   // PEANUTS
    uint64_t left = vka_mem_placed_bytes(NULL);
    static int nlog; if (nlog++ < 4) VLOG("pool memory %#lx+%#zx given back as anonymous memory (%.2f GiB placed)", (unsigned long)s.lo, n, left / 1073741824.0);
}
// PEANUTS: the holes of a segment given back end with it (unplace reads them, so they stay until it is done; no placement comes to the range before pend_done)
static void holes_gone(uintptr_t lo, uintptr_t hi) { if (!atomic_load(&g_nhole)) return; pthread_mutex_lock(&g_pl); holes_cut(lo, hi); pthread_mutex_unlock(&g_pl); }
static void unplace_all(segvec *v) { for (int i = 0; i < v->n; i++) { unplace(&v->s[i]); holes_gone(v->s[i].lo, v->s[i].hi); pend_done(v->s[i].lo, v->s[i].hi); } free(v->s); *v = (segvec){0}; }   // PEANUTS: holes_gone

// The segments one pool holds references on (by start)
typedef struct { uintptr_t *lo; int n, cap; } seglist;
static void sl_add(seglist *l, uintptr_t lo) { if (l->n == l->cap) { l->cap = l->cap ? l->cap * 2 : 2; l->lo = realloc(l->lo, (size_t)l->cap * sizeof *l->lo); } l->lo[l->n++] = lo; }
static int sl_has(const seglist *l, uintptr_t lo) { for (int i = 0; i < l->n; i++) if (l->lo[i] == lo) return 1; return 0; }
static int place_ref(uintptr_t lo, uintptr_t hi, VkDeviceSize *grow, seglist *l) { if (!place(lo, hi, grow)) return 0; sl_add(l, lo); return 1; }
// Make [lo, hi) GPU-visible: segments over what no segment covers yet, references on the ones that do, all listed in l. 0 = some part is not placed. Caller holds g_pl
// (so the table changes under no one else here: it is read without g_rw, and written under it), except while pend_wait waits: then the step starts again at a.
// A segment l lists already (a pool placed by parts holds its earlier parts there) takes no second reference
static int cover(uintptr_t lo, uintptr_t hi, seglist *l) {
    int ok = 1;
    for (uintptr_t a = lo; a < hi;) {
        int k = sg_find(a);
        if (k >= 0 && a < g_sg[k].hi) {
            // PEANUTS begin: a range given back inside this segment lies in the ask: its CPU pages are the host's, not the GPU's, until the segment's map is made whole
            if (atomic_load_explicit(&g_nhole, memory_order_relaxed) && vkh_over(&g_hole, a, hi < g_sg[k].hi ? hi : g_sg[k].hi) && !compact(g_sg[k].lo, g_sg[k].hi)) {
                static _Atomic int nred; if (atomic_fetch_add(&nred, 1) < 8) VRED("pool memory %#lx+%#lx: a range given back inside placed memory %#lx+%#lx lies in it and could not be placed again (%s): the GPU does not see that range",
                    (unsigned long)a, (unsigned long)(hi - a), (unsigned long)g_sg[k].lo, (unsigned long)(g_sg[k].hi - g_sg[k].lo), g_sg[k].fd_alias ? "an exported alias" : "its protections were not read, or no memory");
                ok = 0;
            }
            // PEANUTS end
            if (!sl_has(l, g_sg[k].lo)) { pthread_rwlock_wrlock(&g_rw); g_sg[k].refs++; pthread_rwlock_unlock(&g_rw); sl_add(l, g_sg[k].lo); }
            a = g_sg[k].hi; continue;
        }
        uintptr_t e = k + 1 < g_nsg && g_sg[k + 1].lo < hi ? g_sg[k + 1].lo : hi;   // the gap up to the next segment
        VkDeviceSize grow = 0;
        if (pend_wait(a, e)) continue;
        if (place_ref(a, e, &grow, l)) { a = e; continue; }
        if (grow) {   // the driver wants more than the gap: take the bytes after it too, when nothing placed is there
            uintptr_t g = a + ((grow + pg_align() - 1) & ~(VkDeviceSize)(pg_align() - 1));
            if (k + 1 >= g_nsg || g_sg[k + 1].lo >= g) { if (pend_wait(a, g)) continue; if (place_ref(a, g, NULL, l)) { a = g; continue; } }
            VRED("pool memory %#lx+%#lx: the driver wants %llu bytes, which would overlap placed memory: not placed", (unsigned long)a, (unsigned long)(e - a), (unsigned long long)grow);
            ok = 0; a = e; continue;
        }
        uintptr_t piece = V.max_alloc ? (uintptr_t)V.max_alloc & ~(pg_align() - 1) : 0;
        if (piece && e - a > piece) {   // larger than one allocation can be: pieces of maxMemoryAllocationSize (a lookup answers within one piece)
            VLOG("pool memory %#lx+%#lx is larger than one allocation: placed in pieces of %lu MiB", (unsigned long)a, (unsigned long)(e - a), (unsigned long)(piece >> 20));
            for (uintptr_t b = a; b < e; b += piece) ok &= place_ref(b, b + piece < e ? b + piece : e, NULL, l);
            a = e; continue;
        }
        ok = 0; a = e;
    }
    return ok;
}
// Drop a pool's references; segments no pool needs any more are given back. Caller holds g_pl and g_rw for writing
static void uncover(seglist *l, segvec *v) {
    for (int j = 0; j < l->n; j++) { int k = sg_find(l->lo[j]); if (k >= 0 && g_sg[k].lo == l->lo[j] && --g_sg[k].refs <= 0) detach(k, v); }
    free(l->lo); *l = (seglist){0};
}

// Without placed maps (an emulator's driver), host memory the GPU sees: one allocation of the guest type mapped wherever the driver maps it, entered as a segment at that address.
// For the selftest only (a game's pools must sit at their own addresses); it stays for the process's life
void *vka_mem_mapped(size_t n) {
    if (!vka_init()) return NULL;
    seg_t s = {.refs = 1 << 30}; void *p = NULL; VkMemoryRequirements mr;
    if (!(s.buf = seg_buffer(n))) return NULL;
    vk.vkGetBufferMemoryRequirements(V.dev, s.buf, &mr);
    VkMemoryAllocateFlagsInfo af = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO, .flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT};
    VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .pNext = V.bda ? &af : NULL, .allocationSize = mr.size, .memoryTypeIndex = V.guest_type};
    if (V.guest_type == UINT32_MAX || !(mr.memoryTypeBits >> V.guest_type & 1) || vk.vkAllocateMemory(V.dev, &ai, NULL, &s.mem) || vk.vkBindBufferMemory(V.dev, s.buf, s.mem, 0)
        || vk.vkMapMemory(V.dev, s.mem, 0, VK_WHOLE_SIZE, 0, &p)) { vk.vkDestroyBuffer(V.dev, s.buf, NULL); if (s.mem) vk.vkFreeMemory(V.dev, s.mem, NULL); return NULL; }
    memset(p, 0, n);
    s.lo = (uintptr_t)p; s.hi = s.lo + n;
    if (V.bda) { VkBufferDeviceAddressInfo bdi = {VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, .buffer = s.buf}; s.bda = vk.vkGetBufferDeviceAddress(V.dev, &bdi); }
    pthread_mutex_lock(&g_pl); pthread_rwlock_wrlock(&g_rw); sg_insert(&s); pthread_rwlock_unlock(&g_rw); pthread_mutex_unlock(&g_pl);
    return p;
}

// The host gives [lo, hi) back (heap shrink, UnmapPhysicalMemory). A segment there stays, with what the range covers of it noted as a hole ("Ranges given back inside
// placed memory", above), also when the range covers all of it: a segment in the table is referenced by a pool that is live or being finalized, and it goes at that
// pool's finalize (mtl_pool_del), through the pool's own references. Xenoblade Chronicles X makes small pools (0x2000-0x5000) in a block it maps with
// MapPhysicalMemory, then its main thread unmaps the block while another thread finalizes the pools, in either order. Giving such a segment back here (as before)
// left the pools' references naming a segment that had gone: the finalize then dropped a reference on whatever segment sat at that address. Kept, the segment's Vulkan
// memory (a few pages there) stays allocated until the finalize; lookups answer "not placed" for all of it meanwhile.
// Before it looks, the release waits for give-backs over the range that another thread has started (mtl_pool_del: the segment left the table, unplace runs without
// g_pl): returning at once let the host map inaccessible pages over a range that unplace was still reading and mapping read-write again (#1334: SIGSEGV in unplace,
// a read of a page given back). The wait drops g_pl and g_rw. Lock order: the host holds its map lock (hle_svc.c g_map_lock) here, then g_pl, then g_pend.mu; a
// give-back takes g_rw, g_swmu, g_pl (holes_gone) and g_pend.mu, never the host's map lock, and its fence wait needs only the replay thread, which never takes the
// host's map lock either (hle_svc.c dm_guest_read_mapped). DM_VK_RELEASE_PART=0: every segment the range touches is taken from the GPU, as before holes
static void lazy_release_note(uintptr_t lo, uintptr_t hi);
static int pool_over(uintptr_t lo, uintptr_t hi, uintptr_t *mem, uint64_t *size);   // PEANUTS: a live pool over [lo, hi) (Pools, below)
static _Atomic uint64_t g_rel_live, g_rel_whole;   // give-backs under a live pool's segment kept as holes, and of those, the ones over a whole segment
int vka_mem_release(uintptr_t lo, uintptr_t hi) {
    if (!vka_ok() || hi <= lo) return 0;
    segvec v = {0};
    struct { uintptr_t lo, hi, slo, shi; int whole; } part[4]; int npart = 0, nholes = 0; uint64_t hbytes = 0;   // PEANUTS: the holes this call made (the first 4, for its lines)
    pthread_mutex_lock(&g_pl);
    while (pend_wait_as(lo, hi, "before the host gives the range back")) {}   // (detach runs under g_pl: none starts over the range after this but ours)
    pthread_rwlock_wrlock(&g_rw);
    int k = sg_find(lo); if (k < 0 || g_sg[k].hi <= lo) k++;
    while (k < g_nsg && g_sg[k].lo < hi) {
        uint64_t clo, chi; int plan = vkh_release_plan(&g_hole, g_sg[k].lo, g_sg[k].hi, lo, hi, release_part(), &clo, &chi);
        if (plan == VKH_NONE) { k++; continue; }
        if (plan == VKH_HOLE) {
            if (npart < 4) part[npart++] = (typeof(part[0])){(uintptr_t)clo, (uintptr_t)chi, g_sg[k].lo, g_sg[k].hi, vkh_covers(&g_hole, g_sg[k].lo, g_sg[k].hi)};
            atomic_fetch_add(&g_sg_gen, 1);   // (the lookup caches hold the segment, or its parts between the holes it had)
            k++; continue;
        }
        static _Atomic int nred; if (atomic_fetch_add(&nred, 1) < 8) VRED("guest memory %#lx+%#lx is given back under pool memory %#lx+%#lx (%s): that memory leaves the GPU, and a later finalize of its pool finds the segment gone",
                                                                          (unsigned long)lo, (unsigned long)(hi - lo), (unsigned long)g_sg[k].lo, (unsigned long)(g_sg[k].hi - g_sg[k].lo), release_part() ? "no memory to note it as a range given back" : "DM_VK_RELEASE_PART=0");
        detach(k, &v);
    }
    atomic_store(&g_nhole, g_hole.n); nholes = g_hole.n; hbytes = vkh_bytes(&g_hole);   // PEANUTS
    pthread_rwlock_unlock(&g_rw); pthread_mutex_unlock(&g_pl);
    unplace_all(&v);
    // PEANUTS begin: the lines of the holes made (outside the table's lock). Under a pool that is still live the game gave back memory its pool still names: the
    // segment stays until the pool is finalized (counted); with no live pool there it is the range of a finalized pool that a joined segment still held, or of a pool
    // being finalized right now
    for (int i = 0; i < npart; i++) {
        uintptr_t pm = 0; uint64_t psz = 0;
        static _Atomic int nlog; int c;
        if (part[i].whole ? pool_over(part[i].slo, part[i].shi, &pm, &psz) : pool_over(part[i].lo, part[i].hi, &pm, &psz)) {
            uint64_t n = atomic_fetch_add(&g_rel_live, 1) + 1, w = atomic_load(&g_rel_whole) + (part[i].whole ? 1 : 0); if (part[i].whole) atomic_fetch_add(&g_rel_whole, 1);
            if (n <= 8 || !(n & 63)) VLOG("guest memory %#lx+%#lx is given back under live pool memory %#lx+%#llx: %#lx+%#lx of placed memory %#lx+%#lx is not placed until it is mapped again%s (%llu such give-backs, %llu over a whole segment)",
                                          (unsigned long)lo, (unsigned long)(hi - lo), (unsigned long)pm, (unsigned long long)psz, (unsigned long)part[i].lo, (unsigned long)(part[i].hi - part[i].lo), (unsigned long)part[i].slo, (unsigned long)(part[i].shi - part[i].slo),
                                          part[i].whole ? "; the segment is kept until its pools are finalized" : ", the rest stays", (unsigned long long)n, (unsigned long long)w);
        } else if ((c = atomic_fetch_add(&nlog, 1)) < 8 || !(c & 63))
            VLOG("guest memory %#lx+%#lx is given back inside placed memory %#lx+%#lx (no live pool there): %#lx+%#lx is no longer placed, %s (%d ranges given back inside placed memory now, %.1f MiB)",
                 (unsigned long)lo, (unsigned long)(hi - lo), (unsigned long)part[i].slo, (unsigned long)(part[i].shi - part[i].slo), (unsigned long)part[i].lo, (unsigned long)(part[i].hi - part[i].lo),
                 part[i].whole ? "the segment goes when the pool being finalized drops it" : "the rest stays", nholes, hbytes / 1048576.0);
    }
    // PEANUTS end
    lazy_release_note(lo, hi);   // pools not placed yet over the range: their storage leaves the guest too
    fb_gone(lo, hi, 0);          // file-backed pieces there: dropped (the host maps fresh pages over the range next)
    return 0;
}

// The segments this thread found, by address block (the draws look up their vertex and uniform buffers, ~10 lookups a draw): valid while g_sg_gen stands.
// A segment is unplaced only after the last fence reserved has completed (unplace), so one still in a cache that the generation has not caught yet is not freed under
// a submission that uses it
// A slot also holds the gap around the last address it missed, [ng[0], ng[1]) with no segment in it: an address in no segment took g_rw and the search every time (DOOM
// Eternal: ~1 M lookups a second, 99 % of the misses). Slots are a hash of the 64 KiB block: a plain mask put ranges 64 MiB apart in one slot
enum { NLC = 1024 };   // direct-mapped by 64 KiB block of the address: the level's ~8,000 draws read buffers in ~1,000 segments
typedef struct { uint64_t gen; seg_t s[NLC]; uintptr_t ng[NLC][2]; } lcache;
_Static_assert(NLC == 1 << (64 - 54), "lookup hashes into the top 10 bits");
static __thread lcache *t_lc;
// The recording thread's cache outside TLS: a __thread variable of a dlopen'ed library is reached through the dynamic TLS descriptor resolver at every access, and the
// lookups run ~10 times a draw (profile p2: the lookup 8 % of the replay thread, the resolver in it). The first thread that records a submission (vka_mem_rec_thread) owns it
// for the life of the process; any other thread keeps its own TLS cache, so the global one is only ever touched by its owner (DM_VK_LC_GLOBAL=0: TLS for every thread)
static lcache g_rlc; static _Atomic(void *) g_rlc_tp;
void vka_mem_rec_thread(void) {
    void *tp = __builtin_thread_pointer(), *none = NULL;
    if (!atomic_load_explicit(&g_rlc_tp, memory_order_relaxed) && VKA_ENV("DM_VK_LC_GLOBAL", 1)) atomic_compare_exchange_strong(&g_rlc_tp, &none, tp);
}
static const seg_t *lookup(uintptr_t a, seg_t *tmp) {   // the segment holding a, or NULL
    lcache *c;
    if (__builtin_thread_pointer() == atomic_load_explicit(&g_rlc_tp, memory_order_relaxed)) c = &g_rlc;
    else { c = t_lc; if (!c) c = t_lc = calloc(1, sizeof *c); }
    uint64_t gen = atomic_load_explicit(&g_sg_gen, memory_order_acquire);
    unsigned li = (unsigned)((uint64_t)(a >> 16) * 0x9E3779B97F4A7C15ull >> 54);
    seg_t *e = c ? &c->s[li] : NULL;
    if (e && c->gen == gen) {
        if (a >= e->lo && a < e->hi) return e;
        if (a >= c->ng[li][0] && a < c->ng[li][1]) return NULL;   // in the gap this slot last found
    }
    if (pthread_rwlock_tryrdlock(&g_rw)) {   // contended: a table edit holds it
        uint64_t t0 = mono_ns(); pthread_rwlock_rdlock(&g_rw);
        atomic_fetch_add_explicit(c == &g_rlc ? &g_lkw_rec_ns : &g_lkw_oth_ns, mono_ns() - t0, memory_order_relaxed);
    }
    gen = atomic_load_explicit(&g_sg_gen, memory_order_relaxed);
    if (c && c->gen != gen) { memset(c->s, 0, sizeof c->s); memset(c->ng, 0, sizeof c->ng); c->gen = gen; }
    int i = sg_find(a); const seg_t *r = NULL;
    if (i >= 0 && a < g_sg[i].hi) {
        *tmp = g_sg[i]; r = tmp;
        // PEANUTS begin: with ranges given back inside segments, the answer is the part of the segment around a that holds none (its start boff bytes into the buffer), and none for an address in one
        if (g_hole.n) {
            uint64_t plo, phi;
            if (!vkh_piece(&g_hole, tmp->lo, tmp->hi, a, &plo, &phi)) r = NULL;
            else { tmp->boff = plo - tmp->lo; if (tmp->bda) tmp->bda += tmp->boff; tmp->lo = (uintptr_t)plo; tmp->hi = (uintptr_t)phi; }
        }
        // PEANUTS end
        if (c && r) *e = *tmp;   // PEANUTS: the answer (was g_sg[i])
    } else if (c) {   // in no segment: the gap from the segment before a to the one after it
        c->ng[li][0] = i >= 0 ? g_sg[i].hi : 0; c->ng[li][1] = i + 1 < g_nsg ? g_sg[i + 1].lo : UINTPTR_MAX;
    }
    pthread_rwlock_unlock(&g_rw);
    return r;
}
int vka_addr(uint64_t addr, uint64_t len, VkBuffer *buf, VkDeviceSize *off, VkDeviceAddress *bda) {
    seg_t tmp; const seg_t *g = lookup((uintptr_t)addr, &tmp);
    int ok = g && addr + len <= g->hi;
    if (ok) { if (buf) *buf = g->buf; if (off) *off = addr - g->lo + g->boff; if (bda) *bda = g->bda ? g->bda + (addr - g->lo) : 0; }   // PEANUTS: boff
    return ok;
}

// Diagnostics (DM_VK_NANSCAN): the segment holding addr and its neighbours
void vka_mem_describe(uint64_t addr, char *out, size_t n) {
    pthread_rwlock_rdlock(&g_rw);
    int i = sg_find((uintptr_t)addr); size_t o = 0;
    o += (size_t)snprintf(out + o, n - o, "%d segments; ", g_nsg);
    for (int k = i - 1; k <= i + 1 && o < n; k++) if (k >= 0 && k < g_nsg)
        o += (size_t)snprintf(out + o, n - o, "%s[%#lx-%#lx refs %d mem %#llx] ", k == i ? "*" : "", (unsigned long)g_sg[k].lo, (unsigned long)g_sg[k].hi, g_sg[k].refs, (unsigned long long)(uintptr_t)g_sg[k].mem);
    pthread_rwlock_unlock(&g_rw);
}
uint64_t vka_addr_run(uint64_t addr, uint64_t len, VkBuffer *buf, VkDeviceSize *off) {
    seg_t tmp; const seg_t *g = lookup((uintptr_t)addr, &tmp); uint64_t n = 0;
    if (g) { n = g->hi - addr; if (n > len) n = len; *buf = g->buf; *off = addr - g->lo + g->boff; }   // PEANUTS: boff
    return n;
}

// PEANUTS begin: GPU bindings resolve NVN virtual pools, queue targeted cross-pool segment joins, and support CPU reads through virtual-pool mappings
static void rjoin_queue(uintptr_t a, uintptr_t e, const char *why);
uint64_t nvn_sparse_run(uint64_t addr, uint64_t len, uint64_t *physical);
// The replay thread's translations, remembered (DM_VK_GAR_MEMO, live, default 1): it translates the same few buffer ranges thousands of times a frame (DOOM Eternal binds
// ~67,000 buffer ranges a frame, 82 % of them the range the draw before bound). A translation depends only on the segment map and the virtual pools' maps, so a slot keyed
// by address, length and both generations answers a repeat without the segment and chunk lookups. The generations are read before translating: a change during it leaves
// a stale key. Only the thread that owns the global lookup cache (vka_mem_rec_thread) reads or writes the slots
typedef struct { uint64_t addr, len, sg, vp, run; VkBuffer buf; VkDeviceSize off; } gar_ent;
static gar_ent g_gar[4096];
static uint64_t gpu_addr_run(uint64_t addr, uint64_t len, VkBuffer *buf, VkDeviceSize *off);
uint64_t vka_gpu_addr_run(uint64_t addr, uint64_t len, VkBuffer *buf, VkDeviceSize *off) {
    if (!len || __builtin_thread_pointer() != atomic_load_explicit(&g_rlc_tp, memory_order_relaxed) || !VKA_ENV("DM_VK_GAR_MEMO", 1)) return gpu_addr_run(addr, len, buf, off);
    uint64_t sg = atomic_load_explicit(&g_sg_gen, memory_order_acquire), vp = nvn_sparse_gen();
    gar_ent *e = &g_gar[(addr ^ (len << 32 | len >> 32)) * 0x9E3779B97F4A7C15ull >> 52];   // (52: the top 12 bits, 4,096 slots)
    if (e->addr == addr && e->len == len && e->sg == sg && e->vp == vp) { *buf = e->buf; *off = e->off; return e->run; }
    uint64_t run = gpu_addr_run(addr, len, buf, off);
    if (run) *e = (gar_ent){addr, len, sg, vp, run, *buf, *off};
    return run;
}
static uint64_t gpu_addr_run(uint64_t addr, uint64_t len, VkBuffer *buf, VkDeviceSize *off) {
    uint64_t run = vka_addr_run(addr, len, buf, off);
    if (run || !len) return run;
    uint64_t physical = 0;
    uint64_t mapped = nvn_sparse_run(addr, len, &physical);
    if (!mapped) return 0;
    // PEANUTS: placement only when a piece is not placed yet: a range over several placed buffers otherwise
    // takes pool_need's locked scan on every lookup (DOOM Eternal's job threads, ~36k a second)
    run = vka_addr_run(physical, mapped, buf, off);
    uint64_t cov = run;
    for (VkBuffer cb; cov && cov < mapped;) {
        VkDeviceSize co;
        uint64_t r = vka_addr_run(physical + cov, mapped - cov, &cb, &co);
        if (!r) break;
        cov += r;
    }
    if (cov < mapped) {
        mtl_pool_need((const void *)(uintptr_t)physical, mapped, "a buffer in an NVN virtual pool");
        run = vka_addr_run(physical, mapped, buf, off);
    }
    if (run && run < mapped) {
        VkBuffer nb; VkDeviceSize no;
        if (vka_addr_run(physical + run, 1, &nb, &no))
            rjoin_queue((uintptr_t)physical, (uintptr_t)(physical + mapped), "virtual pool buffer");
    }
    static _Atomic int logged;
    if (!atomic_exchange(&logged, 1)) VLOG("virtual pool buffer %#llx resolves to %#llx (%llu of %llu bytes placed)",
                                           (unsigned long long)addr, (unsigned long long)physical, (unsigned long long)run, (unsigned long long)mapped);
    return run;
}
// Windows over a virtual pool: a range the game gives the GPU in one piece (a storage buffer) whose bytes lie in several runs of physical memory, which vka_gpu_addr_run cannot make
// one buffer range. A virtual pool is built from the game's physical pools, mapped at virtual offsets of their own, and a pool is placed as a segment (one VkDeviceMemory, one
// VkBuffer) of its own: Monster Hunter Rise maps 4 MiB pools one after another into a virtual range, and its allocator hands them out downwards, so virtual piece k + 1 lies
// 4 MiB below piece k in guest memory: adjacent, but in the opposite order, which no join of segments can make one range. A range of 10 to 24 MiB of such a pool was bound as its first 4 MiB
// and the shaders read past that (robustness is off): the shadow pixel shaders walk a tree in an 18.9 MiB window, so their loops ran on garbage and never ended (the GPU hung on both
// drivers), and the vertex and compute shaders that read the rest of such buffers (the characters') read garbage too.
// The window is one sparse buffer over the range (sparse binding and residency), whose granules are bound, in virtual order, to the memory the segments already hold: no copy, and
// the GPU's writes to it are the game's (the same bytes as the segment buffers). Binds go through vka_sparse.c's queue (before the next submission, which every later one waits
// for); the pieces are looked up again when the table of segments or the virtual pool's maps change (vka_gmem_gen). A gap with nothing mapped stays unbound and reads 0.
// DM_VK_VWIN=0 turns it off (then a storage buffer is cut at its first run, as before)
enum { VW_MAX = 24, VW_PIECES = 128, VW_GRAN = 65536 };
typedef struct { uint64_t v, n; VkDeviceMemory mem; VkDeviceSize moff; } vpiece;
typedef struct { uint64_t lo, hi; VkBuffer buf; vka_gmem_gen_t gen; int np, ready; vpiece p[VW_PIECES]; } vwin;
static vwin g_vw[VW_MAX]; static int g_nvw; static pthread_mutex_t g_vwmu = PTHREAD_MUTEX_INITIALIZER;
static uint64_t vw_up(uint64_t n) { return (n + VW_GRAN - 1) & ~(uint64_t)(VW_GRAN - 1); }
// The pieces of physical memory (each inside one segment) behind [lo, hi), by virtual address, merged where both the virtual and the memory offsets follow on; -1: a piece the granule
// cannot bind (its virtual start, its memory offset, or its rounded-up end past its segment)
static int vw_pieces(uint64_t lo, uint64_t hi, vpiece *out, int cap, char *why, size_t nw) {
    int np = 0; why[0] = 0;
    for (uint64_t pos = lo; pos < hi;) {
        uint64_t ph = 0, k = nvn_sparse_run(pos, hi - pos, &ph);
        if (!k) { pos += 4096; continue; }   // nothing mapped here
        mtl_pool_need((const void *)(uintptr_t)ph, k, "a buffer in an NVN virtual pool");
        for (uint64_t done = 0; done < k;) {
            seg_t tmp; const seg_t *g = lookup((uintptr_t)(ph + done), &tmp);
            if (!g) break;   // not placed (it stays unbound)
            uint64_t n = g->hi - (ph + done); if (n > k - done) n = k - done;
            VkDeviceSize moff = (ph + done) - g->lo + g->boff, segsz = g->hi - g->lo + g->boff;   // (a buffer is bound to its memory at 0)
            uint64_t v = pos + done;
            if ((v - lo) % VW_GRAN || moff % VW_GRAN || moff + vw_up(n) > segsz) {
                snprintf(why, nw, "piece at virtual +%#llx (%#llx bytes) is %#llx into its segment of %#llx bytes (sparse granule %u)", (unsigned long long)(v - lo), (unsigned long long)n, (unsigned long long)moff, (unsigned long long)segsz, VW_GRAN); return -1; }
            if (np && out[np - 1].mem == g->mem && out[np - 1].v + out[np - 1].n == v && out[np - 1].moff + out[np - 1].n == moff && !(out[np - 1].n % VW_GRAN)) out[np - 1].n += n;
            else { if (np == cap) { snprintf(why, nw, "more than %d pieces", cap); return -1; } out[np++] = (vpiece){v, n, g->mem, moff}; }
            done += n;
        }
        pos += k;
    }
    return np;
}
#define VW_SAME(a, b) ((a).v == (b).v && (a).n == (b).n && (a).mem == (b).mem && (a).moff == (b).moff)
// Make the window's binds current (caller holds g_vwmu): the pieces it has that are gone are unbound, the new ones bound (both queued: vks_buf_bind); 1 = current
static int vw_sync(vwin *w) {
    vka_gmem_gen_t gen = vka_gmem_gen();   // (read before the pieces: a change while they are looked up makes the next call look again)
    if (w->ready && vka_gmem_gen_eq(w->gen, gen)) return 1;
    vpiece np[VW_PIECES]; char why[200]; int n = vw_pieces(w->lo, w->hi, np, VW_PIECES, why, sizeof why);
    if (n < 0) { static _Atomic int k; if (atomic_fetch_add(&k, 1) < 6) VRED("virtual window %#llx+%#llx: %s: the range stays cut at its first run", (unsigned long long)w->lo, (unsigned long long)(w->hi - w->lo), why); return 0; }
    for (int i = 0; i < w->np; i++) {
        int keep = 0; for (int j = 0; j < n && !keep; j++) keep = VW_SAME(w->p[i], np[j]);
        if (!keep) vks_buf_bind(w->buf, w->p[i].v - w->lo, vw_up(w->p[i].n), VK_NULL_HANDLE, 0);
    }
    int nb = 0;
    for (int j = 0; j < n; j++) {
        int had = 0; for (int i = 0; i < w->np && !had; i++) had = VW_SAME(w->p[i], np[j]);
        if (!had) { vks_buf_bind(w->buf, np[j].v - w->lo, vw_up(np[j].n), np[j].mem, np[j].moff); nb++; }
    }
    static _Atomic int logged; if (nb && atomic_fetch_add(&logged, 1) < 16)
        VLOG("virtual window %#llx+%#llx: %d piece%s of physical memory bound as one buffer (%d new binds)", (unsigned long long)w->lo, (unsigned long long)(w->hi - w->lo), n, n == 1 ? "" : "s", nb);
    memcpy(w->p, np, (size_t)n * sizeof *np); w->np = n; w->gen = gen; w->ready = 1;
    return 1;
}
static vwin *vw_new(uint64_t lo, uint64_t hi) {
    if (g_nvw == VW_MAX) { VRED_ONCE("virtual windows: all %d in use, a range stays cut at its first run", VW_MAX); return NULL; }
    VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .flags = VK_BUFFER_CREATE_SPARSE_BINDING_BIT | VK_BUFFER_CREATE_SPARSE_RESIDENCY_BIT, .size = hi - lo,
        .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                 VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT |
                 VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_TEXEL_BUFFER_BIT};
    VkBuffer b = VK_NULL_HANDLE; VkResult r = vk.vkCreateBuffer(V.dev, &bi, NULL, &b);
    if (r) { VRED_ONCE("virtual window: vkCreateBuffer %d (%llu bytes): a range stays cut at its first run", r, (unsigned long long)(hi - lo)); return NULL; }
    VkMemoryRequirements mr; vk.vkGetBufferMemoryRequirements(V.dev, b, &mr);
    if (!mr.alignment || VW_GRAN % mr.alignment || V.guest_type == UINT32_MAX || !(mr.memoryTypeBits >> V.guest_type & 1)) {
        VRED_ONCE("virtual window: the sparse buffer needs alignment %llu and memory types %#x, not the guest type %u at %u: ranges stay cut at their first run", (unsigned long long)mr.alignment, mr.memoryTypeBits, V.guest_type, VW_GRAN);
        vk.vkDestroyBuffer(V.dev, b, NULL); return NULL;
    }
    vwin *w = &g_vw[g_nvw++]; memset(w, 0, sizeof *w); w->lo = lo; w->hi = hi; w->buf = b; return w;
}
// [addr, addr + len) of a virtual pool as one range of a sparse buffer (*buf at *off), len bytes of it; 0: not possible (the caller keeps what vka_gpu_addr_run gave)
uint64_t vka_vwin_run(uint64_t addr, uint64_t len, VkBuffer *buf, VkDeviceSize *off) {
    static int on = -1; if (on < 0) on = V.sparse_buf && VKA_ENV("DM_VK_VWIN", 1) && vks_timeline();
    if (!on || !len || vka_hung()) return 0;
    // The window starts at addr itself, not at its granule: a sparse buffer's offsets only have to follow the memory's (the pools are 2 MiB aligned), and a game's buffer may start
    // anywhere in the virtual granule (Monster Hunter Rise's at 32 KiB into it)
    uint64_t lo = addr, hi = addr + vw_up(len), r = 0;
    pthread_mutex_lock(&g_vwmu);
    vwin *w = NULL; for (int i = 0; i < g_nvw && !w; i++) if (g_vw[i].lo <= addr && addr + len <= g_vw[i].hi) w = &g_vw[i];
    if (!w) w = vw_new(lo, hi);
    if (w && vw_sync(w) && w->np > 0) { *buf = w->buf; *off = addr - w->lo; r = len; }   // no piece placed: 0, so the caller keeps the first run (or counts it unplaced)
    pthread_mutex_unlock(&g_vwmu);
    return r;
}
int vka_gpu_addr(uint64_t addr, uint64_t len, VkBuffer *buf, VkDeviceSize *off) {
    return len != 0 && vka_gpu_addr_run(addr, len, buf, off) == len;
}
int plat_mem_read(uint64_t addr, void *buf, size_t len);
uint64_t dm_guest_unmapped(uintptr_t addr, uint64_t len);
int vka_cpu_read_gpu(uint64_t addr, uint64_t n, void *out) {
    if (!n) return 1;
    if (vka_addr(addr, n, NULL, NULL, NULL)) { if (out) memcpy(out, (const void *)(uintptr_t)addr, (size_t)n); return 1; }
    uint64_t done = 0;
    while (done < n) {
        uint64_t phys = 0;
        uint64_t k = nvn_sparse_run(addr + done, n - done, &phys);
        if (!k) return 0;
        if (out) {
            if (vka_addr(phys, k, NULL, NULL, NULL)) memcpy((uint8_t *)out + done, (const void *)(uintptr_t)phys, (size_t)k);
            else if (plat_mem_read(phys, (uint8_t *)out + done, (size_t)k)) return 0;
        } else if (!vka_addr(phys, k, NULL, NULL, NULL) && dm_guest_unmapped((uintptr_t)phys, k)) return 0;
        done += k;
    }
    return 1;
}
// PEANUTS end

// Raw global memory's sink (dmsh_abi.h DMSH_GMEM_MAP_*, entry 0's words 6 and 7; vk_android_spv.py gmem_sink): the device address of a buffer of its own that the library's
// branchless helpers load from and store to when an address lies in no pool, so such an access touches no guest memory (the translator's helpers skipped it in a branch).
// The buffer is 16 KiB, the sink the 8 KiB-aligned address in it. Made once; 0 without buffer device addresses or when it could not be made (logged)
uint64_t vka_mem_sink(void) {
    static uint64_t bda; static int tried;
    if (tried || !V.bda) return bda;
    tried = 1;
    VkBuffer b; VkDeviceMemory mem; VkMemoryRequirements mr;
    VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = 2 * VKA_GMEM_SINK_ALIGN, .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT};
    if (vk.vkCreateBuffer(V.dev, &bi, NULL, &b)) { VRED("raw global memory sink: vkCreateBuffer failed"); return 0; }
    vk.vkGetBufferMemoryRequirements(V.dev, b, &mr);
    uint32_t t = vka_mem_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0);
    if (t == UINT32_MAX) t = vka_mem_type(mr.memoryTypeBits, 0, 0);
    VkMemoryAllocateFlagsInfo af = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO, .flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT};
    VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .pNext = &af, .allocationSize = mr.size, .memoryTypeIndex = t};
    if (t == UINT32_MAX || vk.vkAllocateMemory(V.dev, &ai, NULL, &mem)) { VRED("raw global memory sink: no memory"); vk.vkDestroyBuffer(V.dev, b, NULL); return 0; }
    vk.vkBindBufferMemory(V.dev, b, mem, 0);
    VkBufferDeviceAddressInfo bdi = {VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, .buffer = b};
    bda = vka_gmem_sink_at(vk.vkGetBufferDeviceAddress(V.dev, &bdi));   // 8 KiB aligned inside the buffer: its low word never reads as a hint (vka_gmem.h)
    return bda;   // (kept for the process's life)
}

// The placed segments in address order (raw global memory's table, vka_draw.c gmem_map): at most max, the count returned
// The list changes only with the segment table (holes included: g_sg_gen) or the virtual pools' maps (nvn_sparse_gen), and the draws and the write logs ask for it several
// times a frame: the last answer is kept per generation pair and max. The generations are read before the walk, so a change during it leaves a stale key and the next call walks again
static int chunks_walk(uint64_t *lo, uint64_t *hi, uint64_t *bda, int max);
int vka_mem_chunks(uint64_t *lo, uint64_t *hi, uint64_t *bda, int max) {
    static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
    static struct { uint64_t sg, sp, *v; size_t cap; int max, n; } c = {.max = -1};
    uint64_t sg = atomic_load_explicit(&g_sg_gen, memory_order_acquire), sp = nvn_sparse_gen();
    pthread_mutex_lock(&mu);
    int n;
    if (c.max == max && c.sg == sg && c.sp == sp) {
        n = c.n; size_t k = n > 0 ? (size_t)n : 0;
        if (k) { memcpy(lo, c.v, k * sizeof *lo); memcpy(hi, c.v + k, k * sizeof *hi); memcpy(bda, c.v + 2 * k, k * sizeof *bda); }
    } else {
        n = chunks_walk(lo, hi, bda, max); size_t k = n > 0 ? (size_t)n : 0;
        if (3 * k > c.cap) { uint64_t *v = realloc(c.v, 3 * k * sizeof *v); if (v) { c.v = v; c.cap = 3 * k; } }
        if (3 * k <= c.cap) {
            if (k) { memcpy(c.v, lo, k * sizeof *lo); memcpy(c.v + k, hi, k * sizeof *hi); memcpy(c.v + 2 * k, bda, k * sizeof *bda); }
            c.sg = sg; c.sp = sp; c.max = max; c.n = n;
        } else c.max = -1;   // (no memory for the copy: the next call walks again)
    }
    pthread_mutex_unlock(&mu);
    return n;
}
static int chunks_walk(uint64_t *lo, uint64_t *hi, uint64_t *bda, int max) {
    // PEANUTS begin: list already-placed NVN virtual-pool runs alongside direct segments and merge linearly (no mtl_pool_need here)
    int vcap = (max > 0 && nvn_sparse_has()) ? (max > 4096 ? 4096 : max) : 0;
    uint64_t *vbuf = vcap > 0 ? malloc((size_t)vcap * 3 * sizeof(uint64_t)) : NULL;
    int nvr = 0;
    if (vbuf) nvr = nvn_sparse_runs(vbuf, vbuf + vcap, vbuf + 2 * vcap, vcap);
    uint64_t *tmp = (nvr > 0 && max > 0) ? malloc((size_t)max * 6 * sizeof(uint64_t)) : NULL;
    uint64_t *dlo = tmp ? tmp : lo, *dhi = tmp ? tmp + max : hi, *dbda = tmp ? tmp + 2 * max : bda;
    uint64_t *mlo = tmp ? tmp + 3 * max : NULL, *mhi = tmp ? tmp + 4 * max : NULL, *mbda = tmp ? tmp + 5 * max : NULL;
    // PEANUTS end
    pthread_rwlock_rdlock(&g_rw);
    int n = 0; for (int i = 0; i < g_nsg && n < max; i++) if (g_sg[i].bda) {
        if (!g_hole.n || !vkh_over(&g_hole, g_sg[i].lo, g_sg[i].hi)) { dlo[n] = g_sg[i].lo; dhi[n] = g_sg[i].hi; dbda[n] = g_sg[i].bda; n++; continue; }   // PEANUTS: dlo/dhi/dbda
        // PEANUTS: a segment with ranges given back inside it: its parts between them (an access in one goes to the sink, as in no pool)
        for (uint64_t at = g_sg[i].lo, a, e; n < max && vkh_next_piece(&g_hole, g_sg[i].lo, g_sg[i].hi, &at, &a, &e);) { dlo[n] = a; dhi[n] = e; dbda[n] = g_sg[i].bda + (a - g_sg[i].lo); n++; }   // PEANUTS: dlo/dhi/dbda
    }
    // PEANUTS begin: resolve already-placed pieces of each virtual-pool run (skipping unplaced physical gaps) and merge linearly
    int nv = 0; uint64_t vbytes = 0;
    if (tmp && vbuf && nvr > 0) {
        uint64_t *vlo = vbuf, *vhi = vbuf + vcap, *plo = vbuf + 2 * vcap;
        for (int j = 0; j < nvr && nv < max; j++) {
            uint64_t cur_v = vlo[j], end_v = vhi[j], cur_p = plo[j];
            while (cur_v < end_v && nv < max) {
                int si = sg_find((uintptr_t)cur_p);
                if (si < 0 || cur_p >= g_sg[si].hi || !g_sg[si].bda) {
                    int nxt = si + 1;
                    while (nxt < g_nsg && !g_sg[nxt].bda) nxt++;
                    if (nxt >= g_nsg || g_sg[nxt].lo >= cur_p + (end_v - cur_v)) break;
                    uint64_t skip = g_sg[nxt].lo - cur_p;
                    cur_v += skip; cur_p += skip;
                    continue;
                }
                uint64_t take = g_sg[si].hi - cur_p;
                if (take > end_v - cur_v) take = end_v - cur_v;
                if (!g_hole.n || !vkh_over(&g_hole, cur_p, cur_p + take)) {
                    mlo[nv] = cur_v; mhi[nv] = cur_v + take; mbda[nv] = g_sg[si].bda + (cur_p - g_sg[si].lo); nv++; vbytes += take;
                } else {
                    for (uint64_t at = cur_p, a, e; nv < max && vkh_next_piece(&g_hole, cur_p, cur_p + take, &at, &a, &e);) {
                        uint64_t va = cur_v + (a - cur_p), ve = cur_v + (e - cur_p);
                        mlo[nv] = va; mhi[nv] = ve; mbda[nv] = g_sg[si].bda + (a - g_sg[si].lo); nv++; vbytes += (ve - va);
                    }
                }
                cur_v += take; cur_p += take;
            }
        }
    }
    int n_total = n + nv, nsg = g_nsg;   // (nsg: dev's check below, read under the lock)
    pthread_rwlock_unlock(&g_rw);
    free(vbuf);
    if (tmp) {
        if (nv > 0) {
            static _Atomic int vlogged;
            if (!atomic_exchange(&vlogged, 1))
                VLOG("gmem virtual pools: %d placed runs (%.1f MiB) merged into gmem_map (%d direct)", nv, vbytes / (1024.0 * 1024.0), n);
            n = vkp_merge_chunks(dlo, dhi, dbda, n, mlo, mhi, mbda, nv, lo, hi, bda, max);
        } else if (n > 0) {
            memcpy(lo, dlo, (size_t)n * sizeof *lo); memcpy(hi, dhi, (size_t)n * sizeof *hi); memcpy(bda, dbda, (size_t)n * sizeof *bda);
        }
        free(tmp);
    }
    // the direct segments or the virtual-pool runs did not all fit (max entries; nvn_sparse_runs lists at most vcap runs, capped at 4096, and drops what is past them)
    if ((n == max && (n < nsg || n < n_total)) || (vcap && nvr == vcap))
        VRED_ONCE("more than %d placed segments or %d virtual-pool runs (at most 4096): raw global memory sees the first %d segments and %d runs", max, vcap, n, nvr);
    // PEANUTS end
    return n;
}

// ---------- Pools ----------
// A pool becomes placed memory when the GPU is first given an address in it (mtl_pool_need: a buffer made on it, its buffer address, a texture's address, a linear texture,
// whose GPU content is copied back into the storage), not when the game makes it. Until then it stays anonymous guest memory, committed page by page as the CPU writes it:
// the replay reads textures from guest memory on the CPU (uploads into images of their own), and NVN hands the GPU no other address of a pool. Mario Kart World 1.8.0 makes
// 4,641 MiB of pools before its first frame, of which 765 MiB hold anything that is not zero: a 2.37 GiB texture heap that holds 349 MiB of textures and no buffer,
// 1,183 MiB of physical pools (GPU_NO_ACCESS) that only back virtual pools, 371 MiB of CPU_NO_ACCESS texture pools; placed at Initialize, all of it was committed
// (peanuts-docs/reference/memory.md "Placed pools commit what the game only reserved").
// Large pools are placed by parts (vka_place.h): a pool of at least DM_VK_PLACE_PART_MB (1024; 0 = whole pools, as before) becomes placed memory granule by granule
// (16 MiB, counted from the pool's start): the granules the GPU is given an address in, not the whole pool. Pokemon Pokopia makes a 3.4 GiB pool
// before its first frame and gives the GPU a buffer 38 MiB into it: placed whole, its 3.4 GiB of driver memory (committed when allocated) and the rest made the low-memory
// killer end the game before its first frame. NVN gives the GPU an address only by a buffer, a texture or the pool's own address (which places the rest of the pool),
// so a granule no buffer or texture lies in is one the GPU is never sent to. A range given to the GPU across a granule placed earlier and one placed now lies in two
// segments, and lookups over the whole range would fail there (vka_addr: index buffers, indirect arguments, storage buffers): the segments are joined into one at the
// replay's next submission (Joining parts, below)
typedef struct { uintptr_t mem; uint64_t size; seglist segs; int lazy, part; uint64_t id, pbytes; uint32_t nparts, nspan; uint64_t *gmap; } pool_ent;   // gmap: a pool placed by parts, one bit a granule placed (under g_pmu)   // lazy: 1 not (wholly) placed yet, 2 being placed (mtl_pool_need); part: placed by parts (pbytes placed so far, in nparts placements); id: unique (two pools may share a start)
static pool_ent *g_pool; static int g_npool, g_poolcap;
static pthread_mutex_t g_pmu = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t g_lzcv = PTHREAD_COND_INITIALIZER;   // g_lzcv: a placement by mtl_pool_need ended
static _Atomic int g_nlazy; static uint64_t g_lazy_bytes, g_pool_id;   // pools not (wholly) placed yet and their bytes not placed (g_lazy_bytes, g_pool_id under g_pmu)
static _Atomic uint64_t g_lzgen = 1;   // bumped when a pool not placed yet comes (mtl_pool_add): mtl_pool_need's per-thread record of ranges with nothing left to place holds while it stands
// The default is 1024
static uint64_t part_min(void) {
    static int64_t v = -1;
    if (v < 0) {
        v = (int64_t)VKA_ENV("DM_VK_PLACE_PART_MB", 1024) << 20; if (v < 0) v = 0;
        if (!v) VLOG("DM_VK_PLACE_PART_MB=0: every memory pool is placed whole");
    }
    return (uint64_t)v;
}
static uint64_t part_gran(void) {
    static int64_t v = -1;
    if (v < 0) { v = (int64_t)16 << 20; uintptr_t al = pg_align(); v = (v + (int64_t)al - 1) & ~(int64_t)(al - 1); }
    return (uint64_t)v;
}
static int can_place(uint64_t size) { return size && vka_ok() && placed_on() && (V.placed || V.fd_alias); }
// Place [mem, mem+size) (page aligned out): its segments into *l (which may list some already: they take no second reference). Caller holds g_pl. *lg: the placed total
// crossed a 256 MiB step since the last line (*tot). *mine: the bytes this call placed
static int place_pool(uintptr_t mem, uint64_t size, seglist *l, int *lg, uint64_t *tot, uint64_t *mine_out) {
    uintptr_t al = pg_align(), lo = mem & ~(al - 1), hi = (mem + size + al - 1) & ~(al - 1);
    // The placement's own time and bytes: from here (not the wait for another placement), less the time cover waited for give-backs (pend_wait, which lets other
    // placements run: their bytes are theirs)
    uint64_t b0 = t_place_bytes, tw = mono_ns(); t_pend_ns = 0;
    int placed = cover(lo, hi, l); *tot = g_placed_bytes;
    uint64_t mine = t_place_bytes - b0, waitns = t_pend_ns;
    if (*tot >= g_placed_logged + (256ull << 20) || *tot + (256ull << 20) <= g_placed_logged) { g_placed_logged = *tot; *lg = 1; }
    if (mine) { atomic_fetch_add(&g_place_bytes, mine); atomic_fetch_add(&g_place_n, 1); }
    atomic_fetch_add(&g_place_ns, mono_ns() - tw - waitns);
    if (mine_out) *mine_out = mine;
    return placed;
}
static void placed_line(uint64_t tot) {
    pthread_mutex_lock(&g_pmu); int n = g_npool, nl = atomic_load(&g_nlazy), np = 0; uint64_t lb = g_lazy_bytes;
    for (int i = 0; i < g_npool; i++) if (g_pool[i].lazy && g_pool[i].pbytes) np++;
    pthread_mutex_unlock(&g_pmu);
    VLOG("%.2f GiB of memory pools is placed Vulkan memory (%d pools whole, %d by parts; %d pools, %.2f GiB not placed: no GPU address taken in them yet)", tot / 1073741824.0, n - nl, np, nl, lb / 1073741824.0);
}
static void maps_start(void);
void mtl_pool_add(const void *mem, uint64_t size) {
    vka_init(); swap_hooks(); maps_start();
    int placed = 0, lazy = 0, part = 0; uint64_t t0 = mono_ns(); seglist l = {0};
    if (can_place(size)) { lazy = 1; part = vkp_by_parts(size, part_min(), part_gran()); }
    else placed = vka_addr((uintptr_t)mem, size, NULL, NULL, NULL);   // the selftest's mapped allocation
    pthread_mutex_lock(&g_pmu);
    if (g_npool == g_poolcap) { g_poolcap = g_poolcap ? g_poolcap * 2 : 64; g_pool = realloc(g_pool, (size_t)g_poolcap * sizeof *g_pool); }
    g_pool[g_npool++] = (pool_ent){(uintptr_t)mem, size, l, lazy, part, ++g_pool_id, 0, 0, 0, part ? calloc((size_t)(size / part_gran() / 64 + 1), 8) : NULL};
    if (lazy) { atomic_fetch_add(&g_nlazy, 1); g_lazy_bytes += size; atomic_fetch_add(&g_lzgen, 1); }
    static int nlog; int first = nlog++ < 8;
    pthread_mutex_unlock(&g_pmu);
    if (lazy) {
        static _Atomic int once, oncep;
        if (!atomic_exchange(&once, 1)) VLOG("memory pool %p+%#llx: placed when the GPU is first given an address in it", mem, (unsigned long long)size);
        if (part && !atomic_exchange(&oncep, 1)) VLOG("memory pool %p+%#llx: placed by parts of %llu MiB, those the GPU is given an address in (pools of %llu MiB and more; DM_VK_PLACE_PART_MB)",
                                                      mem, (unsigned long long)size, (unsigned long long)(part_gran() >> 20), (unsigned long long)(part_min() >> 20));
        return;
    }
    VkDeviceAddress bda = 0; vka_addr((uintptr_t)mem, 1, NULL, NULL, &bda);
    if (!placed) { static _Atomic int nred; if (size && atomic_fetch_add(&nred, 1) < 8) VRED("memory pool %p+%#llx is not in placed memory: the GPU does not see it", mem, (unsigned long long)size); }
    else if (first) VLOG("memory pool %p+%#llx placed at device address %#llx (%.1f ms)", mem, (unsigned long long)size, (unsigned long long)bda, (mono_ns() - t0) / 1e6);
}
// The GPU is given [addr, addr+len) (why: by what): every pool not placed yet that overlaps it is placed now, whole (its other addresses follow from this one), or, for a
// pool placed by parts, the granules [addr, addr+len) touches. Returns once they are placed, also when another thread is placing one of them
// Ranges a thread asked for with nothing left to place (no pool not placed yet overlaps them, or the parts they touch are placed), while g_lzgen stands (direct-mapped by
// a hash of the 4 KiB page): the asks that keep missing one placed segment (a buffer past its pool's end, one across two segments, a buffer of a sparse virtual pool) skip the scan of every pool.
// Indexed by (a >> 16) & 63 every 4 MiB-aligned pool base shared slot 0: DOOM Eternal asks for the buffer addresses of ~360 pools from three job threads, the asks evicted each
// other and each took g_pmu and scanned every pool (~60 % of each job thread)
enum { NNEG = 1024, NDONE = 8 };
_Static_assert(NNEG == 1 << (64 - 54), "pool_need hashes into the top 10 bits");
// [a, e) of pool p (placed by parts) lies in granules all placed already: nothing to place, and no wait for a placement of another part (caller holds g_pmu)
static int parts_placed(const pool_ent *p, uintptr_t a, uintptr_t e) {
    if (!p->gmap) return 0;
    uint64_t g = part_gran(), s = a > p->mem ? a - p->mem : 0, t = (e < p->mem + p->size ? e : p->mem + p->size) - p->mem;
    if (t <= s) return 1;
    for (uint64_t k = s / g; k <= (t - 1) / g; k++) if (!(p->gmap[k >> 6] >> (k & 63) & 1)) return 0;
    return 1;
}
static void parts_mark(pool_ent *p, uintptr_t lo, uintptr_t hi) {   // caller holds g_pmu
    if (!p->gmap || hi <= lo) return;
    uint64_t g = part_gran();
    for (uint64_t k = (lo - p->mem) / g; k <= (hi - 1 - p->mem) / g; k++) p->gmap[k >> 6] |= 1ull << (k & 63);
}
// Joining parts. A range the GPU is given across a part placed earlier and one placed now lies in two segments (two VkDeviceMemory, two VkBuffers, device addresses
// that do not follow on), and lookups that need it in one piece fail: an index buffer or indirect arguments skip the draw, a storage buffer is cut at the first
// segment's end. Pokemon Pokopia's 3.4 GiB pool met it about once a run, and four draws a frame skipped for an index buffer in it 168 s in were a Pokemon with missing
// textures (v0.2.6). So the ask that makes such a range (mtl_pool_need) queues its segments to be joined: one new allocation over all of them, mapped placed over their
// range with their bytes, and the old ones freed. The join cannot be made where the ask is: the GPU may still read or write the old memory (a write after the copy
// would be lost, a CPU write after the swap unseen by work recorded before it), and the replay thread may be recording commands that name the old buffers. So it is
// made on the replay thread at the start of a submission (vka_mem_join_due from vka_rp_sub_begin), where nothing recorded is held back (every part, submission and
// upload batch was handed to the queue: commits are synchronous, the upload batch is flushed first) and the queue is waited idle. The game reaches the new range
// only by the buffer it just made, and its commands that name it come in a later submission, which begins with the join. Every cache of segment handles or device
// addresses (the lookup caches, raw global memory's table, the descriptor memo) is keyed by the table's generation, which the join bumps.
// Not taken: VK_EXT_map_memory_placed maps one allocation at one address, so a segment cannot grow in place; a sparse buffer over the whole pool (one VkBuffer, its
// parts bound granule by granule) needs sparseResidencyBuffer and queue binds ordered with the replay, which the drivers in use do not all have; copying the range into
// scratch for each draw would need render passes broken for the copy and still leave storage buffers written across the parts.
// Cost: a wait for the queue once per submission that has joins to make (they are rare: the parts are 16 MiB granules and most buffers are small), and for a moment the
// joined bytes twice (the new allocation before the old ones are freed): at most the join cap a join (half of MemAvailable past the texture cache's reserve, 256 to 2048 MiB, 256 under memory pressure, or a fixed DM_VK_PLACE_JOIN_MB); a larger run stays in parts ([RED], as before;
// 0 = no joins). Only segments the pool alone holds are joined (a segment shared with another pool keeps its own memory). Pools placed whole after parts are not
// joined either (a whole-pool ask: every range across the parts' ends; their bytes would be the whole pool twice)
enum { NJOIN = 32 };
static struct { uint64_t id; uintptr_t a, e; const char *why; } g_join[NJOIN];   // the asks across parts, by pool (under g_pmu)
static int g_njoin; static _Atomic int g_join_n;   // (g_join_n: the count, read without the lock by vka_mem_join_due)
// The cap is measured (vka_place.h vkp_join_cap_auto): half of what MemAvailable holds past the texture cache's reserve when the join is decided, 256 to 2048 MiB, and
// 256 MiB while memory is under pressure as the texture cache reads it (vka_tex.c vka_tex_join_mem), read again at most every 500 ms (joins are rare).
// DM_VK_PLACE_JOIN_MB (read once) fixes it instead; DM_VK_PLACE_JOIN_MB=-1 is the measured cap
static pthread_once_t g_join_once = PTHREAD_ONCE_INIT;
static int64_t g_join_fixed;   // set once under g_join_once: -1 measured, else the fixed cap in bytes (0 = joins off)
typedef struct { uint64_t avail, reserve, cap, ns; int pressed; } join_mem_t;   // one reading of the measured cap's inputs and the cap they give
static pthread_mutex_t g_join_mu = PTHREAD_MUTEX_INITIALIZER;   // (a leaf lock: taken under g_pmu or g_pl, takes nothing)
static join_mem_t g_join_mem;
static join_mem_t join_mem(void) {   // the measured cap and its inputs, at most 500 ms old
    pthread_mutex_lock(&g_join_mu);
    uint64_t now = mono_ns();
    if (!g_join_mem.ns || now - g_join_mem.ns >= 500000000ull) {
        join_mem_t m = {.ns = now};
        vka_tex_join_mem(&m.avail, &m.reserve, &m.pressed);
        m.cap = vkp_join_cap_auto(m.avail, m.reserve, m.pressed);
        g_join_mem = m;
    }
    join_mem_t r = g_join_mem;
    pthread_mutex_unlock(&g_join_mu);
    return r;
}
static void join_cap_init(void) {
    char e[32]; int set = vka_env_str("DM_VK_PLACE_JOIN_MB", e, sizeof e) && e[0];
    int64_t m = vkp_join_mode(set, set ? strtod(e, NULL) : 0);   // (at most VKP_JOIN_MAX_MB: the shift stays in range)
    g_join_fixed = m < 0 ? -1 : m << 20;
    if (!g_join_fixed) VLOG("DM_VK_PLACE_JOIN_MB=0: parts of a pool that a range given to the GPU lies across are not joined");
    else if (g_join_fixed < 0) { join_mem_t j = join_mem();
        VLOG("memory pool joins: up to half the memory available past the texture cache's reserve when a join is decided, 256 MiB under memory pressure (256 to 2048 MiB, now %llu MiB: %llu MiB available, reserve %llu MiB%s; DM_VK_PLACE_JOIN_MB=<MiB> fixes it)",
             (unsigned long long)(j.cap >> 20), (unsigned long long)(j.avail >> 20), (unsigned long long)(j.reserve >> 20), j.pressed ? ", under pressure" : ""); }
    else VLOG("memory pool joins: up to %lld MiB (DM_VK_PLACE_JOIN_MB)", (long long)(g_join_fixed >> 20));
}
static int join_measured(void) { pthread_once(&g_join_once, join_cap_init); return g_join_fixed < 0; }
// The cap in bytes; m (may be NULL): the reading a measured cap came from, so a decision and the reason it logs are the same reading
static uint64_t join_cap_m(join_mem_t *m) {
    if (!join_measured()) { if (m) *m = (join_mem_t){.cap = (uint64_t)g_join_fixed}; return (uint64_t)g_join_fixed; }
    join_mem_t j = join_mem(); if (m) *m = j;
    return j.cap;
}
static uint64_t join_cap(void) { return join_cap_m(NULL); }
static const char *join_cap_why(const join_mem_t *m) {
    return !join_measured() ? "more than DM_VK_PLACE_JOIN_MB" : m->pressed ? "more than 256 MiB while memory is under pressure (DM_VK_PLACE_JOIN_MB)"
         : "more than half the memory available past the texture cache's reserve (DM_VK_PLACE_JOIN_MB)";
}
static int join_queue(uint64_t id, uintptr_t a, uintptr_t e, const char *why) {   // caller holds g_pmu; 0 = not queued
    for (int j = 0; j < g_njoin; j++) if (g_join[j].id == id && g_join[j].a == a && g_join[j].e == e) return 1;   // (queued already)
    if (!join_cap() || g_njoin == NJOIN) return 0;
    g_join[g_njoin++] = (typeof(g_join[0])){id, a, e, why}; atomic_store(&g_join_n, g_njoin);
    return 1;
}
// PEANUTS begin: targeted cross-pool segment joins for virtual-pool buffers spanning contiguous physical pools (with gen-keyed refusal cache)
enum { NRJOIN_NEG = 64 };
static struct { uintptr_t a, e; const char *why; } g_rjoin[NJOIN];
static int g_nrjoin; static _Atomic int g_rjoin_n;
static vkp_rjoin_neg_t g_rjoin_neg[NRJOIN_NEG]; static int g_rjoin_neg_w;
static const char *rjoin_reason(int plan, const join_mem_t *m) {   // m: the reading the plan's cap came from (join_cap_m)
    return plan == -1 ? "placed and exported-alias parts mixed"
         : plan == -2 ? join_cap_why(m)
         : plan == -3 ? "more than one allocation can be"
         : plan == -4 ? "parts are not end to end"
         : "the join failed";
}
static void rjoin_queue(uintptr_t a, uintptr_t e, const char *why) {
    join_mem_t jm; uint64_t cap = join_cap_m(&jm);
    if (!cap || e <= a || e - a > cap || (V.max_alloc && e - a > V.max_alloc)) return;
    uint64_t gen = atomic_load_explicit(&g_sg_gen, memory_order_acquire);
    pthread_mutex_lock(&g_pmu);
    for (int j = 0; j < g_nrjoin; j++) if (g_rjoin[j].a <= a && g_rjoin[j].e >= e) { pthread_mutex_unlock(&g_pmu); return; }
    if (vkp_rjoin_neg_hit(g_rjoin_neg, NRJOIN_NEG, gen, a, e)) { pthread_mutex_unlock(&g_pmu); return; }
    pthread_mutex_unlock(&g_pmu);
    pthread_rwlock_rdlock(&g_rw);
    gen = atomic_load_explicit(&g_sg_gen, memory_order_relaxed);
    int k0 = 0, k1 = 0;
    int plan = vkp_rjoin_plan(g_sg, sizeof *g_sg, offsetof(seg_t, fd_alias), g_nsg, a, e, cap, V.max_alloc, &k0, &k1);
    pthread_rwlock_unlock(&g_rw);
    if (plan == 0) return;   // already in one segment
    if (plan < 0) {
        pthread_mutex_lock(&g_pmu);
        vkp_rjoin_neg_put(g_rjoin_neg, NRJOIN_NEG, &g_rjoin_neg_w, gen, a, e);
        pthread_mutex_unlock(&g_pmu);
        static _Atomic int nref;
        if (atomic_fetch_add(&nref, 1) < 8)
            VRED("virtual pool range %#lx+%#lx (%s): cross-pool join refused (%s)", (unsigned long)a, (unsigned long)(e - a), why, rjoin_reason(plan, &jm));
        return;
    }
    pthread_mutex_lock(&g_pmu);
    for (int j = 0; j < g_nrjoin; j++) if (g_rjoin[j].a <= a && g_rjoin[j].e >= e) { pthread_mutex_unlock(&g_pmu); return; }
    if (g_nrjoin < NJOIN) { g_rjoin[g_nrjoin++] = (typeof(g_rjoin[0])){a, e, why}; atomic_store(&g_rjoin_n, g_nrjoin); }
    pthread_mutex_unlock(&g_pmu);
}
// PEANUTS end
typedef struct { uint64_t gen; uintptr_t a, e; int join; } negent;   // PEANUTS(upstream-candidate): join, 1 = the recorded ask was a joining one (vka_place.h vkp_neg_hit)
static __thread negent t_neg[NNEG];
// [a, e) lies in parts of pool *p that were all placed by earlier asks (a buffer made over two parts that two other buffers placed): no placement, but it may lie across
// two of them as well. Called without the locks
static void join_placed(const pool_ent *p, uintptr_t a, uintptr_t e, const char *why) {
    uintptr_t sa = a > p->mem ? a : p->mem, se = e < p->mem + p->size ? e : p->mem + p->size;
    if (se <= sa || vka_addr(sa, se - sa, NULL, NULL, NULL)) return;
    pthread_mutex_lock(&g_pmu); int q = join_queue(p->id, sa, se, why); pthread_mutex_unlock(&g_pmu);
    static _Atomic int n; int k = atomic_fetch_add(&n, 1);
    if (q && (k < 4 || !(k & 63))) VLOG("memory pool %#lx+%#llx (placed by parts): the GPU is given %#lx+%#lx (%s) across parts placed earlier: they are joined into one at the replay's next submission",
                                        (unsigned long)p->mem, (unsigned long long)p->size, (unsigned long)a, (unsigned long)(e - a), why);
    else if (!q && k < 8) VRED("memory pool %#lx+%#llx (placed by parts): the GPU is given %#lx+%#lx (%s) across parts placed earlier, which are not joined (%s): lookups over the whole range fail (draws that need it in one piece are skipped)",
                               (unsigned long)p->mem, (unsigned long long)p->size, (unsigned long)a, (unsigned long)(e - a), why, join_cap() ? "more than 32 joins waiting" : "DM_VK_PLACE_JOIN_MB=0");
}
// PEANUTS(upstream-candidate) begin: placed for the GPU, joined only for one that needs the range in one piece. A texture's own storage is never looked up in one piece
// (vka_tex.c reads it on the CPU through staging; raw global memory finds each address's segment on its own; a linear texture's write-back and a buffer texture ask for
// themselves, hle_nvn.c), so its ask places the parts and queues no join: Kirby and the Forgotten Land's 1.4 GiB shader-code pool grew one segment to 352 MiB by
// joins for textures, each join longer than the last (17 to 84 ms of a frame), until one more was past DM_VK_PLACE_JOIN_MB and refused ([RED] … which are not joined).
// A command that names an address in the range still asks with join (mtl_pool_need), and joins its own range then
static void pool_need(const void *addr, uint64_t len, const char *why, int join);
void mtl_pool_need(const void *addr, uint64_t len, const char *why) { pool_need(addr, len, why, 1); }
void mtl_pool_place(const void *addr, uint64_t len, const char *why) { pool_need(addr, len, why, 0); }
static void pool_need(const void *addr, uint64_t len, const char *why, int join) {
// PEANUTS(upstream-candidate) end
    if (!atomic_load_explicit(&g_nlazy, memory_order_relaxed)) return;
    uintptr_t a = (uintptr_t)addr, e = a + (len ? len : 1);
    if (e < a) e = UINTPTR_MAX;
    if (vka_addr(a, e - a, NULL, NULL, NULL)) return;   // placed already (the common case: one lookup, cached per thread)
    negent *ng = &t_neg[(uint64_t)(a >> 12) * 0x9E3779B97F4A7C15ull >> 54];   // (54: the top 10 bits, NNEG slots)
    uint64_t gen = atomic_load_explicit(&g_lzgen, memory_order_acquire);
    if (vkp_neg_hit(ng->gen, ng->a, ng->e, ng->join, gen, a, e, join)) return;   // PEANUTS(upstream-candidate): a record left by mtl_pool_place does not answer a joining ask
    uint64_t done[NDONE]; int ndone = 0;   // pools placed by parts this call has placed its part of (each is still not wholly placed: the scan skips it)
    for (;;) {
        pthread_mutex_lock(&g_pmu);
        int k = -1, busy = 0; pool_ent cp = {0};   // cp: a pool whose parts [a, e) lies in are all placed (one segment, or a join to queue)
        for (int i = 0; i < g_npool; i++) if (g_pool[i].lazy && g_pool[i].mem < e && a < g_pool[i].mem + (g_pool[i].size ? g_pool[i].size : 1)) {
            int skip = 0; for (int j = 0; j < ndone; j++) if (done[j] == g_pool[i].id) skip = 1;
            if (skip) continue;
            if (parts_placed(&g_pool[i], a, e)) { if (!cp.id && g_pool[i].lazy == 1) cp = g_pool[i]; continue; }
            if (g_pool[i].lazy == 2) busy = 1; else { k = i; break; }
        }
        if (k < 0 && busy) { pthread_cond_wait(&g_lzcv, &g_pmu); pthread_mutex_unlock(&g_pmu); continue; }
        if (k < 0) { *ng = (negent){gen, a, e, join}; pthread_mutex_unlock(&g_pmu); if (cp.id && join) join_placed(&cp, a, e, why); return; }   // PEANUTS(upstream-candidate): join   // (gen read before the scan: a pool added since bumped it)
        if (ndone == NDONE) { pthread_mutex_unlock(&g_pmu); static _Atomic int nr; if (!atomic_fetch_add(&nr, 1)) VRED("the GPU is given %#lx+%#lx across more than %d memory pools placed by parts: the rest is not placed", (unsigned long)a, (unsigned long)(e - a), NDONE); return; }
        pool_ent pe = g_pool[k]; g_pool[k].lazy = 2;
        pthread_mutex_unlock(&g_pmu);
        uint64_t plo = pe.mem, phi = pe.mem + pe.size;
        int whole = !(pe.part && vkp_part(pe.mem, pe.size, a, e, part_gran(), &plo, &phi));
        seglist l = pe.segs; int lg = 0, span = 0, joinq = 0; uint64_t tot = 0, t0 = mono_ns(), mine = 0;   // (l: the parts it holds already)
        uintptr_t sa = a > pe.mem ? a : pe.mem, se = e < pe.mem + pe.size ? e : pe.mem + pe.size;   // the ask in the pool
        pthread_mutex_lock(&g_pl);
        int placed = place_pool(plo, phi - plo, &l, &lg, &tot, &mine);
        if (placed && !whole && join) span = !vka_addr(sa, se - sa, NULL, NULL, NULL);   // PEANUTS(upstream-candidate): join (no ask to join, nothing to report)
        pthread_mutex_unlock(&g_pl);
        pthread_mutex_lock(&g_pmu);   // (mtl_pool_del waits while the pool is being placed: it is still in the table)
        uint32_t nparts = 0, nspan = 0;
        for (int i = 0; i < g_npool; i++) if (g_pool[i].id == pe.id) {
            pool_ent *p = &g_pool[i]; p->segs = l;
            if (whole && (placed || !pe.part)) { g_lazy_bytes -= pe.size - (pe.pbytes < pe.size ? pe.pbytes : pe.size); p->lazy = 0; atomic_fetch_sub(&g_nlazy, 1); }
            else {   // a part, or a whole placement of a pool placed by parts that failed: it stays not wholly placed, what was placed counted
                uint64_t m = mine < pe.size - p->pbytes ? mine : pe.size - p->pbytes; p->pbytes += m; g_lazy_bytes -= m; p->lazy = 1;
                if (placed && !whole) parts_mark(p, plo, phi);
            }
            if (mine) p->nparts++;
            if (span) { p->nspan++; joinq = join_queue(pe.id, sa, se, why); }
            nparts = p->nparts; nspan = span ? p->nspan : 0;
            break;
        }
        if ((!whole || pe.part) && ndone < NDONE) done[ndone++] = pe.id;
        pthread_cond_broadcast(&g_lzcv);
        static int nlog; int first = nlog++ < 8 || (whole && pe.pbytes);
        pthread_mutex_unlock(&g_pmu);
        if (!placed) { static _Atomic int nred; if (atomic_fetch_add(&nred, 1) < 8) VRED("memory pool %#lx+%#llx is not in placed memory: the GPU does not see it", (unsigned long)pe.mem, (unsigned long long)pe.size); }
        else if (whole && pe.pbytes) VLOG("memory pool %#lx+%#llx placed whole after %u parts (%.0f MiB) when the GPU was given %#lx+%#lx (%s; %.1f ms): ranges across the parts' ends lie in two segments",
                                         (unsigned long)pe.mem, (unsigned long long)pe.size, nparts, pe.pbytes / 1048576.0, (unsigned long)a, (unsigned long)(e - a), why, (mono_ns() - t0) / 1e6);
        else if (whole && first) VLOG("memory pool %#lx+%#llx placed when the GPU was given %#lx+%#lx (%s; %.1f ms)", (unsigned long)pe.mem, (unsigned long long)pe.size, (unsigned long)a, (unsigned long)(e - a), why, (mono_ns() - t0) / 1e6);
        else if (!whole && mine && (nparts <= 8 || !(nparts & 63)))
            VLOG("memory pool %#lx+%#llx: part %u, %#llx+%#llx (%.0f MiB), placed when the GPU was given %#lx+%#lx (%s; %.1f ms; %.0f MiB of the pool placed)", (unsigned long)pe.mem, (unsigned long long)pe.size, nparts,
                 (unsigned long long)plo, (unsigned long long)(phi - plo), mine / 1048576.0, (unsigned long)a, (unsigned long)(e - a), why, (mono_ns() - t0) / 1e6, (pe.pbytes + mine) / 1048576.0);
        if (span && joinq && (nspan <= 4 || !(nspan & 63))) VLOG("memory pool %#lx+%#llx (placed by parts): the GPU is given %#lx+%#lx (%s) across two of its parts: they are joined into one at the replay's next submission (%u so far)",
                                                               (unsigned long)pe.mem, (unsigned long long)pe.size, (unsigned long)a, (unsigned long)(e - a), why, nspan);
        else if (span && !joinq) { static _Atomic int nr; if (atomic_fetch_add(&nr, 1) < 8) VRED("memory pool %#lx+%#llx (placed by parts): the GPU is given %#lx+%#lx (%s) across two of its parts, which are not joined (%s): lookups over the whole range fail (draws that need it in one piece are skipped)",
                                     (unsigned long)pe.mem, (unsigned long long)pe.size, (unsigned long)a, (unsigned long)(e - a), why, join_cap() ? "more than 32 joins waiting" : "DM_VK_PLACE_JOIN_MB=0"); }
        if (lg) placed_line(tot);
    }
}
// PEANUTS: 1 = a pool the game has not finalized overlaps [lo, hi) (the first found into *mem, *size); takes g_pmu
static int pool_over(uintptr_t lo, uintptr_t hi, uintptr_t *mem, uint64_t *size) {
    int live = 0;
    pthread_mutex_lock(&g_pmu);
    for (int j = 0; j < g_npool && !live; j++) if (g_pool[j].mem < hi && lo < g_pool[j].mem + g_pool[j].size) { live = 1; if (mem) *mem = g_pool[j].mem; if (size) *size = g_pool[j].size; }
    pthread_mutex_unlock(&g_pmu);
    return live;
}
static void lazy_release_note(uintptr_t lo, uintptr_t hi) {
    pthread_mutex_lock(&g_pmu);   // pools not placed yet over the range: their storage leaves the guest too
    for (int i = 0; i < g_npool; i++) if (g_pool[i].lazy && g_pool[i].mem < hi && lo < g_pool[i].mem + g_pool[i].size) {
        static _Atomic int nred; if (atomic_fetch_add(&nred, 1) < 8) VRED("guest memory %#lx+%#lx is given back under live pool memory %#lx+%#llx (not placed): its textures read zeros there", (unsigned long)lo, (unsigned long)(hi - lo), (unsigned long)g_pool[i].mem, (unsigned long long)g_pool[i].size);
    }
    pthread_mutex_unlock(&g_pmu);
}
// Asynchronous give-back (DM_VK_GIVEBACK_ASYNC=1, or game.tsv pool_giveback async): a finalized pool's segments are detached from the table on the game's thread as before
// (so no lookup finds them and a placement over their range waits in pend_wait), and the give-back itself (unplace: the wait for the GPU, the copy of the bytes into anonymous
// pages, the free) runs on one worker thread, in order. DRAGON BALL FighterZ (Unreal Engine 4.19) finalizes an 8 MiB pool every few seconds in battle; given back on its
// render thread that cost 8-19 ms and a dropped frame each time. The game may touch the range meanwhile: reads and writes reach the placed memory until unplace turns the
// range read-only (writers then wait in the fault hook until the swap ends), and the copy is made after that, so no write is lost. A release of guest memory over a range
// still being given back (vka_mem_release) waits for it first, since the host maps fresh pages there next
typedef struct gb_job { struct gb_job *next; segvec v; uintptr_t lo, hi; } gb_job;
static gb_job *g_gb_head, *g_gb_tail; static pthread_mutex_t g_gbmu = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t g_gbcv = PTHREAD_COND_INITIALIZER;
static int giveback_async(void) {
    static int v = -1;
    if (v < 0) { v = VKA_ENV("DM_VK_GIVEBACK_ASYNC", DM_GAME_POOL_GIVEBACK_ASYNC) != 0; if (v) VLOG("pool give-backs on a worker thread (DM_VK_GIVEBACK_ASYNC=1, or this game's default)"); }
    return v;
}
static void *gb_worker(void *arg) {
    (void)arg;
    for (;;) {
        pthread_mutex_lock(&g_gbmu);
        while (!g_gb_head) pthread_cond_wait(&g_gbcv, &g_gbmu);
        gb_job *j = g_gb_head; g_gb_head = j->next; if (!g_gb_head) g_gb_tail = NULL;
        pthread_mutex_unlock(&g_gbmu);
        unplace_all(&j->v);
        fb_gone(j->lo, j->hi, 1);
        pend_done(j->lo, j->hi);   // (the job's own entry, made at mtl_pool_del: a release of the range waits until here)
        free(j);
    }
    return NULL;
}
static int g_gb_ok;
static void gb_start(void) {
    pthread_t t; pthread_attr_t a; pthread_attr_init(&a); pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    int r = pthread_create(&t, &a, gb_worker, NULL); pthread_attr_destroy(&a); g_gb_ok = !r;
    if (g_gb_ok) pthread_setname_np(t, "dm-giveback"); else VRED("pool give-backs: no worker thread (error %d): given back on the game's thread", r);
}
static int giveback_queue(segvec *v, uintptr_t lo, uintptr_t hi) {   // 1 = queued for the worker (v taken), 0 = give it back here
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    pthread_once(&once, gb_start);
    if (!g_gb_ok) return 0;
    gb_job *j = malloc(sizeof *j); if (!j) return 0;
    *j = (gb_job){NULL, *v, lo, hi}; *v = (segvec){0};
    pthread_mutex_lock(&g_gbmu);
    if (g_gb_tail) g_gb_tail->next = j; else g_gb_head = j;
    g_gb_tail = j;
    pthread_cond_signal(&g_gbcv); pthread_mutex_unlock(&g_gbmu);
    return 1;
}
void mtl_pool_del(const void *mem) {
    pool_ent e = {0};
    pthread_mutex_lock(&g_pmu);
    for (int i = 0; i < g_npool; i++) if (g_pool[i].mem == (uintptr_t)mem) {
        if (g_pool[i].lazy == 2) { pthread_cond_wait(&g_lzcv, &g_pmu); i = -1; continue; }   // being placed (mtl_pool_need): its segments are given back below once it is
        e = g_pool[i]; g_pool[i] = g_pool[--g_npool];
        if (e.lazy == 1) { atomic_fetch_sub(&g_nlazy, 1); g_lazy_bytes -= e.size - (e.pbytes < e.size ? e.pbytes : e.size); }   // (a pool placed by parts: its parts are in segs)
        break;
    }
    pthread_mutex_unlock(&g_pmu);
    free(e.gmap);
    if (!e.segs.n) { free(e.segs.lo); fb_gone((uintptr_t)mem, (uintptr_t)mem + e.size, 1); return; }
    segvec v = {0}; uint64_t t0 = mono_ns();
    // Asynchronous: the pool's whole range becomes pending too, in the same step as its segments (under g_pl), and stays so until the worker is done with the job,
    // its file-backed pieces included (fb_gone runs after the segments' own entries end)
    pthread_mutex_lock(&g_pl); pthread_rwlock_wrlock(&g_rw); uncover(&e.segs, &v);
    int job = v.n && giveback_async() && pend_add((uintptr_t)mem, (uintptr_t)mem + e.size);   // (no memory to note the range: given back here)
    pthread_rwlock_unlock(&g_rw); pthread_mutex_unlock(&g_pl);
    if (job && giveback_queue(&v, (uintptr_t)mem, (uintptr_t)mem + e.size)) { atomic_fetch_add(&g_give_ns, mono_ns() - t0); return; }   // (fb_gone and the entry's end on the worker)
    unplace_all(&v);
    atomic_fetch_add(&g_give_ns, mono_ns() - t0);
    fb_gone((uintptr_t)mem, (uintptr_t)mem + e.size, 1);
    if (job) pend_done((uintptr_t)mem, (uintptr_t)mem + e.size);   // (no worker: given back here)
}
// Joining parts (see above). Segments k0..k1 (end to end, held by this pool alone: l) into one: a new allocation of the guest type mapped placed over their range with
// their bytes. Caller holds g_pl, on the replay thread at a submission's start with the queue idle (vka_mem_join_due). 1 = joined, 0 = not (the parts as they were)
static void join_finish(seg_t *sp, seg_t *old, int cnt, seglist *l);
static int join(int k0, int k1, seglist *l) {
    uintptr_t lo = g_sg[k0].lo, hi = g_sg[k1].hi; size_t n = hi - lo; int cnt = k1 - k0 + 1;
    seg_t s = {lo, hi, .refs = 1}; VkMemoryRequirements mr; VkResult r; void *p = NULL;
    if (!(s.buf = seg_buffer(n))) return 0;
    vk.vkGetBufferMemoryRequirements(V.dev, s.buf, &mr);
    VkMemoryAllocateFlagsInfo af = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO, .flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT};
    VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .pNext = V.bda ? &af : NULL, .allocationSize = mr.size, .memoryTypeIndex = V.guest_type};
    if (V.guest_type == UINT32_MAX || !(mr.memoryTypeBits >> V.guest_type & 1) || (mr.size > n && !V.placed_range) || (r = vk.vkAllocateMemory(V.dev, &ai, NULL, &s.mem))) {
        VRED("joining pool memory %#lx+%#zx: no allocation for it (%.2f GiB placed): its %d parts stay apart", (unsigned long)lo, n, g_placed_bytes / 1073741824.0, cnt);
        vk.vkDestroyBuffer(V.dev, s.buf, NULL); return 0;
    }
    vk.vkBindBufferMemory(V.dev, s.buf, s.mem, 0);
    if (vk.vkMapMemory(V.dev, s.mem, 0, VK_WHOLE_SIZE, 0, &p) || !p) { VRED("joining pool memory %#lx+%#zx: vkMapMemory failed", (unsigned long)lo, n); vk.vkDestroyBuffer(V.dev, s.buf, NULL); vk.vkFreeMemory(V.dev, s.mem, NULL); return 0; }
    seg_t *old = malloc((size_t)cnt * sizeof *old); if (!old) { vk.vkUnmapMemory(V.dev, s.mem); vk.vkDestroyBuffer(V.dev, s.buf, NULL); vk.vkFreeMemory(V.dev, s.mem, NULL); return 0; }
    memcpy(old, &g_sg[k0], (size_t)cnt * sizeof *old);
    nvn_dirty_hold((const void *)lo, n);   // (as place: no protection of the tracker's in the range until the swap ends)
    prun pr[MAXRUN]; int npr = prot_runs(lo, hi, pr, MAXRUN);
    if (!prot_known(pr, &npr, lo, hi)) {   // every page is placed memory, so every run is mapped: runs not known are not copied blind (a page with no access would fault here)
        nvn_dirty_unhold(); free(old); vk.vkUnmapMemory(V.dev, s.mem); vk.vkDestroyBuffer(V.dev, s.buf, NULL); vk.vkFreeMemory(V.dev, s.mem, NULL);
        VRED("joining pool memory %#lx+%#zx: its protections could not be read: its %d parts stay apart", (unsigned long)lo, n, cnt); return 0;
    }
    // Out of the table first: a lookup meanwhile misses (and a CPU access waits in the swap's fault hook) rather than taking a buffer about to be freed
    pthread_rwlock_wrlock(&g_rw);
    atomic_fetch_add(&g_sg_gen, 1);
    memmove(&g_sg[k0], &g_sg[k1 + 1], (size_t)(g_nsg - k1 - 1) * sizeof *g_sg); g_nsg -= cnt;
    if (g_hole.n) { vkh_cut(&g_hole, lo, hi); atomic_store(&g_nhole, g_hole.n); }   // PEANUTS: ranges given back inside the parts end here: the new memory gets the CPU's bytes for the whole range, zeros from pages with no access
    pthread_rwlock_unlock(&g_rw);
    swap_begin(lo, hi);
    prot_readonly(pr, npr);   // writers wait in the fault hook from here
    for (int i = 0; i < npr; i++) if (!(pr[i].prot & PROT_READ)) sw_mprotect(pr[i].lo, pr[i].hi - pr[i].lo, PROT_READ);   // (a page with no access: its bytes are the GPU's too)
    memcpy(p, (const void *)lo, n);
    vk.vkUnmapMemory(V.dev, s.mem); unmap_note(p);
    // The old memory freed before the new is mapped over its range: the Adreno driver's vkFreeMemory takes the placed range down even after an unmap with
    // VK_MEMORY_UNMAP_RESERVE_BIT_EXT (unplace), so freed later it would take the new map down. The queue is idle: nothing on the GPU uses it
    atomic_fetch_add(&vka_seg_gen, 1);   // (views over the old buffers are made again, vka_tbuf.c)
    for (int i = 0; i < cnt; i++) { unmap_placed(old[i].mem); vk.vkDestroyBuffer(V.dev, old[i].buf, NULL); vk.vkFreeMemory(V.dev, old[i].mem, NULL); }
    sw_hole_check(lo, n, 1, "joining pool memory");
    int ok = 0;
    for (int t = 0; t < 2 && !ok; t++) {
        VkMemoryMapPlacedInfoEXT pi = {VK_STRUCTURE_TYPE_MEMORY_MAP_PLACED_INFO_EXT, .pPlacedAddress = (void *)lo};
        VkMemoryMapInfoKHR mi = {VK_STRUCTURE_TYPE_MEMORY_MAP_INFO_KHR, .pNext = &pi, .flags = VK_MEMORY_MAP_PLACED_BIT_EXT, .memory = s.mem, .offset = 0, .size = V.placed_range ? n : VK_WHOLE_SIZE};
        void *q = NULL;
        if (!(r = vk.vkMapMemory2KHR(V.dev, &mi, &q)) && q == (void *)lo) ok = 1;
        else if (!r) unmap_placed(s.mem);
    }
    // The parts are freed and the bytes are only in the new memory: without its map the CPU would lose them (as compact)
    if (!ok) die("joining pool memory %#lx+%#zx: the placed map failed (%d) after its parts were freed", (unsigned long)lo, n, r);
    prefault(lo, hi);   // before any protection splits it (see prefault)
    prot_apply(pr, npr);
    swap_end_ok(0);   // (the read-only pass over pages with no access is not in a snapshot: marked)
    swap_end();
    nvn_dirty_unhold();
    prefault_line();
    join_finish(&s, old, cnt, l);
    return 1;
}
// The table and the pools' lists after a join: the new segment in, every pool that referenced a part referencing it instead (caller holds g_pl; frees old)
static void join_finish(seg_t *sp, seg_t *old, int cnt, seglist *l) {
    seg_t s = *sp; uintptr_t lo = s.lo;
    if (V.bda) { VkBufferDeviceAddressInfo bai = {VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, .buffer = s.buf}; s.bda = vk.vkGetBufferDeviceAddress(V.dev, &bai); }
    pthread_mutex_lock(&g_pmu);
    int nrefs = 0;
    for (int p = 0; p < g_npool; p++) {
        seglist *sl = &g_pool[p].segs;
        int hit = 0, w = 0;
        for (int j = 0; j < sl->n; j++) {
            int gone = 0;
            for (int i = 0; i < cnt; i++) if (sl->lo[j] == old[i].lo) { gone = 1; hit = 1; break; }
            if (!gone) sl->lo[w++] = sl->lo[j];
        }
        sl->n = w;
        if (hit) { sl_add(sl, lo); nrefs++; }
    }
    pthread_mutex_unlock(&g_pmu);
    s.refs = nrefs > 0 ? nrefs : 1;
    pthread_rwlock_wrlock(&g_rw); sg_insert(&s); pthread_rwlock_unlock(&g_rw);   // (the placed bytes are the same)
    if (l) {
        int w = 0; for (int j = 0; j < l->n; j++) { int gone = 0; for (int i = 0; i < cnt; i++) if (l->lo[j] == old[i].lo) gone = 1; if (!gone) l->lo[w++] = l->lo[j]; }
        l->n = w; sl_add(l, lo);
    }
    free(old);
}
// Joining parts on a driver without placed maps (the exported alias, vka_fd_alias.h: the host maps the memory's fd at the guest address itself): one new exported
// allocation over the range, the bytes copied into its driver map, its fd mapped over the range (MAP_FIXED replaces the parts' own maps), then the parts freed (their
// driver maps live elsewhere, so freeing them takes nothing in the guest range down). The swap as in join. Before this, a range the GPU is given across two parts of a
// pool placed by parts stayed apart on such a driver: Kirby and the Forgotten Land on the Adreno 740's system driver skipped the draws of textures in its 1.4 GiB pool
// that lie across a 16 MiB part's end (missing background textures; `which are not joined (a part is an exported alias)`, 2026-11-13)
static int join_alias(int k0, int k1, seglist *l) {
    uintptr_t lo = g_sg[k0].lo, hi = g_sg[k1].hi; size_t n = hi - lo; int cnt = k1 - k0 + 1;
    vka_fd_memory ex; VkResult r = vka_fd_create(&vk, V.pd, V.dev, &V.memp, n, V.bda, &ex);
    if (r) { VRED("joining pool memory %#lx+%#zx (exported alias): no allocation for it (%d; %.2f GiB placed): its %d parts stay apart", (unsigned long)lo, n, r, g_placed_bytes / 1073741824.0, cnt); return 0; }
    seg_t s = {lo, hi, .mem = ex.mem, .buf = ex.buf, .refs = 1, .fd_alias = 1};
    seg_t *old = malloc((size_t)cnt * sizeof *old); if (!old) { vka_fd_destroy(&vk, V.dev, &ex); return 0; }
    memcpy(old, &g_sg[k0], (size_t)cnt * sizeof *old);
    nvn_dirty_hold((const void *)lo, n);
    prun pr[MAXRUN]; int npr = prot_runs(lo, hi, pr, MAXRUN);
    if (!prot_known(pr, &npr, lo, hi)) {
        nvn_dirty_unhold(); free(old); vka_fd_destroy(&vk, V.dev, &ex);
        VRED("joining pool memory %#lx+%#zx (exported alias): its protections could not be read: its %d parts stay apart", (unsigned long)lo, n, cnt); return 0;
    }
    pthread_rwlock_wrlock(&g_rw);
    atomic_fetch_add(&g_sg_gen, 1);
    memmove(&g_sg[k0], &g_sg[k1 + 1], (size_t)(g_nsg - k1 - 1) * sizeof *g_sg); g_nsg -= cnt;
    pthread_rwlock_unlock(&g_rw);
    swap_begin(lo, hi);
    prot_readonly(pr, npr);   // writers wait in the fault hook from here
    for (int i = 0; i < npr; i++) if (!(pr[i].prot & PROT_READ)) sw_mprotect(pr[i].lo, pr[i].hi - pr[i].lo, PROT_READ);
    memcpy(ex.mapped, (const void *)lo, n);
    void *q = (void *)syscall(__NR_mmap, lo, n, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, ex.fd, 0);
    // A failed MAP_FIXED may have taken the parts' maps down already, and the bytes are in the new memory only: as join, the host stops rather than lose them
    if (q != (void *)lo) die("joining pool memory %#lx+%#zx (exported alias): the map of the new memory over the range failed (errno %d)", (unsigned long)lo, n, errno);
    close(ex.fd);
    for (int i = 0; i < cnt; i++) seg_free(&old[i], 1, 0);   // (the queue is idle: vka_mem_join_due)
    prefault(lo, hi);
    prot_apply(pr, npr);
    swap_end_ok(0);
    swap_end();
    nvn_dirty_unhold();
    prefault_line();
    join_finish(&s, old, cnt, l);
    return 1;
}
// Contiguous segments are joined only under memory-map pressure: the process's maps at the last count (maps_tick) at DM_VK_COALESCE_PCT (default 40, the share where
// the dirty tracker starts coarsening) of vm.max_map_count or more; 0 = always, as before. A join saves one map a segment and costs a copy of all its bytes on the
// replay thread with the queue idle: Kirby and the Forgotten Land places its 1.4 GiB pool in 16 MiB parts as the player walks, and joining them (up to 256 MiB, 32 a
// submission) held the frame 100-700 ms at the same two spots of the first path at 7 % of the limit (130,000-770,000 page faults on the replay thread, 2026-11-13).
// Ocarina of Time's thousands of small pools, which the joins are for, pass the share long before the 75 % budget. Not counted yet (the first count, DM_VK_MAPS=0): no joins
static int coalesce_pressure(void) {
    int pct = VKA_ENV("DM_VK_COALESCE_PCT", 40); if (pct <= 0) return 1;
    int n = atomic_load(&g_maps_n), mx = atomic_load(&g_maps_max);
    return n > 0 && mx > 0 && (int64_t)n * 100 >= (int64_t)mx * pct;
}
static int contiguous_segs_due(void) {
    if (!coalesce_pressure()) return 0;
    pthread_rwlock_rdlock(&g_rw);
    int due = 0;
    for (int i = 0; i < g_nsg - 1; i++) {
        if (g_sg[i].hi == g_sg[i + 1].lo && !g_sg[i].fd_alias && !g_sg[i + 1].fd_alias) { due = 1; break; }
    }
    pthread_rwlock_unlock(&g_rw);
    return due;
}
// The time vka_mem_join_due waited for the queue (the upload batch's flush and vka_queue_idle; cumulative ns, the replay thread's): the pace cost line puts it apart
// from the joins' scan and work (vka_exec_begin_parts times the whole call)
static uint64_t g_join_idle_ns;
void vka_mem_join_stats(uint64_t *idle_ns) { *idle_ns = g_join_idle_ns; }
// At the start of a submission (vka_rp_sub_begin, the replay thread; nothing recorded is held back there): the joins the asks queued (Joining parts). The queue is
// waited idle once for all of them. A pool being placed (lazy 2) keeps its joins for the next submission; one finalized or placed whole since drops them
void vka_mem_join_due(void) {
    int has_join = atomic_load_explicit(&g_join_n, memory_order_relaxed);
    int has_rjoin = atomic_load_explicit(&g_rjoin_n, memory_order_relaxed);   // PEANUTS: targeted cross-pool virtual-pool joins
    int has_contig = contiguous_segs_due();
    if (!has_join && !has_rjoin && !has_contig) return;   // PEANUTS
    if (has_join) {
        pthread_mutex_lock(&g_pmu);
        int any = 0;
        for (int j = 0; j < g_njoin && !any; j++) for (int i = 0; i < g_npool; i++) if (g_pool[i].id == g_join[j].id && g_pool[i].lazy == 1) { any = 1; break; }
        if (!any) {   // all for pools gone, placed whole, or being placed: drop the first two kinds
            int w = 0; for (int j = 0; j < g_njoin; j++) { int keep = 0; for (int i = 0; i < g_npool; i++) if (g_pool[i].id == g_join[j].id && g_pool[i].lazy == 2) keep = 1; if (keep) g_join[w++] = g_join[j]; }
            g_njoin = w; atomic_store(&g_join_n, w);
            pthread_mutex_unlock(&g_pmu);
            if (!has_rjoin && !has_contig) return;   // PEANUTS
        } else {
            pthread_mutex_unlock(&g_pmu);
        }
    }
    uint64_t t0 = mono_ns();
    vka_up_flush();   // an open upload batch to the queue: it may name a part's buffer
    int idle = vka_queue_idle(); g_join_idle_ns += mono_ns() - t0;
    if (!idle) return;   // (a GPU hang, or not idle in the hang time: tried again at the next submission)
    uint64_t t1 = mono_ns();
    for (;;) {
        pthread_mutex_lock(&g_pmu);
        int r = -1, pi = -1;
        for (int j = 0; j < g_njoin && r < 0;) {
            int k = -1; for (int i = 0; i < g_npool; i++) if (g_pool[i].id == g_join[j].id) { k = i; break; }
            if (k < 0 || !g_pool[k].lazy) { g_join[j] = g_join[--g_njoin]; continue; }   // finalized, or placed whole since
            if (g_pool[k].lazy == 1) { r = j; pi = k; } else j++;
        }
        if (r < 0) { atomic_store(&g_join_n, g_njoin); pthread_mutex_unlock(&g_pmu); break; }
        typeof(g_join[0]) q = g_join[r]; g_join[r] = g_join[--g_njoin]; atomic_store(&g_join_n, g_njoin);
        pool_ent pe = g_pool[pi]; g_pool[pi].lazy = 2;   // (as a placement: mtl_pool_need and mtl_pool_del wait for it)
        pthread_mutex_unlock(&g_pmu);
        seglist l = pe.segs; uintptr_t jlo = 0, jhi = 0; int k0 = 0, k1 = 0, c, done = 0, shared = 0, across = 0, alias = 0; uint64_t tj = mono_ns();
        join_mem_t jm; uint64_t cap = join_cap_m(&jm);   // read once: the decision and the [RED] reason below are the same reading
        pthread_mutex_lock(&g_pl);
        _Static_assert(sizeof(uintptr_t) == 8 && offsetof(seg_t, lo) == 0 && offsetof(seg_t, hi) == 8, "vkp_join reads a segment's bounds as two uint64_t");
        c = vkp_join(g_sg, sizeof *g_sg, g_nsg, q.a, q.e, &k0, &k1);
        if (c > 1) {
            jlo = g_sg[k0].lo; jhi = g_sg[k1].hi;
            int nalias = 0; for (int k = k0; k <= k1; k++) { nalias += g_sg[k].fd_alias; if (g_sg[k].refs != 1 || !sl_has(&l, g_sg[k].lo)) shared = 1; }
            alias = nalias && nalias != c;   // (placed and exported-alias parts mixed: not joined)
            int fits = jhi - jlo <= cap && (!V.max_alloc || jhi - jlo <= V.max_alloc);
            if (fits && join_measured() && jhi - jlo > ((uint64_t)VKP_JOIN_MIN_MB << 20)) {   // a join the old fixed 256 MiB refused ([RED] … which are not joined)
                static _Atomic int nbig; if (atomic_fetch_add(&nbig, 1) < 8) VLOG("memory pool %#lx+%#llx: a join of %llu MiB, past the old 256 MiB cap, taken: %llu MiB available, the texture cache's reserve %llu MiB",
                                                                                  (unsigned long)pe.mem, (unsigned long long)pe.size, (unsigned long long)((jhi - jlo) >> 20),
                                                                                  (unsigned long long)(jm.avail >> 20), (unsigned long long)(jm.reserve >> 20)); }
            // A part shared with another pool is joined as the contiguous joins do (join with no list: every pool that references the parts takes the new segment),
            // since the range is one the GPU is given now. These were left to the contiguous joins at each submission's start, which ran whatever the memory-map count
            // and are now kept for map pressure (DM_VK_COALESCE_PCT): without this, Kirby and the Forgotten Land's textures in a shader-code pool that lie across a
            // part shared with another pool were skipped (missing textures, `which are not joined (a part is shared with another pool)`, 2026-11-13)
            if (!alias && fits) { seglist *lp = shared ? NULL : &l; done = nalias ? join_alias(k0, k1, lp) : join(k0, k1, lp); across = done && shared; }
        }
        pthread_mutex_unlock(&g_pl);
        pthread_mutex_lock(&g_pmu);
        for (int i = 0; i < g_npool; i++) if (g_pool[i].id == pe.id) { if (!across) g_pool[i].segs = l; g_pool[i].lazy = 1; break; }   // (a join across pools updated every pool's list itself)
        pthread_cond_broadcast(&g_lzcv);
        pthread_mutex_unlock(&g_pmu);
        static uint64_t nj; static _Atomic int nred;
        if (done) { if (++nj <= 16 || !(nj & 63)) VLOG("memory pool %#lx+%#llx: %d parts joined into one%s, %#lx+%#lx, for %#lx+%#lx (%s; queue idle %.1f ms, join %.1f ms; %llu joins)", (unsigned long)pe.mem, (unsigned long long)pe.size, c,
                                                      across ? " with the other pools that share them" : "", (unsigned long)jlo, (unsigned long)(jhi - jlo), (unsigned long)q.a, (unsigned long)(q.e - q.a), q.why, (t1 - t0) / 1e6, (mono_ns() - tj) / 1e6, (unsigned long long)nj); }
        else if (c > 1 && atomic_fetch_add(&nred, 1) < 8)
            VRED("memory pool %#lx+%#llx: %#lx+%#lx (%s) lies across %d of its parts, %#lx+%#lx, which are not joined (%s): lookups over the whole range fail (draws that need it in one piece are skipped)",
                 (unsigned long)pe.mem, (unsigned long long)pe.size, (unsigned long)q.a, (unsigned long)(q.e - q.a), q.why, c, (unsigned long)jlo, (unsigned long)(jhi - jlo),
                 alias ? "placed and exported-alias parts mixed" : jhi - jlo > cap ? join_cap_why(&jm) : (V.max_alloc && jhi - jlo > V.max_alloc) ? "more than one allocation can be" : "the join failed");
    }
    // PEANUTS begin: process targeted cross-pool joins queued for virtual-pool buffers (placed or exported-alias; record refusals by segment gen)
    if (has_rjoin) {
        for (;;) {
            pthread_mutex_lock(&g_pmu);
            if (!g_nrjoin) { atomic_store(&g_rjoin_n, 0); pthread_mutex_unlock(&g_pmu); break; }
            typeof(g_rjoin[0]) rq = g_rjoin[--g_nrjoin]; atomic_store(&g_rjoin_n, g_nrjoin);
            pthread_mutex_unlock(&g_pmu);
            pthread_mutex_lock(&g_pl);
            int k0 = 0, k1 = 0, done = 0, cnt = 0;
            uintptr_t clo = 0, chi = 0;
            join_mem_t jm; uint64_t cap = join_cap_m(&jm);
            int plan = vkp_rjoin_plan(g_sg, sizeof *g_sg, offsetof(seg_t, fd_alias), g_nsg, rq.a, rq.e, cap, V.max_alloc, &k0, &k1);
            if (plan > 0) {
                cnt = k1 - k0 + 1; clo = g_sg[k0].lo; chi = g_sg[k1].hi;
                done = plan == 2 ? join_alias(k0, k1, NULL) : join(k0, k1, NULL);
            }
            uint64_t gen = atomic_load_explicit(&g_sg_gen, memory_order_acquire);
            pthread_mutex_unlock(&g_pl);
            if (done) {
                static uint64_t n_rjoin;
                if (++n_rjoin <= 16 || !(n_rjoin & 63))
                    VLOG("virtual pool range join: %d segments joined into %#lx+%#lx for %#lx+%#lx (%s; total: %llu)",
                         cnt, (unsigned long)clo, (unsigned long)(chi - clo), (unsigned long)rq.a, (unsigned long)(rq.e - rq.a), rq.why, (unsigned long long)n_rjoin);
            } else if (plan != 0) {
                pthread_mutex_lock(&g_pmu);
                vkp_rjoin_neg_put(g_rjoin_neg, NRJOIN_NEG, &g_rjoin_neg_w, gen, rq.a, rq.e);
                pthread_mutex_unlock(&g_pmu);
                static _Atomic int nred;
                if (atomic_fetch_add(&nred, 1) < 8)
                    VRED("virtual pool range %#lx+%#lx (%s): cross-pool join refused (%s)",
                         (unsigned long)rq.a, (unsigned long)(rq.e - rq.a), rq.why, rjoin_reason(plan, &jm));
            }
        }
    }
    // PEANUTS end
    if (contiguous_segs_due()) {
        pthread_mutex_lock(&g_pl);
        for (int it = 0; it < 32 && g_nsg > 1; it++) {
            int k0 = -1, k1 = -1;
            for (int i = 0; i < g_nsg - 1; i++) {
                if (g_sg[i].hi == g_sg[i + 1].lo && !g_sg[i].fd_alias && !g_sg[i + 1].fd_alias) {
                    k0 = i; k1 = i + 1;
                    while (k1 + 1 < g_nsg && g_sg[k1].hi == g_sg[k1 + 1].lo && !g_sg[k1 + 1].fd_alias
                           && (g_sg[k1 + 1].hi - g_sg[k0].lo) <= join_cap()
                           && (!V.max_alloc || (g_sg[k1 + 1].hi - g_sg[k0].lo) <= V.max_alloc)
                           && (k1 + 1 - k0 < 32)) {
                        k1++;
                    }
                    break;
                }
            }
            if (k0 < 0) break;
            uintptr_t clo = g_sg[k0].lo, chi = g_sg[k1].hi; int ccnt = k1 - k0 + 1;
            if (!join(k0, k1, NULL)) break;
            static uint64_t n_cjoin;
            if (++n_cjoin <= 16 || !(n_cjoin & 63))
                VLOG("placed memory coalesced: %d contiguous segments joined into one %#lx+%#lx (total: %llu)", ccnt, (unsigned long)clo, (unsigned long)(chi - clo), (unsigned long long)n_cjoin);
        }
        pthread_mutex_unlock(&g_pl);
    }
}
// The live memory pools (the frame capture's regions, vka_capture.c): at most max of them, the count returned
int vka_pools(uint64_t *lo, uint64_t *size, int max) {
    pthread_mutex_lock(&g_pmu);
    int n = g_npool; for (int i = 0; i < n && i < max; i++) { lo[i] = g_pool[i].mem; size[i] = g_pool[i].size; }
    pthread_mutex_unlock(&g_pmu);
    return n;
}
int vka_pool_bda(uint64_t addr, VkDeviceAddress *bda) { VkDeviceAddress b = 0; if (!vka_addr(addr, 1, NULL, NULL, &b) || !b) return 0; *bda = b; return 1; }
void mtl_alias_drop_pool(const void *pool) { vka_tex_drop_pool(pool); }
int mtl_addr(uint64_t addr, uint64_t len, void **buf, uint64_t *off) {
    VkBuffer b; VkDeviceSize o;
    if (!vka_addr(addr, len, &b, &o, NULL)) { if (off) *off = 0; return 0; }
    if (buf) *buf = (void *)b; if (off) *off = o; return 1;
}
uint64_t vka_mem_placed_nolock(void) { return g_placed_bytes; }
uint64_t vka_mem_placed_bytes(uint64_t *peak) { pthread_rwlock_rdlock(&g_rw); uint64_t n = g_placed_bytes; if (peak) *peak = g_placed_peak; pthread_rwlock_unlock(&g_rw); return n; }

// ---------- The process's memory maps ----------
// Linux lets a process have vm.max_map_count mappings (65,530); past it every mmap, mprotect or munmap that needs one more fails with ENOMEM, in any thread: the alias
// region's MapPhysicalMemory (hle_svc.c: FATAL SVC 0x2c mprotect … errno=12), scudo, the garbage collector. The dirty-page tracker's write protections split placed
// memory, and the GPU driver's mappings (kgsl) never merge again: each split stays until the segment goes. Blocks (nvn_dirty.c, DM_DIRTY_BLOCK_KB) bound the splits
// to a placed pool's bytes / 64 KiB, which is still more than the limit for a game with gigabytes of placed texture pools that it writes over a long session (Mario Kart
// World: 34-36k maps at its title, the limit after about seven minutes of racing). So a thread reads the count every 5 seconds, with the pieces of
// each placed segment (vka_mapbudget.h vkmb_line), and
// - makes the tracker coarser as the count climbs (vkmb_block: blocks from 40 % of the limit, 4 times larger at 50, 60 and 70 %): new splits land on fewer boundaries;
// - past DM_VK_MAPS_BUDGET percent (75) makes the CPU map of the segments with the most pieces again in one piece (compact), down to 55 %. That is a swap like a
//   placement's: the tracker is held over the segment (its protected pages released and stamped: their textures upload again), the CPU map is taken down and the
//   same memory mapped placed again at the same address, faulted in before any protection splits it (see prefault), the range's other protections put back. The
//   memory, its buffer and its GPU address stay: the GPU does not see it. Threads that touch the range meanwhile wait in the swap's fault hook. At most every 20 s
//   and 8 segments a round. DM_VK_MAPS=2 turns it off (counts only); DM_VK_MAPS=0 the whole thread.
// Open: between the unmap and the placed map (microseconds) a system call that reads or writes the range (not through the host's pre-write hook) fails with EFAULT
// instead of waiting, as during a give-back (unplace)
typedef struct { long total, guest, placed, out_kgsl; } mscan;
static uint64_t *g_ms_lo, *g_ms_hi; static int *g_ms_pc, *g_ms_fa, g_ms_cap;   // the segments as the scan saw them, their pieces, exported alias or not (the maps thread's own)
static vkmb_hist g_ms_hist;   // the maps outside the guest block by (name, permissions, size), when DM_VK_MAPS_HIST is on (the maps thread's own)
static int maps_scan(mscan *o, int nseg, uintptr_t glo, uintptr_t ghi, vkmb_hist *hist) {
    memset(o, 0, sizeof *o); if (nseg) memset(g_ms_pc, 0, (size_t)nseg * sizeof *g_ms_pc);
    if (hist) vkmb_hist_reset(hist);
    int fd = open("/proc/self/maps", O_RDONLY | O_CLOEXEC); if (fd < 0) return 0;
    static char b[131072]; size_t have = 0; ssize_t k = 0;
    for (;;) {
        if (have == sizeof b) { k = -1; break; }   // a line longer than the buffer: not the maps' text
        if ((k = read(fd, b + have, sizeof b - have)) <= 0) break;
        have += (size_t)k; size_t s = 0;
        for (size_t i = 0; i < have; i++) if (b[i] == '\n') {
            uint64_t a; int kg;
            if (vkmb_line(b + s, i - s, &a, &kg)) {
                o->total++;
                if (a >= glo && a < ghi) { o->guest++; int g = vkmb_seg(g_ms_lo, g_ms_hi, nseg, a); if (g >= 0) { o->placed++; g_ms_pc[g]++; } }
                else { o->out_kgsl += kg; if (hist) vkmb_hist_add(hist, b + s, i - s); }
            }
            s = i + 1;
        }
        memmove(b, b + s, have - s); have -= s;
    }
    close(fd);
    return k == 0;
}
// One segment's CPU map made again in one piece (see above). Caller holds g_pl. 1 = done, 0 = the segment is no longer there as the scan saw it
// PEANUTS: it also ends the ranges given back inside the segment ("Ranges given back inside placed memory"): the map taken down and made again puts the Vulkan memory
// back under them, so the bytes the CPU has there (the host's pages: what the game wrote since it mapped them again, nothing where they are still given back) are
// kept aside first and written into the memory after, zeros where the CPU had no access. 0 as well when the holes' protections could not be read or there is no memory for their bytes (the segment and its holes as they were)
static int compact(uintptr_t lo, uintptr_t hi) {
    int k = sg_find(lo); if (k < 0 || g_sg[k].lo != lo || g_sg[k].hi != hi) return 0;   // given back (or placed again) since the scan
    // An exported alias (vka_fd_alias.h) is the host's own mmap of the memory's fd, and the driver's map of it lives elsewhere: unmap_placed would take that map
    // down and a placed map is not what the alias is (on a driver without placed maps it lands elsewhere and the host stops). The maps thread never picks one
    if (g_sg[k].fd_alias) return 0;
    VkDeviceMemory mem = g_sg[k].mem; size_t n = hi - lo;
    nvn_dirty_hold((const void *)lo, n);   // (as place: no protection of the tracker's in the range until the swap ends)
    prun pr[MAXRUN]; int npr = prot_runs(lo, hi, pr, MAXRUN), exact = prot_known(pr, &npr, lo, hi);
    // PEANUTS begin: the holes, their protections and room for their bytes (hsave: the holes end to end, zero pages where nothing is copied)
    vkh_range *h = NULL; prun *hr = NULL; uint8_t *hsave = MAP_FAILED; size_t hbytes = 0; uint64_t ht0 = mono_ns();
    int nh = atomic_load(&g_nhole) ? holes_copy(lo, hi, &h) : 0, nhr = 0, hbad = 0;
    if (nh) {
        for (int i = 0; i < nh; i++) hbytes += h[i].hi - h[i].lo;
        if (nh > 0) hr = hole_runs(h, nh, lo, hi, 0, &nhr, &hbad);
        if (hr && !hbad) hsave = mmap(NULL, hbytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (hsave == MAP_FAILED) { nvn_dirty_unhold(); free(h); free(hr); return 0; }
    }
    // PEANUTS end
    swap_begin(lo, hi);
    // PEANUTS begin: the holes read-only (a writer waits in the fault hook from here, as in place), then their readable bytes aside; a run lies in one hole
    for (int i = 0, j = 0; i < nhr; i++) {
        size_t off = 0; while (j < nh && hr[i].lo >= h[j].hi) j++;
        for (int q = 0; q < j; q++) off += h[q].hi - h[q].lo;
        if (hr[i].prot < 0 || j == nh) continue;
        if (hr[i].prot & PROT_WRITE) sw_mprotect(hr[i].lo, hr[i].hi - hr[i].lo, hr[i].prot & ~PROT_WRITE);
        if (hr[i].prot & PROT_READ) memcpy(hsave + off + (hr[i].lo - h[j].lo), (const void *)hr[i].lo, hr[i].hi - hr[i].lo);
    }
    // PEANUTS end
    unmap_placed(mem);   // (the bytes stay in the memory: nothing to copy, and a write before this is not lost)
    sw_hole_check(lo, n, 0, "compacting pool memory");
    int ok = 0; VkResult r = VK_SUCCESS;
    for (int t = 0; t < 2 && !ok; t++) {
        VkMemoryMapPlacedInfoEXT pi = {VK_STRUCTURE_TYPE_MEMORY_MAP_PLACED_INFO_EXT, .pPlacedAddress = (void *)lo};
        VkMemoryMapInfoKHR mi = {VK_STRUCTURE_TYPE_MEMORY_MAP_INFO_KHR, .pNext = &pi, .flags = VK_MEMORY_MAP_PLACED_BIT_EXT, .memory = mem, .offset = 0, .size = V.placed_range ? n : VK_WHOLE_SIZE};
        void *q = NULL;
        if (!(r = vk.vkMapMemory2KHR(V.dev, &mi, &q)) && q == (void *)lo) ok = 1;
        else if (!r) unmap_placed(mem);
    }
    // The memory was mapped at this address before; without its map the GPU and the CPU would see different bytes (the segment's lookups still name it)
    if (!ok) die("compacting pool memory %#lx+%#zx: the placed map at the same address failed (%d)", (unsigned long)lo, n, r);
    { size_t off = 0; for (int i = 0; i < nh; i++) { memcpy((void *)(uintptr_t)h[i].lo, hsave + off, h[i].hi - h[i].lo); off += h[i].hi - h[i].lo; } }   // PEANUTS: the holes' bytes into the memory (the map is whole and read-write here)
    prefault(lo, hi);   // before any protection splits it (see prefault)
    prot_apply(pr, npr);
    if (nh) prot_apply(hr, nhr);   // PEANUTS: the holes' protections (the segment's runs may not have been read: more than one read takes)
    swap_end_ok(exact && !nh);     // PEANUTS: marked with holes (their read-only pass is in no snapshot)
    swap_end();
    nvn_dirty_unhold();
    // PEANUTS begin: no hole in the segment any more (lines after the swap, see prefault)
    if (nh) {
        holes_cut(lo, hi); munmap(hsave, hbytes); free(h); free(hr);
        static _Atomic int nlog; int c = atomic_fetch_add(&nlog, 1);
        if (c < 8 || !(c & 63)) VLOG("placed memory %#lx+%#zx: %d ranges given back inside it (%.1f MiB) are placed again with the bytes the CPU had there (%.1f ms; %d left elsewhere)", (unsigned long)lo, n, nh, hbytes / 1048576.0, (mono_ns() - ht0) / 1e6, atomic_load(&g_nhole));
    }
    // PEANUTS end
    return 1;
}
// The largest groups of maps outside the guest block (vka_mapbudget.h vkmb_hist), from DM_VK_MAPS_HIST percent of vm.max_map_count (40, the share where the dirty
// tracker starts coarsening; 0 off): when the count climbs past it, at each further 10 % step, and every 30 s while it stays over. The count falls and climbs again
// in cycles, so each climb past the share gets its own lines
static void maps_hist_log(const mscan *m, int pct, int step, int hist_pct, uint64_t now) {
    static int armed = 1, last_step = -1; static uint64_t last_ns;
    if (hist_pct <= 0) return;
    if (pct < hist_pct) { armed = 1; last_step = -1; return; }
    if (!armed && step <= last_step && now - last_ns < 30000000000ull) return;
    const vkmb_hist *h = &g_ms_hist; int idx[10], n = vkmb_hist_top(h, idx, 10), groups = 0;
    for (int i = 0; i < VKMB_HCAP; i++) groups += h->e[i].used;
    VLOG("memory maps outside the guest block: %ld of %ld in all (%d %% of the limit), %.0f MiB, in %d groups of (name, permissions, size)%s; the largest by maps (DM_VK_MAPS_HIST):",
         m->total - m->guest, m->total, pct, h->bytes / 1048576.0, groups, h->dropped ? ", some not sorted: the table is full" : "");
    for (int j = 0; j < n; j++) {
        const vkmb_hent *e = &h->e[idx[j]];
        VLOG("  maps outside #%d: %ld maps (%.1f %%), %.1f MiB: %s %s %s", j + 1, e->n, h->lines ? e->n * 100.0 / h->lines : 0.0, e->bytes / 1048576.0,
             e->perms, vkmb_bucket_name[e->bucket], e->name);
    }
    if (h->dropped) VLOG("  maps outside: %ld maps not sorted (more than %d groups)", h->dropped, VKMB_HCAP);
    void vka_pso_builds_log(void); vka_pso_builds_log();   // the compiles running now (the driver's compiler is the suspect for the scudo secondary maps)
    armed = 0; last_step = step; last_ns = now;
}
static void maps_tick(int *line_due) {
    static uint64_t last_compact_ns, last_line_ns; static int last_step = -1, nred_read, nred_cover;
    int mx = 0; plat_maps_count(&mx);   // (vm.max_map_count, read once)
    uint8_t *gb; size_t gs; void svc_guest_range(uint8_t **base, size_t *size); svc_guest_range(&gb, &gs);
    pthread_rwlock_rdlock(&g_rw);
    int nseg = g_nsg;
    if (nseg > g_ms_cap) { int c = nseg + nseg / 2 + 64; g_ms_lo = realloc(g_ms_lo, (size_t)c * 8); g_ms_hi = realloc(g_ms_hi, (size_t)c * 8); g_ms_pc = realloc(g_ms_pc, (size_t)c * sizeof *g_ms_pc); g_ms_fa = realloc(g_ms_fa, (size_t)c * sizeof *g_ms_fa); g_ms_cap = c; }
    for (int i = 0; i < nseg; i++) { g_ms_lo[i] = g_sg[i].lo; g_ms_hi[i] = g_sg[i].hi; g_ms_fa[i] = g_sg[i].fd_alias; }
    pthread_rwlock_unlock(&g_rw);
    int hist_pct = VKA_ENV("DM_VK_MAPS_HIST", 40);
    mscan m; uint64_t t0 = mono_ns();
    if (!maps_scan(&m, nseg, (uintptr_t)gb, (uintptr_t)gb + gs, hist_pct > 0 ? &g_ms_hist : NULL) || !m.total) { if (!nred_read++) VRED("memory maps: /proc/self/maps could not be read: the maps budget is off"); return; }
    double scan_ms = (mono_ns() - t0) / 1e6;
    atomic_store(&g_maps_n, (int)m.total); atomic_store(&g_maps_max, mx);
    int pct = (int)(m.total * 100 / mx), step = pct / 10, act = 0;
    size_t want = vkmb_block(m.total, mx, 64 << 10), had = nvn_dirty_block_bytes();
    if (want > had) { nvn_dirty_block_at_least(want); act = 1; }
    long shed = vkmb_shed(m.total, mx, VKA_ENV("DM_VK_MAPS_BUDGET", VKMB_BUDGET_PCT), VKMB_TARGET_PCT);
    int npieced = 0; long inseg = 0; for (int i = 0; i < nseg; i++) if (g_ms_pc[i] > 1) { npieced++; inseg += g_ms_pc[i] - 1; }
    if (shed > 0 && VKA_ENV("DM_VK_MAPS", 1) < 2 && mono_ns() - last_compact_ns >= 20000000000ull) {
        enum { maxn = 8 };
        int idx[maxn]; long covered = 0, shed_done = 0; int k = vkmb_pick(g_ms_pc, g_ms_fa, nseg, shed, idx, maxn, &covered), done = 0;
        uint64_t c0 = mono_ns(), bytes = 0;
        for (int j = 0; j < k; j++) {
            pthread_mutex_lock(&g_pl);
            if (compact((uintptr_t)g_ms_lo[idx[j]], (uintptr_t)g_ms_hi[idx[j]])) { done++; shed_done += g_ms_pc[idx[j]] - 1; bytes += g_ms_hi[idx[j]] - g_ms_lo[idx[j]]; }
            pthread_mutex_unlock(&g_pl);
        }
        last_compact_ns = mono_ns(); act = 1;
        VLOG("memory maps: %ld of %d (%d %%), over the budget: %d placed segments (%.0f MiB) made one piece each again, about %ld maps fewer, %.1f ms (their textures upload again)",
             m.total, mx, pct, done, bytes / 1048576.0, shed_done, (mono_ns() - c0) / 1e6);
        if (covered < shed && nred_cover < 4) { nred_cover++;
            VRED("memory maps: %ld of %d, %ld over the target: placed memory's pieces cover only %ld of them (%ld maps in placed memory, %ld more in the guest block, %ld outside it)",
                 m.total, mx, shed, covered, m.placed, m.guest - m.placed, m.total - m.guest); }
        if (covered < shed && (m.guest - m.placed) > 2000) {
            nvn_dirty_release_all();
            act = 1;
            VLOG("memory maps: released dirty tracking protections across all pools to merge %ld guest anonymous maps", m.guest - m.placed);
        }
    }
    uint64_t now = mono_ns();
    if (*line_due || act || step != last_step || now - last_line_ns >= 60000000000ull) {
        VLOG("memory maps: %ld of %d (vm.max_map_count, %d %%): placed memory %ld in %d segments (%d split, %ld pieces more than one each), guest block anonymous %ld, outside the guest block %ld (%ld of them kgsl); dirty tracking by %s%zu KiB; read in %.1f ms (DM_VK_MAPS); the driver's CPU maps kept after vkUnmapMemory %llu of %llu",
             m.total, mx, pct, m.placed, nseg, npieced, inseg, m.guest - m.placed, m.total - m.guest, m.out_kgsl,
             nvn_dirty_block_bytes() ? "blocks of " : "pages of ", nvn_dirty_block_bytes() ? nvn_dirty_block_bytes() >> 10 : (size_t)getpagesize() >> 10, scan_ms,
             (unsigned long long)atomic_load(&g_um_kept), (unsigned long long)atomic_load(&g_um_n));
        last_line_ns = now; last_step = step; *line_due = 0;
    }
    maps_hist_log(&m, pct, step, hist_pct, now);
}
static void *maps_main(void *arg) {
    (void)arg; pthread_setname_np(pthread_self(), "vk-maps");
    int line_due = 1;
    for (;;) {
        sleep(5);
        maps_tick(&line_due);
    }
    return NULL;
}
static void maps_start_once(void) {
    if (!VKA_ENV("DM_VK_MAPS", 1)) { VLOG("DM_VK_MAPS=0: the memory maps are not counted (no budget for the dirty tracker, no compaction)"); return; }
    pthread_t th; if (pthread_create(&th, NULL, maps_main, NULL)) { VRED("memory maps: the counting thread did not start"); return; }
    pthread_detach(th);
}
static void maps_start(void) { static pthread_once_t o = PTHREAD_ONCE_INIT; pthread_once(&o, maps_start_once); }

// The hook hle_svc.c calls when it gives guest memory back (weak no-op there for the Apple builds; its region and open hooks stay the weak no-ops)   // PEANUTS: the open hook is below
int dm_gfx_guest_release(uintptr_t lo, uintptr_t hi) { return vka_mem_release(lo, hi); }
// PEANUTS begin: the open hook (hle_svc.c calls it before it makes [lo, lo + n) accessible: MapPhysicalMemory, a growing heap). A range given back inside a placed
// segment that the game maps again under a pool that is still live becomes placed again here: that pool counts as placed, so no ask of mtl_pool_need would do it,
// and the game's buffers there would stay unseen. With no live pool over it the hole stays (plain guest memory, as any memory outside a pool) until the GPU is given
// an address in it (cover). Without holes it is one load. The host holds its map lock here, as when it calls the release hook, which takes g_pl too
void dm_gfx_guest_open(void *lo, size_t n) {
    if (!n || !atomic_load_explicit(&g_nhole, memory_order_relaxed)) return;
    uintptr_t a = (uintptr_t)lo, e = a + n;
    pthread_rwlock_rdlock(&g_rw); int over = vkh_over(&g_hole, a, e); pthread_rwlock_unlock(&g_rw);
    if (!over) return;   // (the usual map, somewhere else: it does not wait behind a placement for g_pl)
    pthread_mutex_lock(&g_pl);
    // A segment with holes being given back keeps them until unplace ends (holes_gone): the host must not map pages there that unplace then replaces (as vka_mem_release)
    while (pend_wait_as(a, e, "before the host maps the range again")) {}
    for (uintptr_t at = a; at < e;) {
        int i = vkh_find(&g_hole, at); uint64_t hl, he;
        if (!vkh_next_hole(&g_hole, at, e, &i, &hl, &he)) break;
        at = (uintptr_t)he;
        int k = sg_find((uintptr_t)hl);
        if (k < 0 || hl >= g_sg[k].hi) continue;   // (its segment is being given back)
        if (he > g_sg[k].hi) he = g_sg[k].hi;      // (a hole across two segments: the rest at the next turn)
        at = (uintptr_t)he;
        if (pool_over((uintptr_t)hl, (uintptr_t)he, NULL, NULL) && !compact(g_sg[k].lo, g_sg[k].hi)) { static _Atomic int nred; if (atomic_fetch_add(&nred, 1) < 8) VRED("guest memory %#lx+%#lx is mapped again under a live pool, inside placed memory %#lx+%#lx, and could not be placed again: the GPU does not see it",
                                                               (unsigned long)hl, (unsigned long)(he - hl), (unsigned long)g_sg[k].lo, (unsigned long)(g_sg[k].hi - g_sg[k].lo)); }
    }
    pthread_mutex_unlock(&g_pl);
}
// PEANUTS end
// A guest code address as module and offset (log lines; vka_draw.c's dispatch census): 0 = in no module
int vka_mod_off(uint64_t addr, const char **name, uint64_t *off) {
    module_t *m = addr ? module_of((const void *)(uintptr_t)addr) : NULL;
    if (!m) return 0;
    *name = m->name; *off = addr - (uint64_t)(uintptr_t)m->base; return 1;
}
// ---------- File-backed pools (DM_MEM_FILEBACK; vka_fileback.h) ----------
// From Anka Native (EddizEge's MIT fork, v0.2.2; NOTICE.md). DM_MEM_FILEBACK (read once; default 1 with the shader kind, every game; 0 turns it off; the launcher's
// per-game "RAM saver (uses storage)" sets DM_MEM_FILEBACK_KINDS=shader,texture): a memory pool of the kinds DM_MEM_FILEBACK_KINDS names (default "shader";
// "shader,texture" adds the large ones) becomes, at
// nvnMemoryPoolInitialize (hle_nvn.c, after mtl_pool_add), a MAP_SHARED mapping of an unlinked sparse file in TMPDIR (the app's cache folder) instead of private anonymous
// memory, by the swap the placements use: the range read-only (writers wait in the fault hook and the pre-write hook), the pages that hold data copied into the file's
// mapping elsewhere, that mapping moved over the range with mremap, the protections put back. Why: a pool the GPU is not given is written once and read rarely on the CPU
// (the host hashes shader code, vka_tex.c reads texture storage to make its images), and as anonymous memory under pressure it sits in zram, which keeps ~0.6-0.7 of each
// byte in RAM; as clean file pages the kernel drops it and reads it back from flash when touched. Only pools the GPU has not been given: one placed later (mtl_pool_need)
// has its pages replaced by the placed map as any pool's (the bytes copied first), and that part of the file is punched out (fb_placed). At nvnMemoryPoolFinalize
// (mtl_pool_del) what is still the file's goes back to anonymous memory with its bytes (the file's data extents) and the file range is punched; a release of guest memory
// under it (vka_mem_release) drops it (the host maps fresh pages there next). Kinds: shader = NVN_MEMORY_POOL_FLAGS_SHADER_CODE; texture = any other pool of
// 64 MiB or more that is neither virtual, physical nor compressible (a game's large texture pools: each area load writes what it streams into them to
// flash, so only when chosen). The shader kind needs a shader-code pool that stays unplaced: hle_nvn.c "Shader-code pools" (DM_VK_PLACE_SHADER_POOLS=0, the default)
// places one only for a command that hands the GPU data in it, not for the program addresses the game takes; with DM_VK_PLACE_SHADER_POOLS=1 its address places it and
// punches it out of the file at once, so the kind is off then (the copy and the flash writes would be for nothing). Shader code is written once per load and read on the
// CPU only (keys_hash), so its flash writes are about the game's shader code a boot. A failure
// leaves the range anonymous with its bytes ([RED] line), never half moved. Logged: each pool moved and given back (the first 8, then every 64th), the MiB moved and read
// back, the file's blocks on disk, the process's write_bytes since the first move (all of its writes to storage, not only these), the failures
static pthread_mutex_t g_fbmu = PTHREAD_MUTEX_INITIALIZER;   // the table and the file's size; lock order g_pl, then g_fbmu (never held across a swap)
static vkfb_tab g_fb; static _Atomic int g_fb_n;            // pieces still mapped from the file (g_fb_n: their count, read without the lock)
static int g_fb_fd = -2, g_fb_pm = -2, g_fb_err; static uint64_t g_fb_next;
static struct { uint64_t pools, moved, back, cut, fails, back_fails, gone; int64_t wb0; } g_fbs;
static int fb_kinds(void) {   // bit 1 shader, bit 2 texture; 0 off
    static int v = -1;
    if (v >= 0) return v;
    const char *e = getenv("DM_MEM_FILEBACK"), *k = getenv("DM_MEM_FILEBACK_KINDS");
    // PEANUTS: default on (the shader kind) only on a phone with less than DM_MEM_FILEBACK_RAM_GB (9) GiB of RAM, or when DM_MEM_FILEBACK_KINDS is set (the launcher's
    // RAM saver): on the Thor (15 GiB, ~10 GiB available) DBZ Kakarot's boot and first loads moved 258 MiB of shader pools through the file and wrote ~350 MB to flash
    // for 8 MiB file-backed at the end, and 18 frames of 0.1-0.6 s took 200-20,000 major faults each; with it off none did and pool placement fell 1.2 -> 0.7 s (2026-11-21)
    int on;
    if (e && *e) on = atoi(e) > 0;
    else if (k && *k) on = 1;
    else if (!DM_GAME_MEM_FILEBACK) { on = 0; VLOG("file-backed pools off for this game (DM_MEM_FILEBACK=1 turns them on)"); }
    else {
        long long kb = 0; FILE *mf = fopen("/proc/meminfo", "re"); char ml[128];
        while (mf && fgets(ml, sizeof ml, mf)) if (sscanf(ml, "MemTotal: %lld kB", &kb) == 1) break;
        if (mf) fclose(mf);
        const char *g = getenv("DM_MEM_FILEBACK_RAM_GB"); long long lim = (g && *g ? atoll(g) : 9) << 20;   // PEANUTS
        on = !kb || kb < lim;
        if (!on) VLOG("file-backed pools: off by default, %.1f GiB of RAM (DM_MEM_FILEBACK=1 or the RAM saver turns them on; DM_MEM_FILEBACK_RAM_GB=%lld)", kb / 1048576.0, lim >> 20);
    }
    v = 0;
    if (on) { const char *ks = k && *k ? k : "shader"; v = (strstr(ks, "shader") ? 1 : 0) | (strstr(ks, "texture") ? 2 : 0);
              if ((v & 1) && !nvn_shader_pools_deferred()) { v &= ~1; VLOG("file-backed pools: shader kind off: DM_VK_PLACE_SHADER_POOLS=1 places shader-code pools for their address"); }
              if (v) VLOG("file-backed pools (DM_MEM_FILEBACK): %s%s%s (DM_MEM_FILEBACK_KINDS=%s), an unlinked file in %s", v & 1 ? "shader-code pools" : "", v == 3 ? " and " : "",
                   v & 2 ? "texture pools (large: flash writes at every area load)" : "", ks, getenv("TMPDIR") ? getenv("TMPDIR") : "(no TMPDIR: off)");
              if (!v && !strstr(ks, "shader") && !strstr(ks, "texture")) VRED("DM_MEM_FILEBACK_KINDS=%s names no kind (shader, texture): file-backed pools stay off", ks); }
    return v;
}
static int64_t proc_write_bytes(void) {   // /proc/self/io write_bytes, -1 unknown
    FILE *f = fopen("/proc/self/io", "re"); if (!f) return -1;
    char ln[128]; long long v = -1; while (fgets(ln, sizeof ln, f)) if (sscanf(ln, "write_bytes: %lld", &v) == 1) break;
    fclose(f); return v;
}
static void fb_line(char *b, size_t n) {   // (caller holds g_fbmu) the state for the log lines
    int64_t d = g_fb_fd >= 0 ? vkfb_disk(g_fb_fd) : -1, wb = proc_write_bytes();
    snprintf(b, n, "%d pieces, %.1f MiB file-backed; moved %.1f MiB in %llu pools, read back %.1f MiB, %.1f MiB cut by placements or releases; file blocks %.1f MiB (reserved at each move, written or not); process write_bytes %.1f MiB since the first; %llu failures",
             g_fb.n, vkfb_tab_bytes(&g_fb) / 1048576.0, g_fbs.moved / 1048576.0, (unsigned long long)g_fbs.pools, g_fbs.back / 1048576.0, g_fbs.cut / 1048576.0, d >= 0 ? d / 1048576.0 : -1.0,
             wb >= 0 && g_fbs.wb0 >= 0 ? (wb - g_fbs.wb0) / 1048576.0 : -1.0, (unsigned long long)(g_fbs.fails + g_fbs.back_fails));
}
int dm_gfx_fileback_line(char *b, size_t n) {   // hle_nvn.c shp_report: the totals line (0: no pool was moved and none failed)
    pthread_mutex_lock(&g_fbmu);
    int any = g_fbs.pools || g_fbs.fails; if (any) fb_line(b, n);
    pthread_mutex_unlock(&g_fbmu);
    return any;
}
// The readable runs of a range (vka_fileback.h's copies): 0 = a run is not mapped or the runs were not read (not moved then)
static int fb_runs(uintptr_t lo, uintptr_t hi, prun *pr, int *npr, vkfb_run *rr, int *nrr) {
    *npr = prot_runs(lo, hi, pr, MAXRUN); *nrr = 0;
    if (!prot_known(pr, npr, lo, hi)) return 0;
    for (int i = 0; i < *npr; i++) if (pr[i].prot & PROT_READ) rr[(*nrr)++] = (vkfb_run){pr[i].lo, pr[i].hi};
    return 1;
}
void dm_gfx_pool_fileback(const void *mem, uint64_t size, int kind) {   // hle_nvn.c nvnMemoryPoolInitialize, after mtl_pool_add; kind 1 shader code, 2 other
    int k = fb_kinds(); if (!(k & kind) || !size) return;
    if (kind == 2 && size < (64ull << 20)) return;
    uintptr_t lo = (uintptr_t)mem, hi = lo + size; const char *what = kind == 1 ? "shader code" : "texture";
    if ((lo | size) & (VKFB_PG - 1)) { static _Atomic int n; if (atomic_fetch_add(&n, 1) < 4) VLOG("file-backed pools: pool %#lx+%#llx is not page aligned: stays anonymous", (unsigned long)lo, (unsigned long long)size); return; }
    uint64_t t0 = mono_ns();
    pthread_mutex_lock(&g_pl);   // no placement over it meanwhile
    int si = sg_find(hi - 1), placed = si >= 0 && g_sg[si].hi > lo;   // (the last segment starting below hi: segments are disjoint and sorted)
    pthread_mutex_lock(&g_fbmu);
    int over = 0; for (int i = 0; i < g_fb.n; i++) over |= g_fb.p[i].lo < hi && lo < g_fb.p[i].hi;
    if (g_fb_fd == -2) {
        const char *dir = getenv("TMPDIR"); g_fb_fd = dir && *dir ? vkfb_open(dir, &g_fb_err) : (g_fb_err = ENOENT, -1);
        g_fb_pm = open("/proc/self/pagemap", O_RDONLY | O_CLOEXEC); g_fbs.wb0 = proc_write_bytes();
        if (g_fb_fd < 0) VRED("file-backed pools: no unlinked file in TMPDIR %s (%s): pools stay anonymous memory", dir ? dir : "(unset)", strerror(g_fb_err));
        else VLOG("file-backed pools: unlinked file in %s (descriptor %d)%s", dir, g_fb_fd, g_fb_pm < 0 ? "; /proc/self/pagemap not readable: every readable page of a pool is looked at (zero pages still skipped)" : "");
    }
    int64_t off = g_fb_fd < 0 || placed || over ? -1 : vkfb_alloc(g_fb_fd, &g_fb_next, size);
    pthread_mutex_unlock(&g_fbmu);
    if (off < 0) {
        pthread_mutex_unlock(&g_pl);
        if (g_fb_fd >= 0 && (placed || over)) { static _Atomic int n; if (atomic_fetch_add(&n, 1) < 8) VLOG("file-backed pools: pool %#lx+%#llx (%s) %s: stays as it is", (unsigned long)lo, (unsigned long long)size, what,
                                                                                     placed ? "is placed memory already" : "overlaps a file-backed piece"); }
        else if (g_fb_fd >= 0) { g_fbs.fails++; static _Atomic int n; if (atomic_fetch_add(&n, 1) < 8) VRED("file-backed pools: pool %#lx+%#llx (%s): the file did not grow (%s): stays anonymous memory", (unsigned long)lo, (unsigned long long)size, what, strerror((int)-off)); }
        return;
    }
    nvn_dirty_hold(mem, size);   // (as place: the tracker's protections must not change under the swap)
    prun pr[MAXRUN]; vkfb_run rr[MAXRUN]; int npr, nrr, r = -EFAULT, lost = 0; uint64_t copied = 0;
    int known = fb_runs(lo, hi, pr, &npr, rr, &nrr), exact = known;
    if (known) {
        swap_begin(lo, hi);
        prot_readonly(pr, npr);   // writers wait in the fault hook from here
        r = vkfb_to_file(g_fb_fd, (uint64_t)off, lo, size, rr, nrr, g_fb_pm, &copied, &lost);
        if (lost) plat_mem_name_guest((void *)lo, size);   // (mapped again as anonymous memory from the copy)
        if (!r || lost) prot_apply(pr, npr);   // the new mapping is read-write: the protections the range had
        else for (int i = 0; i < npr; i++) sw_mprotect(pr[i].lo, pr[i].hi - pr[i].lo, pr[i].prot);   // not moved: the old pages, their protections back
        swap_end_ok(exact && !lost);
        swap_end();
    }
    nvn_dirty_unhold();
    pthread_mutex_unlock(&g_pl);
    char st[400];
    pthread_mutex_lock(&g_fbmu);
    if (!r && !vkfb_tab_add(&g_fb, lo, hi, (uint64_t)off)) r = -ENOMEM;   // (not in the table: it would never go back; a table that cannot grow is a failure, the pool is moved back below)
    int nlog = 0; if (!r) { g_fbs.pools++; g_fbs.moved += copied; atomic_store(&g_fb_n, g_fb.n); nlog = g_fbs.pools <= 8 || !(g_fbs.pools & 63); } else g_fbs.fails++;
    if (r && r != -ENOMEM) vkfb_punch(g_fb_fd, (uint64_t)off, size);
    fb_line(st, sizeof st);
    pthread_mutex_unlock(&g_fbmu);
    if (r == -ENOMEM && known) {   // moved, but not recorded: back to anonymous memory now
        pthread_mutex_lock(&g_pl); swap_begin(lo, hi); prot_readonly(pr, npr); uint64_t c2; int l2;
        int r2 = vkfb_to_anon(g_fb_fd, (uint64_t)off, lo, size, rr, nrr, &c2, &l2); if (!r2 || l2) plat_mem_name_guest((void *)lo, size); prot_apply(pr, npr); swap_end_ok(0); swap_end(); pthread_mutex_unlock(&g_pl);
        if (!r2 || l2) { pthread_mutex_lock(&g_fbmu); vkfb_punch(g_fb_fd, (uint64_t)off, size); pthread_mutex_unlock(&g_fbmu); }
        VRED("file-backed pools: pool %#lx+%#llx (%s): no room in the table: %s", (unsigned long)lo, (unsigned long long)size, what, !r2 || l2 ? "moved back to anonymous memory" : "STAYS FILE-BACKED, not in the table");
    } else if (r) { static _Atomic int n; if (atomic_fetch_add(&n, 1) < 8)
        VRED("file-backed pools: pool %#lx+%#llx (%s) not moved: %s%s; it stays anonymous memory with its bytes. %s", (unsigned long)lo, (unsigned long long)size, what,
             known ? strerror(-r) : "its protections were not read or a page of it is not mapped", lost ? " (the range was taken down by the failed mremap and mapped again from the copy)" : "", st); }
    else if (nlog) VLOG("file-backed pools: pool %#lx+%.1f MiB (%s): %.1f MiB of data moved to the file (%.1f ms); %s", (unsigned long)lo, size / 1048576.0, what, copied / 1048576.0, (mono_ns() - t0) / 1e6, st);
    if (!r) sync_file_range(g_fb_fd, off, (off64_t)size, SYNC_FILE_RANGE_WRITE);   // its dirty pages start to go to flash now (no wait), so they are clean, and droppable, sooner
}
// A placement replaced [lo, hi) (caller holds g_pl): file-backed pieces there are no longer mapped; their file ranges are punched (the bytes went into the placed memory)
static void fb_placed(uintptr_t lo, uintptr_t hi) {
    if (!atomic_load_explicit(&g_fb_n, memory_order_relaxed)) return;
    pthread_mutex_lock(&g_fbmu);
    vkfb_piece cut[16]; int k = vkfb_cut(&g_fb, lo, hi, cut, 16);
    for (int i = 0; i < k && i < 16; i++) { vkfb_punch(g_fb_fd, cut[i].off, cut[i].hi - cut[i].lo); g_fbs.cut += cut[i].hi - cut[i].lo; }
    int bad = k < 0 || k > 16; atomic_store(&g_fb_n, g_fb.n);
    pthread_mutex_unlock(&g_fbmu);
    if (bad) { static _Atomic int n; if (atomic_fetch_add(&n, 1) < 4) VRED("file-backed pools: placement %#lx-%#lx over %d pieces (or the table could not grow): some file ranges are not punched (disk space only)", (unsigned long)lo, (unsigned long)hi, k); }
    else if (k) { static _Atomic int n; if (atomic_fetch_add(&n, 1) < 8) VLOG("file-backed pools: placement %#lx-%#lx took %d file-backed piece%s (punched out of the file)", (unsigned long)lo, (unsigned long)hi, k, k == 1 ? "" : "s"); }
}
// [lo, hi) finalized (back: its pieces go back to anonymous memory, with their bytes) or released by the host (back 0: dropped, the host maps fresh pages there)
static void fb_gone(uintptr_t lo, uintptr_t hi, int back) {
    if (!atomic_load_explicit(&g_fb_n, memory_order_relaxed) || hi <= lo) return;
    uint64_t t0 = mono_ns();
    if (back) pthread_mutex_lock(&g_pl);   // (no placement over it meanwhile; a release runs with the range going away)
    pthread_mutex_lock(&g_fbmu);
    int cap = g_fb.n + 1; vkfb_piece *cut = malloc((size_t)cap * sizeof *cut);
    int k = cut ? vkfb_cut(&g_fb, lo, hi, cut, cap) : 0;
    if (k > cap) k = cap;
    if (!back) for (int i = 0; i < k; i++) { vkfb_punch(g_fb_fd, cut[i].off, cut[i].hi - cut[i].lo); g_fbs.cut += cut[i].hi - cut[i].lo; }
    atomic_store(&g_fb_n, g_fb.n);
    pthread_mutex_unlock(&g_fbmu);
    uint64_t rb = 0; int failed = 0, lostn = 0;
    for (int i = 0; back && i < k; i++) {
        uintptr_t a = cut[i].lo, e = cut[i].hi; prun pr[MAXRUN]; vkfb_run rr[MAXRUN]; int npr, nrr, l = 0, r = -EFAULT; uint64_t c = 0;
        int known = fb_runs(a, e, pr, &npr, rr, &nrr);
        if (known) {
            swap_begin(a, e); prot_readonly(pr, npr);
            r = vkfb_to_anon(g_fb_fd, cut[i].off, a, e - a, rr, nrr, &c, &l);
            if (!r || l) plat_mem_name_guest((void *)a, e - a);   // (named as the guest block again, as sw_mmap_fixed does: it merges with its neighbours)
            if (!r || l) prot_apply(pr, npr); else for (int j = 0; j < npr; j++) sw_mprotect(pr[j].lo, pr[j].hi - pr[j].lo, pr[j].prot);
            swap_end_ok(!r && !l); swap_end();
        }
        pthread_mutex_lock(&g_fbmu);
        if (!r || l) { vkfb_punch(g_fb_fd, cut[i].off, e - a); rb += c; lostn += l; }
        else { failed++; vkfb_tab_add(&g_fb, a, e, cut[i].off); atomic_store(&g_fb_n, g_fb.n); }   // still the file's: kept in the table (a later release or this range's next pool finds it)
        pthread_mutex_unlock(&g_fbmu);
    }
    if (back) pthread_mutex_unlock(&g_pl);
    free(cut);
    if (!k) return;
    char st[400]; pthread_mutex_lock(&g_fbmu); g_fbs.back += rb; g_fbs.back_fails += (uint64_t)failed; g_fbs.gone++; uint64_t ng = g_fbs.gone; fb_line(st, sizeof st); pthread_mutex_unlock(&g_fbmu);
    if (failed) VRED("file-backed pools: %#lx-%#lx: %d of %d pieces did not go back to anonymous memory (a mapping or the protections failed): they stay file-backed with their bytes. %s", (unsigned long)lo, (unsigned long)hi, failed, k, st);
    else if (ng <= 8 || !(ng & 63) || lostn) VLOG("file-backed pools: %#lx-%#lx %s: %d piece%s, %.1f MiB read back (%.1f ms)%s; %s", (unsigned long)lo, (unsigned long)hi, back ? "finalized, back to anonymous memory" : "released (dropped)",
                                                  k, k == 1 ? "" : "s", rb / 1048576.0, (mono_ns() - t0) / 1e6, lostn ? " (a failed mremap took a range down: mapped again from the copy)" : "", st);
}
#endif
