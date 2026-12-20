// The shader-code pool lookup's remembered answers (dm/gfx/nvn/nvn_shpcache.h) against a plain search: random tables of pools that do not overlap, random
// ranges in and around them, the table changed (and its count moved on) now and then
#include <stdio.h>
#include <stdlib.h>
#include "../../gfx/nvn/nvn_shpcache.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

enum { NP = 40 };
static uint64_t P_lo[NP], P_hi[NP]; static int np;
static uint64_t rnd(void) { return ((uint64_t)rand() << 31) ^ (uint64_t)rand(); }
static void table(void) {   // sorted, not overlapping, sizes from 4 KB to 8 MB, gaps from 0 to 16 MB
    np = 1 + rand() % NP; uint64_t a = 0x80000000ull + (rnd() % 0x1000000);
    for (int i = 0; i < np; i++) { P_lo[i] = a; P_hi[i] = a + 0x1000 + rnd() % 0x800000; a = P_hi[i] + (rand() % 4 ? rnd() % 0x1000000 : 0); }
}
// hle_nvn.c shp_find's search: the last pool starting before e, hit when it ends after a; the gap's ends for a miss
static int search(uint64_t a, uint64_t e, uint64_t *l, uint64_t *h, uint64_t *glo, uint64_t *ghi) {
    int i = -1; for (int k = 0; k < np; k++) if (P_lo[k] < e) i = k;
    *glo = 0; *ghi = i + 1 < np ? P_lo[i + 1] : UINT64_MAX;
    if (i < 0) return 0;
    *l = P_lo[i]; *h = P_hi[i]; if (P_hi[i] > a) return 1;
    *glo = P_hi[i]; return 0;
}

int main(void) {
    static shpc_slot t[SHPC_N]; uint64_t lo, hi;
    CHECK(shpc_get(t, 0, 0x1000, 0x1001, &lo, &hi) == -1, "zeroed: nothing remembered");
    // a hit remembered for a range inside the pool, not for one past its end or after the count moved on
    shpc_put(t, 2, 0x10000, 1, 0x10000, 0x20000, 0, 0);
    CHECK(shpc_get(t, 2, 0x10100, 0x10200, &lo, &hi) == 1 && lo == 0x10000 && hi == 0x20000, "hit inside");
    CHECK(shpc_get(t, 2, 0x1ff00, 0x20100, &lo, &hi) == -1, "past the pool's end");
    CHECK(shpc_get(t, 4, 0x10100, 0x10200, &lo, &hi) == -1, "the table changed");
    // a miss remembered for the gap
    shpc_put(t, 4, 0x350000, 0, 0, 0, 0x300000, 0x400000);
    CHECK(shpc_get(t, 4, 0x350000, 0x3a0000, &lo, &hi) == 0 && shpc_get(t, 4, 0x3f0000, 0x400001, &lo, &hi) == -1, "gap");

    // random: every remembered answer the search's
    srand(7); uint32_t seq = 10; long got = 0, wrong = 0;
    for (int round = 0; round < 200; round++) {
        table(); seq += 2;
        for (int q = 0; q < 20000; q++) {
            uint64_t a, n;
            int pick = rand() % np;
            switch (rand() % 3) {
            case 0: a = P_lo[pick] + rnd() % (P_hi[pick] - P_lo[pick]); break;   // in a pool
            case 1: a = P_hi[pick] + rnd() % 0x100000; break;                    // just after one
            default: a = P_lo[0] - 0x100000 + rnd() % (P_hi[np - 1] - P_lo[0] + 0x200000); break;
            }
            n = rand() % 3 ? rnd() % 0x2000 : rnd() % 0x400000;
            if (rand() % 2) {   // a range ending at a pool's edge or a byte either side of it
                int k = rand() % np; uint64_t edge = (rand() % 2 ? P_hi[k] : P_lo[k]) + (uint64_t)(rand() % 3) - 1;
                if (edge > a) n = edge - a; else if (edge > 0x1000) { a = edge - 1 - rnd() % 0x1000; n = edge - a; }
            }
            uint64_t e = a + (n ? n : 1);
            uint64_t l = 0, h = 0, glo, ghi; int want = search(a, e, &l, &h, &glo, &ghi);
            int c = shpc_get(t, seq, a, e, &lo, &hi);
            if (c >= 0) { got++; if (c != want || (c && (lo != l || hi != h))) wrong++; }
            else shpc_put(t, seq, a, want, l, h, glo, ghi);
        }
    }
    CHECK(wrong == 0, "%ld of %ld remembered answers wrong", wrong, got);
    CHECK(got > 100000, "remembered %ld (the cache is used)", got);
    printf("t_nvn_shpcache: %s (%ld remembered)\n", fails ? "FAIL" : "ok", got);
    return fails != 0;
}
