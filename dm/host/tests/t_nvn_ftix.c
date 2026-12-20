// The registered textures' address index (hle_nvn.c g_ft, g_ftix through vka_spanix.h): random adds, deletes by serial, removals at a position (nvn_ft_written,
// nvn_ft_poll) and flushes, made on two copies of the list: the linear flush hle_nvn.c made before, and the walk over the index's candidates, highest position
// first, with ft_remove's swap-remove. Each flush must mark the same textures, and both lists must hold the same textures after it
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "../../gfx/vk_android/vka_spanix.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; if (fails < 20) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } } while (0)

static uint64_t rng = 0x2545F4914F6CDD1Dull;
static uint64_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return rng; }
static uint64_t below(uint64_t n) { return rnd() % n; }

typedef struct { uint64_t mem, size, serial; } flush_tex;
enum { CAP = 4096 };
static flush_tex old[CAP], g_ft[CAP]; static size_t nold, g_nft;
static vksx g_ftix = {.shift = 16, .max_cells = 256};
static uint64_t g_ftbits[(CAP + 63) / 64];

static void ft_remove(size_t i) {   // hle_nvn.c ft_remove
    size_t last = g_nft - 1;
    vksx_remove(&g_ftix, (uint32_t)i, g_ft[i].mem, g_ft[i].mem + g_ft[i].size);
    if (i != last) { vksx_remove(&g_ftix, (uint32_t)last, g_ft[last].mem, g_ft[last].mem + g_ft[last].size); vksx_insert(&g_ftix, (uint32_t)i, g_ft[last].mem, g_ft[last].mem + g_ft[last].size); }
    g_ft[i] = g_ft[last]; g_nft = last;
}
static int by_serial(const void *a, const void *b) { uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b; return x < y ? -1 : x > y; }
static int same_lists(void) {
    static uint64_t x[CAP], y[CAP];
    if (nold != g_nft) return 0;
    for (size_t i = 0; i < nold; i++) { x[i] = old[i].serial; y[i] = g_ft[i].serial; }
    qsort(x, nold, sizeof *x, by_serial); qsort(y, nold, sizeof *y, by_serial);
    return !memcmp(x, y, nold * sizeof *x);
}

int main(void) {
    static uint64_t m1[CAP], m2[CAP];
    uint64_t serial = 1; long flushes = 0, marked = 0;
    for (int step = 0; step < 200000; step++) {
        switch (below(10)) {
        case 0: case 1: case 2: case 3: {   // ft_add: mostly textures of up to 4 MiB in 256 MiB of pools, a few over the 16 MiB of the cells
            if (g_nft == CAP) break;
            uint64_t mem = below(256u << 20), size = below(50) ? 1 + below(4u << 20) : (16u << 20) + below(64u << 20);
            old[nold++] = (flush_tex){mem, size, serial};
            g_ft[g_nft] = (flush_tex){mem, size, serial++};
            vksx_insert(&g_ftix, (uint32_t)g_nft, mem, mem + size); g_nft++;
            break; }
        case 4: {   // ft_del: one serial, maybe registered
            uint64_t s = 1 + below(serial);
            for (size_t i = 0; i < nold; i++) if (old[i].serial == s) { old[i] = old[--nold]; break; }
            for (size_t i = 0; i < g_nft; i++) if (g_ft[i].serial == s) { ft_remove(i); break; }
            break; }
        case 5:   // nvn_ft_written / nvn_ft_poll: the entry at a position leaves
            if (g_nft) { size_t i = below(g_nft); uint64_t s = g_ft[i].serial; ft_remove(i); for (size_t j = 0; j < nold; j++) if (old[j].serial == s) { old[j] = old[--nold]; break; } }
            break;
        default: {   // ft_flush, before and now
            uint64_t a = below(256u << 20), n = below(4) ? 1 + below(256u << 10) : 1 + below(64u << 20);
            size_t k1 = 0, k2 = 0;
            for (size_t i = 0; i < nold;)
                if (old[i].mem < a + n && a < old[i].mem + old[i].size) { m1[k1++] = old[i].serial; old[i] = old[--nold]; } else i++;
            vksx_query(&g_ftix, a, a + n, (uint32_t)g_nft, g_ftbits);
            for (int i = vksx_prev(g_ftbits, (int)g_nft - 1); i >= 0; i = vksx_prev(g_ftbits, i - 1))
                if (g_ft[i].mem < a + n && a < g_ft[i].mem + g_ft[i].size) { m2[k2++] = g_ft[i].serial; ft_remove((size_t)i); }
            qsort(m1, k1, sizeof *m1, by_serial); qsort(m2, k2, sizeof *m2, by_serial);
            CHECK(k1 == k2 && !memcmp(m1, m2, k1 * sizeof *m1), "flush [%#llx, +%#llx) marked %zu textures, before %zu", (unsigned long long)a, (unsigned long long)n, k2, k1);
            flushes++; marked += (long)k1;
            break; }
        }
        if (step % 64 == 0) CHECK(same_lists(), "lists differ after step %d", step);
        if (fails) break;
    }
    CHECK(same_lists(), "lists differ at the end");
    CHECK(flushes > 50000 && marked > 50000, "too few cases: %ld flushes, %ld marks", flushes, marked);
    vksx_free(&g_ftix);
    if (fails) { printf("t_nvn_ftix: %d failures\n", fails); return 1; }
    printf("t_nvn_ftix: %ld flushes both ways, %ld textures marked: ok\n", flushes, marked);
    return 0;
}
