"""Exercise PNTPGRP3 learned-program format, hashing, upgrade, and build.gradle check."""
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]

HARNESS = r'''
#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define VKA_NSTAGE 8
#define VKA_FS_RETYPE 4
#define VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST 3
#define VK_NULL_HANDLE ((void *)0)
#define GPL_SHADERS 2

typedef struct { uint64_t key; } vka_shader;
typedef struct { int dummy; } vka_layout;
typedef struct {
    uint8_t topo, vin_static;
    uint8_t fs_variant, alpha_func, a2c, samples, depth_clamp, poly_mode, gl_depth, gs_fx, patch_cp;
    uint32_t vin_u, vin_s;
    uint64_t tex_u[5], tex_s[5];
} vka_gkey;
typedef struct { vka_gkey k; } pstate;

static struct { int vin_dyn; } V = { .vin_dyn = 0 };
static _Atomic int g_prep_depth_zero = 1;
static int g_pushed_count = 0;
static int g_pstate_calls = 0;
static vka_gkey g_last_gkey;

static uint64_t fnv(const void *p, size_t n, uint64_t h) {
    const uint8_t *b = (const uint8_t *)p;
    for (size_t i = 0; i < n; i++) { h ^= b[i]; h *= 1099511628211ull; }
    return h;
}

typedef struct { uint8_t md[6][8]; uint8_t n, fs_variant, alpha_func, a2c, samples, depth_clamp, poly_mode, pad; uint32_t vin_u, vin_s; } prec;
_Static_assert(sizeof(prec) == 64, "prec is a file record");
typedef struct { prec p; uint64_t tex_u[5], tex_s[5]; } lrec;
_Static_assert(sizeof(lrec) == 144, "lrec is a PNTPGRP3 file record");
typedef struct { uint64_t magic, rec_size; } plearn_hdr;
_Static_assert(sizeof(plearn_hdr) == 16, "plearn_hdr is 16 bytes");
#define PLEARN_MAGIC 0x3350524750544e50ull

static lrec g_last_pushed;
static void pf_push(const lrec *r, int set) { (void)set; g_last_pushed = *r; g_pushed_count++; }
static int vka_shaders_by_keys(const uint8_t md[6][8], unsigned n, vka_shader *sh[VKA_NSTAGE]) {
    (void)md; (void)n;
    static vka_shader dummy;
    sh[0] = &dummy;
    return 1;
}
static int vka_layout_of(vka_shader *const sh[VKA_NSTAGE], int compute, vka_layout *lay) {
    (void)sh; (void)compute; lay->dummy = 1; return 1;
}
static int pstate_fill(pstate *P, vka_shader *const sh[VKA_NSTAGE], const vka_layout *lay, const vka_gkey *k) {
    (void)sh; (void)lay;
    P->k = *k;
    g_last_gkey = *k;
    g_pstate_calls++;
    return 1;
}
static void *gpl_link(pstate *P, const vka_gkey *k, int mode) { (void)P; (void)k; (void)mode; return (void *)(uintptr_t)1; }

PREC_HASH
LREC_HASH
PLEARN_PARSE
PROG_PARTS
PF_LEARN_DRAW

static uint64_t old_prec_hash(const prec *r) {
    uint64_t h = 0;
    for (unsigned i = 0; i < r->n && i < 6; i++) h += fnv(r->md[i], 8, 1469598103934665603ull) * 0x9e3779b97f4a7c15ull;
    h ^= fnv(&r->fs_variant, sizeof *r - offsetof(prec, fs_variant), 1469598103934665603ull) * ((r->fs_variant | r->alpha_func | r->a2c | r->depth_clamp | r->poly_mode | r->vin_u | r->vin_s | (r->samples > 1)) ? 1 : 0);
    return h ? h : 1;
}

int main(void) {
    /* 1. prec_hash matches old formula for all 256 state combos when pad == 0 */
    for (unsigned mask = 0; mask < 256; mask++) {
        prec r;
        memset(&r, 0, sizeof r);
        r.n = 2;
        r.md[0][0] = 0x12; r.md[1][0] = 0x34;
        r.fs_variant = (mask & 1) ? 1 : 0;
        r.alpha_func = (mask & 2) ? 4 : 0;
        r.a2c = (mask & 4) ? 1 : 0;
        r.samples = (mask & 8) ? 4 : 1;
        r.depth_clamp = (mask & 16) ? 1 : 0;
        r.poly_mode = (mask & 32) ? 1 : 0;
        r.vin_u = (mask & 64) ? 0x3u : 0;
        r.vin_s = (mask & 128) ? 0x4u : 0;
        assert(prec_hash(&r) == old_prec_hash(&r));
    }

    /* Non-zero pad (patch_cp) changes prec_hash */
    prec p0, p1;
    memset(&p0, 0, sizeof p0);
    p0.n = 2; p0.samples = 1; p0.md[0][0] = 0xaa;
    p1 = p0; p1.pad = 4;
    assert(prec_hash(&p0) != prec_hash(&p1));

    /* 2. lrec_hash equals prec_hash when tex_u/tex_s are zero, differs otherwise */
    lrec lr;
    memset(&lr, 0, sizeof lr);
    lr.p = p0;
    assert(lrec_hash(&lr) == prec_hash(&p0));
    for (int st = 0; st < 5; st++) {
        lrec lu = lr;
        lu.tex_u[st] = 1ull << st;
        assert(lrec_hash(&lu) != lrec_hash(&lr));
        assert(lrec_hash(&lu) != 0);

        lrec ls = lr;
        ls.tex_s[st] = 1ull << (st + 10);
        assert(lrec_hash(&ls) != lrec_hash(&lr));
        assert(lrec_hash(&ls) != 0);
    }

    /* 3. plearn_parse: legacy 64-byte records */
    prec leg[3];
    memset(leg, 0, sizeof leg);
    for (int i = 0; i < 3; i++) { leg[i].n = 2; leg[i].samples = 1; leg[i].md[0][0] = (uint8_t)(i + 1); }
    lrec out[4];
    int is_leg = 0;
    size_t n = plearn_parse((const uint8_t *)leg, sizeof leg, out, 4, &is_leg);
    assert(n == 3 && is_leg == 1);
    for (int i = 0; i < 3; i++) {
        assert(out[i].p.md[0][0] == (uint8_t)(i + 1));
        for (int s = 0; s < 5; s++) assert(out[i].tex_u[s] == 0 && out[i].tex_s[s] == 0);
    }

    /* 4. plearn_parse: PNTPGRP3 with 0, 1 (160B), 3 (448B, div by 64!) */
    uint8_t buf[sizeof(plearn_hdr) + 3 * sizeof(lrec)];
    plearn_hdr hdr = { PLEARN_MAGIC, sizeof(lrec) };
    memcpy(buf, &hdr, sizeof hdr);
    for (int i = 0; i < 3; i++) {
        lrec r;
        memset(&r, 0, sizeof r);
        r.p.n = 2; r.p.samples = 1; r.p.pad = (uint8_t)(i + 3);
        r.tex_u[i] = 0x11223344ull + (uint64_t)i;
        r.tex_s[4] = 0x55667788ull;
        memcpy(buf + sizeof hdr + (size_t)i * sizeof(lrec), &r, sizeof r);
    }
    assert(plearn_parse(buf, sizeof(plearn_hdr), out, 4, &is_leg) == 0 && is_leg == 0);
    assert(plearn_parse(buf, sizeof(plearn_hdr) + sizeof(lrec), out, 4, &is_leg) == 1 && is_leg == 0);
    assert(plearn_parse(buf, sizeof buf, out, 4, &is_leg) == 3 && is_leg == 0);
    for (int i = 0; i < 3; i++) {
        assert(out[i].p.pad == (uint8_t)(i + 3));
        assert(out[i].tex_u[i] == 0x11223344ull + (uint64_t)i);
        assert(out[i].tex_s[4] == 0x55667788ull);
    }

    /* 5. Malformed PNTPGRP3 (including 64-byte length!) must NOT fall back to 64-byte parsing */
    uint8_t bad64[64];
    memset(bad64, 0, sizeof bad64);
    memcpy(bad64, &hdr.magic, 8);
    assert(plearn_parse(bad64, sizeof bad64, out, 4, &is_leg) == 0 && is_leg == 0);
    assert(plearn_parse(bad64, 8, out, 4, &is_leg) == 0 && is_leg == 0);
    plearn_hdr bad_hdr = { PLEARN_MAGIC, 64 };
    memcpy(bad64, &bad_hdr, sizeof bad_hdr);
    assert(plearn_parse(bad64, sizeof bad64, out, 4, &is_leg) == 0 && is_leg == 0);

    /* 6. pf_learn_draw -> prog_parts round-trip for tex_u, tex_s, patch_cp */
    vka_shader vs = { 0x1111222233334444ull }, fs = { 0x5555666677778888ull };
    vka_shader *sh[VKA_NSTAGE] = { &vs, &fs, 0 };
    vka_gkey gk;
    memset(&gk, 0, sizeof gk);
    gk.samples = 1; gk.patch_cp = 4;
    gk.tex_u[1] = 0xaa; gk.tex_s[3] = 0xbb;
    pf_learn_draw(sh, &gk);
    assert(g_pushed_count == 1);
    assert(g_last_pushed.p.pad == 4);
    assert(g_last_pushed.tex_u[1] == 0xaa && g_last_pushed.tex_s[3] == 0xbb);
    assert(prog_parts(&g_last_pushed) == 1);
    assert(g_pstate_calls == 1);
    assert(g_last_gkey.patch_cp == 4);
    assert(g_last_gkey.tex_u[1] == 0xaa && g_last_gkey.tex_s[3] == 0xbb);

    return 0;
}
'''


def gradle_accepts(data: bytes) -> bool:
    """Mirror android/app/build.gradle vk_programs.bin validation."""
    n = len(data)
    has_v3_magic = n >= 8 and data[:8] == b'PNTPGRP3'
    is_v3 = has_v3_magic and n >= 16 and struct.unpack('<Q', data[8:16])[0] == 144 and (n - 16) % 144 == 0
    is_v2 = (not has_v3_magic) and (n % 64 == 0)
    return is_v3 or is_v2


class PsoLearnFormatTests(unittest.TestCase):
    @unittest.skipUnless(shutil.which('cc'), 'C compiler required')
    def test_pntpgrp3_c_logic(self):
        source = (ROOT / 'dm/gfx/vk_android/vka_pso.c').read_text()
        p_prec = source.index('static uint64_t prec_hash(')
        p_lrec = source.index('static uint64_t lrec_hash(', p_prec)
        p_parse = source.index('static size_t plearn_parse(', p_lrec)
        p_pl = source.index('static int pl_add(', p_parse)
        p_pp = source.index('static int prog_parts(', p_pl)
        p_pp_end = source.index('// The preparing step', p_pp)
        p_learn = source.index('static void pf_learn_draw(', p_pp_end)
        p_learn_end = source.index('// On a line of its own', p_learn)

        c_src = (HARNESS
                 .replace('PREC_HASH', source[p_prec:p_lrec])
                 .replace('LREC_HASH', source[p_lrec:p_parse])
                 .replace('PLEARN_PARSE', source[p_parse:p_pl])
                 .replace('PROG_PARTS', source[p_pp:p_pp_end])
                 .replace('PF_LEARN_DRAW', source[p_learn:p_learn_end]))

        with tempfile.TemporaryDirectory(prefix='peanuts-learn-fmt-') as td:
            path = Path(td)
            src, exe = path / 'test.c', path / 'test'
            src.write_text(c_src)
            subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror',
                            '-pthread', '-fsanitize=address,undefined', str(src), '-o', str(exe)], check=True)
            subprocess.run([str(exe)], cwd=td, check=True)

    def test_build_gradle_vk_programs_validation(self):
        gradle = (ROOT / 'android/app/build.gradle').read_text()
        self.assertIn("PNTPGRP3", gradle)
        self.assertIn("144L", gradle)
        self.assertTrue(gradle_accepts(b'\0' * 64))
        self.assertTrue(gradle_accepts(b'PNTPGRP3' + struct.pack('<Q', 144)))
        self.assertTrue(gradle_accepts(b'PNTPGRP3' + struct.pack('<Q', 144) + b'\0' * 144))
        self.assertTrue(gradle_accepts(b'PNTPGRP3' + struct.pack('<Q', 144) + b'\0' * (3 * 144)))
        self.assertTrue(gradle_accepts(b'PNTPGRP3' + struct.pack('<Q', 144) + b'\0' * (89 * 144)))
        self.assertFalse(gradle_accepts(b'PNTPGRP3' + b'\0' * 56))
        self.assertFalse(gradle_accepts(b'PNTPGRP3' + struct.pack('<Q', 64) + b'\0' * 48))
        self.assertFalse(gradle_accepts(b'\0' * 100))


if __name__ == '__main__':
    unittest.main()
