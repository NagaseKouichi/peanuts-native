// Platform layer, Android side (Bionic, arm64, API 33+): the services plat.h names, on Linux system calls. peanuts-docs/development/android/PORTING.md maps each Apple call to what replaces it here.
// What Android cannot do yet logs a [RED] line once and fails as the Apple call fails, so the caller's fallback runs.
#ifndef _GNU_SOURCE
#define _GNU_SOURCE   // process_vm_readv, pipe2 (the Android build defines it for every file)
#endif
#include "../dm.h"
#include <dirent.h>
#include <ftw.h>
#include <fcntl.h>
#include <linux/futex.h>
#include <malloc.h>
#include <semaphore.h>
#include <stdatomic.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include "plat_guestmap.h"
#include "plat_thread_name.h"
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/system_properties.h>
#include <sys/uio.h>
#include <sys/xattr.h>
#include <unistd.h>

#define RED_ONCE(...) do { static _Atomic int once_; if (!atomic_exchange(&once_, 1)) LOG("[RED] " __VA_ARGS__); } while (0)

// ---- Object file conventions ----
// The tables are ELF sections; the linker bounds each by __start_<name> / __stop_<name>. Weak: an image without the section has none
#define TABLE(n) extern const char __start_##n[] __attribute__((weak, visibility("hidden"))), __stop_##n[] __attribute__((weak, visibility("hidden")));
TABLE(swhle) TABLE(swforce) TABLE(swnvn)
const void *plat_table(const char *name, unsigned long *size) {
    const char *b = NULL, *e = NULL;
    if (!strcmp(name, "swhle")) { b = __start_swhle; e = __stop_swhle; }
    else if (!strcmp(name, "swforce")) { b = __start_swforce; e = __stop_swforce; }
    else if (!strcmp(name, "swnvn")) { b = __start_swnvn; e = __stop_swnvn; }
    *size = b && e > b ? (unsigned long)(e - b) : 0;
    return *size ? b : NULL;
}

// ---- Time ----
uint64_t plat_clock_ns(clockid_t c) { struct timespec ts; clock_gettime(c, &ts); return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec; }
uint64_t plat_abs_time(void) { return plat_clock_ns(CLOCK_MONOTONIC); }
void plat_timebase(plat_timebase_t *tb) { tb->numer = tb->denom = 1; }
void plat_wait_until(uint64_t abs) {
    struct timespec ts = {(time_t)(abs / 1000000000ull), (long)(abs % 1000000000ull)};
    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL) == EINTR) {}
}
int64_t plat_process_age_ns(void) {   // starttime (field 22 of /proc/self/stat, clock ticks after boot) against CLOCK_BOOTTIME
    char b[1024]; int fd = open("/proc/self/stat", O_RDONLY | O_CLOEXEC); if (fd < 0) return -1;
    ssize_t n = read(fd, b, sizeof b - 1); close(fd); if (n <= 0) return -1; b[n] = 0;
    char *p = strrchr(b, ')'); if (!p) return -1;   // the command name may hold spaces: fields count from after it (field 3 first)
    unsigned long long start = 0; int f = 2;
    for (char *t = strtok(p + 1, " "); t; t = strtok(NULL, " ")) if (++f == 22) { start = strtoull(t, NULL, 10); break; }
    long hz = sysconf(_SC_CLK_TCK); if (f != 22 || hz <= 0) return -1;
    return (int64_t)plat_clock_ns(CLOCK_BOOTTIME) - (int64_t)(start * (1000000000ull / (unsigned long long)hz));
}

// ---- Memory ----
// process_vm_readv / writev on this process: the kernel copies and fails with EFAULT on a page that is not mapped (readable / writable), as vm_read_overwrite / vm_write do
static int vm_copy(uint64_t addr, void *local, size_t len, int wr) {
    if (!len) return 0;
    struct iovec l = {local, len}, r = {(void *)(uintptr_t)addr, len};
    ssize_t n = wr ? process_vm_writev(getpid(), &l, 1, &r, 1, 0) : process_vm_readv(getpid(), &l, 1, &r, 1, 0);
    if (n == (ssize_t)len) return 0;
    if (n < 0 && (errno == ENOSYS || errno == EPERM)) {   // seccomp or an old kernel: a pipe copies through the kernel too (reads only; a write has no such path)
        if (wr) return -1;
        int p[2]; if (pipe2(p, O_CLOEXEC)) return -1;
        size_t done = 0;
        while (done < len) { size_t k = len - done > 4096 ? 4096 : len - done;
            if (write(p[1], (const uint8_t *)(uintptr_t)addr + done, k) != (ssize_t)k || read(p[0], (uint8_t *)local + done, k) != (ssize_t)k) break;
            done += k; }
        close(p[0]); close(p[1]); return done == len ? 0 : -1;
    }
    return -1;
}
int plat_mem_read(uint64_t addr, void *out, size_t len) { return vm_copy(addr, out, len, 0); }
int plat_mem_write(uint64_t addr, const void *src, size_t len) { return vm_copy(addr, (void *)src, len, 1); }
// /proc/self/maps: the first mapping that ends above addr (as vm_region: the one holding addr, or the next one)
int plat_mem_region(uint64_t addr, uint64_t *start, uint64_t *size, int *prot) {
    FILE *f = fopen("/proc/self/maps", "re"); if (!f) return -1;
    char line[512]; int r = -1;
    while (fgets(line, sizeof line, f)) {
        unsigned long long a, b; char perm[5] = "";
        if (sscanf(line, "%llx-%llx %4s", &a, &b, perm) != 3 || b <= addr) continue;
        *start = a; *size = b - a; *prot = (perm[0] == 'r' ? PROT_READ : 0) | (perm[1] == 'w' ? PROT_WRITE : 0) | (perm[2] == 'x' ? PROT_EXEC : 0);
        r = 0; break;
    }
    fclose(f); return r;
}
// PEANUTS: a second view of the same pages needs them to be shared memory. The loader maps modules as private anonymous memory, except in a run with a hook module: there the module
// arena is a memfd (plat_mem_reserve_shared), and a view is a second mmap of it. Page-aligned ranges inside the memfd only; anything else has no view
static int g_shared_fd = -1; static uint8_t *g_shared; static size_t g_shared_len;
void *plat_mem_reserve_shared(size_t size) {
    int fd = memfd_create("nxnative modules", MFD_CLOEXEC);
    if (fd < 0) { LOG("[RED] memfd_create errno %d: the modules have no writable view", errno); return NULL; }
    void *p = ftruncate(fd, (off_t)size) ? MAP_FAILED : mmap(NULL, size, PROT_NONE, MAP_SHARED, fd, 0);
    if (p == MAP_FAILED) { LOG("[RED] memfd of %#zx bytes not mapped (errno %d): the modules have no writable view", size, errno); close(fd); return NULL; }
    // the modules run from this memory: an executable mapping of a memfd that the device's policy refuses is found here, before any module is placed, and the run falls back to private memory
    if (mprotect(p, getpagesize(), PROT_READ | PROT_EXEC) || mprotect(p, getpagesize(), PROT_NONE)) { LOG("[RED] an executable mapping of a memfd is refused (errno %d): the modules have no writable view", errno); munmap(p, size); close(fd); return NULL; }
    g_shared_fd = fd; g_shared = p; g_shared_len = size;
    return p;
}
static void *shared_view(void *at, void *addr, size_t len) {
    uint64_t a = (uintptr_t)addr, b = (uintptr_t)g_shared, pg = plat_page_size();
    if (g_shared_fd < 0 || !len || a < b || len > g_shared_len || a - b > g_shared_len - len || ((a | len | (uintptr_t)at) & (pg - 1))) return MAP_FAILED;
    return mmap(at, len, PROT_READ | PROT_WRITE, MAP_SHARED | (at ? MAP_FIXED : 0), g_shared_fd, (off_t)(a - b));
}
void *plat_mem_alias(void *addr, size_t len) {
    void *p = shared_view(NULL, addr, len);
    if (p != MAP_FAILED) return p;
    RED_ONCE("no writable alias of %p+%#zx: only a run with a hook module has memfd-backed modules (peanuts-docs/development/android/PORTING.md)", addr, len);
    return NULL;
}
int plat_mem_alias_at(void *at, void *addr, size_t len) { return at && shared_view(at, addr, len) == at ? 0 : -1; }
void plat_icache_invalidate(void *p, size_t len) { __builtin___clear_cache((char *)p, (char *)p + len); }
size_t plat_page_size(void) { return (size_t)getpagesize(); }
// The guest block goes where the Vulkan probe found free space and placed its maps (0x4000000000, 256 GiB into the 39-bit user space), so later placed Vulkan memory
// (peanuts-docs/development/android/PORTING.md, next steps) lands at known addresses, and never above 1 << 39: a kernel with 48-bit user addresses would otherwise hand out 0x7f.. addresses the
// probed phone cannot have. DM_GUEST_BASE=<hex> picks another start. MAP_NORESERVE: the block is address space only, nothing is charged until it is mapped.
// Every start is a multiple of GUEST_ALIGN, so the heap and alias regions begin where placed Vulkan memory can be mapped (dm/gfx/vk_android: minPlacedMemoryMapAlignment)
#define GUEST_VA_END (1ull << 39)
#define GUEST_ALIGN 0x200000ull
static void *reserve_at(uint64_t at, size_t size) {
    void *p = mmap((void *)(uintptr_t)at, size, PROT_NONE, PLAT_GUEST_MAP | MAP_FIXED_NOREPLACE, -1, 0);
    if (p == MAP_FAILED) return NULL;
    if ((uint64_t)(uintptr_t)p != at) { munmap(p, size); return NULL; }   // a kernel without MAP_FIXED_NOREPLACE takes the address as a hint only
    return p;
}
void *plat_mem_reserve(size_t size) {
    const char *e = getenv("DM_GUEST_BASE");
    uint64_t want = e && *e ? strtoull(e, NULL, 16) : 0x4000000000ull, step = 0x1000000000ull;   // then the next 64 GiB boundaries up, then the ones below
    void *p = NULL; uint64_t at = 0;
    if (want & (GUEST_ALIGN - 1)) die("DM_GUEST_BASE %s is not 2 MiB-aligned", e);
    for (uint64_t a = want; !p && a + size <= GUEST_VA_END; a += step) if ((p = reserve_at(a, size))) at = a;
    for (uint64_t a = want & ~(step - 1); !p && a >= 2 * step; a -= step) if ((p = reserve_at(a - step, size))) at = a - step;
    if (!p) {
        uint8_t *raw = mmap(NULL, size + GUEST_ALIGN, PROT_NONE, PLAT_GUEST_MAP, -1, 0);
        if (raw == MAP_FAILED) return NULL;
        p = (void *)(((uintptr_t)raw + GUEST_ALIGN - 1) & ~(uintptr_t)(GUEST_ALIGN - 1));
        if ((uint8_t *)p > raw) munmap(raw, (size_t)((uint8_t *)p - raw));
        munmap((uint8_t *)p + size, (size_t)(raw + GUEST_ALIGN - (uint8_t *)p));
        LOG("[RED] guest block: no room at a fixed address below %#llx; the kernel gave %p", GUEST_VA_END, p);
    } else if (at != want) LOG("guest block: %#llx was taken, reserved at %#llx", (unsigned long long)want, (unsigned long long)at);
    if ((uint64_t)(uintptr_t)p + size > GUEST_VA_END) LOG("[RED] guest block %p+%#zx ends above %#llx (the 39-bit user space)", p, size, GUEST_VA_END);
    plat_mem_name_guest(p, size);
    return p;
}
// Its name in /proc/self/maps (fails quietly where the kernel has no anonymous VMA names). The kernel merges two neighbouring anonymous mappings only when their names are
// the same, so a fixed map inside the block (guest_release, the Vulkan replay's give-back) is named again: unnamed, every such map stayed a mapping of its own beside the
// named rest, and the alias region's map and unmap churn left thousands of them (vm.max_map_count, peanuts-docs/reference/memory.md). The flags must match as well (plat_guestmap.h)
void plat_mem_name_guest(void *p, size_t n) { prctl(PR_SET_VMA, PR_SET_VMA_ANON_NAME, p, n, "nxnative guest"); }
// Lines of /proc/self/maps, counted in a stack buffer (no allocation: at the limit malloc may need a new mapping itself); vm.max_map_count read once
int plat_maps_count(int *max) {
    static _Atomic int mx;
    if (max) {
        int m = atomic_load(&mx);
        if (!m) { char b[32]; int fd = open("/proc/sys/vm/max_map_count", O_RDONLY | O_CLOEXEC); ssize_t k = fd >= 0 ? read(fd, b, sizeof b - 1) : -1; if (fd >= 0) close(fd);
                  m = k > 0 ? (b[k] = 0, atoi(b)) : 0; if (m <= 0) m = 65530; atomic_store(&mx, m); }   // (the kernel's default when it cannot be read)
        *max = m;
    }
    int fd = open("/proc/self/maps", O_RDONLY | O_CLOEXEC); if (fd < 0) return -1;
    char b[16384]; ssize_t k; int n = 0;
    while ((k = read(fd, b, sizeof b)) > 0) for (ssize_t i = 0; i < k; i++) n += b[i] == '\n';
    close(fd);
    return k < 0 ? -1 : n;
}
int64_t plat_footprint_bytes(void) {
    char b[128]; int fd = open("/proc/self/statm", O_RDONLY | O_CLOEXEC); if (fd < 0) return -1;
    ssize_t n = read(fd, b, sizeof b - 1); close(fd); if (n <= 0) return -1; b[n] = 0;
    unsigned long long total, rss; if (sscanf(b, "%llu %llu", &total, &rss) != 2) return -1;
    return (int64_t)(rss * (unsigned long long)getpagesize());
}

struct plat_zone { char unused; };
static struct plat_zone g_zone;
plat_zone_t *plat_zone_create(const char *name) { (void)name; return &g_zone; }   // Scudo's heap: the accounting goes by malloc_usable_size
void *plat_zone_malloc(plat_zone_t *z, size_t n) { (void)z; return malloc(n); }
void *plat_zone_memalign(plat_zone_t *z, size_t align, size_t n) { (void)z; void *p = NULL; return posix_memalign(&p, align < sizeof(void *) ? sizeof(void *) : align, n) ? NULL : p; }
void *plat_zone_realloc(plat_zone_t *z, void *p, size_t n) { (void)z; return realloc(p, n); }
void plat_zone_free(plat_zone_t *z, void *p) { (void)z; free(p); }
size_t plat_malloc_size(const void *p) { return malloc_usable_size(p); }
size_t plat_malloc_good_size(size_t n) { return n; }   // Scudo has no such query; asking for exactly n is always right

// Open addressing, keys never NULL; the callers hold their own lock (as with CFDictionary)
struct plat_ptrmap { const void **k; void **v; size_t cap, used; };
#define TOMB ((const void *)1)
static size_t ph(const void *k, size_t cap) { uint64_t x = (uint64_t)(uintptr_t)k; x ^= x >> 33; x *= 0xff51afd7ed558ccdull; x ^= x >> 33; return (size_t)x & (cap - 1); }
plat_ptrmap_t *plat_ptrmap_create(void) {
    plat_ptrmap_t *m = calloc(1, sizeof *m); if (!m) return NULL;
    m->cap = 64; m->k = calloc(m->cap, sizeof *m->k); m->v = calloc(m->cap, sizeof *m->v);
    if (!m->k || !m->v) die("pointer map allocation failed");
    return m;
}
void *plat_ptrmap_get(plat_ptrmap_t *m, const void *k) {
    for (size_t i = ph(k, m->cap), n = 0; n < m->cap && m->k[i]; i = (i + 1) & (m->cap - 1), n++) if (m->k[i] == k) return m->v[i];
    return NULL;
}
static void pm_grow(plat_ptrmap_t *m) {
    plat_ptrmap_t o = *m; m->cap *= 2; m->used = 0;
    m->k = calloc(m->cap, sizeof *m->k); m->v = calloc(m->cap, sizeof *m->v);
    if (!m->k || !m->v) die("pointer map allocation failed");
    for (size_t i = 0; i < o.cap; i++) if (o.k[i] && o.k[i] != TOMB) plat_ptrmap_set(m, o.k[i], o.v[i]);
    free(o.k); free(o.v);
}
void plat_ptrmap_set(plat_ptrmap_t *m, const void *k, void *v) {
    if ((m->used + 1) * 4 > m->cap * 3) pm_grow(m);
    size_t i = ph(k, m->cap), tomb = SIZE_MAX;
    for (; m->k[i]; i = (i + 1) & (m->cap - 1)) {
        if (m->k[i] == k) { m->v[i] = v; return; }
        if (m->k[i] == TOMB && tomb == SIZE_MAX) tomb = i;
    }
    if (tomb != SIZE_MAX) i = tomb; else m->used++;
    m->k[i] = k; m->v[i] = v;
}
void plat_ptrmap_remove(plat_ptrmap_t *m, const void *k) {
    for (size_t i = ph(k, m->cap), n = 0; n < m->cap && m->k[i]; i = (i + 1) & (m->cap - 1), n++) if (m->k[i] == k) { m->k[i] = TOMB; m->v[i] = NULL; return; }
}

// ---- Guest thread slots ----
// Bionic's thread pointer (tpidr_el0) points at its TCB; slot 2 (TLS_SLOT_APP, tpidr_el0 + 0x10) is the one Bionic leaves to applications since Android 10. It holds this
// thread's plat_slots_t; the rewritten code loads it and adds the key page entry (the slot's offset). Every thread that runs guest code gets one before it does (guest_thread_init)
#define TLS_SLOT_APP 2
#define SLOTS_MAGIC 0x4e58534c4f545321ull   // "NXSLOTS!"
typedef struct { plat_slots_t s; uint64_t magic; } slots_block;
static pthread_key_t g_slots_key; static pthread_once_t g_slots_once = PTHREAD_ONCE_INIT;
static void **tcb(void) { void **tp; __asm__ volatile("mrs %0, tpidr_el0" : "=r"(tp)); return tp; }
static void slots_free(void *p) { void **tp = tcb(); if (tp[TLS_SLOT_APP] == p) tp[TLS_SLOT_APP] = NULL; free(p); }
static void slots_key_init(void) { if (pthread_key_create(&g_slots_key, slots_free)) die("cannot create the thread slot key"); }
plat_slots_t *plat_slots_own(void) {
    void **tp = tcb();
    slots_block *b = tp[TLS_SLOT_APP];
    if (b) { if (b->magic != SLOTS_MAGIC) die("[RED] TLS_SLOT_APP (tpidr_el0 + 0x10) holds %p, not this host's thread slots: another library uses the slot", (void *)b); return &b->s; }
    pthread_once(&g_slots_once, slots_key_init);
    if (!(b = calloc(1, sizeof *b))) die("thread slot allocation failed");
    b->magic = SLOTS_MAGIC; tp[TLS_SLOT_APP] = b; pthread_setspecific(g_slots_key, b);
    return &b->s;
}
void plat_slots_init(void) {
    plat_slots_own();
    LOG("thread slots: tpidr_el0 + %#x → K18 +0 KTLS +8 KTLR +0x10 KGATE +0x18", TLS_SLOT_APP * 8);
}
uint64_t plat_slot_key_entry(unsigned slot) { return (uint64_t)slot * 8; }
void plat_slot_check(uint64_t off) {   // the load the rewritten code makes: [[tpidr_el0 + 0x10] + entry]
    dm_slot_set(18, (void *)0x1234);
    uint8_t *base = tcb()[TLS_SLOT_APP];
    if (!base || *(uint64_t *)(base + off) != 0x1234) die("thread slot layout mismatch (key page entry %#llx)", (unsigned long long)off);
    dm_slot_set(18, 0);
}

// ---- Threads ----
plat_thread_t plat_thread_of(pthread_t t) { return (plat_thread_t)pthread_gettid_np(t); }
plat_thread_t plat_thread_self(void) { return (plat_thread_t)gettid(); }
void plat_thread_self_release(plat_thread_t t) { (void)t; }
void plat_thread_set_name(const char *name) { char b[16]; plat_thread_name_ascii(b, name); pthread_setname_np(pthread_self(), b); }   // ASCII only (plat_thread_name.h)
// PEANUTS(upstream-candidate): general host fix, not Peanuts-specific — excludes the guard page from the reported stack range.
// Bionic's pthread_getattr_np range starts at the mapping base, so it includes the PROT_NONE guard below the stack (glibc and Darwin leave it out). svcQueryMemory reports this range
// as the main thread stack and IL2CPP's GC scans all of it: Fire Emblem Engage faulted in the guard page (main+0x4731f4, GC_mark_from) ~1 s after nnMain. The guard is left out here
void plat_thread_stack(uint64_t *top, uint64_t *size) {
    pthread_attr_t a; void *lo = NULL; size_t n = 0, g = 0;
    if (!pthread_getattr_np(pthread_self(), &a)) { pthread_attr_getstack(&a, &lo, &n); pthread_attr_getguardsize(&a, &g); pthread_attr_destroy(&a); }
    if (g < n) { lo = (char *)lo + g; n -= g; }
    *top = (uint64_t)(uintptr_t)lo + n; *size = n;
}

// Suspension without ptrace: a real-time signal stops the thread in its handler, which saves the registers from its ucontext and waits on a futex until the resume. One thread at a time
// (the dumps stop threads one by one). The handler runs on the thread's signal stack (SA_ONSTACK): Linux has no red zone, and the rewritten guest code parks registers below sp
static struct { pthread_mutex_t mu; _Atomic int state; _Atomic pid_t tid; plat_regs_t regs; } g_susp = {PTHREAD_MUTEX_INITIALIZER, 0, 0, {{0}}};
enum { SU_IDLE, SU_ASKED, SU_STOPPED, SU_RESUME, SU_LEFT };
static int susp_sig(void) { return SIGRTMIN + 2; }   // SIGRTMIN is past Bionic's reserved signals already
static void futex_wait(_Atomic int *a, int v, const struct timespec *rel) { syscall(SYS_futex, a, FUTEX_WAIT_PRIVATE, v, rel, NULL, 0); }
static void futex_wake(_Atomic int *a) { syscall(SYS_futex, a, FUTEX_WAKE_PRIVATE, INT32_MAX, NULL, NULL, 0); }
static void on_susp(int sig, siginfo_t *si, void *uc_) {
    (void)sig; (void)si; int e = errno; ucontext_t *uc = uc_;
    if (atomic_load(&g_susp.tid) != gettid()) { errno = e; return; }
    for (int i = 0; i < 29; i++) g_susp.regs.x[i] = PLAT_UC_X(uc, i);
    g_susp.regs.fp = PLAT_UC_FP(uc); g_susp.regs.lr = PLAT_UC_LR(uc); g_susp.regs.sp = PLAT_UC_SP(uc); g_susp.regs.pc = PLAT_UC_PC(uc); g_susp.regs.cpsr = PLAT_UC_CPSR(uc);
    int want = SU_ASKED;
    if (atomic_compare_exchange_strong(&g_susp.state, &want, SU_STOPPED)) {   // lost to the requester's timeout: nothing waits for this thread
        futex_wake(&g_susp.state);
        int s; while ((s = atomic_load(&g_susp.state)) != SU_RESUME) futex_wait(&g_susp.state, s, NULL);
        atomic_store(&g_susp.state, SU_LEFT); futex_wake(&g_susp.state);
    }
    errno = e;
}
static void susp_install(void) {
    struct sigaction sa = {.sa_sigaction = on_susp, .sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESTART};
    sigemptyset(&sa.sa_mask); sigaction(susp_sig(), &sa, NULL);
}
static pthread_once_t g_susp_once = PTHREAD_ONCE_INIT;
int plat_thread_suspend(plat_thread_t t) {
    if (!t || (pid_t)t == gettid()) return -1;
    pthread_once(&g_susp_once, susp_install);
    pthread_mutex_lock(&g_susp.mu);
    atomic_store(&g_susp.state, SU_ASKED); atomic_store(&g_susp.tid, (pid_t)t);
    if (syscall(SYS_tgkill, getpid(), (pid_t)t, susp_sig())) { atomic_store(&g_susp.tid, 0); atomic_store(&g_susp.state, SU_IDLE); pthread_mutex_unlock(&g_susp.mu); return -1; }
    uint64_t dl = plat_abs_time() + 500000000ull;   // a thread blocked with the signal masked never answers
    while (atomic_load(&g_susp.state) == SU_ASKED) {
        uint64_t now = plat_abs_time(); if (now >= dl) break;
        struct timespec rel = {0, (long)((dl - now) < 10000000ull ? dl - now : 10000000ull)}; futex_wait(&g_susp.state, SU_ASKED, &rel);
    }
    int want = SU_ASKED;
    if (atomic_compare_exchange_strong(&g_susp.state, &want, SU_IDLE)) { atomic_store(&g_susp.tid, 0); pthread_mutex_unlock(&g_susp.mu); return -1; }
    return 0;   // stopped; the lock stays held until plat_thread_resume
}
int plat_thread_get_regs(plat_thread_t t, plat_regs_t *r) {
    if (atomic_load(&g_susp.tid) != (pid_t)t || atomic_load(&g_susp.state) != SU_STOPPED) return -1;
    *r = g_susp.regs; return 0;
}
void plat_thread_resume(plat_thread_t t) {
    if (atomic_load(&g_susp.tid) != (pid_t)t || atomic_load(&g_susp.state) != SU_STOPPED) return;
    atomic_store(&g_susp.state, SU_RESUME); futex_wake(&g_susp.state);
    int s; while ((s = atomic_load(&g_susp.state)) != SU_LEFT) futex_wait(&g_susp.state, s, NULL);
    atomic_store(&g_susp.tid, 0); atomic_store(&g_susp.state, SU_IDLE);
    pthread_mutex_unlock(&g_susp.mu);
}
static int task_stat(pid_t tid, char *b, size_t n) {
    char p[64]; snprintf(p, sizeof p, "/proc/self/task/%d/stat", (int)tid);
    int fd = open(p, O_RDONLY | O_CLOEXEC); if (fd < 0) return -1;
    ssize_t k = read(fd, b, n - 1); close(fd); if (k <= 0) return -1; b[k] = 0; return 0;
}
int plat_thread_run_state(plat_thread_t t) {   // the state letter after the command name, in Mach's TH_STATE_* numbers
    char b[512]; if (task_stat((pid_t)t, b, sizeof b)) return -1;
    const char *p = strrchr(b, ')'); if (!p || !p[1] || !p[2]) return -1;
    switch (p[2]) { case 'R': return 1; case 'T': case 't': return 2; case 'S': return 3; case 'D': return 4; case 'Z': case 'X': return 5; default: return -1; }
}
int64_t plat_thread_cpu_us(plat_thread_t t) {   // the thread's CPU-time clock: (~tid << 3) | CPUCLOCK_PERTHREAD | CPUCLOCK_SCHED
    struct timespec ts; clockid_t c = (clockid_t)((~(unsigned)t << 3) | 4 | 2);
    if (clock_gettime(c, &ts)) return -1;
    return (int64_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}
int64_t plat_thread_self_system_ns(void) {
    struct rusage ru; if (getrusage(RUSAGE_THREAD, &ru)) return 0;
    return (int64_t)ru.ru_stime.tv_sec * 1000000000ll + (int64_t)ru.ru_stime.tv_usec * 1000ll;
}
int plat_threads(plat_thread_t **list, unsigned *n) {
    DIR *d = opendir("/proc/self/task"); if (!d) return -1;
    unsigned cap = 64, k = 0; plat_thread_t *l = malloc(cap * sizeof *l);
    for (struct dirent *e; l && (e = readdir(d));) {
        if (e->d_name[0] < '0' || e->d_name[0] > '9') continue;
        if (k == cap) { plat_thread_t *m = realloc(l, (cap *= 2) * sizeof *l); if (!m) { free(l); l = NULL; break; } l = m; }
        l[k++] = (plat_thread_t)strtoul(e->d_name, NULL, 10);
    }
    closedir(d); if (!l) return -1;
    *list = l; *n = k; return 0;
}
void plat_threads_release(plat_thread_t *list, unsigned n) { (void)n; free(list); }
// Classes as nice values (Android's THREAD_PRIORITY_DISPLAY -4, default 0, BACKGROUND 10); setpriority with a thread ID sets that thread only
static int qos_nice(plat_qos_t q) { return q == PLAT_QOS_USER_INTERACTIVE ? -4 : q == PLAT_QOS_UTILITY ? 10 : 0; }
int plat_qos_set_self(plat_qos_t q) { return setpriority(PRIO_PROCESS, (id_t)gettid(), qos_nice(q)) ? -1 : 0; }
plat_qos_t plat_qos_of(pthread_t t) {
    errno = 0; int n = getpriority(PRIO_PROCESS, (id_t)pthread_gettid_np(t));
    if (errno) return PLAT_QOS_UNSPECIFIED;
    return n < 0 ? PLAT_QOS_USER_INTERACTIVE : n > 0 ? PLAT_QOS_UTILITY : PLAT_QOS_USER_INITIATED;
}
void *plat_qos_override_start(pthread_t t, plat_qos_t q) { (void)t; (void)q; return NULL; }   // no priority lending between threads of an app
void plat_qos_override_end(void *ov) { (void)ov; }

struct plat_sem { sem_t s; };
plat_sem_t *plat_sem_create(long value) { plat_sem_t *s = malloc(sizeof *s); if (s && sem_init(&s->s, 0, (unsigned)value)) { free(s); s = NULL; } return s; }
void plat_sem_signal(plat_sem_t *s) { sem_post(&s->s); }
int plat_sem_wait_ns(plat_sem_t *s, int64_t ns) {
    if (ns < 0) { while (sem_wait(&s->s)) if (errno != EINTR) return -1; return 0; }
    uint64_t dl = plat_clock_ns(CLOCK_MONOTONIC) + (uint64_t)ns; struct timespec ts = {(time_t)(dl / 1000000000ull), (long)(dl % 1000000000ull)};
    while (sem_clockwait(&s->s, CLOCK_MONOTONIC, &ts)) if (errno != EINTR) return -1;
    return 0;
}
void plat_sem_destroy(plat_sem_t *s) { if (s) { sem_destroy(&s->s); free(s); } }
int plat_cond_timedwait_rel(pthread_cond_t *cv, pthread_mutex_t *mu, const struct timespec *rel) {
    uint64_t dl = plat_clock_ns(CLOCK_MONOTONIC) + (uint64_t)rel->tv_sec * 1000000000ull + (uint64_t)rel->tv_nsec;
    struct timespec ts = {(time_t)(dl / 1000000000ull), (long)(dl % 1000000000ull)};
    return pthread_cond_clockwait(cv, mu, CLOCK_MONOTONIC, &ts);
}

typedef struct qjob { void (*fn)(void *); void *ctx; struct qjob *next; } qjob;
struct plat_queue { pthread_mutex_t mu; pthread_cond_t cv; qjob *head, *tail; char name[16]; };
static void *queue_run(void *p) {
    plat_queue_t *q = p; plat_thread_set_name(q->name);
    for (;;) {
        pthread_mutex_lock(&q->mu);
        while (!q->head) pthread_cond_wait(&q->cv, &q->mu);
        qjob *j = q->head; q->head = j->next; if (!q->head) q->tail = NULL;
        pthread_mutex_unlock(&q->mu);
        j->fn(j->ctx); free(j);
    }
    return NULL;
}
plat_queue_t *plat_queue_create(const char *name) {
    plat_queue_t *q = calloc(1, sizeof *q); if (!q) die("work queue allocation failed");
    pthread_mutex_init(&q->mu, NULL); pthread_cond_init(&q->cv, NULL); snprintf(q->name, sizeof q->name, "%s", name);
    pthread_t t; if (pthread_create(&t, NULL, queue_run, q)) die("work queue %s: cannot start its thread", name);
    pthread_detach(t); return q;
}
void plat_queue_async(plat_queue_t *q, void (*fn)(void *), void *ctx) {
    qjob *j = malloc(sizeof *j); if (!j) die("work queue job allocation failed");
    *j = (qjob){fn, ctx, NULL};
    pthread_mutex_lock(&q->mu); if (q->tail) q->tail->next = j; else q->head = j; q->tail = j; pthread_cond_signal(&q->cv); pthread_mutex_unlock(&q->mu);
}
static void drain_mark(void *s) { sem_post(s); }
void plat_queue_drain(plat_queue_t *q) { sem_t s; sem_init(&s, 0, 0); plat_queue_async(q, drain_mark, &s); while (sem_wait(&s) && errno == EINTR) {} sem_destroy(&s); }
typedef struct { uint64_t ns; void (*fn)(void *); void *ctx; } after_job;
static void *after_run(void *p) { after_job j = *(after_job *)p; free(p); plat_wait_until(plat_abs_time() + j.ns); j.fn(j.ctx); return NULL; }
void plat_after_ns(uint64_t ns, void (*fn)(void *), void *ctx) {
    after_job *j = malloc(sizeof *j); pthread_t t; if (!j) return;
    *j = (after_job){ns, fn, ctx};
    if (pthread_create(&t, NULL, after_run, j)) { free(j); return; }
    pthread_detach(t);
}
// A signal's handler only writes its number to a pipe; a host thread reads it and runs fn, where any call is allowed
static struct { int sig; void (*fn)(void *); void *ctx; } g_sigs[8]; static _Atomic int g_nsigs; static int g_sigpipe[2] = {-1, -1};
static void on_sig_pipe(int sig) { int e = errno; uint8_t b = (uint8_t)sig; if (write(g_sigpipe[1], &b, 1)) {} errno = e; }
static void *sig_run(void *p) {
    (void)p; plat_thread_set_name("dm signals");
    for (uint8_t b; read(g_sigpipe[0], &b, 1) == 1 || errno == EINTR;)
        for (int i = 0; i < atomic_load(&g_nsigs); i++) if (g_sigs[i].sig == b) g_sigs[i].fn(g_sigs[i].ctx);
    return NULL;
}
void plat_on_signal(int sig, void (*fn)(void *), void *ctx) {
    static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER; pthread_mutex_lock(&mu);
    if (g_sigpipe[0] < 0) { pthread_t t; if (pipe2(g_sigpipe, O_CLOEXEC) || pthread_create(&t, NULL, sig_run, NULL)) die("signal thread: cannot start"); pthread_detach(t); }
    int n = atomic_load(&g_nsigs); if (n == 8) die("too many signal handlers");
    g_sigs[n].sig = sig; g_sigs[n].fn = fn; g_sigs[n].ctx = ctx; atomic_store(&g_nsigs, n + 1);
    struct sigaction sa = {.sa_handler = on_sig_pipe, .sa_flags = SA_RESTART | SA_ONSTACK}; sigemptyset(&sa.sa_mask); sigaction(sig, &sa, NULL);
    pthread_mutex_unlock(&mu);
}

// ---- Signal contexts ----
// The kernel's records after the general registers in __reserved: fpsimd_context first, then esr_context for a fault
static struct _aarch64_ctx *uc_record(ucontext_t *uc, uint32_t magic) {
    uint8_t *p = (uint8_t *)uc->uc_mcontext.__reserved, *end = p + sizeof uc->uc_mcontext.__reserved;
    while (p + sizeof(struct _aarch64_ctx) <= end) {
        struct _aarch64_ctx *h = (struct _aarch64_ctx *)p;
        if (!h->magic || !h->size) return NULL;
        if (h->magic == magic) return h;
        p += h->size;
    }
    return NULL;
}
struct fpsimd_context *plat_uc_fpsimd(ucontext_t *uc) {
    static struct fpsimd_context none;   // the kernel always writes one; this keeps a reader from faulting if it did not
    struct fpsimd_context *f = (struct fpsimd_context *)uc_record(uc, FPSIMD_MAGIC);
    return f ? f : &none;
}
uint64_t plat_uc_esr(ucontext_t *uc) { struct esr_context *e = (struct esr_context *)uc_record(uc, ESR_MAGIC); return e ? e->esr : 0; }

// ---- Files ----
int plat_fd_path(int fd, char *out, size_t n) {
    char p[64]; snprintf(p, sizeof p, "/proc/self/fd/%d", fd);
    ssize_t k = readlink(p, out, n - 1); if (k <= 0) return -1;
    out[k] = 0; return 0;
}
// No copy-on-write clone on ext4 / f2fs: a full copy of the tree, with the guest names (xattrs) and times. The target must not exist, as for clonefile
static int copy_file(const char *from, const char *to, const struct stat *st, int times) {   // PEANUTS: times (a delta commit's copy keeps none)
    int in = open(from, O_RDONLY | O_CLOEXEC); if (in < 0) return -1;
    int out = open(to, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, st->st_mode & 07777); if (out < 0) { int e = errno; close(in); errno = e; return -1; }
    uint8_t b[65536]; ssize_t k; int r = 0;
    while ((k = read(in, b, sizeof b)) != 0) {
        if (k < 0) { if (errno == EINTR) continue; r = -1; break; }
        for (ssize_t o = 0; o < k;) { ssize_t w = write(out, b + o, (size_t)(k - o)); if (w < 0) { if (errno == EINTR) continue; r = -1; break; } o += w; }
        if (r) break;
    }
    if (times) { struct timespec t[2] = {st->st_atim, st->st_mtim}; futimens(out, t); }   // PEANUTS
    int e = errno; close(in); if (close(out)) r = -1; errno = e; return r;
}
static void copy_xattrs(const char *from, const char *to) {
    char names[1024]; ssize_t n = llistxattr(from, names, sizeof names);
    for (ssize_t o = 0; n > 0 && o < n; o += (ssize_t)strlen(names + o) + 1) {
        char v[1024]; ssize_t k = lgetxattr(from, names + o, v, sizeof v);
        if (k >= 0) lsetxattr(to, names + o, v, (size_t)k, 0);
    }
}
// PEANUTS begin: a commit's changed files and their times (#1270): .work's before the copy and the copy's, logged with the time in the save once
// plat_rename_swap has swapped that copy in. One line per changed file and commit (16 at most)
enum { NOTE_MAX = 16 };
typedef struct { char rel[256]; struct timespec work, copy; } note_file;
static __thread struct { char root[1100]; int n, more; note_file f[NOTE_MAX]; } g_note;
static void note_changed(const char *to, const struct stat *work) {
    size_t l = strlen(g_note.root);
    if (!l || strncmp(to, g_note.root, l) || to[l] != '/') return;
    if (g_note.n == NOTE_MAX) { g_note.more++; return; }
    note_file *f = &g_note.f[g_note.n++]; struct stat sc;
    snprintf(f->rel, sizeof f->rel, "%s", to + l + 1); f->work = work->st_mtim;
    f->copy = lstat(to, &sc) ? (struct timespec){0, 0} : sc.st_mtim;
}
static void note_report(const char *a, const char *b) {
    if (!g_note.root[0] || strcmp(a, g_note.root)) return;
    for (int i = 0; i < g_note.n; i++) {
        note_file *f = &g_note.f[i]; char p[4400]; struct stat ss; snprintf(p, sizeof p, "%s/%s", b, f->rel);
        struct timespec s = lstat(p, &ss) ? (struct timespec){0, 0} : ss.st_mtim;
        LOG("save commit: %s changed: .work mtime %lld.%09ld, its copy %lld.%09ld, in the save %lld.%09ld", f->rel, (long long)f->work.tv_sec, f->work.tv_nsec,
            (long long)f->copy.tv_sec, f->copy.tv_nsec, (long long)s.tv_sec, s.tv_nsec);
    }
    if (g_note.more) LOG("save commit: and %d more changed files", g_note.more);
    g_note.root[0] = 0;
}
// PEANUTS end
static int file_same(const char *x, const struct stat *sx, const char *y);   // PEANUTS
// PEANUTS: base (a commit's full copy, #1270): a file whose content differs from base's is written without its old time, so it has the time of this
// write. Its .work time is no proof of a change: a write through Android's shared storage (FUSE) can leave it as it was, and the new save kept the old one's
static int clone_tree(const char *from, const char *base, const char *to) {
    struct stat st; if (lstat(from, &st)) return -1;
    if (S_ISLNK(st.st_mode)) { char l[4096]; ssize_t k = readlink(from, l, sizeof l - 1); if (k < 0) return -1; l[k] = 0; return symlink(l, to); }
    if (!S_ISDIR(st.st_mode)) {   // PEANUTS: times
        int same = !base || file_same(from, &st, base);
        if (copy_file(from, to, &st, same)) return -1;
        copy_xattrs(from, to); if (!same) note_changed(to, &st); return 0; }
    if (mkdir(to, st.st_mode & 07777)) return -1;
    DIR *d = opendir(from); if (!d) return -1;
    int r = 0;
    for (struct dirent *e; !r && (e = readdir(d));) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char a[4096], b[4096], c[4096];
        if (snprintf(a, sizeof a, "%s/%s", from, e->d_name) >= (int)sizeof a || snprintf(b, sizeof b, "%s/%s", to, e->d_name) >= (int)sizeof b
            || (base && snprintf(c, sizeof c, "%s/%s", base, e->d_name) >= (int)sizeof c)) { errno = ENAMETOOLONG; r = -1; break; }
        r = clone_tree(a, base ? c : NULL, b);
    }
    int e = errno; closedir(d); copy_xattrs(from, to);
    struct timespec t[2] = {st.st_atim, st.st_mtim}; utimensat(AT_FDCWD, to, t, AT_SYMLINK_NOFOLLOW);
    errno = e; return r;
}
int plat_clone_tree(const char *from, const char *to) { return clone_tree(from, NULL, to); }   // PEANUTS
// PEANUTS begin: b's folder attributes (its guest name) made a's: those a lacks removed, a's copied
static void swap_dir_meta(const char *a, const char *b) {
    char na[1024], nb[1024]; ssize_t n = llistxattr(a, na, sizeof na), m = llistxattr(b, nb, sizeof nb);
    for (ssize_t o = 0; m > 0 && o < m; o += (ssize_t)strlen(nb + o) + 1) {
        int keep = 0;
        for (ssize_t p = 0; n > 0 && p < n; p += (ssize_t)strlen(na + p) + 1) if (!strcmp(na + p, nb + o)) keep = 1;
        if (!keep) lremovexattr(b, nb + o);
    }
    copy_xattrs(a, b);
}
// PEANUTS end
// PEANUTS begin: delta commits (#571): a commit copies only what changed since the save, listing everything it keeps in .dm-keep; a mount updates .work in place
static int swap_rm_tree(const char *p);
static int xattrs_same(const char *x, const char *y) {
    char nx[1024], ny[1024]; ssize_t a = llistxattr(x, nx, sizeof nx), b = llistxattr(y, ny, sizeof ny);
    if (a < 0) a = 0;
    if (b < 0) b = 0;
    if (a != b || memcmp(nx, ny, (size_t)a)) return 0;
    for (ssize_t o = 0; o < a; o += (ssize_t)strlen(nx + o) + 1) {
        char vx[1024], vy[1024]; ssize_t k = lgetxattr(x, nx + o, vx, sizeof vx), l = lgetxattr(y, nx + o, vy, sizeof vy);
        if (k != l || (k > 0 && memcmp(vx, vy, (size_t)k))) return 0;
    }
    return 1;
}
static int content_same(const char *x, const char *y) {
    enum { N = 1 << 20 };
    int fx = open(x, O_RDONLY | O_CLOEXEC), fy = open(y, O_RDONLY | O_CLOEXEC);
    uint8_t *bx = malloc(N), *by = malloc(N);
    int same = fx >= 0 && fy >= 0 && bx && by;
    while (same) {
        ssize_t k = read(fx, bx, N), l = read(fy, by, N);
        if (k < 0 || l < 0 || k != l || memcmp(bx, by, (size_t)k)) same = 0;
        else if (!k) break;
    }
    if (fx >= 0) close(fx);
    if (fy >= 0) close(fy);
    free(bx); free(by);
    return same;
}
static int file_same(const char *x, const struct stat *sx, const char *y) {
    struct stat sy; if (lstat(y, &sy) || (sx->st_mode & S_IFMT) != (sy.st_mode & S_IFMT)) return 0;
    if (S_ISLNK(sx->st_mode)) {
        char lx[4096], ly[4096]; ssize_t k = readlink(x, lx, sizeof lx), l = readlink(y, ly, sizeof ly);
        return k >= 0 && k == l && !memcmp(lx, ly, (size_t)k);
    }
    if (sx->st_size != sy.st_size || (sx->st_mode & 07777) != (sy.st_mode & 07777) || !xattrs_same(x, y)) return 0;
    return content_same(x, y);
}
static int copy_entry(const char *from, const struct stat *st, const char *to) {
    if (S_ISDIR(st->st_mode)) return plat_clone_tree(from, to);
    if (S_ISLNK(st->st_mode)) { char l[4096]; ssize_t k = readlink(from, l, sizeof l - 1); if (k < 0) return -1; l[k] = 0; return symlink(l, to); }
    if (copy_file(from, to, st, 0)) return -1;
    copy_xattrs(from, to); return 0;
}
typedef struct { char *p; size_t n, cap; } keep_buf;
static int keep_add(keep_buf *k, const char *rel, int dir) {
    size_t l = strlen(rel) + (dir ? 1 : 0) + 1;
    if (k->n + l > k->cap) { size_t c = k->cap ? k->cap * 2 : 65536; while (c < k->n + l) c *= 2; char *q = realloc(k->p, c); if (!q) return -1; k->p = q; k->cap = c; }
    memcpy(k->p + k->n, rel, strlen(rel)); k->n += strlen(rel);
    if (dir) k->p[k->n++] = '/';
    k->p[k->n++] = 0; return 0;
}
static int mkdirs_like(const char *from, const char *to, const char *rel) {
    char r[4096]; snprintf(r, sizeof r, "%s", rel);
    for (char *s = r; ; s++) {
        if (*s && *s != '/') continue;
        char c = *s; *s = 0;
        char pf[4200], pt[4200]; struct stat st;
        snprintf(pf, sizeof pf, "%s/%s", from, r); snprintf(pt, sizeof pt, "%s/%s", to, r);
        if (lstat(pf, &st) || (mkdir(pt, st.st_mode & 07777) && errno != EEXIST)) return -1;
        copy_xattrs(pf, pt);   // PEANUTS: stage 2 gives b's folder these (swap_dir_meta), so its guest name must come along
        if (!c) return 0;
        *s = c;
    }
}
// PEANUTS begin: one folder's names in the old copy, exactly as they are, for a volume that folds case (shared storage, an SD card): there lstat finds "save.dat"
// for "SAVE.DAT", so whether the old copy has a name is asked of its folder's listing, not of lstat
typedef struct { char **v; size_t n; } name_list;
static int name_cmp(const void *x, const void *y) { return strcmp(*(char *const *)x, *(char *const *)y); }
static void names_free(name_list *s) { for (size_t i = 0; i < s->n; i++) free(s->v[i]); free(s->v); s->v = NULL; s->n = 0; }
static int names_load(const char *dir, name_list *s) {   // a folder the old copy lacks: no names
    s->v = NULL; s->n = 0;
    DIR *d = opendir(dir); if (!d) return errno == ENOENT || errno == ENOTDIR ? 0 : -1;
    size_t cap = 0; int r = 0;
    for (struct dirent *e; (e = readdir(d));) {
        if (s->n == cap) { size_t c = cap ? cap * 2 : 64; char **q = realloc(s->v, c * sizeof *q); if (!q) { r = -1; break; } s->v = q; cap = c; }
        if (!(s->v[s->n] = strdup(e->d_name))) { r = -1; break; }
        s->n++;
    }
    int e = errno; closedir(d);
    if (r) { names_free(s); errno = e; return -1; }
    qsort(s->v, s->n, sizeof *s->v, name_cmp); return 0;
}
static int names_has(const name_list *s, const char *n) { return s->n && bsearch(&n, s->v, s->n, sizeof *s->v, name_cmp) != NULL; }
// PEANUTS end
// clash (PEANUTS: a volume that folds case, else NULL): set, with -1, when a name of .work matches an old copy's name only by case; the caller then makes a full copy
static int clone_changed(const char *from, const char *base, const char *to, const char *rel, keep_buf *k, int *clash) {
    char df[4200]; snprintf(df, sizeof df, "%s%s%s", from, *rel ? "/" : "", rel);
    name_list bn = {0};
    if (clash) { char db[4200]; snprintf(db, sizeof db, "%s%s%s", base, *rel ? "/" : "", rel); if (names_load(db, &bn)) return -1; }
    DIR *d = opendir(df); if (!d) { names_free(&bn); return -1; }
    int r = 0;
    for (struct dirent *e; !r && (e = readdir(d));) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char rr[4096], pf[4200], pb[4200], pt[4200]; struct stat st, sb;
        if (snprintf(rr, sizeof rr, "%s%s%s", rel, *rel ? "/" : "", e->d_name) >= (int)sizeof rr) { errno = ENAMETOOLONG; r = -1; break; }
        snprintf(pf, sizeof pf, "%s/%s", from, rr); snprintf(pb, sizeof pb, "%s/%s", base, rr); snprintf(pt, sizeof pt, "%s/%s", to, rr);
        if (lstat(pf, &st)) { r = -1; break; }
        if (clash && !names_has(&bn, e->d_name) && !lstat(pb, &sb)) { *clash = 1; errno = EEXIST; r = -1; break; }   // PEANUTS: the old copy has it only in another case
        if (S_ISDIR(st.st_mode)) {
            if (keep_add(k, rr, 1)) { r = -1; break; }
            if ((lstat(pb, &sb) || !S_ISDIR(sb.st_mode) || (st.st_mode & 07777) != (sb.st_mode & 07777) || !xattrs_same(pf, pb)) && mkdirs_like(from, to, rr)) { r = -1; break; }   // a folder whose mode or guest name changed goes too: stage 2 gives the save's folder those
            r = clone_changed(from, base, to, rr, k, clash);
        } else {
            if (keep_add(k, rr, 0)) { r = -1; break; }
            if (file_same(pf, &st, pb)) continue;
            if (*rel && mkdirs_like(from, to, rel)) { r = -1; break; }
            r = copy_entry(pf, &st, pt);
            if (!r) note_changed(pt, &st);   // PEANUTS: #1270
        }
    }
    int er = errno; closedir(d); names_free(&bn); errno = er; return r;
}
// Whether the folder's volume folds case (shared storage, SD cards, picked folders): create .DmCase, look it up as .dmcase. Such a volume gets a full copy, since the delta
// compares names exactly (lstat of the old copy's path) but a case-folding volume finds "save.dat" for "SAVE.DAT", so the entry would be kept in .dm-keep and deleted by stage 1
static int fs_case_insensitive(const char *dir) {
    char p[4200], q[4200]; struct stat st;
    snprintf(p, sizeof p, "%s/.DmCase", dir); snprintf(q, sizeof q, "%s/.dmcase", dir);
    int fd = open(p, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600); if (fd < 0) return 1;   // cannot probe: the safe answer is a full copy
    close(fd);
    int r = !lstat(q, &st); unlink(p); return r;
}
int plat_clone_changed(const char *from, const char *base, const char *to) {
    snprintf(g_note.root, sizeof g_note.root, "%s", to); g_note.n = g_note.more = 0;   // PEANUTS: #1270
    struct stat st, sb; char m[4200];
    snprintf(m, sizeof m, "%s/.dm-keep", from);
    if (lstat(base, &sb) || !S_ISDIR(sb.st_mode) || !lstat(m, &st)) return plat_clone_tree(from, to);
    if (lstat(from, &st) || mkdir(to, st.st_mode & 07777)) return -1;
    // PEANUTS: a volume that folds case (shared storage, an SD card, a picked folder) takes the delta copy too, its names checked against the old copy's listings: a
    // full copy there wrote and swapped every file of the save at each commit, on Android's shared storage some 25 ms an operation (Tears of the Kingdom's 636
    // files: 25 s of the game waiting at each photo). Only a name that matches an old one only by case ("SAVE.DAT" for "save.dat": kept, then deleted by stage 1)
    // gets the full copy, with a changed file written fresh (#1270)
    int fold = fs_case_insensitive(to), clash = 0;
    keep_buf k = {0};
    int r = clone_changed(from, base, to, "", &k, fold ? &clash : NULL);
    if (r && clash) {
        free(k.p);
        LOG("save commit: %s has a name that differs from the save's only in case: a full copy", from);
        if (swap_rm_tree(to)) return -1;
        g_note.n = g_note.more = 0;
        return clone_tree(from, base, to);
    }
    if (!r) {
        snprintf(m, sizeof m, "%s/.dm-keep", to);
        int fd = open(m, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
        if (fd < 0) r = -1;
        else { for (size_t o = 0; !r && o < k.n;) { ssize_t w = write(fd, k.p + o, k.n - o); if (w < 0) { if (errno != EINTR) r = -1; } else o += (size_t)w; } int e = errno; if (close(fd)) r = -1; errno = e; }
    }
    int e = errno; free(k.p); errno = e; return r;
}
static int update_tree(const char *from, const char *to) {
    DIR *d = opendir(to); if (!d) return -1;
    int r = 0;
    for (struct dirent *e; !r && (e = readdir(d));) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char pf[4200], pt[4200]; struct stat sf, st;
        snprintf(pf, sizeof pf, "%s/%s", from, e->d_name); snprintf(pt, sizeof pt, "%s/%s", to, e->d_name);
        if (lstat(pt, &st)) continue;
        if (lstat(pf, &sf) || S_ISDIR(sf.st_mode) != S_ISDIR(st.st_mode) || (S_ISDIR(st.st_mode) && !xattrs_same(pf, pt))) r = swap_rm_tree(pt);
    }
    closedir(d);
    if (r || !(d = opendir(from))) return -1;
    for (struct dirent *e; !r && (e = readdir(d));) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char pf[4200], pt[4200]; struct stat sf, st;
        snprintf(pf, sizeof pf, "%s/%s", from, e->d_name); snprintf(pt, sizeof pt, "%s/%s", to, e->d_name);
        if (lstat(pf, &sf)) { r = -1; break; }
        if (S_ISDIR(sf.st_mode)) r = lstat(pt, &st) ? plat_clone_tree(pf, pt) : (chmod(pt, sf.st_mode & 07777), update_tree(pf, pt));
        else if (!file_same(pf, &sf, pt)) r = (unlink(pt) && errno != ENOENT) ? -1 : copy_entry(pf, &sf, pt);
    }
    int er = errno; closedir(d); errno = er; return r;
}
int plat_update_tree(const char *from, const char *to) {
    struct stat st; if (lstat(to, &st) || !S_ISDIR(st.st_mode)) { errno = ENOENT; return -1; }
    return update_tree(from, to);
}
// PEANUTS end
static int swap_rm_cb(const char *p, const struct stat *st, int f, struct FTW *w) { (void)st; (void)f; (void)w; return remove(p); }
static int swap_rm_tree(const char *p) { return nftw(p, swap_rm_cb, 16, FTW_DEPTH | FTW_PHYS); }
// PEANUTS begin: every file and folder of a tree on the storage (fsync). plat_clone_tree's copy leaves its data in the page cache, so a swap, or the journal marker
// that rolls it forward, could reach the storage before the files it brings in: a phone that rebooted seconds after a save came back with that save's files empty
// or zeroed, and the game started over (#195). An error is returned, not skipped: the caller then leaves b as it is
static int swap_sync_cb(const char *p, const struct stat *st, int f, struct FTW *w) {
    (void)st; (void)w; if (f != FTW_F && f != FTW_D && f != FTW_DP) return 0;
    int fd = open(p, O_RDONLY | O_CLOEXEC | (f == FTW_F ? 0 : O_DIRECTORY)); if (fd < 0) return -1;
    int r = fsync(fd), e = errno; close(fd);
    if (r && (e == EINVAL || e == EROFS || e == ENOSYS || e == ENOTSUP)) r = 0;   // a filesystem without fsync for this kind of file (nothing more can be done there)
    errno = e; return r;
}
static int swap_sync_tree(const char *p) { return nftw(p, swap_sync_cb, 16, FTW_DEPTH | FTW_PHYS); }
// PEANUTS end
// b is brought to a's content in place, by FILE operations under a roll-forward journal, on every filesystem. Not RENAME_EXCHANGE, even where the filesystem has it
// (app-private ext4/f2fs): exchanging the directories gives b a new inode, and a folder sync tool (Syncthing) watching b with inotify keeps watching the swapped-out
// one, so it never sees a commit (#485). Renaming a DIRECTORY on shared storage (/sdcard, FUSE) also costs about 1.2 s (a file rename 10 ms). The journal: marker b.pend1 (holds a's path) is written once a is complete; stage 1 deletes what b has and a lacks; b.pend2
// replaces b.pend1; stage 2 renames a's files over b's (each rename atomic), and the markers go. A crash after the marker is finished at the next mount
// (plat_swap_recover), a crash before it leaves b untouched, so b ends as the old version or the new one, never a mix. a is left empty (the callers delete it); a failure
// after the marker returns -2 and a must stay for the roll-forward at the next commit or mount.
// PEANUTS begin: a delta copy's .dm-keep: stage 1 removes from b only what the list lacks
typedef struct { char *buf; char **v; size_t n; } swap_keep;
static int swap_keep_cmp(const void *x, const void *y) { return strcmp(*(char *const *)x, *(char *const *)y); }
static void swap_keep_free(swap_keep *k) { free(k->buf); free(k->v); memset(k, 0, sizeof *k); }
static int swap_keep_load(const char *a, swap_keep *k) {
    memset(k, 0, sizeof *k);
    char p[4200]; snprintf(p, sizeof p, "%s/.dm-keep", a);
    int fd = open(p, O_RDONLY | O_CLOEXEC); if (fd < 0) return errno == ENOENT ? 0 : -1;
    struct stat st; if (fstat(fd, &st)) { close(fd); return -1; }
    size_t n = (size_t)st.st_size, o = 0;
    if (!(k->buf = malloc(n + 1))) { close(fd); return -1; }
    while (o < n) { ssize_t r = read(fd, k->buf + o, n - o); if (r <= 0) { if (r < 0 && errno == EINTR) continue; close(fd); swap_keep_free(k); errno = EIO; return -1; } o += (size_t)r; }
    close(fd); k->buf[n] = 0;
    size_t c = 0; for (size_t i = 0; i < n; i++) if (!k->buf[i]) c++;
    if (!(k->v = malloc((c + 1) * sizeof *k->v))) { swap_keep_free(k); return -1; }
    for (size_t i = 0; i < n; i += strlen(k->buf + i) + 1) k->v[k->n++] = k->buf + i;
    qsort(k->v, k->n, sizeof *k->v, swap_keep_cmp);
    return 1;
}
static int swap_keep_has(const swap_keep *k, const char *rel) { const char *p = rel; return bsearch(&p, k->v, k->n, sizeof *k->v, swap_keep_cmp) != NULL; }
static int swap_stage1(const char *a, const char *b, const swap_keep *k, const char *rel) {   // remove from b what a does not have
    DIR *d = opendir(b); if (!d) return errno == ENOENT ? 0 : -1;
    int r = 0;
    for (struct dirent *e; !r && (e = readdir(d));) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char pa[4096], pb[4096], rr[4096];
        if (snprintf(pa, sizeof pa, "%s/%s", a, e->d_name) >= (int)sizeof pa || snprintf(pb, sizeof pb, "%s/%s", b, e->d_name) >= (int)sizeof pb
            || snprintf(rr, sizeof rr, "%s%s%s", rel, *rel ? "/" : "", e->d_name) >= (int)sizeof rr - 1) { r = -1; errno = ENAMETOOLONG; break; }
        struct stat sa, sb;
        if (lstat(pb, &sb)) continue;
        if (k->v) {
            if (!S_ISDIR(sb.st_mode)) { if (!swap_keep_has(k, rr)) r = swap_rm_tree(pb); continue; }
            size_t l = strlen(rr); rr[l] = '/'; rr[l + 1] = 0;
            int kept = swap_keep_has(k, rr); rr[l] = 0;
            r = kept ? swap_stage1(pa, pb, k, rr) : swap_rm_tree(pb);
        }
        else if (lstat(pa, &sa)) r = swap_rm_tree(pb);
        else if (S_ISDIR(sb.st_mode) && S_ISDIR(sa.st_mode)) r = swap_stage1(pa, pb, k, rr);
        else if (S_ISDIR(sb.st_mode) != S_ISDIR(sa.st_mode)) r = swap_rm_tree(pb);   // a file where a directory is or the reverse
    }
    int er = errno; closedir(d); errno = er; return r;
}
// PEANUTS end
// PEANUTS begin: a file over a file in two renames, the old one aside first (#1270). Android's shared storage (FUSE) gives a file renamed over another
// that one's time some seconds later (on the Thor: also with the old file synced first), so the new save looked as old as the one it replaced and a sync
// app saw no change; a rename onto a free name keeps the new file's time. Aside (.dm-old-<name> beside it), the old file keeps the save whole until the new
// one is in place: a stop between the two leaves .pend2, and stage 2 runs again (recovery) and moves the new one in; swap_settle_aside, once no journal is left
#define SWAP_ASIDE ".dm-old-"
static int swap_replace(const char *pa, const char *pb, const char *b, const char *name) {
    struct stat st; char old[4200];
    if (lstat(pb, &st) || !S_ISREG(st.st_mode)) return rename(pa, pb);
    if (snprintf(old, sizeof old, "%s/" SWAP_ASIDE "%s", b, name) >= (int)sizeof old) { errno = ENAMETOOLONG; return -1; }
    if (rename(pb, old) || rename(pa, pb)) return -1;
    unlink(old); return 0;
}
// With no journal left for b (never while .pend1 / .pend2 is there, so never before recovery): an old file aside goes once its name holds the new one, and comes
// back when its name is empty (a stop that the journal did not cover). Below every folder of b
static void settle_aside(const char *d) {
    DIR *dd = opendir(d); if (!dd) return;
    for (struct dirent *e; (e = readdir(dd));) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char p[4200], q[4200]; struct stat st, sq;
        if (snprintf(p, sizeof p, "%s/%s", d, e->d_name) >= (int)sizeof p || lstat(p, &st)) continue;
        if (S_ISDIR(st.st_mode)) { settle_aside(p); continue; }
        if (strncmp(e->d_name, SWAP_ASIDE, sizeof SWAP_ASIDE - 1) || !S_ISREG(st.st_mode) || !e->d_name[sizeof SWAP_ASIDE - 1]) continue;
        if (snprintf(q, sizeof q, "%s/%s", d, e->d_name + sizeof SWAP_ASIDE - 1) >= (int)sizeof q) continue;
        if (lstat(q, &sq)) { if (rename(p, q)) LOG("[RED] save swap: %s could not go back to %s (errno=%d)", p, q, errno); else LOG("save swap: %s back to its name (its new version was missing)", p); }
        else if (S_ISREG(sq.st_mode)) unlink(p);
    }
    closedir(dd);
}
static void swap_settle_aside(const char *b) {
    char m[4200]; struct stat st;
    for (int k = 1; k <= 2; k++) { snprintf(m, sizeof m, "%s.pend%d", b, k); if (!lstat(m, &st)) return; }
    settle_aside(b);
}
// PEANUTS end
static int swap_stage2(const char *a, const char *b, int top) {   // move a's files over b's (PEANUTS: top skips .dm-keep)
    DIR *d = opendir(a); if (!d) return errno == ENOENT ? 0 : -1;
    int r = 0;
    for (struct dirent *e; !r && (e = readdir(d));) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..") || (top && !strcmp(e->d_name, ".dm-keep"))) continue;
        char pa[4096], pb[4096];
        if (snprintf(pa, sizeof pa, "%s/%s", a, e->d_name) >= (int)sizeof pa || snprintf(pb, sizeof pb, "%s/%s", b, e->d_name) >= (int)sizeof pb) { r = -1; errno = ENAMETOOLONG; break; }
        struct stat sa, sb; if (lstat(pa, &sa)) continue;
        if (S_ISDIR(sa.st_mode)) {
            if (!lstat(pb, &sb) && !S_ISDIR(sb.st_mode) && swap_rm_tree(pb)) r = -1;
            else if (mkdir(pb, sa.st_mode & 07777) && errno != EEXIST) r = -1;
            else { chmod(pb, sa.st_mode & 07777); swap_dir_meta(pa, pb); if (!(r = swap_stage2(pa, pb, 0))) rmdir(pa); }   // PEANUTS: the folder's mode and guest name (xattrs) too
        }
        else if (!lstat(pb, &sb) && S_ISDIR(sb.st_mode) && swap_rm_tree(pb)) r = -1;   // PEANUTS: a file over a file is one atomic rename (a folder watcher never sees it missing)
        else r = swap_replace(pa, pb, b, e->d_name);   // PEANUTS: #1270
    }
    int er = errno; closedir(d); errno = er; return r;
}
// PEANUTS begin: only the folders synced after stage 2 (the renamed files were synced in a)
static int swap_sync_dirs_cb(const char *p, const struct stat *st, int f, struct FTW *w) { return f == FTW_D || f == FTW_DP ? swap_sync_cb(p, st, f, w) : 0; }
static int swap_sync_dirs(const char *p) { return nftw(p, swap_sync_dirs_cb, 16, FTW_DEPTH | FTW_PHYS); }
// PEANUTS end
static int swap_marker(const char *m, const char *a) {
    int fd = open(m, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600); if (fd < 0) return -1;
    size_t n = strlen(a); int r = write(fd, a, n) == (ssize_t)n ? fsync(fd) : -1; int e = errno; close(fd); errno = e; return r;
}
// The folder holding b synced: a marker's unlink is on the storage before the stage it guards runs
static void swap_dir_sync(const char *b) {
    char d[4200]; snprintf(d, sizeof d, "%s", b); char *s = strrchr(d, '/'); if (s) { if (s == d) s[1] = 0; else *s = 0; } else strcpy(d, ".");
    int fd = open(d, O_RDONLY | O_DIRECTORY | O_CLOEXEC); if (fd >= 0) { fsync(fd); close(fd); }
}
// Whether a folder holds a file anywhere below it (folders alone do not count): stage 2 leaves a as empty folders
static int swap_has_files(const char *a) {
    DIR *d = opendir(a); if (!d) return 0;
    int r = 0;
    for (struct dirent *e; !r && (e = readdir(d));) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char p[4096]; struct stat st;
        if (snprintf(p, sizeof p, "%s/%s", a, e->d_name) >= (int)sizeof p || lstat(p, &st)) { r = 1; break; }   // cannot tell: count it as a file
        r = S_ISDIR(st.st_mode) ? swap_has_files(p) : 1;
    }
    closedir(d); return r;
}
// Stage 2 runs only with .pend1 gone from the storage: a .pend1 left beside a stage 2 that has emptied a would run stage 1 against the empty a at the next recovery and delete
// everything in b. So .pend2 is written, .pend1 unlinked and the folder synced, then stage 2
static int swap_apply(const char *a, const char *b, int stage1) {
    char m1[4200], m2[4200]; snprintf(m1, sizeof m1, "%s.pend1", b); snprintf(m2, sizeof m2, "%s.pend2", b);
    if (stage1) {
        swap_keep k; if (swap_keep_load(a, &k) < 0) return -1;   // PEANUTS: .dm-keep
        int r = swap_stage1(a, b, &k, ""); swap_keep_free(&k);
        if (r) return -1;
        if (swap_marker(m2, a)) return -1;
        swap_dir_sync(b);   // PEANUTS: .pend2's directory entry on the storage before .pend1 goes (FAT / exFAT / FUSE may reorder entries)
        if (unlink(m1)) return -1;
    } else if (unlink(m1) && errno != ENOENT) return -1;   // recovery from .pend2: a .pend1 beside it (a stop between writing .pend2 and unlinking .pend1) goes first
    swap_dir_sync(b);
    if (swap_stage2(a, b, 1)) return -1;
    swap_sync_dirs(b);
    unlink(m2); swap_dir_sync(b);   // PEANUTS: and .pend2's unlink
    swap_settle_aside(b);   // PEANUTS: the journal is done (#1270)
    return 0;
}
int plat_rename_swap(const char *a, const char *b) {
    if (swap_sync_tree(a)) return -1;   // PEANUTS: a's files on the storage before anything points at them (#195)
    char m1[4200]; if (snprintf(m1, sizeof m1, "%s.pend1", b) >= (int)sizeof m1) { errno = ENAMETOOLONG; return -1; }
    if (swap_marker(m1, a)) {   // PEANUTS: a marker that could not be written (a full disk) goes, or a stays (-2) for the one left
        int e = errno; int kept = unlink(m1) && errno != ENOENT; errno = e; return kept ? -2 : -1;
    }                                                                   // from here on the commit is rolled forward, also after a crash
    swap_dir_sync(b);   // PEANUTS: the marker's directory entry on the storage before stage 1 deletes anything (FAT / exFAT / FUSE may reorder entries)
    if (swap_apply(a, b, 1)) return -2;                                 // PEANUTS: -2: the marker stays, a must be kept for the roll-forward
    note_report(a, b);   // PEANUTS: #1270
    return 0;
}
// The folder a marker of b may name: only b's own siblings b.new (a commit), b.re (a work directory's reclone) and b.restore (the Android launcher's save restore,
// SaveStore.java, which keeps this journal's format and rules). Anything else is refused: the swap deletes from b what a lacks and then deletes a, so a marker naming another
// folder (damaged, or written by hand) must never run. Compared by name and by the real path of the two parents
static int swap_marker_ok(const char *a, const char *b) {
    const char *sa = strrchr(a, '/'), *sb = strrchr(b, '/');
    const char *na = sa ? sa + 1 : a, *nb = sb ? sb + 1 : b;
    size_t lb = strlen(nb);
    if (strncmp(na, nb, lb) || (strcmp(na + lb, ".new") && strcmp(na + lb, ".re") && strcmp(na + lb, ".restore"))) return 0;
    char pa[4096], pb[4096], ra[PATH_MAX], rb[PATH_MAX];
    snprintf(pa, sizeof pa, "%.*s", sa ? (int)(sa - a) : 1, sa ? a : ".");
    snprintf(pb, sizeof pb, "%.*s", sb ? (int)(sb - b) : 1, sb ? b : ".");
    if (!pa[0]) strcpy(pa, "/");
    if (!pb[0]) strcpy(pb, "/");
    return realpath(pa, ra) && realpath(pb, rb) && !strcmp(ra, rb);
}
// At mount, before the save folder b is used: finishes a swap a crash interrupted. The rules match SaveStore.recover (the launcher's side of the same journal): an empty marker
// is dropped and the next one looked at; a marker naming anything but b.new / b.re / b.restore is refused; .pend1 (stage 1 to come) with its folder gone is refused (stage 1
// would delete everything in b); both leave b and the marker as they are, with a [RED] line
void plat_swap_recover(const char *b) {
    char m[4200], a[4096];
    {   // b.old: left by the earlier three-directory-rename scheme (b -> b.old, a -> b): b missing -> the old version comes back; both present -> b is the new one, b.old goes
        char o[4200]; struct stat st; snprintf(o, sizeof o, "%s.old", b);
        if (!lstat(o, &st)) { if (lstat(b, &st)) rename(o, b); else swap_rm_tree(o); }
    }
    for (int k = 2; k >= 1; k--) {
        snprintf(m, sizeof m, "%s.pend%d", b, k);
        int fd = open(m, O_RDONLY | O_CLOEXEC); if (fd < 0) continue;
        ssize_t n = read(fd, a, sizeof a - 1); close(fd);
        if (n <= 0) { unlink(m); continue; }   // written but empty: that stage had not started; the other marker may still hold the swap
        a[n] = 0;
        while (n > 0 && (a[n - 1] == '\n' || a[n - 1] == '\r' || a[n - 1] == ' ')) a[--n] = 0;
        struct stat st;
        if (!swap_marker_ok(a, b)) { LOG("[RED] save swap journal %s names %s, not %s.new / .re / .restore: refused, the save is left as it is", m, a, b); return; }
        if (k == 1 && (lstat(a, &st) || !S_ISDIR(st.st_mode))) { LOG("[RED] save swap journal %s names %s, which is gone: stage 1 refused (it would empty the save), the save is left as it is", m, a); return; }
        if (k == 1 && !swap_has_files(a) && swap_has_files(b)) {   // a .pend1 left by an older recovery after its stage 2 emptied a: the swap was done, b is the new version
            LOG("[RED] save swap journal %s names %s, which holds no files while %s does: stage 1 refused (it would empty the save); the marker and the empty folder go, the save stays", m, a, b);
            unlink(m); swap_dir_sync(b); swap_rm_tree(a); return;
        }
        if (!swap_apply(a, b, k == 1)) swap_rm_tree(a);
        return;
    }
    swap_settle_aside(b);   // PEANUTS: no journal left (#1270)
}
// Linux keeps an application's attributes in the user. namespace
static const char *xname(const char *name, char *b, size_t n) { snprintf(b, n, "user.%s", name); return b; }
// Shared storage (/sdcard, FUSE) keeps no user. attributes and answers EOPNOTSUPP: there no attribute can be present, so reading or removing one reports it absent (PLAT_ENOATTR), as plat.h promises.
// Without this every CreateDirectory / CreateFile on a save under /sdcard failed (set_guest_name removes a stale alias name), and the game's save spun forever. Setting one still fails there.
static int xattr_absent(int r) { if (r < 0 && errno == EOPNOTSUPP) errno = PLAT_ENOATTR; return r; }
ssize_t plat_getxattr(const char *path, const char *name, void *buf, size_t n) { char x[256]; ssize_t r = lgetxattr(path, xname(name, x, sizeof x), buf, n); xattr_absent((int)r); return r; }
int plat_setxattr(const char *path, const char *name, const void *buf, size_t n) { char x[256]; return lsetxattr(path, xname(name, x, sizeof x), buf, n, 0); }
int plat_removexattr(const char *path, const char *name) { char x[256]; return xattr_absent(lremovexattr(path, xname(name, x, sizeof x))); }

// ---- Device ----
void plat_device_model(char *out, size_t n) {
    char m[PROP_VALUE_MAX] = "", b[PROP_VALUE_MAX] = "";
    __system_property_get("ro.product.manufacturer", b); __system_property_get("ro.product.model", m);
    snprintf(out, n, "%s%s%s", b, *b && *m ? " " : "", m);
}
void plat_build_commit(char *out, size_t n) { const char *c = getenv("DM_BUILD_COMMIT"); if (c && *c) snprintf(out, n, "%s", c); }   // the launcher passes the commit Gradle stamped into the APK (BuildConfig.NX_COMMIT)

// ---- SHA-256 (FIPS 180-4) ----
typedef struct { uint32_t h[8]; uint64_t len; uint8_t buf[64]; unsigned nbuf; } sha_state;
_Static_assert(sizeof(sha_state) <= sizeof(plat_sha256_t), "plat_sha256_t holds the state");
static const uint32_t K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
#define ROR(x, n) ((x) >> (n) | (x) << (32 - (n)))
static void sha_block(sha_state *s, const uint8_t *p) {
    uint32_t w[64], a = s->h[0], b = s->h[1], c = s->h[2], d = s->h[3], e = s->h[4], f = s->h[5], g = s->h[6], h = s->h[7];
    for (int i = 0; i < 16; i++) w[i] = (uint32_t)p[4 * i] << 24 | (uint32_t)p[4 * i + 1] << 16 | (uint32_t)p[4 * i + 2] << 8 | p[4 * i + 3];
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ w[i - 15] >> 3, s1 = ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ w[i - 2] >> 10;
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    for (int i = 0; i < 64; i++) {
        uint32_t t1 = h + (ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i], t2 = (ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d; s->h[4] += e; s->h[5] += f; s->h[6] += g; s->h[7] += h;
}
void plat_sha256_init(plat_sha256_t *c) {
    static const uint32_t iv[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    sha_state *s = (sha_state *)c; memcpy(s->h, iv, sizeof iv); s->len = 0; s->nbuf = 0;
}
void plat_sha256_update(plat_sha256_t *c, const void *data, size_t n) {
    sha_state *s = (sha_state *)c; const uint8_t *p = data; s->len += n;
    if (s->nbuf) { size_t k = 64 - s->nbuf < n ? 64 - s->nbuf : n; memcpy(s->buf + s->nbuf, p, k); s->nbuf += (unsigned)k; p += k; n -= k; if (s->nbuf == 64) { sha_block(s, s->buf); s->nbuf = 0; } }
    for (; n >= 64; p += 64, n -= 64) sha_block(s, p);
    if (n) { memcpy(s->buf, p, n); s->nbuf = (unsigned)n; }
}
void plat_sha256_final(uint8_t out[32], plat_sha256_t *c) {
    sha_state *s = (sha_state *)c; uint64_t bits = s->len * 8; uint8_t pad[72] = {0x80};
    size_t k = s->nbuf < 56 ? 56 - s->nbuf : 120 - s->nbuf;
    for (int i = 0; i < 8; i++) pad[k + i] = (uint8_t)(bits >> (56 - 8 * i));
    plat_sha256_update(c, pad, k + 8);
    for (int i = 0; i < 8; i++) { out[4 * i] = (uint8_t)(s->h[i] >> 24); out[4 * i + 1] = (uint8_t)(s->h[i] >> 16); out[4 * i + 2] = (uint8_t)(s->h[i] >> 8); out[4 * i + 3] = (uint8_t)s->h[i]; }
}
void plat_sha256(const void *p, size_t n, uint8_t out[32]) { plat_sha256_t c; plat_sha256_init(&c); plat_sha256_update(&c, p, n); plat_sha256_final(out, &c); }

// ---- Sorting ----
static void msort(uint8_t *a, uint8_t *t, size_t n, size_t sz, int (*cmp)(const void *, const void *)) {
    if (n < 2) return;
    size_t h = n / 2; msort(a, t, h, sz, cmp); msort(a + h * sz, t, n - h, sz, cmp);
    size_t i = 0, j = h, k = 0;
    while (i < h && j < n) { if (cmp(a + j * sz, a + i * sz) < 0) memcpy(t + k++ * sz, a + j++ * sz, sz); else memcpy(t + k++ * sz, a + i++ * sz, sz); }   // equal keys keep their order
    while (i < h) memcpy(t + k++ * sz, a + i++ * sz, sz);
    while (j < n) memcpy(t + k++ * sz, a + j++ * sz, sz);
    memcpy(a, t, n * sz);
}
int plat_sort_stable(void *base, size_t n, size_t size, int (*cmp)(const void *, const void *)) {
    uint8_t *t = malloc(n * size ? n * size : 1); if (!t) return -1;
    msort(base, t, n, size, cmp); free(t); return 0;
}
