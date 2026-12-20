"""floor_auto() does not ratchet the highest-clock hold after drops that held (#606, 2026-12-08)."""  # PEANUTS: the auto GPU clock floor's backoff
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]

HARNESS = r'''
#include <assert.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct { int perf_hint; } V = {0};
int dm_fps_cap_get(void) { return 60; }
int nxhost_fps_limit_get(void) { return 60; }
static double mtl_gpu_ms(uint64_t f) { (void)f; return 0.0; }
static double VKA_ENVF(const char *k, double d) { (void)k; return d; }
static int VKA_ENV(const char *k, int d) { (void)k; return d; }
#define VLOG(...) ((void)0)

@BLOCK@

static uint64_t g_f;
static int g_fl = -1;
static void run(uint64_t n, double span_ms) {   // n frames whose span (recording start to GPU end) is span_ms, at a 60 fps period
    for (uint64_t i = 0; i < n; i++) {
        g_f++;
        if (g_f > 3) vka_floor_span(g_f - 3, (uint64_t)(span_ms * 1e6));
        g_fl = floor_auto(100, g_f);
    }
}
static uint64_t held_after_burst(void) {   // frames still at the highest clock after a burst ends, in calm frames
    uint64_t n = 0;
    for (; n < 6000; n++) { run(1, 8.0); if (g_fl == 0) break; }
    return n;
}

int main(int argc, char **argv) {
    assert(argc == 2);
    if (!strcmp(argv[1], "host_repeated_bursts")) {
        // KGSL host DCVS (the Thor's 8 Gen 2 with Turnip): long calm stretches with a short heavy burst now and then. Before the fix the calm
        // frames at 0 rewrote lowered_f every frame, so every burst counted as a failed drop: holds of 182, 482, 1082, 2282, 4682 frames.
        g_kg_host = 1;
        run(200, 8.0); assert(g_fl == 0);
        for (int b = 0; b < 8; b++) {
            run(1500, 8.0); assert(g_fl == 0);
            run(120, 20.0); assert(g_fl == 100);
            uint64_t h = held_after_burst();
            printf("burst %d: held %llu frames\n", b, (unsigned long long)h);
            assert(h < 120);
        }
    } else if (!strcmp(argv[1], "host_repeated_bursts_gaps")) {
        // Repeated bursts separated by 300, 500 and 900 calm frames must stay bounded (no backoff ratchet).
        g_kg_host = 1;
        const uint64_t gaps[] = {300, 500, 900};
        for (int gi = 0; gi < 3; gi++) {
            run(700, 8.0); assert(g_fl == 0);
            for (int b = 0; b < 8; b++) {
                run(gaps[gi], 8.0); assert(g_fl == 0);
                run(120, 20.0); assert(g_fl == 100);
                uint64_t h = held_after_burst();
                printf("gap %llu burst %d: held %llu frames\n", (unsigned long long)gaps[gi], b, (unsigned long long)h);
                assert(h < 120);
            }
        }
    } else if (!strcmp(argv[1], "host_failed_drop_backs_off")) {
        // A drop that has to be taken back within 300 frames still backs off: the next drop waits at least 300 frames.
        g_kg_host = 1;
        run(200, 20.0); assert(g_fl == 100);
        run(100, 8.0); assert(g_fl == 0);            // dropped
        run(40, 20.0); assert(g_fl == 100);          // failed within 300 frames
        uint64_t h = held_after_burst();
        assert(h >= 250);
    } else if (!strcmp(argv[1], "stepped_repeated_bursts")) {
        // The queue hint's stepped floor (not host DCVS) gets the same bound.
        g_kg_host = 0;
        run(600, 8.0); assert(g_fl == 0);
        for (int b = 0; b < 6; b++) {
            run(1500, 8.0); assert(g_fl == 0);
            run(120, 20.0); assert(g_fl == 100);
            uint64_t n = 0;
            for (; n < 8000; n++) { run(1, 8.0); if (g_fl == 0) break; }
            assert(n < 600);
        }
    } else {
        return 2;
    }
    return 0;
}
'''


class FloorLatch(unittest.TestCase):
    def _run(self, scenario):
        src = (ROOT / 'dm/gfx/vk_android/vka_dev.c').read_text()
        start = src.index('enum { FSPAN = 64 };')
        end = src.index('void vka_floor_stats(', start)
        with tempfile.TemporaryDirectory() as td:
            c, exe = Path(td) / 'latch.c', Path(td) / 'latch'
            c.write_text(HARNESS.replace('@BLOCK@', src[start:end]))
            built = subprocess.run(['cc', '-std=gnu11', '-Wall', '-Wno-unused-function', '-Wno-address', str(c), '-o', str(exe)], capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stderr)
            ran = subprocess.run([str(exe), scenario], capture_output=True, text=True)
            self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)

    @unittest.skipUnless(shutil.which('cc'), 'C compiler required')
    def test_host_repeated_bursts(self):
        self._run('host_repeated_bursts')

    @unittest.skipUnless(shutil.which('cc'), 'C compiler required')
    def test_host_repeated_bursts_gaps(self):
        self._run('host_repeated_bursts_gaps')

    @unittest.skipUnless(shutil.which('cc'), 'C compiler required')
    def test_host_failed_drop_backs_off(self):
        self._run('host_failed_drop_backs_off')

    @unittest.skipUnless(shutil.which('cc'), 'C compiler required')
    def test_stepped_repeated_bursts(self):
        self._run('stepped_repeated_bursts')


if __name__ == '__main__':
    unittest.main()
