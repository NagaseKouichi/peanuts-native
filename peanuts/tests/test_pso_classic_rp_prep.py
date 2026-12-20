"""Exercise classic-RP prep skip and miss logging in dm/gfx/vk_android/vka_pso.c."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]

HARNESS = r'''
#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vka_pwquiesce.h"

#define VKA_NSTAGE 8
#define PP_MAXT 8

typedef struct { uint64_t key; } vka_shader;
typedef struct {
    uint8_t fs_variant, alpha_func, a2c, samples, depth_clamp, poly_mode, gl_depth, gs_fx, patch_cp;
    uint32_t vin_u, vin_s;
    uint64_t tex_u[5], tex_s[5];
} vka_gkey;

static int g_classic_rp = 0;
static int g_gpl = 1;
static int g_vka_init_ok = 1;
static int g_pc_open_calls = 0;
static int g_pg_open_calls = 0;
static int g_vlog_count = 0;
static char g_last_vlog[512];

static int vka_classic_rp(void) { return g_classic_rp; }
static int gpl_on(void) { return g_gpl; }
static int vka_init(void) { return g_vka_init_ok; }
static int vka_env_val = 1;
static int VKA_ENV(const char *name, int def) { (void)name; (void)def; return vka_env_val; }
static void pc_open(void) { g_pc_open_calls++; }
static void pg_open(void) { g_pg_open_calls++; }
static void VLOG(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_last_vlog, sizeof g_last_vlog, fmt, ap);
    va_end(ap);
    g_vlog_count++;
}
static void VRED_ONCE(const char *fmt, ...) { (void)fmt; }
static uint64_t now_ns(void) { return 0; }
static uint64_t fnv(const void *p, size_t n, uint64_t h) {
    const uint8_t *b = (const uint8_t *)p;
    for (size_t i = 0; i < n; i++) { h ^= b[i]; h *= 1099511628211ull; }
    return h;
}

typedef struct { uint8_t md[6][8]; uint8_t n, fs_variant, alpha_func, a2c, samples, depth_clamp, poly_mode, pad; uint32_t vin_u, vin_s; } prec;
_Static_assert(sizeof(prec) == 64, "prec is a file record");
typedef struct { prec p; uint64_t tex_u[5], tex_s[5]; } lrec;
typedef struct { uint64_t magic, rec_size; } plearn_hdr;
#define PLEARN_MAGIC 0x3350524750544e50ull

static size_t g_npairs = 0, g_nlearn = 0;
static uint64_t *g_pl_set = NULL;
static size_t g_pl_cap = 0, g_pl_n = 0;
static pthread_mutex_t g_pl_mu = PTHREAD_MUTEX_INITIALIZER;
static _Atomic uint32_t g_pairs_done = 0, g_learn_done = 0;
static void *g_pcl = (void *)(uintptr_t)1;
static char g_pcl_path[64] = "parts.cache";
static _Atomic uint64_t g_pp_next = 0, g_pp_made = 0, g_pp_quick = 0, g_pp_none = 0, g_pp_ns = 0;
static _Atomic uint32_t g_pp_cur[PP_MAXT];
static _Atomic uint32_t g_pp_left = UINT32_MAX, g_pg_skipped = 0;
static _Atomic int g_pp_skip = 0;
static vka_pwq g_pw_quiesce = VKA_PWQ_INIT;
static _Atomic int g_pw_processed = 0, g_pw_start_total = 0;
static uint32_t g_pp_total = 999, g_pp_base_pairs = 0, g_pp_base_learn = 0;
static _Atomic uint64_t g_ln_unready = 0, g_mr_unlisted = 0, g_mr_state = 0, g_mr_listed = 0;
static pthread_mutex_t g_save_mu = PTHREAD_MUTEX_INITIALIZER, g_mu = PTHREAD_MUTEX_INITIALIZER;
static struct { int n; } g_lib[4];
enum { L_PRE = 1, L_FS = 2, L_PREFS = 3 };
static void *pp_main(void *a) { (void)a; return NULL; }
static void pp_mark(uint32_t upto) { (void)upto; }
static void pcl_save(int force) { (void)force; }
static size_t vka_shader_drop_modules(void) { return 0; }
static void usleep(unsigned usec) { (void)usec; }

PREC_HASH
PL_ADD
PP_PREPARE
LN_MISS_NOTE

static void reset_state(void) {
    g_classic_rp = 0;
    g_gpl = 1;
    g_vka_init_ok = 1;
    vka_env_val = 1;
    g_pc_open_calls = 0;
    g_pg_open_calls = 0;
    g_vlog_count = 0;
    g_last_vlog[0] = 0;
    g_pp_total = 999;
    g_npairs = 0;
    g_nlearn = 0;
    atomic_store(&g_pairs_done, 0);
    atomic_store(&g_learn_done, 0);
    atomic_store(&g_ln_unready, 0);
    atomic_store(&g_mr_unlisted, 0);
    atomic_store(&g_mr_state, 0);
    atomic_store(&g_mr_listed, 0);
    free(g_pl_set);
    g_pl_set = NULL;
    g_pl_cap = 0;
    g_pl_n = 0;
}

static void fill_prog(vka_shader *vs, vka_shader *fs, vka_shader *sh[VKA_NSTAGE], uint64_t vk, uint64_t fk) {
    memset(sh, 0, sizeof(vka_shader *) * VKA_NSTAGE);
    vs->key = vk;
    fs->key = fk;
    sh[0] = vs;
    sh[1] = fs;
}

static uint64_t hash_for(vka_shader *const sh[VKA_NSTAGE]) {
    prec r;
    memset(&r, 0, sizeof r);
    r.samples = 1;
    for (int st = 0; st < VKA_NSTAGE; st++) {
        if (sh[st] && r.n < 6) {
            uint64_t kk = sh[st]->key;
            for (int b = 0; b < 8; b++) r.md[r.n][b] = (uint8_t)(kk >> (56 - 8 * b));
            r.n++;
        }
    }
    return prec_hash(&r);
}

int main(void) {
    vka_shader vs, fs;
    vka_shader *sh[VKA_NSTAGE];
    vka_gkey k;

    /* 1. pp_prepare skips under DM_VK_CLASSIC_RP=1 */
    reset_state();
    g_classic_rp = 1;
    pp_prepare();
    assert(g_pc_open_calls == 1);
    assert(g_pg_open_calls == 0);
    assert(g_pp_total == 999);
    assert(g_vlog_count == 1);
    assert(strstr(g_last_vlog, "skipped under classic render passes") != NULL);

    /* 2. ln_miss_note under DM_VK_CLASSIC_RP=1: counts g_ln_unready & g_mr_*, suppresses VLOG */
    reset_state();
    g_classic_rp = 1;
    fill_prog(&vs, &fs, sh, 0x1111222233334444ull, 0x5555666677778888ull);
    memset(&k, 0, sizeof k);
    k.samples = 1;
    for (int i = 0; i < 5; i++) ln_miss_note(sh, &k);
    assert(atomic_load(&g_ln_unready) == 5);
    assert(atomic_load(&g_mr_unlisted) == 5);
    assert(g_vlog_count == 0);

    /* 3. ln_miss_note under dynamic rendering: unlisted vs pending vs listed */
    reset_state();
    fill_prog(&vs, &fs, sh, 0xaaaa000000000001ull, 0xbbbb000000000002ull);
    memset(&k, 0, sizeof k);
    k.samples = 1;
    ln_miss_note(sh, &k);
    assert(atomic_load(&g_mr_unlisted) == 1);
    assert(strstr(g_last_vlog, "not in the lists") != NULL);

    pthread_mutex_lock(&g_pl_mu);
    pl_add(hash_for(sh));
    pthread_mutex_unlock(&g_pl_mu);

    g_npairs = 10;
    atomic_store(&g_pairs_done, 5);
    ln_miss_note(sh, &k);
    assert(atomic_load(&g_mr_listed) == 1);
    assert(strstr(g_last_vlog, "in the lists, not yet prepared") != NULL);

    atomic_store(&g_pairs_done, 10);
    g_nlearn = 4;
    atomic_store(&g_learn_done, 2);
    ln_miss_note(sh, &k);
    assert(strstr(g_last_vlog, "in the lists, not yet prepared") != NULL);

    atomic_store(&g_learn_done, 4);
    ln_miss_note(sh, &k);
    assert(strstr(g_last_vlog, "in the lists)") != NULL);

    /* 4. tex_u / tex_s across all 5 stages (0..4) and patch_cp classify as g_mr_state + tex 1 */
    for (int st = 0; st < 5; st++) {
        memset(&k, 0, sizeof k);
        k.samples = 1;
        k.tex_u[st] = 1ull << st;
        uint64_t before = atomic_load(&g_mr_state);
        ln_miss_note(sh, &k);
        assert(atomic_load(&g_mr_state) == before + 1);
        assert(strstr(g_last_vlog, "tex 1") != NULL);

        memset(&k, 0, sizeof k);
        k.samples = 1;
        k.tex_s[st] = 1ull << (st + 8);
        before = atomic_load(&g_mr_state);
        ln_miss_note(sh, &k);
        assert(atomic_load(&g_mr_state) == before + 1);
        assert(strstr(g_last_vlog, "tex 1") != NULL);
    }
    memset(&k, 0, sizeof k);
    k.samples = 1;
    k.patch_cp = 4;
    uint64_t before_state = atomic_load(&g_mr_state);
    ln_miss_note(sh, &k);
    assert(atomic_load(&g_mr_state) == before_state + 1);

    /* 5. Log cap of 60 still counts all misses in g_ln_unready */
    reset_state();
    fill_prog(&vs, &fs, sh, 0x1234ull, 0x5678ull);
    memset(&k, 0, sizeof k);
    k.samples = 1;
    for (int i = 0; i < 65; i++) ln_miss_note(sh, &k);
    assert(atomic_load(&g_ln_unready) == 65);
    assert(g_vlog_count == 60);

    free(g_pl_set);
    return 0;
}
'''


class ClassicRpPrepTests(unittest.TestCase):
    @unittest.skipUnless(shutil.which('cc'), 'C compiler required')
    def test_classic_rp_skip_and_miss_note(self):
        source = (ROOT / 'dm/gfx/vk_android/vka_pso.c').read_text()
        p_prec = source.index('static uint64_t prec_hash(')
        p_pl = source.index('static int pl_add(', p_prec)
        p_slurp = source.index('static void *pl_slurp(', p_pl)
        prec_hash = source[p_prec:p_pl]
        pl_add = source[p_pl:p_slurp]
        p_pp = source.index('static void pp_prepare(void) {')
        pp_prepare = source[p_pp:source.index('// The programs the game sets', p_pp)]
        p_ln = source.index('static void ln_miss_note(')
        ln_miss_note = source[p_ln:source.index('static gval *gfx_obtain(', p_ln)]

        pf_main = source[source.index('static void *pf_main('):source.index('// From the game\'s threads')]
        self.assertIn('!vka_classic_rp()', pf_main)

        c_src = (HARNESS
                 .replace('PREC_HASH', prec_hash)
                 .replace('PL_ADD', pl_add)
                 .replace('PP_PREPARE', pp_prepare)
                 .replace('LN_MISS_NOTE', ln_miss_note))

        with tempfile.TemporaryDirectory(prefix='peanuts-classic-rp-') as td:
            path = Path(td)
            src, exe = path / 'test.c', path / 'test'
            src.write_text(c_src)
            subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror',
                            '-Wno-parentheses', '-Wno-unused-function', '-I' + str(ROOT / 'dm/gfx/vk_android'),
                            '-pthread', '-fsanitize=address,undefined', str(src), '-o', str(exe)], check=True)
            subprocess.run([str(exe)], cwd=td, check=True)


if __name__ == '__main__':
    unittest.main()
