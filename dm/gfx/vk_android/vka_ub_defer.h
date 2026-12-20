// PEANUTS: deferred inline uniform buffer updates (coalescing, overlap test, and CPU shadow apply), pure C with no Vulkan dependency.
// Used by dm/gfx/vk_android/vka_draw.c (vka_rp_ub_defer, ub_overlaps, ub_apply) and checked by dm/host/tests/t_android_ubdefer.c.
#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum { VKA_UB_MAX = 256 };

typedef struct {
    uint64_t dst, n, cap;
    uint8_t *data;
} vka_ub_ent;

// PEANUTS: deferred uniform updates keep several shadows (vka_ub_defer.h)
// Shadows already built for a uniform buffer binding (vka_draw.c ubo_desc keeps the scratch span of memo slot i in its own array): a slot stays good while no changed update
// since it was made touched its range (the update log) and no other write to guest memory was recorded (the caller's `other` count)
// m_hash (the caller sets it, DM_VK_UBM_HASH): the slot is a hash of the key, one probe (DOOM Eternal binds ~6,900 copied uniform ranges a frame; the 8 round-robin slots
// missed most of them, and each miss is a scratch copy); 0: the first VKA_UBM_SCAN slots, scanned and reused oldest first. A slot is current only for the epoch it was made
// in (valid == m_epoch + 1), so a flush is one increment instead of a sweep of every slot
enum { VKA_UBM_N = 512, VKA_UBM_SCAN = 8, VKA_UBL_N = 128 };
typedef struct {
    int n;
    uint64_t lo, hi;
    // PEANUTS: deferred uniform updates keep several shadows (vka_ub_defer.h)
    uint64_t seq;                                         // changed updates so far (never reset): the update log's clock
    struct { uint64_t lo, hi; } log[VKA_UBL_N];           // update number s (1 based) is log[s % VKA_UBL_N]
    struct { uint64_t addr, size, seq, other, valid; int clean; } m[VKA_UBM_N];   // PEANUTS: clean: the shadow was read with every pending write known (vka_ub_memo_prev)
    int m_next, m_hash;
    uint64_t m_epoch;
    vka_ub_ent e[VKA_UB_MAX];
} vka_ub_q;

// PEANUTS: deferred uniform updates keep several shadows (vka_ub_defer.h)
static inline void vka_ub_memo_clear(vka_ub_q *q) {
    q->m_epoch++;
}
static inline int vka_ub_memo_slot(uint64_t addr, uint64_t size, uint64_t other) {
    return (int)((addr ^ (size << 24 | size >> 40) ^ (other << 48 | other >> 16)) * 0x9E3779B97F4A7C15ull >> 55);   // (55: the top 9 bits, VKA_UBM_N slots)
}

static inline void vka_ub_reset(vka_ub_q *q) {
    q->n = 0;
    q->lo = 0;
    q->hi = 0;
    // PEANUTS: deferred uniform updates keep several shadows (vka_ub_defer.h)
    vka_ub_memo_clear(q);
}

// Did a changed update after number `since` touch [addr, addr + size)? (Too many since to look at: yes.)
static inline int vka_ub_touched_since(const vka_ub_q *q, uint64_t since, uint64_t addr, uint64_t size) {
    if (q->seq - since > VKA_UBL_N) return 1;
    uint64_t b = size <= UINT64_MAX - addr ? addr + size : UINT64_MAX;
    for (uint64_t s = since + 1; s <= q->seq; s++) {
        if (q->log[s % VKA_UBL_N].lo < b && addr < q->log[s % VKA_UBL_N].hi) return 1;
    }
    return 0;
}

// The memo slot holding the shadow of exactly [addr, addr + size) that is still current, or -1
static inline int vka_ub_memo_find(const vka_ub_q *q, uint64_t addr, uint64_t size, uint64_t other) {
    int i0 = q->m_hash ? vka_ub_memo_slot(addr, size, other) : 0, n = q->m_hash ? 1 : VKA_UBM_SCAN;
    for (int i = i0; i < i0 + n; i++) {
        if (q->m[i].valid == q->m_epoch + 1 && q->m[i].addr == addr && q->m[i].size == size && q->m[i].other == other && !vka_ub_touched_since(q, q->m[i].seq, addr, size)) return i;
    }
    return -1;
}

// A slot for a shadow made now (the key's, or the oldest one's), already marked current
static inline int vka_ub_memo_put(vka_ub_q *q, uint64_t addr, uint64_t size, uint64_t other) {
    int i = q->m_hash ? vka_ub_memo_slot(addr, size, other) : q->m_next;
    if (!q->m_hash) q->m_next = (i + 1) % VKA_UBM_SCAN;
    q->m[i].addr = addr; q->m[i].size = size; q->m[i].seq = q->seq; q->m[i].other = other; q->m[i].valid = q->m_epoch + 1; q->m[i].clean = 0;
    return i;
}

// PEANUTS: incremental shadows (vka_draw.c ubo_desc, DM_VK_UB_INC). The newest clean slot of exactly [addr, addr + size) made with this `other` count, whether or not an
// update touched its range since, or -1. Its shadow plus the queue's updates over the range (vka_ub_apply) is the range as the GPU will see it now: since it was made no
// other write was recorded, and every update since is in the queue, which holds each updated byte's newest value (the same assumption the memo makes: the CPU does not
// write a range that inline updates are deferred over while the pass is open). A clean slot also says the range has no pending opaque write or copy over it (ub_hazard)
static inline int vka_ub_memo_prev(const vka_ub_q *q, uint64_t addr, uint64_t size, uint64_t other) {
    int best = -1, i0 = q->m_hash ? vka_ub_memo_slot(addr, size, other) : 0, n = q->m_hash ? 1 : VKA_UBM_SCAN;   // (hashed: the key's one slot)
    for (int i = i0; i < i0 + n; i++) {
        if (q->m[i].valid != q->m_epoch + 1 || !q->m[i].clean || q->m[i].addr != addr || q->m[i].size != size || q->m[i].other != other) continue;
        if (best < 0 || q->m[i].seq > q->m[best].seq) best = i;
    }
    return best;
}

static inline void vka_ub_free(vka_ub_q *q) {
    for (int i = 0; i < VKA_UB_MAX; i++) free(q->e[i].data);
    memset(q, 0, sizeof *q);
}

static inline int vka_ub_overlaps(const vka_ub_q *q, uint64_t addr, uint64_t size) {
    uint64_t b = size <= UINT64_MAX - addr ? addr + size : UINT64_MAX;   // PEANUTS: bounded draw ranges
    if (!q->n || !size || b <= q->lo || addr >= q->hi) return 0;
    for (int i = 0; i < q->n; i++) {
        if (q->e[i].dst < b && addr < q->e[i].dst + q->e[i].n) return 1;
    }
    return 0;
}

static inline void vka_ub_apply(const vka_ub_q *q, uint64_t addr, void *out, size_t size) {
    uint64_t b = size <= UINT64_MAX - addr ? addr + (uint64_t)size : UINT64_MAX;
    if (!q->n || !size || b <= q->lo || addr >= q->hi) return;
    uint8_t *c = (uint8_t *)out;
    for (int i = 0; i < q->n; i++) {
        uint64_t lo = q->e[i].dst > addr ? q->e[i].dst : addr;
        uint64_t hi = q->e[i].dst + q->e[i].n < b ? q->e[i].dst + q->e[i].n : b;
        if (lo < hi) memcpy(c + (lo - addr), q->e[i].data + (lo - q->e[i].dst), (size_t)(hi - lo));
    }
}

// Coalesce an inline update [dst, dst + n) into q, preserving write order.
// Returns 1 if kept (setting *changed = 1 if bytes or bounds changed, 0 if an identical repeat was skipped), 0 if q is full or allocation failed.
static inline int vka_ub_defer(vka_ub_q *q, uint64_t dst, uint64_t n, const void *data, int *changed) {
    if (changed) *changed = 0;
    if (!n || dst > UINT64_MAX - n) return 0;
    uint64_t end = dst + n;
    int slot = -1;
    for (int i = q->n - 1; i >= 0; i--) {
        uint64_t lo = q->e[i].dst, hi = lo + q->e[i].n;
        if (lo <= dst && end <= hi) {
            if (!memcmp(q->e[i].data + (dst - lo), data, (size_t)n)) return 1;
            slot = i;
            break;
        }
        if (lo <= end && dst <= hi) {
            slot = i;
            break;
        }
    }
    if (slot >= 0) {
        uint64_t lo = q->e[slot].dst, hi = lo + q->e[slot].n;
        uint64_t new_lo = dst < lo ? dst : lo, new_hi = end > hi ? end : hi;
        uint64_t need = new_hi - new_lo;
        if (need > q->e[slot].cap) {
            uint64_t nc = need < 256 ? 256 : need * 2;
            uint8_t *p = (uint8_t *)realloc(q->e[slot].data, (size_t)nc);
            if (!p) return 0;
            q->e[slot].data = p;
            q->e[slot].cap = nc;
        }
        if (new_lo < lo) memmove(q->e[slot].data + (lo - new_lo), q->e[slot].data, (size_t)(hi - lo));
        q->e[slot].dst = new_lo;
        memcpy(q->e[slot].data + (dst - new_lo), data, (size_t)n);
        q->e[slot].n = need;
        if (new_lo < q->lo) q->lo = new_lo;
        if (new_hi > q->hi) q->hi = new_hi;
    } else {
        if (q->n == VKA_UB_MAX) return 0;
        int i = q->n;
        if (n > q->e[i].cap) {
            uint64_t nc = n < 256 ? 256 : n * 2;
            uint8_t *p = (uint8_t *)realloc(q->e[i].data, (size_t)nc);
            if (!p) return 0;
            q->e[i].data = p;
            q->e[i].cap = nc;
        }
        memcpy(q->e[i].data, data, (size_t)n);
        q->e[i].dst = dst;
        q->e[i].n = n;
        if (!q->n) {
            q->lo = dst;
            q->hi = end;
        } else {
            if (dst < q->lo) q->lo = dst;
            if (end > q->hi) q->hi = end;
        }
        q->n++;
    }
    // PEANUTS: deferred uniform updates keep several shadows (vka_ub_defer.h)
    q->seq++;
    q->log[q->seq % VKA_UBL_N].lo = dst;
    q->log[q->seq % VKA_UBL_N].hi = end;
    if (changed) *changed = 1;
    return 1;
}
