// Texture storage against shapes the original NVN driver gives (digitalhivehub ran Tears of the Kingdom's driver under emulation, nxnative PR #11; MacNativeGames 3c482a7):
// cube array depth counts layer-faces, packaged byte 0 = block height (low nibble) and block depth (high nibble), linear storage (LINEAR or LINEAR_RENDER_TARGET alone)
// counts pixel rows, also for BC. pkg is byte 0 + 1 (0 = automatic), as nvn_texdesc stores it. The MINIMAL_LAYOUT shapes (flag 0x200) are the driver's from PR #11's t_tex,
// the array and packaged ones from TotK 1.2.1's driver (sdk b9046c31, GitHub issue #183): automatic blocks only when they add no padding to the layer, else 1 GOB. The sparse (flag 0x20) shapes are block heights read off a game's guest bytes instead: a sparse texture at least one 64 KB tile wide and high
// takes its tile's block height (384x384 DXT5, 1350x270 BGRA8), a smaller one keeps the automatic one (192x160 DXT5 and 384x384 DXT1, Yoshi's Crafted World)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../nvn/nvn_tex.h"

typedef struct { const char *what; int target, format, flags; unsigned w, h, depth, levels, stride; int pkg; uint64_t size, layer, off1; unsigned align, th, td; } shape_t;
static const shape_t driver[] = {
    {"cube array RGBA8 4x4 depth 6",                9, 0x25, 0,    4, 4, 6, 1, 0, 0,         3072, 512, 0, 512, 0, 0},
    {"cube array RGBA8 64x64 depth 12, 7 levels",   9, 0x25, 0,    64, 64, 12, 7, 0, 0,      294912, 24576, 16384, 512, 3, 0},
    {"packaged 3D BC4 64^3, 7 levels, byte 0x40",   2, 0x49, 0,    64, 64, 64, 7, 0, 0x41,   163328, 163328, 131072, 512, 0, 4},
    {"packaged 3D RGBA8 32^3, byte 0x00",           2, 0x25, 0,    32, 32, 32, 1, 0, 0x01,   131072, 131072, 0, 512, 0, 0},
    {"packaged 3D RGBA8 32^3, byte 0x12",           2, 0x25, 0,    32, 32, 32, 1, 0, 0x13,   131072, 131072, 0, 512, 2, 1},
    {"packaged 2D RGBA8 64x64, byte 0x13",          1, 0x25, 0,    64, 64, 1, 1, 0, 0x14,    16384, 16384, 0, 512, 3, 0},
    {"linear RT RGBA8 260x260 stride 1152",         1, 0x25, 0x40, 260, 260, 1, 1, 1152, 0,  299520, 299520, 0, 128, 0, 0},
    {"linear RT RGBA8 1x1 stride 128",              1, 0x25, 0x40, 1, 1, 1, 1, 128, 0,       128, 128, 0, 128, 0, 0},
    {"linear BC1 64x64 stride 128",                 1, 0x42, 0x10, 64, 64, 1, 1, 128, 0,     8192, 8192, 0, 32, 0, 0},
    {"minimal RG8 260x260, 9 levels",               1, 0x0d, 0x200, 260, 260, 1, 9, 0, 0,   214528, 214528, 152064, 512, 0, 0},
    {"minimal RGB565 320x320 (Depths)",             1, 0x3c, 0x200, 320, 320, 1, 1, 0, 0,   204800, 204800, 0, 512, 0, 0},
    {"minimal RGB5A1 320x320 (Depths)",             1, 0x3b, 0x200, 320, 320, 1, 1, 0, 0,   204800, 204800, 0, 512, 0, 0},
    {"minimal RGBA8 64x128, no padding: automatic", 1, 0x25, 0x200, 64, 128, 1, 1, 0, 0,    32768, 32768, 0, 512, 4, 0},
    {"minimal R8 8x1920, 11 levels",                1, 0x01, 0x200, 8, 1920, 1, 11, 0, 0,   246784, 246784, 122880, 512, 0, 0},
    {"minimal 3D RGBA8 64x64x8: automatic",         2, 0x25, 0x200, 64, 64, 8, 1, 0, 0,     131072, 131072, 0, 512, 0, 3},
    {"minimal 3D RGBA8 64x64x9",                    2, 0x25, 0x200, 64, 64, 9, 1, 0, 0,     147456, 147456, 0, 512, 0, 0},
    {"minimal 2D array RGBA8 64x64x3, 7 levels",    4, 0x25, 0x200, 64, 64, 3, 7, 0, 0,     70656, 23552, 16384, 512, 0, 0},
    {"minimal RGB565 320x320, packaged byte 0x04",  1, 0x3c, 0x200, 320, 320, 1, 1, 0, 5,   245760, 245760, 0, 512, 4, 0},
    {"sparse DXT5 192x160, under a tile",           1, 0x48, 0x20, 192, 160, 1, 1, 0, 0,     0x10000, 0x10000, 0, 0x10000, 2, 0},
    {"sparse DXT1 384x384, narrower than a tile",   1, 0x45, 0x20, 384, 384, 1, 1, 0, 0,     0x20000, 0x20000, 0, 0x10000, 4, 0},
    {"sparse DXT5 384x384, a tile wide",            1, 0x48, 0x20, 384, 384, 1, 1, 0, 0,     0x40000, 0x40000, 0, 0x10000, 3, 0},
    {"sparse BGRA8 1350x270",                       1, 0x9c, 0x20, 1350, 270, 1, 1, 0, 0,    0x210000, 0x210000, 0, 0x10000, 4, 0},
    {"sparse ASTC 6x5 256x1024, packaged 04 00",    1, 0x7c, 0x20, 256, 1024, 1, 1, 0, 5,    0x30000, 0x30000, 0, 0x10000, 4, 0},          // packed: 11 GOBs wide (Village in the Shade)
    {"sparse ASTC 6x5 2048x2048, packaged 03 04",   1, 0x7c, 0x20, 2048, 2048, 1, 1, 0, 0x40004, 0x2a0000, 0x2a0000, 0, 0x10000, 3, 0},   // tiled: 96 GOBs wide
};

static void *prep_dst;
static size_t prep_len;
static int prep_calls;
static void rec_prepare(void *dst, size_t len) { prep_dst = dst; prep_len = len; prep_calls++; }
static void reset_prepare(void) { prep_dst = NULL; prep_len = 0; prep_calls = 0; }

static int check_fill(const uint8_t *buf, size_t len, uint8_t val) {
    for (size_t i = 0; i < len; i++) if (buf[i] != val) return 0;
    return 1;
}

static int test_linear_writes(int *total_checks) {
    int fail = 0, checks = 0;

    // 1. 1920x1080 full frame write (LINEAR | VIDEO_DECODE, implicit stride = 7680).
    checks++;
    {
        nvn_texdesc d = {.target = 1, .format = 0x25, .flags = 0x12, .width = 1920, .height = 1080, .depth = 1, .levels = 1};
        nvn_texlayout l; nvn_tex_layout(&d, &l);
        size_t want_size = (size_t)1920 * 4u * 1080u;
        uint8_t *dst = calloc(1, l.size);
        uint8_t *src = malloc(want_size);
        if (!dst || !src) {
            fail++; printf("FAIL linear 1920x1080: OOM\n");
        } else {
            for (size_t i = 0; i < want_size; i++) src[i] = (uint8_t)((i * 37u + 13u) & 0xffu);
            reset_prepare();
            size_t out_stride = 0, out_src_stride = 0;
            int rc = nvn_tex_write_linear(&d, &l, 0, 0, 0, 0, 0, 1920, 1080, 1, 0, dst, src, &out_stride, &out_src_stride, rec_prepare);
            if (l.size != want_size || nvn_tex_linear_stride(&d, &l, 0) != 7680 || rc != 1 || out_stride != 7680 || out_src_stride != 7680 ||
                prep_calls != 1 || prep_dst != dst || prep_len != want_size || memcmp(dst, src, want_size) != 0) {
                fail++;
                printf("FAIL linear 1920x1080: rc=%d size=%llu stride=%zu src_stride=%zu prep=%d\n",
                       rc, (unsigned long long)l.size, out_stride, out_src_stride, prep_calls);
            }
        }
        free(src);
        free(dst);
    }

    // 2a. Partial write with implicit 32-byte LINEAR alignment and padded source stride, preserving untouched bytes.
    checks++;
    {
        nvn_texdesc d = {.target = 1, .format = 0x25, .flags = 0x10, .width = 5, .height = 4, .depth = 1, .levels = 1};
        nvn_texlayout l; nvn_tex_layout(&d, &l);
        uint8_t dst[128];
        memset(dst, 0xA5, sizeof dst);
        uint8_t src[32];
        memset(src, 0x5A, sizeof src);
        for (int i = 0; i < 8; i++) { src[i] = (uint8_t)(0x10 + i); src[16 + i] = (uint8_t)(0x20 + i); }
        reset_prepare();
        size_t out_stride = 0, out_src_stride = 0;
        int rc = nvn_tex_write_linear(&d, &l, 0, 0, 1, 1, 0, 2, 2, 1, 16, dst, src, &out_stride, &out_src_stride, rec_prepare);
        int ok = l.size == 128 && nvn_tex_linear_stride(&d, &l, 0) == 32 && rc == 1 && out_stride == 32 && out_src_stride == 16 &&
                 prep_calls == 1 && prep_dst == dst + 32 + 4 && prep_len == 32 + 8 &&
                 check_fill(dst, 32 + 4, 0xA5) &&
                 memcmp(dst + 32 + 4, src, 8) == 0 &&
                 check_fill(dst + 32 + 12, 32 - 8, 0xA5) &&
                 memcmp(dst + 64 + 4, src + 16, 8) == 0 &&
                 check_fill(dst + 64 + 12, sizeof dst - (64 + 12), 0xA5);
        if (!ok) {
            fail++;
            printf("FAIL linear partial 5x4: rc=%d size=%llu stride=%zu src_stride=%zu prep=%d\n",
                   rc, (unsigned long long)l.size, out_stride, out_src_stride, prep_calls);
        }
    }

    // 2b. Partial write with implicit 128-byte LINEAR_RENDER_TARGET alignment, preserving untouched bytes and padding.
    checks++;
    {
        nvn_texdesc d = {.target = 1, .format = 0x25, .flags = 0x40, .width = 5, .height = 4, .depth = 1, .levels = 1};
        nvn_texlayout l; nvn_tex_layout(&d, &l);
        uint8_t dst[512];
        memset(dst, 0xA5, sizeof dst);
        uint8_t src[8] = {1, 2, 3, 4, 5, 6, 7, 8};
        reset_prepare();
        size_t out_stride = 0, out_src_stride = 0;
        int rc = nvn_tex_write_linear(&d, &l, 0, 0, 2, 2, 0, 2, 1, 1, 0, dst, src, &out_stride, &out_src_stride, rec_prepare);
        int ok = l.size == 512 && nvn_tex_linear_stride(&d, &l, 0) == 128 && rc == 1 && out_stride == 128 && out_src_stride == 8 &&
                 prep_calls == 1 && prep_dst == dst + 2 * 128 + 8 && prep_len == 8 &&
                 check_fill(dst, 2 * 128 + 8, 0xA5) &&
                 memcmp(dst + 2 * 128 + 8, src, 8) == 0 &&
                 check_fill(dst + 2 * 128 + 16, sizeof dst - (2 * 128 + 16), 0xA5);
        if (!ok) {
            fail++;
            printf("FAIL linear RT partial 5x4: rc=%d size=%llu stride=%zu\n", rc, (unsigned long long)l.size, out_stride);
        }
    }

    // 3. Explicit stride precedence over implicit alignment.
    checks++;
    {
        nvn_texdesc d = {.target = 1, .format = 0x25, .flags = 0x10, .width = 5, .height = 4, .depth = 1, .levels = 1, .stride = 256};
        nvn_texlayout l; nvn_tex_layout(&d, &l);
        uint8_t dst[1024];
        memset(dst, 0xA5, sizeof dst);
        uint8_t src[16];
        for (int i = 0; i < 16; i++) src[i] = (uint8_t)(0x40 + i);
        reset_prepare();
        size_t out_stride = 0;
        int rc = nvn_tex_write_linear(&d, &l, 0, 0, 3, 1, 0, 2, 2, 1, 0, dst, src, &out_stride, NULL, rec_prepare);
        int ok = l.size == 1024 && nvn_tex_linear_stride(&d, &l, 0) == 256 && rc == 1 && out_stride == 256 &&
                 prep_calls == 1 && prep_dst == dst + 256 + 12 && prep_len == 256 + 8 &&
                 check_fill(dst, 256 + 12, 0xA5) &&
                 memcmp(dst + 256 + 12, src, 8) == 0 &&
                 check_fill(dst + 256 + 20, 256 - 8, 0xA5) &&
                 memcmp(dst + 512 + 12, src + 8, 8) == 0 &&
                 check_fill(dst + 512 + 20, sizeof dst - (512 + 20), 0xA5);
        if (!ok) {
            fail++;
            printf("FAIL explicit stride precedence: rc=%d size=%llu stride=%zu\n", rc, (unsigned long long)l.size, out_stride);
        }
    }

    // 4. Reject undersized storage stride, undersized source row stride, and truncated storage.
    checks++;
    {
        nvn_texdesc d_small = {.target = 1, .format = 0x25, .flags = 0x10, .width = 5, .height = 4, .depth = 1, .levels = 1, .stride = 16};
        nvn_texlayout l_small; nvn_tex_layout(&d_small, &l_small);
        uint8_t dst[128], src[80];
        memset(dst, 0xA5, sizeof dst);
        memset(src, 0x33, sizeof src);
        reset_prepare();
        int rc1 = nvn_tex_write_linear(&d_small, &l_small, 0, 0, 0, 0, 0, 5, 4, 1, 0, dst, src, NULL, NULL, rec_prepare);
        nvn_texdesc d_ok = {.target = 1, .format = 0x25, .flags = 0x10, .width = 5, .height = 4, .depth = 1, .levels = 1};
        nvn_texlayout l_ok; nvn_tex_layout(&d_ok, &l_ok);
        int rc2 = nvn_tex_write_linear(&d_ok, &l_ok, 0, 0, 0, 0, 0, 2, 2, 1, 4, dst, src, NULL, NULL, rec_prepare);
        nvn_texlayout l_trunc = l_ok; l_trunc.size = 16;
        int rc3 = nvn_tex_write_linear(&d_ok, &l_trunc, 0, 0, 0, 0, 0, 2, 2, 1, 0, dst, src, NULL, NULL, rec_prepare);
        if (nvn_tex_linear_stride(&d_small, &l_small, 20) != 16 || rc1 != -2 || rc2 != -2 || rc3 != -2 ||
            prep_calls != 0 || !check_fill(dst, sizeof dst, 0xA5)) {
            fail++;
            printf("FAIL undersized stride rejection: rc1=%d rc2=%d rc3=%d prep=%d\n", rc1, rc2, rc3, prep_calls);
        }
    }

    // 5. Empty and invalid regions (out-of-bounds, non-2D target, nonzero level/layer/zoffset, compressed format).
    checks++;
    {
        nvn_texdesc d = {.target = 1, .format = 0x25, .flags = 0x10, .width = 5, .height = 4, .depth = 1, .levels = 1};
        nvn_texlayout l; nvn_tex_layout(&d, &l);
        uint8_t dst[128], src[16];
        memset(dst, 0xA5, sizeof dst);
        memset(src, 0x77, sizeof src);
        reset_prepare();
        int rc_empty_w = nvn_tex_write_linear(&d, &l, 0, 0, 0, 0, 0, 0, 2, 1, 0, dst, src, NULL, NULL, rec_prepare);
        int rc_empty_h = nvn_tex_write_linear(&d, &l, 0, 0, 0, 0, 0, 2, 0, 1, 0, dst, src, NULL, NULL, rec_prepare);
        int rc_oob = nvn_tex_write_linear(&d, &l, 0, 0, 4, 0, 0, 2, 1, 1, 0, dst, src, NULL, NULL, rec_prepare);
        int rc_lvl = nvn_tex_write_linear(&d, &l, 1, 0, 0, 0, 0, 1, 1, 1, 0, dst, src, NULL, NULL, rec_prepare);
        int rc_lay = nvn_tex_write_linear(&d, &l, 0, 1, 0, 0, 0, 1, 1, 1, 0, dst, src, NULL, NULL, rec_prepare);
        int rc_z = nvn_tex_write_linear(&d, &l, 0, 0, 0, 0, 1, 1, 1, 1, 0, dst, src, NULL, NULL, rec_prepare);
        nvn_texdesc d_3d = {.target = 2, .format = 0x25, .flags = 0x10, .width = 4, .height = 4, .depth = 2, .levels = 1};
        nvn_texlayout l_3d; nvn_tex_layout(&d_3d, &l_3d);
        int rc_3d = nvn_tex_write_linear(&d_3d, &l_3d, 0, 0, 0, 0, 0, 1, 1, 1, 0, dst, src, NULL, NULL, rec_prepare);
        nvn_texdesc d_bc1 = {.target = 1, .format = 0x42, .flags = 0x10, .width = 64, .height = 64, .depth = 1, .levels = 1, .stride = 128};
        nvn_texlayout l_bc1; nvn_tex_layout(&d_bc1, &l_bc1);
        int rc_bc1 = nvn_tex_write_linear(&d_bc1, &l_bc1, 0, 0, 0, 0, 0, 4, 4, 1, 0, dst, src, NULL, NULL, rec_prepare);
        if (rc_empty_w != 0 || rc_empty_h != 0 || rc_oob != -1 || rc_lvl != -1 || rc_lay != -1 || rc_z != -1 ||
            rc_3d != -1 || rc_bc1 != -1 || prep_calls != 0 || !check_fill(dst, sizeof dst, 0xA5)) {
            fail++;
            printf("FAIL empty/invalid regions: empty=(%d,%d) oob=%d lvl=%d lay=%d z=%d 3d=%d bc1=%d prep=%d\n",
                   rc_empty_w, rc_empty_h, rc_oob, rc_lvl, rc_lay, rc_z, rc_3d, rc_bc1, prep_calls);
        }
    }

    *total_checks = checks;
    return fail;
}

int main(void) {
    int fail = 0, n = (int)(sizeof driver / sizeof *driver);
    for (int i = 0; i < n; i++) {
        const shape_t *c = &driver[i];
        nvn_texdesc d = {.target = c->target, .format = c->format, .flags = c->flags, .width = c->w, .height = c->h, .depth = c->depth, .levels = c->levels, .stride = c->stride, .pkg_block_h = c->pkg};
        nvn_texlayout l; nvn_tex_layout(&d, &l);
        uint64_t off1 = c->levels > 1 ? nvn_tex_level_offset(&d, 1) : 0;
        if (l.size != c->size || l.layer_size != c->layer || off1 != c->off1 || l.align != c->align || l.tileH != c->th || l.tileD != c->td) {
            fail++;
            printf("FAIL %s: size %llu layer %llu level 1 at %llu align %u block %u/%u; driver %llu %llu %llu %u %u/%u\n", c->what, (unsigned long long)l.size, (unsigned long long)l.layer_size,
                   (unsigned long long)off1, l.align, l.tileH, l.tileD, (unsigned long long)c->size, (unsigned long long)c->layer, (unsigned long long)c->off1, c->align, c->th, c->td);
        }
    }
    nvn_texdesc icon = {.target = 1, .format = 0x48, .flags = 0x20, .width = 192, .height = 160, .depth = 1, .levels = 1};
    uint32_t tw, th, td; int tiled = nvn_tex_sparse_tiles(&icon, &tw, &th, &td);
    if (tw != 256 || th != 256 || tiled) { fail++; printf("FAIL sparse DXT5 192x160: tile %ux%u texels, %d tiled levels; want 256x256, 0\n", tw, th, tiled); }
    int lin_checks = 0;
    int lin_fail = test_linear_writes(&lin_checks);
    printf("t_tex_layout: %d of %d shapes and %d of %d linear write checks match\n",
           n + 1 - fail, n + 1, lin_checks - lin_fail, lin_checks);
    return (fail + lin_fail) != 0;
}
