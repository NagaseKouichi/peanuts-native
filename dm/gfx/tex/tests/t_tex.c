// Block-linear deswizzle unit tests (seconds). A round trip; B hand-calculated addresses; E hand-built 3D.
// Usage: t_tex
#include "../nvn_deswizzle.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks, fails;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("  ✗ "); printf(__VA_ARGS__); printf("\n"); } } while (0)
static uint32_t mipd(uint32_t s, unsigned l) { s >>= l; return s ? s : 1; }
static uint64_t rng = 0x9E3779B97F4A7C15ull;
static uint8_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return (uint8_t)rng; }

// Linear size of this level (computed independently on the test side: width-in-blocks bytes, block rows, slices)
static void dims(const nvn_texdesc *d, unsigned l, uint32_t *rb, uint32_t *rows, uint32_t *sl) {
    int bw, bh, bpb = nvn_fmt_bpb(d->format, &bw, &bh);
    *rb = (mipd(d->width, l) + bw - 1) / bw * bpb; *rows = (mipd(d->height, l) + bh - 1) / bh;
    *sl = d->target == 2 ? mipd(d->depth, l) : 1;
}

// ---------- A round trip: first write different random data into every level / layer, then decode them all and compare (overlap between levels or between layers, or out-of-bounds, all fail) ----------
static void roundtrip(const char *tag, int target, int fmt, uint32_t w, uint32_t h, uint32_t depth, uint32_t levels) {
    nvn_texdesc d = {target, fmt, 0, 0, w, h, depth, levels, 0, 0};
    nvn_texlayout L; nvn_tex_layout(&d, &L);
    size_t guard = 4096; uint8_t *st = malloc(L.size + guard); memset(st, 0, L.size); memset(st + L.size, 0xAB, guard);
    uint8_t *ref[64][16] = {{0}}; uint64_t bytes = 0;
    for (unsigned y = 0; y < L.layers; y++) for (unsigned l = 0; l < levels; l++) {
        uint32_t rb, rows, sl; dims(&d, l, &rb, &rows, &sl);
        size_t n = (size_t)rb * rows * sl; ref[y][l] = malloc(n); for (size_t i = 0; i < n; i++) ref[y][l][i] = rnd();
        CHECK(!nvn_swizzle(&d, l, y, ref[y][l], rb, st), "%s write failed layer %u level %u", tag, y, l);
    }
    int guard_ok = 1; for (size_t i = 0; i < guard; i++) guard_ok &= st[L.size + i] == 0xAB;
    CHECK(guard_ok, "%s wrote past the end of storage (out of bounds)", tag);
    int ok = 1;
    for (unsigned y = 0; y < L.layers; y++) for (unsigned l = 0; l < levels; l++) {
        uint32_t rb, rows, sl; dims(&d, l, &rb, &rows, &sl);
        size_t n = (size_t)rb * rows * sl; uint8_t *out = malloc(n);
        CHECK(!nvn_deswizzle(&d, l, y, st, out, rb), "%s decode failed", tag);
        if (memcmp(out, ref[y][l], n)) { ok = 0; printf("  ✗ %s layer %u level %u round trip differs\n", tag, y, l); }
        // The same level decoded in three parts of block rows (nvn_deswizzle_rows: the Vulkan replay's parallel uploads)
        CHECK(nvn_deswizzle_block_rows(&d, l) == (int)rows, "%s level %u: %d block rows, expected %u", tag, l, nvn_deswizzle_block_rows(&d, l), rows);
        memset(out, 0x5A, n);
        for (uint32_t p = 0; p < 3; p++) CHECK(!nvn_deswizzle_rows(&d, l, y, st, out, rb, rows * p / 3, rows * (p + 1) / 3), "%s part decode failed", tag);
        if (memcmp(out, ref[y][l], n)) { ok = 0; printf("  ✗ %s layer %u level %u decoded in parts differs\n", tag, y, l); }
        bytes += n; free(out); free(ref[y][l]);
    }
    checks++; if (!ok) fails++;
    printf("  A %-34s layers %u × levels %u, round trip %llu bytes %s\n", tag, L.layers, levels, (unsigned long long)bytes, ok ? "identical" : "differ");
    free(st);
}

// Compare both copy directions against byte addresses, independently of move()'s segment arithmetic.
// Comparing all storage bytes and padded rows also checks that tails leave unrelated data untouched.
static void differential(const nvn_texdesc *d, unsigned level, unsigned layer) {
    uint32_t rb, rows, slices, bpb; uint64_t base; unsigned th, td;
    int rc = nvn_deswizzle_geom(d, level, layer, &rb, &rows, &slices, &base, &th, &td, &bpb);
    CHECK(!rc, "D geometry failed"); if (rc) return;
    nvn_texlayout L; nvn_tex_layout(d, &L);
    size_t pitch = rb + 1 + (rnd() & 31), nlin = pitch * rows * slices, nst = L.size + 32;
    uint8_t *storage = malloc(nst), *expected = malloc(nst), *linear = malloc(nlin + 32), *out = malloc(nlin + 32);
    for (size_t i = 0; i < nst; i++) storage[i] = rnd();
    memset(linear, 0xAB, nlin + 32); memset(out, 0xAB, nlin + 32);
    uint32_t lb = nvn_tex_level_gobs(d, level) * 64;
    if (lb < rb) lb = rb;
    for (uint32_t z = 0; z < slices; z++) for (uint32_t y = 0; y < rows; y++) for (uint32_t x = 0; x < rb; x++)
        linear[((size_t)z * rows + y) * pitch + x] = storage[base + nvn_bl_offset(x, y, z, lb, rows, th, td)];
    CHECK(!nvn_deswizzle(d, level, layer, storage, out, pitch) && !memcmp(linear, out, nlin + 32),
          "D read differs target %d format %#x flags %#x mip %u layer %u", d->target, d->format, d->flags, level, layer);
    if (rows >= 17 && !(rb & 63)) {
        // Include an aligned GOB between two partial bands. Check the
        // untouched rows in every slice as well as the pitch padding.
        memset(out, 0xAB, nlin + 32);
        for (uint32_t z = 0; z < slices; z++) {
            memset(linear + (size_t)z * rows * pitch, 0xAB, pitch);
            memset(linear + ((size_t)(z + 1) * rows - 1) * pitch, 0xAB, pitch);
        }
        CHECK(!nvn_deswizzle_rows(d, level, layer, storage, out, pitch, 1, rows - 1) &&
              !memcmp(linear, out, nlin + 32), "D partial GOB rows differ format %#x order %d", d->format, nvn_gob_switch2);
    }
    for (size_t i = 0; i < nlin; i++) linear[i] = rnd();
    memcpy(expected, storage, nst);
    for (uint32_t z = 0; z < slices; z++) for (uint32_t y = 0; y < rows; y++) for (uint32_t x = 0; x < rb; x++)
        expected[base + nvn_bl_offset(x, y, z, lb, rows, th, td)] = linear[((size_t)z * rows + y) * pitch + x];
    CHECK(!nvn_swizzle(d, level, layer, linear, pitch, storage) && !memcmp(storage, expected, nst),
          "D write differs target %d format %#x flags %#x mip %u layer %u", d->target, d->format, d->flags, level, layer);
    CHECK(nvn_swizzle(d, level, layer, linear, rb - 1, storage) == -1 && !memcmp(storage, expected, nst),
          "D short source pitch accepted");
    CHECK(nvn_deswizzle(d, level, layer, storage, out, rb - 1) == -1,
          "D short destination pitch accepted");
    free(storage); free(expected); free(linear); free(out);
}

// Bands (nvn_deswizzle_bands): each band deswizzled from a storage that holds only that band's bytes equals the same rows of the whole level (the Vulkan replay's sparse uploads)
static unsigned bands_check(const nvn_texdesc *d, unsigned level, unsigned layer) {
    uint32_t brows; uint64_t bbytes, base; uint32_t rb, rows, slices, bpb; unsigned th, td;
    if (nvn_deswizzle_bands(d, level, &brows, &bbytes) || nvn_deswizzle_geom(d, level, layer, &rb, &rows, &slices, &base, &th, &td, &bpb)) return 0;
    nvn_texlayout L; nvn_tex_layout(d, &L);
    size_t pitch = rb, nlin = pitch * rows, nst = L.size;
    uint8_t *st = malloc(nst), *only = malloc(nst), *full = malloc(nlin), *part = malloc(nlin);
    for (size_t i = 0; i < nst; i++) st[i] = rnd();
    nvn_deswizzle(d, level, layer, st, full, pitch);
    unsigned n = 0;
    for (uint32_t k = 0; k * brows < rows; k++, n++) {
        uint64_t o = base + k * bbytes, e = o + bbytes < nst ? o + bbytes : nst;
        memset(only, 0, nst); memcpy(only + o, st + o, e - o); memset(part, 0xCD, nlin);
        uint32_t y0 = k * brows, y1 = y0 + brows < rows ? y0 + brows : rows;
        CHECK(!nvn_deswizzle_rows(d, level, layer, only, part, pitch, y0, y1) && !memcmp(part + (size_t)y0 * pitch, full + (size_t)y0 * pitch, (size_t)(y1 - y0) * pitch),
              "N band %u of format %#x %ux%u flags %#x level %u layer %u reads outside its bytes", k, d->format, d->width, d->height, d->flags, level, layer);
    }
    free(st); free(only); free(full); free(part);
    return n;
}
static void bands_shapes(void) {
    // Mario Kart World's sparse arrays: 6144x6144 RGBA8 x2 (0x26 is not in this table's formats: RGBA8 0x25), 8192x8192 ASTC 8x8 (0x8E) at its coarser levels; packed and sparse layouts
    nvn_texdesc ds[] = {{4, 0x25, 0x20, 0, 1536, 1536, 2, 4, 0, 0}, {4, 0x25, 0, 0, 1536, 1536, 2, 4, 0, 0}, {4, 0x8E, 0x20, 0, 2048, 2048, 3, 6, 0, 0}, {1, 0x7D, 0x20, 0, 1024, 1024, 1, 5, 0, 0},
                        {0, 0x29, 0, 0, 300, 200, 1, 3, 0, 0}};
    unsigned n = 0;
    for (unsigned i = 0; i < sizeof ds / sizeof *ds; i++) { nvn_texlayout L; nvn_tex_layout(&ds[i], &L);
        for (unsigned l = 0; l < ds[i].levels; l++) n += bands_check(&ds[i], l, L.layers - 1); }
    nvn_texdesc d3 = {2, 0x25, 0, 0, 64, 64, 8, 2, 0, 0}; uint32_t br; uint64_t bb;
    CHECK(nvn_deswizzle_bands(&d3, 0, &br, &bb) == -1, "N a 3D texture has bands");
    printf("  N %u bands: each read from its own bytes only\n", n);
}
// Tiles (the Vulkan replay's sparse residency images, vk_android/vka_sparse.c): in each tiled level of a sparse texture, 64 KB tile (tx, ty) of tw x th texels (nvn_tex_sparse_tiles)
// is stored in bytes [(ty * tiles across + tx) * 64 KB, + 64 KB) from the level and layer's start, and a band is one row of tiles (the replay binds a tile per mapped page)
static unsigned tiles_check(const nvn_texdesc *d, unsigned layer) {
    uint32_t tw, th, td; int ntl = nvn_tex_sparse_tiles(d, &tw, &th, &td); unsigned n = 0;
    uint32_t bw = d->format == 0x8E ? 8 : (d->format >= 0x41 && d->format <= 0x50) ? 4 : 1, bh = bw;
    for (int l = 0; l < ntl; l++) {
        uint32_t rb, rows, slices, bpb, brows; uint64_t base, bbytes; unsigned tH, tD;
        if (nvn_deswizzle_geom(d, (unsigned)l, layer, &rb, &rows, &slices, &base, &tH, &tD, &bpb) || nvn_deswizzle_bands(d, (unsigned)l, &brows, &bbytes)) { CHECK(0, "T format %#x level %d: no geometry", d->format, l); continue; }
        uint32_t w = mipd(d->width, (unsigned)l), ntx = (w + tw - 1) / tw;
        CHECK(brows * bh == th && bbytes == (uint64_t)ntx * 0x10000, "T format %#x %ux%u level %d: bands of %u block rows / %llu bytes, tiles %ux%u x%u", d->format, d->width, d->height, l, brows,
              (unsigned long long)bbytes, tw, th, ntx);
        uint32_t bx = (w + bw - 1) / bw; int bad = 0;
        for (uint32_t y = 0; y < rows && !bad; y++) for (uint32_t x = 0; x < bx && !bad; x++) {
            uint64_t o = nvn_bl_offset(x * bpb, y, 0, rb, rows, tH, tD), t = (uint64_t)(y * bh / th) * ntx + x * bw / tw;
            if (o / 0x10000 != t) { bad = 1; CHECK(0, "T format %#x level %d block (%u, %u) at %#llx, not in tile %llu", d->format, l, x, y, (unsigned long long)o, (unsigned long long)t); }
            n++;
        }
        CHECK(base % 0x10000 == 0, "T format %#x level %d layer %u starts at %#llx, not on a tile", d->format, l, layer, (unsigned long long)base);
    }
    return n;
}
static void tiles_shapes(void) {
    // Mario Kart World 1.8.0's sparse arrays: 8192x8192 x68 ASTC 8x8 (0x8E) and BC (0x50), 12 levels; 6144x6144 x2 RGBA8, 4 levels; and a 1-byte format
    nvn_texdesc ds[] = {{4, 0x8E, 0x20, 0, 8192, 8192, 68, 12, 0, 0}, {4, 0x50, 0x20, 0, 8192, 8192, 68, 12, 0, 0}, {4, 0x25, 0x20, 0, 6144, 6144, 2, 4, 0, 0}, {1, 0x01, 0x20, 0, 1000, 600, 1, 4, 0, 0}};
    unsigned n = 0;
    for (unsigned i = 0; i < sizeof ds / sizeof *ds; i++) { nvn_texlayout L; nvn_tex_layout(&ds[i], &L); n += tiles_check(&ds[i], 0); n += tiles_check(&ds[i], L.layers - 1); }
    printf("  T %u blocks: each in the 64 KB tile of its texels, bands are tile rows\n", n);
}
static void differential_shapes(void) {
    static const int formats[] = {0x01, 0x0D, 0x19, 0x1D, 0x22, 0x25, 0x29, 0x2E, 0x42, 0x44, 0x82, 0x85};
    static const int targets[] = {0, 1, 2, 3, 4, 7, 8, 9};
    static const uint32_t widths[] = {1, 3, 7, 15, 16, 17, 31, 32, 33, 63, 64, 65, 127, 129};
    unsigned cases = 0;
    for (unsigned i = 0; i < 256; i++) {
        nvn_texdesc d = {0};
        d.target = targets[i % 8]; d.format = formats[(i / 8) % 12];
        d.width = widths[rnd() % 14]; d.height = 1 + rnd() % 65; d.depth = 1 + rnd() % 9; d.levels = 4;
        if (d.target == 3) d.height = 3;
        if (d.target == 9) d.depth = 12;
        if ((i / 8) & 1) d.pkg_block_h = 1 + (rnd() % 4) + (d.target == 2 ? (rnd() % 3) * 16 : 0);
        if ((i / 16) & 1) d.flags = 0x20;
        nvn_texlayout L; nvn_tex_layout(&d, &L);
        for (unsigned l = 0; l < d.levels; l++) {
            differential(&d, l, L.layers - 1); cases++;
        }
    }
    // Sparse levels wide enough for padded GOB columns, followed by their mip tails.
    nvn_texdesc sparse = {1, 0x7D, 0x20, 0, 1024, 1024, 1, 5, 0, 0};
    for (unsigned l = 0; l < sparse.levels; l++) { differential(&sparse, l, 0); cases++; }
    const nvn_texdesc aligned[] = {{2, 0x25, 0, 0, 256, 37, 3, 1, 0, 0},
                                   {4, 0x46, 0, 0, 512, 137, 2, 1, 0, 0}};
    for (int order = 0; order < 2; order++) {
        nvn_gob_switch2 = order;
        differential(&aligned[0], 0, 0);
        differential(&aligned[1], 0, 1);
        cases += 2;
    }
    nvn_gob_switch2 = 0;
    printf("  D %u layouts: both directions equal byte-address oracle, including pitch padding and tails\n", cases);
}

// ---------- R the walk one GOB row at a time against the segment-by-segment walk it replaced (kept here as the reference, with the old arithmetic) ----------
static int ref_move(const nvn_texdesc *d, unsigned level, unsigned layer, uint8_t *bl, uint8_t *lin, size_t pitch, int to_linear, uint32_t y0, uint32_t y1) {
    uint32_t row_bytes, rows, slices, bpb; uint64_t base; unsigned th, td;
    if (nvn_deswizzle_geom(d, level, layer, &row_bytes, &rows, &slices, &base, &th, &td, &bpb)) return -1;
    if (pitch < row_bytes) return -1;
    bl += base; uint32_t lb = nvn_tex_level_gobs(d, level) * 64;
    if (lb < row_bytes) lb = row_bytes;
    static const uint16_t kox1[4] = {0, 32, 256, 288}, koy1[8] = {0, 16, 64, 80, 128, 144, 192, 208};
    static const uint16_t kox2[4] = {0, 64, 256, 320}, koy2[8] = {0, 16, 32, 48, 128, 144, 160, 176};
    const uint16_t *kox = nvn_gob_switch2 ? kox2 : kox1, *koy = nvn_gob_switch2 ? koy2 : koy1;
    uint32_t bh = 1u << th, bd = 1u << td;
    uint64_t block = 512ull * bh * bd, gobs_x = (uint64_t)(lb + 63) >> 6, blocks_y = ((uint64_t)rows + 8 * bh - 1) >> (3 + th);
    for (uint32_t z = 0; z < slices; z++) {
        uint64_t zb = (uint64_t)(z >> td) * gobs_x * blocks_y * block + (uint64_t)(z & (bd - 1)) * bh * 512;
        for (uint32_t y = y0; y < rows && y < y1; y++) {
            uint64_t p = (uint64_t)(y >> (3 + th)) * gobs_x * block + (uint64_t)((y & (8 * bh - 1)) >> 3) * 512 + koy[y & 7];
            uint8_t *row = lin + ((size_t)z * rows + y) * pitch;
            uint64_t yb = zb + p; uint32_t nfull = row_bytes >> 4, tail = row_bytes & 15;
            if (to_linear) {
                for (uint32_t j = 0; j < nfull; j++) memcpy(row + (j << 4), bl + yb + ((uint64_t)(j >> 2) * block) + kox[j & 3], 16);
                if (tail) memcpy(row + (nfull << 4), bl + yb + ((uint64_t)(nfull >> 2) * block) + kox[nfull & 3], tail);
            } else {
                for (uint32_t j = 0; j < nfull; j++) memcpy(bl + yb + ((uint64_t)(j >> 2) * block) + kox[j & 3], row + (j << 4), 16);
                if (tail) memcpy(bl + yb + ((uint64_t)(nfull >> 2) * block) + kox[nfull & 3], row + (nfull << 4), tail);
            }
        }
    }
    return 0;
}

// One level: both directions, a random row range, a padded pitch; storage and destination start as the same random bytes, so untouched bytes must stay equal too
static unsigned ref_case(const nvn_texdesc *d, unsigned level, unsigned layer, int partial) {
    uint32_t rb, rows, slices, bpb; uint64_t base; unsigned th, td;
    if (nvn_deswizzle_geom(d, level, layer, &rb, &rows, &slices, &base, &th, &td, &bpb)) return 0;
    nvn_texlayout L; nvn_tex_layout(d, &L);
    size_t pitch = rb + (rnd() & 1 ? 0 : rnd() & 63), nst = L.size + 64, nlin = pitch * rows * slices + 64;
    uint32_t y0 = 0, y1 = UINT32_MAX;
    if (partial) { y0 = rnd() % (rows + 1); y1 = y0 + rnd() % (rows + 3); }
    uint8_t *s0 = malloc(nst), *s1 = malloc(nst), *l0 = malloc(nlin), *l1 = malloc(nlin);
    for (size_t i = 0; i < nst; i++) s0[i] = s1[i] = rnd();
    for (size_t i = 0; i < nlin; i++) l0[i] = l1[i] = rnd();
    int r0 = ref_move(d, level, layer, s0, l0, pitch, 1, y0, y1), r1 = nvn_deswizzle_rows(d, level, layer, s1, l1, pitch, y0, y1);
    CHECK(r0 == r1 && !memcmp(l0, l1, nlin) && !memcmp(s0, s1, nst), "R read differs target %d format %#x %ux%u mip %u rows [%u,%u) sw2 %d", d->target, d->format, d->width, d->height, level, y0, y1, nvn_gob_switch2);
    if (!partial) {
        for (size_t i = 0; i < nlin; i++) l0[i] = l1[i] = rnd();
        r0 = ref_move(d, level, layer, s0, l0, pitch, 0, 0, UINT32_MAX); r1 = nvn_swizzle(d, level, layer, l1, pitch, s1);
        CHECK(r0 == r1 && !memcmp(s0, s1, nst), "R write differs target %d format %#x %ux%u mip %u sw2 %d", d->target, d->format, d->width, d->height, level, nvn_gob_switch2);
    }
    free(s0); free(s1); free(l0); free(l1);
    return 1;
}

static void ref_shapes(void) {
    // bytes per element 1, 2, 4, 8, 16 (R8, RG8, RGBA8, RGBA16F, RGBA32F), BC1 (8 per block), BC3 / BC7 (16 per block), plus whatever else these codes name
    static const int formats[] = {0x01, 0x0D, 0x25, 0x29, 0x2E, 0x19, 0x42, 0x44, 0x82, 0x85};
    static const int targets[] = {0, 1, 2, 3, 4, 7, 8, 9};
    unsigned cases = 0;
    for (int pass = 0; pass < 2; pass++) {   // pass 0: the band walk for every level; pass 1: the default threshold (the random levels fall on both sides of it)
    nvn_band_min_bytes = pass ? NVN_BAND_MIN_BYTES : 0;
    for (int sw2 = 0; sw2 < 2; sw2++) {
        nvn_gob_switch2 = sw2;
        for (unsigned i = 0; i < 1200; i++) {
            nvn_texdesc d = {0};
            d.target = targets[rnd() % 8]; d.format = formats[rnd() % 10];
            // widths and heights 1..300 (under, at and over the GOB's 64 bytes and several block columns), depth up to 40
            d.width = 1 + rnd() % 300; if (rnd() & 1) d.width = (1u << (rnd() % 9)) + (rnd() % 3) - 1; if (!d.width) d.width = 1;
            d.height = 1 + rnd() % 300; d.depth = 1 + rnd() % 40; d.levels = 1 + rnd() % 7;
            if (d.target == 3) d.height = 3;
            if (d.target == 9) d.depth = 1 + rnd() % 12;
            // block height 1..32 GOBs (pkg_block_h; 3D block depth through the layout)
            if (rnd() & 1) d.pkg_block_h = 1u << (rnd() % 6);
            if ((rnd() & 7) == 0) d.flags = 0x20;
            nvn_texlayout L; nvn_tex_layout(&d, &L);
            for (unsigned l = 0; l < d.levels; l++) {
                cases += ref_case(&d, l, rnd() % L.layers, 0);
                cases += ref_case(&d, l, L.layers - 1, 1);
            }
        }
    }
    // Edge: sizes 1..130 wide and tall, per bytes per element, one layer
    for (int sw2 = 0; sw2 < 2; sw2++) {
        nvn_gob_switch2 = sw2;
        for (unsigned f = 0; f < 5; f++) for (unsigned w = 1; w <= 130; w += (w < 70 ? 1 : 7)) for (unsigned h = 1; h <= 130; h += (h < 40 ? 3 : 11)) {
            nvn_texdesc d = {0}; d.target = 1; d.format = formats[f]; d.width = w; d.height = h; d.depth = 1; d.levels = 1;
            cases += ref_case(&d, 0, 0, 0); cases += ref_case(&d, 0, 0, 1);
        }
    }
    }
    nvn_band_min_bytes = NVN_BAND_MIN_BYTES;
    nvn_gob_switch2 = 0;
    CHECK(cases > 1000, "R only %u cases ran", cases);
    printf("  R %u cases: rows walked a GOB row at a time equal the segment walk it replaced, both directions, both GOB orders, whole buffers (untouched bytes too)\n", cases);
}

// Benchmark (T_TEX_BENCH=1): old walk against new on this machine, MB/s of linear output
#include <time.h>
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }
// Each rep takes the next of enough copies of the storage and of the destination to be far larger than the last-level cache, so every rep reads cold; old and new take turns first in each round
static void bench_one(const char *tag, int fmt, uint32_t w, uint32_t h, size_t extra_pitch) {
    nvn_texdesc d = {0}; d.target = 1; d.format = fmt; d.width = w; d.height = h; d.depth = 1; d.levels = 1;
    uint32_t rb, rows, sl, bpb; uint64_t base; unsigned th, td; nvn_deswizzle_geom(&d, 0, 0, &rb, &rows, &sl, &base, &th, &td, &bpb);
    nvn_texlayout L; nvn_tex_layout(&d, &L);
    size_t pitch = rb + extra_pitch, n = pitch * rows, copies = (size_t)(512u * 1024 * 1024) / (L.size + n) + 2;
    uint8_t **st = malloc(copies * sizeof *st), **lin = malloc(copies * sizeof *lin);
    for (size_t i = 0; i < copies; i++) { st[i] = malloc(L.size); lin[i] = malloc(n); memset(st[i], 0x5C + (int)i, L.size); memset(lin[i], 0, n); }
    unsigned reps = (unsigned)copies * 2; double best[3] = {1e9, 1e9, 1e9};   // 0 the old row walk, 1 the band walk, 2 what nvn_deswizzle picks (the threshold, T_TEX_BAND_MIN bytes to move it)
    uint32_t thr = NVN_BAND_MIN_BYTES; if (getenv("T_TEX_BAND_MIN")) thr = (uint32_t)strtoul(getenv("T_TEX_BAND_MIN"), 0, 0);
    for (int round = 0; round < 6; round++) {
        for (int part = 0; part < 3; part++) {
            int mode = (part + round) % 3; double t = now();
            nvn_band_min_bytes = mode == 1 ? 0 : thr;
            for (unsigned i = 0; i < reps; i++) { if (mode == 0) ref_move(&d, 0, 0, st[i % copies], lin[i % copies], pitch, 1, 0, UINT32_MAX); else nvn_deswizzle(&d, 0, 0, st[i % copies], lin[i % copies], pitch); }
            t = now() - t; if (t < best[mode]) best[mode] = t;
        }
    }
    nvn_band_min_bytes = NVN_BAND_MIN_BYTES;
    double mb = (double)rb * rows * reps / 1048576.0;
    printf("  B %-26s %7.1f KiB: %6.0f MB/s old, %6.0f band (x%.2f), %6.0f dispatched (x%.2f)\n", tag, (double)rb * rows / 1024, mb / best[0], mb / best[1], best[0] / best[1], mb / best[2], best[0] / best[2]);
    for (size_t i = 0; i < copies; i++) { free(st[i]); free(lin[i]); }
    free(st); free(lin);
}
static void bench(void) {
    printf("B deswizzle speed on this machine (cold sources, best of 6)\n");
    bench_one("256x256 R8", 0x01, 256, 256, 0);
    bench_one("RGBA8 128x128 (64K)", 0x25, 128, 128, 0);
    bench_one("RGBA8 256x128 (128K)", 0x25, 256, 128, 0);
    bench_one("RGBA8 256x256 (256K)", 0x25, 256, 256, 0);
    bench_one("RGBA8 512x256 (512K)", 0x25, 512, 256, 0);
    bench_one("RGBA8 512x512 (1M)", 0x25, 512, 512, 0);
    bench_one("256x256 BC1 (8B/blk)", 0x42, 256, 256, 0);
    bench_one("512x512 RGBA8", 0x25, 512, 512, 0);
    bench_one("1024x1024 RGBA8", 0x25, 1024, 1024, 0);
    bench_one("1024x1024 RGBA16F", 0x29, 1024, 1024, 0);
    bench_one("2048x2048 BC1 (8B/blk)", 0x42, 2048, 2048, 0);
    bench_one("2048x2048 BC7 (16B/blk)", 0x85, 2048, 2048, 0);
    bench_one("1024x1024 RGBA8 pitch+24", 0x25, 1024, 1024, 24);
    bench_one("2048x2048 BC7 pitch+24", 0x85, 2048, 2048, 24);
}

int main(void) {
    printf("R new walk against the old one\n");
    ref_shapes();
    if (getenv("T_TEX_BENCH")) bench();
    printf("D differential copy checks\n");
    differential_shapes();
    printf("N bands of a level (sparse uploads)\n");
    bands_shapes();
    printf("T tiles of sparse textures (sparse residency)\n");
    tiles_shapes();
    printf("L linear render targets without the separate LINEAR flag\n");
    {
        // Persona 5 Royal asks for 16x16 RGBA8, flags 0x44, stride 128: 2 KB,
        // including row padding. Treating it as block-linear returned only 1 KB.
        nvn_texdesc d = {1, 0x25, 0x44, 0, 16, 16, 1, 1, 128, 0};
        nvn_texlayout L; nvn_tex_layout(&d, &L);
        CHECK(L.size == 2048 && L.layer_size == 2048 && L.align == 128,
              "L render target storage %llu alignment %u, expected 2048 / 128", (unsigned long long)L.size, L.align);
        CHECK(nvn_tex_level_gobs(&d, 0) == 0 && nvn_tex_level_offset(&d, 0) == 0,
              "L linear render target must not have block-linear GOB columns");
        uint8_t storage[2048] = {0}, pixels[1024] = {0};
        CHECK(nvn_deswizzle(&d, 0, 0, storage, pixels, 64) == -1,
              "L linear render target must not be deswizzled");
        d.stride = 0; nvn_tex_layout(&d, &L);
        CHECK(L.size == 2048 && L.align == 128, "L implicit render target stride must align to 128");
        d.flags |= 0x10; nvn_tex_layout(&d, &L);
        CHECK(L.size == 2048 && L.align == 128, "L both linear flags must keep render target alignment");
        d.flags = 0x10; nvn_tex_layout(&d, &L);
        CHECK(L.size == 1024 && L.align == 32, "L ordinary linear texture keeps 32-byte alignment");
        d.flags = 0x44; d.stride = 256; nvn_tex_layout(&d, &L);
        CHECK(L.size == 4096, "L explicit padded stride must be preserved");
    }
    printf("A round trip (random data, non-power-of-2 sizes)\n");
    roundtrip("2D 100×37 R8 4 levels", 1, 0x01, 100, 37, 1, 4);
    roundtrip("2D 100×37 RG8 4 levels", 1, 0x0D, 100, 37, 1, 4);
    roundtrip("2D 100×37 RGBA8 4 levels", 1, 0x25, 100, 37, 1, 4);
    roundtrip("2D 100×37 RGBA16F 4 levels", 1, 0x29, 100, 37, 1, 4);
    roundtrip("2D 100×37 RGBA32F 4 levels", 1, 0x2E, 100, 37, 1, 4);
    roundtrip("2D 100×37 BC3(16B/block) 4 levels", 1, 0x44, 100, 37, 1, 4);
    roundtrip("2D 300×300 BC1(8B/block) 5 levels", 1, 0x42, 300, 300, 1, 5);
    roundtrip("2D array 100×37×3 layers RGBA8 3 levels", 4, 0x25, 100, 37, 3, 3);
    roundtrip("2D array 64×64×2 layers BC3 4 levels", 4, 0x44, 64, 64, 2, 4);
    roundtrip("3D 100×37×5 RGBA8 3 levels", 2, 0x25, 100, 37, 5, 3);
    roundtrip("3D 64×64×20 R8 4 levels", 2, 0x01, 64, 64, 20, 4);
    roundtrip("3D 40×30×9 RGBA32F 3 levels", 2, 0x2E, 40, 30, 9, 3);

    printf("B address formula (expected values hand-calculated from the public GOB 64B×8-row layout)\n");
    struct { uint32_t x, y, z, rb, rows; unsigned th, td; uint64_t want; const char *how; } B[] = {
        {0, 0, 0, 64, 8, 0, 0, 0, "origin"},
        {17, 3, 0, 64, 8, 0, 0, 113, "within GOB: (3/2)·64 + (17%32/16)·32 + (3%2)·16 + 17%16 = 64+32+16+1"},
        {70, 9, 0, 128, 32, 1, 0, 1558, "block height 2: block column 1 1024 + GOB 1 within the block 512 + within GOB (9%2)·16 + 6 = 22"},
        {0, 0, 1, 64, 8, 0, 1, 512, "block depth 2: GOB 1 within the block (z%2·block height 1) = 512"},
        {0, 0, 2, 64, 8, 0, 1, 1024, "block depth 2: block layer 1 = 1 column × 1 row × 1024"},
        {200, 40, 0, 256, 64, 2, 0, 9284, "block height 4 (32 rows): block row 1 4·2048=8192 + block column 3 3·2048=6144? see below"},
    };
    // Last hand-calculated case: rb=256 → 4 GOBs wide; block height 4 GOBs = 32 rows, block 2048 bytes; y=40 → block row 1: 4×2048 = 8192;
    // x=200 → block column 3: 3×2048 = 6144; GOB within the block = (40%32)/8 = 1 → 512; within the GOB x%64=8, y%8=0 → 8. Total 8192+6144+512+8 = 14856
    B[5].want = 14856; B[5].how = "block height 4: block row 8192 + block column 6144 + GOB within block 512 + within GOB 8";
    for (unsigned i = 0; i < sizeof B / sizeof *B; i++) {
        uint64_t got = nvn_bl_offset(B[i].x, B[i].y, B[i].z, B[i].rb, B[i].rows, B[i].th, B[i].td);
        CHECK(got == B[i].want, "B%u got %llu expected %llu", i, (unsigned long long)got, (unsigned long long)B[i].want);
        printf("  B%u (%u,%u,%u) → %llu %s  %s\n", i, B[i].x, B[i].y, B[i].z, (unsigned long long)got, got == B[i].want ? "✓" : "✗", B[i].how);
    }
    // The Switch 2's order inside a GOB (nvn_deswizzle.h): bits 5 and 6 of the offset exchanged, x%32/16 at 64 and y%4/2 at 32. Where only one of the two is set the orders differ
    printf("B2 address formula, the Switch 2's order inside a GOB: (x%%64/32)·256 + (y%%8/4)·128 + (x%%32/16)·64 + (y%%4/2)·32 + (y%%2)·16 + x%%16\n");
    struct { uint32_t x, y; uint64_t want, x1; } B2[] = {{16, 0, 64, 32}, {0, 2, 32, 64}, {21, 5, 213, 181}, {17, 3, 113, 113}, {70, 9, 1558, 1558}};
    nvn_gob_switch2 = 1;
    for (unsigned i = 0; i < sizeof B2 / sizeof *B2; i++) {
        uint64_t got = nvn_bl_offset(B2[i].x, B2[i].y, 0, 128, 32, 1, 0);
        CHECK(got == B2[i].want, "B2 (%u,%u) got %llu expected %llu", B2[i].x, B2[i].y, (unsigned long long)got, (unsigned long long)B2[i].want);
        printf("  B2 (%u,%u) → %llu %s (the X1's order: %llu)\n", B2[i].x, B2[i].y, (unsigned long long)got, got == B2[i].want ? "✓" : "✗", (unsigned long long)B2[i].x1);
    }
    nvn_gob_switch2 = 0;
    for (unsigned i = 0; i < sizeof B2 / sizeof *B2; i++)
        CHECK(nvn_bl_offset(B2[i].x, B2[i].y, 0, 128, 32, 1, 0) == B2[i].x1, "B2 (%u,%u) in the X1's order expected %llu", B2[i].x, B2[i].y, (unsigned long long)B2[i].x1);

    // ---------- E hand-built 3D: place markers into block-linear storage at hand-calculated addresses, decode, and verify where the markers land (round trip A only proves self-consistency, not whether the layout is right) ----------
    // Source of the block height / block depth rule: deko3d dk_image.cpp - for 3D textures block height is fixed at 1 GOB, block depth = pickTileSize(depth + depth/2).
    printf("E hand-built 3D block-linear (markers at hand-calculated addresses, landing points checked after deswizzle)\n");
    {
        nvn_texdesc d = {2, 0x25, 0, 0, 32, 16, 20, 1, 0, 0};   // 3D RGBA8 32×16×20: row 128 bytes = 2 GOBs wide, 16 rows = 2 GOBs high
        nvn_texlayout L; nvn_tex_layout(&d, &L);
        // Block depth: 20 + 10 = 30 ≥ 16 → 16 slices (log2 = 4); block = 512 × 16 = 8192 bytes; one block layer = 2 columns × 2 rows × 8192 = 32768; ceil(20/16) = 2 layers → 65536
        CHECK(L.tileH == 0 && L.tileD == 4, "E 32×16×20 block height/depth = %u/%u, expected 0/4", L.tileH, L.tileD);
        CHECK(L.size == 65536, "E 32×16×20 storage %llu expected 65536", (unsigned long long)L.size);
        struct { uint32_t x, y, z; uint64_t addr; const char *how; } V[] = {
            {0, 0, 0, 0, "origin"},
            {20, 11, 3, 26224, "block row 1·2·8192=16384 + block column (80/64=1)·8192 + GOB within block z%16=3·512=1536 + within GOB (x80%64=16,y3) 64+32+16 = 112"},
            {31, 15, 17, 58364, "depth block 1·32768 + block row 16384 + block column 8192 + GOB within block 1·512 + within GOB (x60,y7) 256+192+32+16+12 = 508"},
            {5, 2, 19, 34404, "depth block 32768 + GOB within block 3·512=1536 + within GOB (x20,y2) 64+32+4 = 100"},
        };
        uint8_t *st = calloc(L.size, 1), *lin = calloc(128 * 16 * 20, 1);
        for (unsigned i = 0; i < 4; i++) for (int k = 0; k < 4; k++) st[V[i].addr + k] = (uint8_t)(0x10 * (i + 1) + k + 1);
        CHECK(!nvn_deswizzle(&d, 0, 0, st, lin, 128), "E deswizzle failed");
        for (unsigned i = 0; i < 4; i++) {
            const uint8_t *p = lin + ((size_t)V[i].z * 16 + V[i].y) * 128 + V[i].x * 4; int ok = 1;
            for (int k = 0; k < 4; k++) ok &= p[k] == (uint8_t)(0x10 * (i + 1) + k + 1);
            CHECK(ok, "E voxel (%u,%u,%u) did not get the marker at hand-calculated address %llu", V[i].x, V[i].y, V[i].z, (unsigned long long)V[i].addr);
            printf("  E (%2u,%2u,%2u) ← storage %5llu %s  %s\n", V[i].x, V[i].y, V[i].z, (unsigned long long)V[i].addr, ok ? "✓" : "✗", V[i].how);
        }
        size_t nz = 0; for (size_t j = 0; j < 128 * 16 * 20; j++) nz += lin[j] != 0;
        CHECK(nz == 16, "E nonzero decoded bytes %zu expected 16 (there should be no data outside the markers)", nz);
        free(st); free(lin);
        // Shape of the real color lookup table on the character select screen: 32³ RGBA16F (ser 17 / 16). Block depth 32 + 16 = 48 ≥ 16 → 16 slices; row 256 bytes = 4 GOBs wide, 32 rows = 4 GOBs high, 2 block layers → 4·4·2·8192 = 262144
        nvn_texdesc lut = {2, 0x29, 0, 0, 32, 32, 32, 1, 0, 0}; nvn_tex_layout(&lut, &L);
        CHECK(L.tileH == 0 && L.tileD == 4 && L.size == 4 * 4 * 2 * 8192ull, "E 32³ RGBA16F block height/depth %u/%u storage %llu, expected 0/4, 262144", L.tileH, L.tileD, (unsigned long long)L.size);
        printf("  E 32³ RGBA16F (the shape of a 32³ color lookup table) block height/depth %u/%u, storage %llu (expected 0/4, 262144)\n", L.tileH, L.tileD, (unsigned long long)L.size);
    }

    // Packaged 32³ RGBA8: markers computed independently with block height/depth 0/0 or 2/1.
    // For byte 0x12, (20,11,3) is at depth block 8192 + column 4096 + GOB 2560 + intra-GOB 112 = 14960.
    // For byte 0x00, the same voxel is at slice 12288 + row 1024 + column 512 + intra-GOB 112 = 13936.
    printf("E packaged 3D block dimensions and mip reductions\n");
    for (unsigned c = 0; c < 2; c++) {
        nvn_texdesc d = {2, 0x25, 0, 0, 32, 32, 32, 3, 0, c ? 0x13 : 1};
        nvn_texlayout L; nvn_tex_layout(&d, &L);
        CHECK(L.size == 151552, "E packaged storage %llu expected 151552", (unsigned long long)L.size);
        for (unsigned l = 0; l < 3; l++) {
            unsigned th, td; nvn_tex_level_tiles(&d, l, &th, &td);
            CHECK(th == (c ? 2 - l : 0) && td == (c ? 1 : 0),
                  "E packaged byte %#x mip %u block %u/%u", d.pkg_block_h - 1, l, th, td);
        }
        CHECK(nvn_tex_level_offset(&d, 1) == 131072 && nvn_tex_level_offset(&d, 2) == 147456,
              "E packaged mip offsets must be 131072 / 147456");
        static const uint32_t xyz[3][3] = {{20,11,3}, {5,2,1}, {31,31,31}};
        static const uint64_t addr[2][3] = {{13936,4196,131068}, {14960,2148,131068}};
        uint8_t *st = calloc(L.size, 1), *lin = calloc(131072, 1);
        for (unsigned i = 0; i < 3; i++) for (unsigned k = 0; k < 4; k++) st[addr[c][i] + k] = (uint8_t)(i * 16 + k + 1);
        CHECK(!nvn_deswizzle(&d, 0, 0, st, lin, 128), "E packaged deswizzle failed");
        for (unsigned i = 0; i < 3; i++) {
            const uint8_t *p = lin + ((size_t)xyz[i][2] * 32 + xyz[i][1]) * 128 + xyz[i][0] * 4;
            int ok = 1; for (unsigned k = 0; k < 4; k++) ok &= p[k] == (uint8_t)(i * 16 + k + 1);
            CHECK(ok, "E packaged byte %#x marker %u at %llu decoded at the wrong voxel", d.pkg_block_h - 1, i, (unsigned long long)addr[c][i]);
        }
        free(st); free(lin);
    }

    // ---------- S sparse layout: Monster Hunter Rise's streamed 1024×1024 ASTC 6×6 sRGB textures (flag SPARSE, packaged block height 8 GOBs), level 0 checked against the game's data ----------
    // A 64 KB tile is 16 GOBs × 8 GOBs here. Level 0 (171 block columns = 43 GOBs) is padded to 48 GOBs × 3 block rows = 9 tiles: its dumped data decodes with no all-zero block that way
    // (2,183 unpadded). Level 1 (86 = 22 GOBs → 32, 2 block rows) is 4 tiles; level 2 (43 block columns, less than a tile's 64) starts the mip tail, packed as before; storage in whole tiles
    printf("S sparse layout (64 KB tiles: tiled levels padded to whole tiles, then the mip tail)\n");
    {
        nvn_texdesc d = {1, 0x8B, 0x20, 0, 1024, 1024, 1, 8, 0, 4 | 4 << 16}; nvn_texlayout L; nvn_tex_layout(&d, &L);
        static const uint64_t off[8] = {0, 0x90000, 0xD0000, 0xDB000, 0xDE000, 0xDEC00, 0xDF000, 0xDF200};
        static const uint32_t gobs[3] = {48, 32, 11};
        for (unsigned l = 0; l < 8; l++) CHECK(nvn_tex_level_offset(&d, l) == off[l], "S level %u offset %#llx expected %#llx", l, (unsigned long long)nvn_tex_level_offset(&d, l), (unsigned long long)off[l]);
        for (unsigned l = 0; l < 3; l++) CHECK(nvn_tex_level_gobs(&d, l) == gobs[l], "S level %u laid out %u GOBs wide, expected %u", l, nvn_tex_level_gobs(&d, l), gobs[l]);
        CHECK(L.size == 0xE0000 && L.align == 0x10000, "S storage %#llx alignment %#x, expected 0xe0000 / 0x10000", (unsigned long long)L.size, L.align);
        printf("  S 1024×1024 ASTC 6×6 sparse: levels at 0, %#llx, %#llx …, storage %#llx (expected 0x90000, 0xd0000, 0xe0000)\n", (unsigned long long)nvn_tex_level_offset(&d, 1), (unsigned long long)nvn_tex_level_offset(&d, 2), (unsigned long long)L.size);
        d.flags = 0; d.pkg_block_h = 4; nvn_tex_layout(&d, &L);   // no packaged tile width
        CHECK(nvn_tex_level_offset(&d, 1) == 0x81000 && L.size == 0xBC400 && nvn_tex_level_gobs(&d, 0) == 43, "S not sparse: level 1 %#llx storage %#llx, expected 0x81000 / 0xbc400",
              (unsigned long long)nvn_tex_level_offset(&d, 1), (unsigned long long)L.size);
    }

    // ---------- S3 sparse 3D tiles (PEANUTS): the standard 3D block shape, so each 64 KB tile holds one tw x th x td brick, tiles in x → y → z order ----------
    // Metroid Prime Remastered's 512x256x368 light volumes (BC6H 0x50, DXT1 0x42; flag SPARSE): laid out with 1-GOB block rows, a tile was 128x32x16 texels of BC6H, the game's
    // pre-swizzled bricks were read scattered over the volume and the volumetric fog came out unlit
    printf("S3 sparse 3D tiles (standard 3D block shape)\n");
    {
        static const struct { int fmt; uint32_t tw, th, td; uint64_t size; } c3[2] = {{0x50, 64, 64, 16, 0x2E00000}, {0x42, 128, 64, 16, 0x1700000}};
        for (int c = 0; c < 2; c++) {
            nvn_texdesc d = {2, c3[c].fmt, 0x20, 0, 512, 256, 368, 1, 0, 0}; nvn_texlayout L; nvn_tex_layout(&d, &L);
            uint32_t tw, th, td; nvn_tex_sparse_tiles(&d, &tw, &th, &td);
            CHECK(tw == c3[c].tw && th == c3[c].th && td == c3[c].td && L.size == c3[c].size, "S3 format %#x: tiles %ux%ux%u storage %#llx, expected %ux%ux%u / %#llx", c3[c].fmt, tw, th, td,
                  (unsigned long long)L.size, c3[c].tw, c3[c].th, c3[c].td, (unsigned long long)c3[c].size);
            uint32_t rb, rows, slices, bpb; uint64_t base; unsigned tH, tD;
            if (nvn_deswizzle_geom(&d, 0, 0, &rb, &rows, &slices, &base, &tH, &tD, &bpb)) { CHECK(0, "S3 format %#x: no geometry", c3[c].fmt); continue; }
            uint32_t ntx = 512 / tw, nty = 256 / th; int bad = 0;
            for (uint32_t z = 0; z < slices && !bad; z++) for (uint32_t y = 0; y < rows && !bad; y++) for (uint32_t x = 0; x < rb / bpb && !bad; x++) {
                uint64_t o = nvn_bl_offset(x * bpb, y, z, rb, rows, tH, tD), t = ((uint64_t)(z / td) * nty + y * 4 / th) * ntx + x * 4 / tw;
                if (o / 0x10000 != t) { bad = 1; CHECK(0, "S3 format %#x block (%u, %u, %u) at %#llx, not in tile %llu", c3[c].fmt, x, y, z, (unsigned long long)o, (unsigned long long)t); }
            }
            CHECK(!bad, "S3 format %#x: bricks", c3[c].fmt);
            d.flags = 0; nvn_tex_layout(&d, &L);   // not sparse: the automatic 1-GOB block height, 16-GOB block depth
            CHECK(L.tileH == 0 && L.tileD == 4, "S3 format %#x not sparse: block height %u depth %u, expected 0 / 4", c3[c].fmt, L.tileH, L.tileD);
        }
        printf("  S3 512x256x368 BC6H / DXT1 sparse: 64x64x16 / 128x64x16-texel tiles, one brick each\n");
    }

    // PEANUTS(upstream-candidate) begin: P packaged in 64 KB tiles without the SPARSE flag: Bayonetta 3's 1024x1024 ASTC 6x6 textures (flags IMAGE, packaged bytes 03 04: block height
    // 8 GOBs, tile width 2^4 GOBs) are laid out in its files as the sparse texture above. Each level's distinct non-zero blocks, written in that layout, must read back whole; read
    // without byte 1 (the layout before), level 0 had the 2,183 all-zero blocks a device dump showed: block columns 0-19 of rows 64-127 and 19-39 of rows 128-170
    printf("P packaged in tiles (packaged byte 1), no SPARSE flag\n");
    {
        nvn_texdesc g = {1, 0x7D, 0x20, 0, 1024, 1024, 1, 4, 0, 4 | 4 << 16}, d = {1, 0x7D, 0x4, 0, 1024, 1024, 1, 4, 0, 4 | 4 << 16}, old = d; old.pkg_block_h = 4;
        nvn_texlayout Lg, L; nvn_tex_layout(&g, &Lg); nvn_tex_layout(&d, &L);
        for (unsigned l = 0; l <= 4; l++) CHECK(nvn_tex_level_offset(&d, l) == nvn_tex_level_offset(&g, l), "P level %u at %#llx, the file's at %#llx", l, (unsigned long long)nvn_tex_level_offset(&d, l), (unsigned long long)nvn_tex_level_offset(&g, l));
        CHECK(nvn_tex_level_gobs(&d, 0) == 48 && nvn_tex_level_gobs(&d, 1) == 32 && nvn_tex_level_gobs(&d, 2) == 11, "P GOB columns %u/%u/%u, expected 48/32/11", nvn_tex_level_gobs(&d, 0), nvn_tex_level_gobs(&d, 1), nvn_tex_level_gobs(&d, 2));
        CHECK(L.size == 0xDE000 && L.align == 512, "P storage %#llx alignment %#x, expected 0xde000 / 512 (the alignment stays the flag's)", (unsigned long long)L.size, L.align);
        uint8_t *st = calloc(1, Lg.size), *lin = malloc(171 * 171 * 16), *ref = malloc(171 * 171 * 16); int whole = 1, zold = -1;
        for (unsigned l = 0; l < 4; l++) {
            uint32_t bx = ((1024u >> l) + 5) / 6; size_t n = (size_t)bx * bx * 16;
            for (size_t i = 0; i < n; i++) ref[i] = (uint8_t)(rnd() | (i % 16 == 0));   // no all-zero block
            CHECK(!nvn_swizzle(&g, l, 0, ref, bx * 16, st), "P level %u write failed", l);
            CHECK(!nvn_deswizzle(&d, l, 0, st, lin, bx * 16), "P level %u read failed", l);
            if (memcmp(lin, ref, n)) { whole = 0; printf("  ✗ P level %u reads other blocks\n", l); }
            if (l == 0) {
                nvn_deswizzle(&old, 0, 0, st, lin, bx * 16); zold = 0; int hole = 1;
                for (uint32_t y = 0; y < bx; y++) for (uint32_t x = 0; x < bx; x++) {
                    int z = 1; for (int k = 0; k < 16; k++) z &= !lin[(y * bx + x) * 16 + k];
                    zold += z; hole &= z == ((y >= 64 && y < 128 && x < 20) || (y >= 128 && x >= 19 && x < 40));
                }
                CHECK(zold == 2183 && hole, "P without byte 1: %d all-zero blocks (expected the dump's 2,183, at its places: %s)", zold, hole ? "yes" : "no");
            }
        }
        d.pkg_block_h = 4; nvn_tex_layout(&d, &L);   // byte 1 0: packed as before
        CHECK(nvn_tex_level_offset(&d, 1) == 0x81000 && nvn_tex_level_gobs(&d, 0) == 43, "P byte 1 0: level 1 %#llx, %u GOBs, expected 0x81000 / 43", (unsigned long long)nvn_tex_level_offset(&d, 1), nvn_tex_level_gobs(&d, 0));
        // SPARSE determines alignment. The packaged width determines level padding.
        nvn_texdesc packed = g, wide = g;
        packed.pkg_block_h = 4;
        wide.pkg_block_h = 4 | 5 << 16;
        nvn_texlayout lp, lw;
        nvn_tex_layout(&packed, &lp);
        nvn_tex_layout(&wide, &lw);
        CHECK(lp.align == 0x10000 && lw.align == lp.align, "P SPARSE alignment");
        CHECK(nvn_tex_level_gobs(&packed, 0) == 43 && nvn_tex_level_offset(&packed, 1) == 0x81000,
              "P SPARSE packed width");
        CHECK(nvn_tex_level_gobs(&wide, 0) == 64 && nvn_tex_level_offset(&wide, 1) == 0xc0000,
              "P SPARSE 32-GOB tiles");
        printf("  P 1024x1024 ASTC 6x6, bytes 03 04: levels at the file's offsets (0x90000, 0xd0000, 0xdb000), every block read back %s; without byte 1, %d all-zero blocks in level 0\n", whole ? "whole" : "WRONG", zold);
        checks++; if (!whole) fails++;
        free(st); free(lin); free(ref);
    }
    // PEANUTS(upstream-candidate) end

    printf("%s: %d/%d checks passed\n", fails ? "RED" : "all passed", checks - fails, checks);
    return fails ? 1 : 0;
}
