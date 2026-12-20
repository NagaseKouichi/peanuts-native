// PEANUTS: an address index over an array of [lo, hi) spans (vka_tex.c g_gw, the GPU writes into guest memory not yet done), so a lookup of a range visits the entries
// near it instead of the whole array. Each 2^shift-byte cell holds the array positions of the spans that touch it; a span over max_cells cells or more (or an empty one) is
// kept in a list every lookup returns. Positions are the array's: the caller removes a position before its entry moves or changes its range, and inserts it again after.
// A lookup marks its candidates (every overlapping entry, and maybe others) in a bitset over the array, so the caller walks them in array order, oldest or newest first,
// and tests each as it tested every entry before. Not thread safe: the caller's lock covers it.
// Header only: dm/host/tests/t_android_spanix.c checks the lookups against the linear scans they replace
#ifndef VKA_SPANIX_H
#define VKA_SPANIX_H
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define VKSX_FREE UINT64_MAX   // a free slot of the cell table (its position list is kept for the next cell that takes the slot)
typedef struct { uint64_t cell; uint32_t *pos; uint32_t n, cap; } vksx_cell;
// all: an allocation failed; every lookup marks every position until vksx_clear
typedef struct { unsigned shift; uint32_t max_cells; vksx_cell *t; uint32_t tcap, tn; uint32_t *wide; uint32_t nwide, wcap; int all; } vksx;

static inline int vksx_push(uint32_t **v, uint32_t *n, uint32_t *cap, uint32_t x) {
    if (*n == *cap) { uint32_t c = *cap ? 2 * *cap : 8; uint32_t *p = realloc(*v, (size_t)c * sizeof *p); if (!p) return 0; *v = p; *cap = c; }
    (*v)[(*n)++] = x;
    return 1;
}
static inline void vksx_drop(uint32_t *v, uint32_t *n, uint32_t x) { for (uint32_t k = *n; k-- > 0;) if (v[k] == x) { v[k] = v[--*n]; return; } }
static inline uint32_t vksx_hash(uint64_t c, uint32_t tcap) { return (uint32_t)((c * 0x9E3779B97F4A7C15ull) >> 32) & (tcap - 1); }
static inline vksx_cell *vksx_find(const vksx *ix, uint64_t c) {   // the cell's slot, NULL when it has none (the table is at most half full: a free slot ends the probe)
    if (!ix->tcap) return NULL;
    for (uint32_t h = vksx_hash(c, ix->tcap);; h = (h + 1) & (ix->tcap - 1)) {
        if (ix->t[h].cell == c) return &ix->t[h];
        if (ix->t[h].cell == VKSX_FREE) return NULL;
    }
}
static inline int vksx_grow(vksx *ix) {   // the table doubled; cells with no position left are dropped
    uint32_t cap = ix->tcap ? 2 * ix->tcap : 64, tn = 0;
    vksx_cell *t = malloc((size_t)cap * sizeof *t);
    if (!t) return 0;
    for (uint32_t i = 0; i < cap; i++) t[i] = (vksx_cell){VKSX_FREE, NULL, 0, 0};
    for (uint32_t i = 0; i < ix->tcap; i++) {
        vksx_cell *s = &ix->t[i];
        if (s->cell == VKSX_FREE || !s->n) { free(s->pos); continue; }
        uint32_t h = vksx_hash(s->cell, cap);
        while (t[h].cell != VKSX_FREE) h = (h + 1) & (cap - 1);
        t[h] = *s; tn++;
    }
    free(ix->t); ix->t = t; ix->tcap = cap; ix->tn = tn;
    return 1;
}
static inline vksx_cell *vksx_slot(vksx *ix, uint64_t c) {   // the cell's slot, made when it has none; NULL when out of memory
    vksx_cell *s = vksx_find(ix, c);
    if (s) return s;
    if (2 * (ix->tn + 1) > ix->tcap && !vksx_grow(ix)) return NULL;
    uint32_t h = vksx_hash(c, ix->tcap);
    while (ix->t[h].cell != VKSX_FREE) h = (h + 1) & (ix->tcap - 1);
    ix->t[h].cell = c; ix->t[h].n = 0; ix->tn++;
    return &ix->t[h];
}
static inline int vksx_cells(const vksx *ix, uint64_t lo, uint64_t hi, uint64_t *c0, uint64_t *c1) {   // 1: [lo, hi) is kept in cells c0..c1; 0: in the wide list
    if (hi <= lo) return 0;
    *c0 = lo >> ix->shift; *c1 = (hi - 1) >> ix->shift;
    return *c1 - *c0 < ix->max_cells;
}
static inline void vksx_insert(vksx *ix, uint32_t i, uint64_t lo, uint64_t hi) {
    uint64_t c0, c1;
    if (!vksx_cells(ix, lo, hi, &c0, &c1)) { if (!vksx_push(&ix->wide, &ix->nwide, &ix->wcap, i)) ix->all = 1; return; }
    for (uint64_t c = c0; c <= c1; c++) { vksx_cell *s = vksx_slot(ix, c); if (!s || !vksx_push(&s->pos, &s->n, &s->cap, i)) ix->all = 1; }
}
static inline void vksx_remove(vksx *ix, uint32_t i, uint64_t lo, uint64_t hi) {   // position i, inserted with the same range
    uint64_t c0, c1;
    if (!vksx_cells(ix, lo, hi, &c0, &c1)) { vksx_drop(ix->wide, &ix->nwide, i); return; }
    for (uint64_t c = c0; c <= c1; c++) { vksx_cell *s = vksx_find(ix, c); if (s) vksx_drop(s->pos, &s->n, i); }
}
static inline void vksx_clear(vksx *ix) {
    for (uint32_t i = 0; i < ix->tcap; i++) { ix->t[i].cell = VKSX_FREE; ix->t[i].n = 0; }
    ix->tn = ix->nwide = 0; ix->all = 0;
}
static inline void vksx_free(vksx *ix) {
    for (uint32_t i = 0; i < ix->tcap; i++) free(ix->t[i].pos);
    free(ix->t); free(ix->wide);
    ix->t = NULL; ix->wide = NULL; ix->tcap = ix->tn = ix->nwide = ix->wcap = 0; ix->all = 0;
}
// Marks in bits ((n + 63) / 64 words) every position of 0..n whose span may overlap [a, b). Every position is marked when the index cannot tell (an empty or wrapped range,
// a failed allocation) and when the candidates are a quarter of n or more: walking the whole array then costs no more than walking them. A range wider than the table
// (all of memory) walks the table's cells instead of the range's
static inline void vksx_query(const vksx *ix, uint64_t a, uint64_t b, uint32_t n, uint64_t *bits) {
    uint32_t nw = (n + 63) / 64;
    if (nw) memset(bits, 0, (size_t)nw * sizeof *bits);
    uint64_t k = ix->nwide;
    if (b > a && !ix->all) {
        uint64_t c0 = a >> ix->shift, c1 = (b - 1) >> ix->shift;
        for (uint32_t j = 0; j < ix->nwide; j++) if (ix->wide[j] < n) bits[ix->wide[j] >> 6] |= 1ull << (ix->wide[j] & 63);
        if (c1 - c0 >= ix->tcap) {
            for (uint32_t s = 0; s < ix->tcap; s++) {
                const vksx_cell *x = &ix->t[s];
                if (x->cell == VKSX_FREE || x->cell < c0 || x->cell > c1) continue;
                for (uint32_t j = 0; j < x->n; j++) if (x->pos[j] < n) bits[x->pos[j] >> 6] |= 1ull << (x->pos[j] & 63);
                k += x->n;
            }
        } else {
            for (uint64_t c = c0; c <= c1; c++) {
                const vksx_cell *x = vksx_find(ix, c);
                if (!x) continue;
                for (uint32_t j = 0; j < x->n; j++) if (x->pos[j] < n) bits[x->pos[j] >> 6] |= 1ull << (x->pos[j] & 63);
                k += x->n;
            }
        }
        if (4 * k < n) return;
    }
    for (uint32_t w = 0; w < nw; w++) bits[w] = ~0ull;
    if (n & 63) bits[nw - 1] = (1ull << (n & 63)) - 1;
}
static inline int vksx_next(const uint64_t *bits, int n, int i) {   // the first marked position in [i, n), -1 when none
    if (i < 0) i = 0;
    while (i < n) {
        uint64_t w = bits[i >> 6] >> (i & 63);
        if (w) { i += __builtin_ctzll(w); return i < n ? i : -1; }
        i = (i | 63) + 1;
    }
    return -1;
}
static inline int vksx_prev(const uint64_t *bits, int i) {   // the last marked position in [0, i], -1 when none
    while (i >= 0) {
        uint64_t w = bits[i >> 6] << (63 - (i & 63));
        if (w) return i - __builtin_clzll(w);
        i = (i & ~63) - 1;
    }
    return -1;
}

// The bytes a walk newest first has covered so far: sorted, disjoint, merged ranges (touching ones too)
typedef struct { uint64_t (*r)[2]; uint32_t n, cap; } vksx_cover;
static inline int vksx_cover_add(vksx_cover *c, uint64_t lo, uint64_t hi) {   // 0 when out of memory (c unchanged)
    uint32_t s = 0, e;
    while (s < c->n && c->r[s][1] < lo) s++;
    for (e = s; e < c->n && c->r[e][0] <= hi; e++) { if (c->r[e][0] < lo) lo = c->r[e][0]; if (c->r[e][1] > hi) hi = c->r[e][1]; }
    if (s == e) {
        if (c->n == c->cap) { uint32_t m = c->cap ? 2 * c->cap : 16; void *p = realloc(c->r, (size_t)m * sizeof *c->r); if (!p) return 0; c->r = p; c->cap = m; }
        memmove(c->r + s + 1, c->r + s, (size_t)(c->n - s) * sizeof *c->r); c->n++;
    } else {
        memmove(c->r + s + 1, c->r + e, (size_t)(c->n - e) * sizeof *c->r); c->n -= e - s - 1;
    }
    c->r[s][0] = lo; c->r[s][1] = hi;
    return 1;
}
static inline int vksx_covers(const vksx_cover *c, uint64_t lo, uint64_t hi) {   // 1: [lo, hi) lies in one of the ranges
    for (uint32_t i = 0; i < c->n && c->r[i][0] <= lo; i++) if (c->r[i][1] >= hi) return 1;
    return 0;
}
// The next piece of [*lo, hi) none of the ranges covers: 1 with it in [*lo, *q), 0 when none is left. Walk with for (p = lo; vksx_uncovered(c, &p, hi, &q); p = q)
static inline int vksx_uncovered(const vksx_cover *c, uint64_t *lo, uint64_t hi, uint64_t *q) {
    uint32_t i = 0;
    for (; i < c->n && c->r[i][0] <= *lo; i++) if (c->r[i][1] > *lo) *lo = c->r[i][1];
    if (*lo >= hi) return 0;
    *q = i < c->n && c->r[i][0] < hi ? c->r[i][0] : hi;
    return 1;
}
#endif
