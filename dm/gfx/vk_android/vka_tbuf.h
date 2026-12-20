// PEANUTS: how a buffer texture bound to a texel buffer slot is read (vka_draw.c tbuf_view), as pure logic, free of Android and Vulkan so a unit test on Linux can check
// it (dm/host/tests/t_android_tbuf.c).
// A read-only buffer texture of up to 1 MiB is read through a copy of the CPU's bytes taken when its draw or dispatch is recorded (DM_VK_TBUF_COPY: the game may refill
// the buffer for its next frame before the GPU has drawn this one). That copy is wrong for a buffer the GPU itself writes earlier in the same work: the CPU sees those
// bytes only once the submission is done, so the copy holds the frame before's, or what the memory held last. Final Fantasy Resonance (AYN Thor, Adreno 740, Turnip):
// the particle system's instance counts are cleared and counted by compute dispatches through storage texel buffers, and the dispatch that turns them into indirect
// draw arguments (544e80ec57b3a10b) read them through such a copy: in a scene's first frame it held leftover memory, the draws got a huge instance count and the GPU
// timed out in 40-50 % of the loads (0 in 12 with DM_VK_TBUF_COPY=0).
// So a store through a storage texel buffer is kept as a GPU write of that range (vka_tex.c vka_tex_gw_tbuf: an opaque write, flagged), and while such a write is not
// done (its submission has not completed: vka_tbuf_gw_pending) a read-only texel buffer over the range is not read through the CPU's copy (DM_VK_TBUF_GW, default 1):
//   - viewed where it is, when the device can view it there (placed memory, the offset a multiple of minTexelBufferOffsetAlignment: 64 on Adreno);
//   - else, outside a draw pass (a dispatch), through a copy the GPU makes before the dispatch (vkCmdCopyBuffer into scratch memory, a full barrier before the first
//     copy and one after the last), which sees what the work recorded before it wrote;
//   - else (a draw: no copy can be recorded inside its pass) through the CPU's copy as before, noted.
// Only stores through storage texel buffers count, not every opaque write: a storage buffer bound without a size is marked over the device's whole storage range, which
// would take the CPU's copy away from buffers the CPU does write (the case the copy was made for). PEANUTS: a storage buffer bound with a size of its own is a real range, and
// its stores count as well, for every game (vka_tbuf_sb_tb; DM_VK_SB_GW=0, live, turns it off for a diagnostic run): Hyrule Warriors: Age of
// Calamity's clustered lighting stores its light list (a buffer texture of 4 MB, read by the lit draws through an image binding) from a dispatch through such a
// buffer. Read as the row image of the CPU's bytes in the same submission, it held leftover memory in the save menu's first frame, the per-cluster light counts in it
// ran up to 65,535 and the GPU timed out (AYN Thor, Turnip, 60 fps, on dev: 7 of 12 entries to the menu before, 0 of 12 with it); Fire Emblem: Three Houses' light
// lists, the same engine, drew black screen tiles. It was the profile key sb_gw for those two games first; the key no longer changes anything.
#ifndef VKA_TBUF_H
#define VKA_TBUF_H
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum { VKTB_NONE, VKTB_PLACE, VKTB_CPU, VKTB_GPU };   // an empty texel buffer; a view of guest memory; a view of the CPU's copy; a view of a copy the GPU makes
#define VKTB_COPY_MAX (1u << 20)                      // the largest buffer read through a copy where it could be viewed in place

// One GPU write as the tracker keeps it (vka_tex.c gw_t): [lo, hi), its submission's fence (0: the submission being recorded), tb: a storage texel buffer's stores.
// 1 = it is such a write, overlaps [a, b) and is not done (done: the newest completed fence)
static inline int vka_tbuf_gw_pending(uint64_t lo, uint64_t hi, uint64_t fence, int tb, uint64_t a, uint64_t b, uint64_t done) {
    return tb && (!fence || fence > done) && lo < b && hi > a;
}
// PEANUTS: a storage buffer binding the shader may store into (vka_draw.c bind_sets): 1 = its stores are kept as a storage texel buffer's (counted by vka_tbuf_gw_pending).
// size: the binding's own size (0: bound to the end of its chunk, marked over the device's whole storage range); sw: DM_VK_SB_GW, else 1
static inline int vka_tbuf_sb_tb(uint64_t size, int sw) { return sw && size != 0; }
// storage: a storage texel buffer binding; placed: all of it is in placed guest memory; aligned: its offset there is one the device can view; copy_sw: DM_VK_TBUF_COPY;
// gw: DM_VK_TBUF_GW is on and a storage texel buffer's write over it is pending; in_pass: a draw pass is open (or the writes are only being built for one)
static inline int vka_tbuf_path(int storage, uint64_t bytes, int placed, int aligned, int copy_sw, int gw, int in_pass) {
    int viewable = placed && aligned, copyable = !storage && bytes && bytes <= VKTB_COPY_MAX;
    if (copyable && gw) return viewable ? VKTB_PLACE : placed && !in_pass ? VKTB_GPU : VKTB_CPU;
    if (copyable && (!viewable || copy_sw)) return VKTB_CPU;
    if (viewable) return VKTB_PLACE;
    // PEANUTS: a read-only buffer over 1 MiB that cannot be viewed (it spans two neighbouring pools placed apart, or is outside placed memory) is read through the CPU's
    // copy as well, kept once per submission (vka_draw.c g_tbc), instead of as an empty texel buffer: models drawn from a 2 MiB buffer texture over two pools were invisible (#2730)
    return !storage && bytes ? VKTB_CPU : VKTB_NONE;
}

// ---- A buffer texture read through an image binding (vka_draw.c tbuf_img_gpu): this fork's row image of the CPU's bytes, or upstream's copy the GPU makes
// (vka_tbuf.c). 1 = upstream's copy: only while a storage texel buffer's stores over the range are pending (gw, as above), and only when the copy can be made and
// read: switches (DM_VK_TBUF, DM_VK_TBUF_GW), shape (1D or 2D rows), cls (the format's numeric class is the binding's: the copy's view has no class twin), fits (an
// image the device takes), placed (all of it in placed guest memory), grid (its offset there a multiple of the texel size)
static inline int vka_tbuf_img_choice(int switches, int shape, int cls, int fits, int gw, int placed, int grid) {
    return switches && gw && shape && cls && fits && placed && grid;
}
// The answers of one draw or dispatch, by texture ID and shape. A draw asks two or three times for a binding (whether its images are to be made, making them,
// binding them), and a store the draw's own earlier binding records changes what the tracker says in between: the first answer holds for the draw. fresh: the
// copy was made, or found made this frame and not written over since, when the draw's images were made; only then is it bound (an older copy is another frame's
// bytes). A full memo answers the row image for what it cannot hold
enum { VKTB_MEMO_N = 64 };
typedef struct { int n; struct { int tid; uint8_t dim, gpu, fresh; } e[VKTB_MEMO_N]; } vktb_memo;
static inline void vktb_memo_reset(vktb_memo *m) { m->n = 0; }
static inline int vktb_memo_find(const vktb_memo *m, int tid, uint8_t dim) {
    for (int i = 0; i < m->n; i++) if (m->e[i].tid == tid && m->e[i].dim == dim) return i;
    return -1;
}
static inline int vktb_memo_put(vktb_memo *m, int tid, uint8_t dim, int gpu) {   // the entry's index, -1 when the memo is full
    if (m->n == VKTB_MEMO_N) return -1;
    m->e[m->n].tid = tid; m->e[m->n].dim = dim; m->e[m->n].gpu = (uint8_t)(gpu != 0); m->e[m->n].fresh = 0;
    return m->n++;
}
static inline void vktb_memo_fresh(vktb_memo *m, int tid, uint8_t dim) { int i = vktb_memo_find(m, tid, dim); if (i >= 0 && m->e[i].gpu) m->e[i].fresh = 1; }
static inline int vktb_memo_bind_gpu(const vktb_memo *m, int tid, uint8_t dim) { int i = vktb_memo_find(m, tid, dim); return i >= 0 && m->e[i].gpu && m->e[i].fresh; }
// PEANUTS: A copy of the CPU's bytes kept for the submission (vka_draw.c g_tbc) may be bound again only in the submission that made it: its scratch memory retires with that
// submission's fence. sub: a count of the submissions recorded (vka_draw_sub_begin), not vka_fence_last() + 1, which stays the same over the submissions whose fences
// the worker reserved ahead (Hogwarts Legacy: three a frame; a copy of the first was bound in the next two from memory handed out again: plants and ground black for single frames)
static inline int vka_tbuf_copy_live(uint64_t made_sub, uint64_t cur_sub) { return made_sub == cur_sub; }
// Static texel buffers (DM_VK_TBUF_STATIC, default 1, 0 the old copies; vka_draw.c tbuf_static): a read-only texel buffer the CPU no longer writes is viewed in place instead of copied
// for every submission. The copy (DM_VK_TBUF_COPY) is there for buffers the game refills for its next frame while the GPU still reads this one (Octopath Traveler 0's
// boost particles); Hogwarts Legacy binds over 1,600 static skinning buffers a frame, whose copies cost 4-5 ms of replay CPU (a profile can still force in-place views with tbuf_copy off).
// Each copied range is watched with the dirty tracker (nvn_dirty.c: its pages write-protected, a CPU write stamps them): a range with no CPU write over VKTS_QUIET
// submissions in a row is static and viewed in place; a CPU write seen after that sends it back to copies for good (the worst case is that one write racing one frame
// the GPU reads); a range written VKTS_WRITES times while watched is refilled, copied for good and no longer protected (no page faults for the game's refills)
enum { VKTS_WATCH, VKTS_STATIC, VKTS_DYNAMIC };
#define VKTS_QUIET 8
#define VKTS_WRITES 4
// gseq: the GPU writes' sequence number at its last binding (vka_tex.c vka_tex_gw_seq): a GPU write recorded since then over the range counts as a write (vka_draw.c tbuf_static)
typedef struct { uint64_t addr, n, stamp, sub, gseq; uint16_t quiet; uint8_t writes, state; } vktb_static;
// A range seen for the first time in submission sub: watched from now on. 1 = the caller stamps it and protects its pages
static inline int vktb_static_start(vktb_static *e, uint64_t addr, uint64_t n, uint64_t sub) {
    e->addr = addr; e->n = n; e->stamp = 0; e->sub = sub; e->gseq = 0; e->quiet = 0; e->writes = 0; e->state = VKTS_WATCH;
    return 1;
}
// The range bound again in submission sub; wrote: the CPU wrote it since its stamp (nvn_dirty_since; an untracked range counts as written). Looked at once a submission:
// later bindings in the same submission take the same answer, unless gpu: a GPU write (a buffer copy, fill, inline update or store recorded since the last look, or an
// inline update deferred and not yet in guest memory) is over the range, which counts as a write at once: the view in place would read the bytes before it, or before
// it lands. 1 = view it in place. *protect = 1: the caller stamps it again and protects its pages
static inline int vktb_static_step2(vktb_static *e, uint64_t sub, int wrote, int gpu, int *protect) {
    *protect = 0;
    if (e->sub == sub && !gpu) return e->state == VKTS_STATIC;
    e->sub = sub; wrote |= gpu;
    switch (e->state) {
    case VKTS_STATIC: if (wrote) { e->state = VKTS_DYNAMIC; return 0; } return 1;
    case VKTS_WATCH:
        if (wrote) { e->quiet = 0; if (++e->writes >= VKTS_WRITES) { e->state = VKTS_DYNAMIC; return 0; } *protect = 1; return 0; }
        if (++e->quiet >= VKTS_QUIET) { e->state = VKTS_STATIC; return 1; }
        return 0;
    default: return 0;
    }
}
static inline int vktb_static_step(vktb_static *e, uint64_t sub, int wrote, int *protect) { return vktb_static_step2(e, sub, wrote, 0, protect); }
// The table of watched ranges (the recording thread's; open addressing by address and size, linear probing). A game that binds texel buffers sub-allocated from a ring
// (a new address every frame) would fill it for the session with ranges seen once, after which no new range was watched (copied as before for good). When it is full,
// the table is rebuilt (at most once a submission) without the ranges not looked at in VKTS_STALE submissions, and without the refilled ones (VKTS_DYNAMIC: copied in any
// case; one seen again is watched again, copied meanwhile). A range dropped while its pages are protected costs at most one page fault each, which unprotects them
enum { VKTS_STALE = 64 };
typedef struct { vktb_static *e; uint32_t cap, max, n; uint64_t rebuilt_sub, full, rebuilds, dropped; } vktb_stable;
static inline uint32_t vktb_static_hash(uint64_t addr, uint64_t n, uint32_t cap) { return (uint32_t)(((addr ^ (n << 24)) * 0x9e3779b97f4a7c15ull) >> 32) & (cap - 1); }   // (cap: a power of two)
static inline vktb_static *vktb_static_slot(vktb_stable *t, uint64_t addr, uint64_t n) {   // the entry of (addr, n) or the empty slot it would take; NULL: neither (no empty slot)
    uint32_t h = vktb_static_hash(addr, n, t->cap);
    for (uint32_t step = 0; step < t->cap; step++) { vktb_static *e = &t->e[(h + step) & (t->cap - 1)]; if (!e->n || (e->addr == addr && e->n == n)) return e; }
    return NULL;
}
// Drops the stale and refilled ranges, keeps the others: the ranges left. 0 = no memory to rebuild with (nothing changed)
static inline int vktb_static_rebuild(vktb_stable *t, uint64_t sub) {
    vktb_static *old = (vktb_static *)malloc((size_t)t->cap * sizeof *old);
    if (!old) return 0;
    memcpy(old, t->e, (size_t)t->cap * sizeof *old); memset(t->e, 0, (size_t)t->cap * sizeof *old);
    uint32_t n = 0;
    for (uint32_t i = 0; i < t->cap; i++) {
        const vktb_static *o = &old[i];
        if (!o->n) continue;
        if (o->state == VKTS_DYNAMIC || sub - o->sub > VKTS_STALE) { t->dropped++; continue; }
        *vktb_static_slot(t, o->addr, o->n) = *o; n++;
    }
    free(old); t->n = n; t->rebuilds++;
    return 1;
}
// The entry of (addr, n) bound in submission sub: found (*fresh 0), or a new one watched from now on (*fresh 1: the caller stamps it and protects its pages, as
// vktb_static_start says), or NULL: the table is full of ranges looked at lately (not watched: copied as before; counted in full)
static inline vktb_static *vktb_static_get(vktb_stable *t, uint64_t addr, uint64_t n, uint64_t sub, int *fresh) {
    *fresh = 0;
    vktb_static *e = vktb_static_slot(t, addr, n);
    if (e && e->n) return e;
    if (t->n >= t->max) {
        if (t->rebuilt_sub == sub || !vktb_static_rebuild(t, sub) || t->n >= t->max) { t->rebuilt_sub = sub; t->full++; return NULL; }
        t->rebuilt_sub = sub;
        e = vktb_static_slot(t, addr, n);
    }
    if (!e) { t->full++; return NULL; }
    *fresh = vktb_static_start(e, addr, n, sub); t->n++;
    return e;
}
#endif
