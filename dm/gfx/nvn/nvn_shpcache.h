// The shader-code pool lookup's remembered answers (hle_nvn.c shp_find): each thread keeps the pool a range hit, or the gap between two pools a range fell in, each
// with the table's sequence count then. While the count is the same (no Initialize or Finalize of a shader-code pool since), a range inside that pool or gap has the
// same answer without the search. 64 answers, one slot per 64 KB of address (direct-mapped). Free of NVN and of locks, so dm/host/tests/t_nvn_shpcache.c can check it
#ifndef NVN_SHPCACHE_H
#define NVN_SHPCACHE_H
#include <stdint.h>

enum { SHPC_N = 64 };
typedef struct { uint64_t lo, hi; uint32_t seq, hit; } shpc_slot;   // zeroed: lo = hi = 0 holds no range
static inline shpc_slot *shpc_of(shpc_slot *t, uint64_t a) { return &t[(a >> 16) & (SHPC_N - 1)]; }
// The remembered answer for [a, e) at table count seq: 1 a pool (its range in *lo, *hi), 0 none, -1 not remembered
static inline int shpc_get(shpc_slot *t, uint32_t seq, uint64_t a, uint64_t e, uint64_t *lo, uint64_t *hi) {
    const shpc_slot *m = shpc_of(t, a);
    if (m->seq != seq || a < m->lo || e > m->hi) return -1;
    if (m->hit) { *lo = m->lo; *hi = m->hi; }
    return (int)m->hit;
}
// A search's answer for a range from a, at table count seq. A hit: the pool [l, h), for ranges inside it (the next pool starts at h or later, so it stays the last
// one before their end). A miss: the gap from the end of the last pool before the range (gap_lo; 0: none) to the next pool's start (gap_hi; UINT64_MAX: none)
static inline void shpc_put(shpc_slot *t, uint32_t seq, uint64_t a, int hit, uint64_t l, uint64_t h, uint64_t gap_lo, uint64_t gap_hi) {
    shpc_slot *m = shpc_of(t, a);
    if (hit) { m->lo = l; m->hi = h; } else { m->lo = gap_lo; m->hi = gap_hi; }
    m->hit = (uint32_t)!!hit; m->seq = seq;
}
#endif
