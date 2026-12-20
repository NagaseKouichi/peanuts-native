"""Occlusion queries handed to the completion thread at each submission's end (vka_exec.c oq_flush, #1955).

A game that begins queries every frame and reports rarely kept them all in flight until the ring of OQ_N was full. oq_flush posts the
queries closed in a submission as a segment without a record (addr 0); oq_done adds it to the running count, writes no guest memory and
gives the queries back. The occlusion functions are taken from vka_exec.c and built with stand-ins for Vulkan (OQ.get, OQ.hreset)."""
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

REPO = Path(__file__).resolve().parents[3]
SOURCE = REPO / 'dm/gfx/vk_android/vka_exec.c'

PRELUDE = r'''
#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define VLOG(...) ((void)0)
#define VRED(...) ((void)0)
#define VKA_ENV(key, def) (def)
typedef int VkResult;
typedef void *VkDevice, *VkQueryPool, *VkCommandBuffer;
typedef void (*PFN_vkResetQueryPool)(VkDevice, VkQueryPool, uint32_t, uint32_t);
typedef VkResult (*PFN_vkGetQueryPoolResults)(VkDevice, VkQueryPool, uint32_t, uint32_t, size_t, void *, uint64_t, uint32_t);
enum { VK_QUERY_RESULT_64_BIT = 1, VK_QUERY_RESULT_WITH_AVAILABILITY_BIT = 4, VK_QUERY_CONTROL_PRECISE_BIT = 1 };
enum { OQ_N = 16384, OQ_RB = 256 };
typedef struct { int kind; uint32_t mode, v, type; uint64_t addr, q0, q1; } pop;

static struct { VkDevice dev; } V;
static VkCommandBuffer g_cb = (VkCommandBuffer)1;
static int g_began, g_ended;
static void cmd_begin(VkCommandBuffer cb, VkQueryPool p, uint32_t q, uint32_t f) { (void)cb; (void)p; (void)q; (void)f; g_began++; }
static void cmd_end(VkCommandBuffer cb, VkQueryPool p, uint32_t q) { (void)cb; (void)p; (void)q; g_ended++; }
static struct { void (*vkCmdBeginQuery)(VkCommandBuffer, VkQueryPool, uint32_t, uint32_t); void (*vkCmdEndQuery)(VkCommandBuffer, VkQueryPool, uint32_t); } vk = {cmd_begin, cmd_end};

static uint64_t g_samples[OQ_N];   // each ring slot's result
static int g_resets;
static VkResult get_results(VkDevice d, VkQueryPool p, uint32_t first, uint32_t count, size_t size, void *data, uint64_t stride, uint32_t flags) {
    (void)d; (void)p; (void)flags; assert(size >= 16 * (size_t)count && stride == 16);
    uint64_t *r = data;
    for (uint32_t i = 0; i < count; i++) { r[2 * i] = g_samples[first + i]; r[2 * i + 1] = 1; }
    return 0;
}
static void host_reset(VkDevice d, VkQueryPool p, uint32_t first, uint32_t count) { (void)d; (void)p; (void)first; g_resets += (int)count; }
static struct { VkQueryPool pool; int precise; PFN_vkResetQueryPool hreset; PFN_vkGetQueryPoolResults get; } OQ = {NULL, 1, host_reset, get_results};

static int g_oq = 1;
static int g_oq_count, g_oq_fresh, g_oq_open;
static uint32_t g_oq_lost;
static uint64_t g_oq_head, g_oq_seg0;
static _Atomic uint64_t g_oq_ready = OQ_N;
static uint64_t g_oq_acc; static pthread_mutex_t g_oq_mu = PTHREAD_MUTEX_INITIALIZER;
static uint64_t g_oqs_reset, g_oqs_rep, g_oqs_const, g_oqs_q, g_oqs_full, g_oqs_skip, g_oqs_fly; static _Atomic uint64_t g_oqs_unav, g_oqs_zero;
static uint64_t g_oqs_sys;
static int oq_on(void) { return g_oq; }

static pop g_post[64]; static int g_npost;
static void post(pop o) { assert(g_npost < 64); g_post[g_npost++] = o; }
static void vka_draw_run_break(void) {}
static int vka_rp_depth(uint32_t *w, uint32_t *h) { (void)w; (void)h; return 0; }
static void vka_rp_end(void) {}
static void dm_guest_write_prepare(void *p, size_t n) { (void)p; (void)n; }   // the host announces its own guest writes (dm_guest_write_prepare): nothing to release here
static void vka_draw_stats(uint64_t *a, uint64_t *b, uint64_t *c, uint64_t *d) { (void)a; if (b) *b = 0; (void)c; (void)d; }
'''

MAIN = r'''
static void complete(uint64_t ticks) {   // the completion thread: this submission's ops, in order (post_run)
    for (int i = 0; i < g_npost; i++) if (g_post[i].kind == 5 || g_post[i].kind == 6) oq_done(&g_post[i], ticks);
    g_npost = 0;
}

int main(void) {
    // A reset, one query closed in the first submission, flushed at its end: a fresh segment with no record.
    oq_reset();
    g_samples[0] = 7;
    vka_oq_draw();
    assert(g_oq_open && g_oq_head == 1);
    oq_flush();
    assert(!g_oq_open && g_ended == 1);
    assert(g_npost == 1 && g_post[0].kind == 5 && g_post[0].addr == 0 && g_post[0].mode == 1 && g_post[0].q0 == 0 && g_post[0].q1 == 1);
    assert(g_oq_seg0 == 1 && !g_oq_fresh && !g_oq_lost);
    complete(100);
    assert(g_oq_acc == 7);
    assert(atomic_load(&g_oq_ready) == 1 + OQ_N && g_resets == 1);   // the query is given back
    assert(atomic_load(&g_oqs_zero) == 0);

    // A second submission with a report: the record holds the sum of both segments (NVN's count is cumulative since the reset).
    uint64_t rec[2] = {0xdeadbeef, 0xdeadbeef};
    g_samples[1] = 5;
    vka_oq_draw();
    assert(oq_report((uint64_t)(uintptr_t)rec, 0) == 1);
    assert(g_npost == 1 && g_post[0].mode == 0 && g_post[0].q0 == 1 && g_post[0].q1 == 2);
    oq_flush();
    assert(g_npost == 1);   // nothing closed since the report: no empty segment
    complete(200);
    assert(rec[0] == 12 && rec[1] == 200);
    assert(atomic_load(&g_oq_ready) == 2 + OQ_N);

    // No report for more submissions than the ring holds: every query comes back and no draw finds the ring full.
    for (uint64_t s = 0; s < OQ_N + 100; s++) {
        g_samples[g_oq_head % OQ_N] = 1;
        vka_oq_draw(); vka_oq_draw();   // (the second draw is inside the open query)
        oq_flush();
        complete(300 + s);
    }
    assert(g_oqs_full == 0 && g_oq_lost == 0);
    assert(atomic_load(&g_oq_ready) == g_oq_head + OQ_N);
    assert(g_oq_acc == 12 + OQ_N + 100);
    assert(g_oqs_fly == 1);

    // Draws counted 1 (no query) still reach the count at the flush.
    g_oq_lost = 3;
    oq_flush();
    assert(g_npost == 1 && g_post[0].v == 3 && g_post[0].q0 == g_post[0].q1);
    complete(1);
    assert(g_oq_acc == 12 + OQ_N + 100 + 3);
    return 0;
}
'''


class OcclusionFlush(unittest.TestCase):
    def test_submission_end_flush(self) -> None:
        cc = shutil.which('cc')
        if not cc:
            self.skipTest('needs a C compiler')
        source = SOURCE.read_text()
        self.assertTrue('static void oq_flush(void)' in source, 'vka_exec.c has no oq_flush')
        start = source.index('static void oq_rec(')
        end = source.index('static void oq_stats(', start)
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / 'oq_flush.c'
            exe = Path(tmp) / 'oq_flush'
            src.write_text(PRELUDE + source[start:end] + MAIN)
            build = subprocess.run([cc, '-std=gnu11', '-O1', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function', '-Wno-unused-variable', '-Wno-unused-parameter',
                                    '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-pthread', str(src), '-o', str(exe)],
                                   capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stderr)

    def test_flush_before_the_post_list_is_taken(self) -> None:   # the segment goes with this submission's fence, after the pass (and its query) ends
        source = SOURCE.read_text()
        body = source[source.index('static uint64_t sub_commit('):]
        body = body[:body.index('\n}\n')]
        flush = re.search(r'vka_rp_end\(\);\s*oq_flush\(\);', body)
        self.assertIsNotNone(flush, 'sub_commit: vka_rp_end then oq_flush')
        self.assertLess(flush.start(), body.index('int n = g_npost; g_npost = 0;'))


if __name__ == '__main__':
    unittest.main()
