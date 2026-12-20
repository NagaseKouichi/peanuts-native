"""floor_auto() on host-DCVS avoids latching max clock when CPU recording overlaps with GPU headroom."""  # PEANUTS: host-DCVS floor_auto recovery and headroom test
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]


class FloorAuto(unittest.TestCase):
    @unittest.skipUnless(shutil.which('cc'), 'C compiler required')
    def test_host_dcvs_floor_auto(self):
        dev_src = (ROOT / 'dm/gfx/vk_android/vka_dev.c').read_text()
        start = dev_src.index('enum { FSPAN = 64 };')
        end = dev_src.index('void vka_floor_stats(', start)
        dev_block = dev_src[start:end]

        harness = r'''
#include <assert.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct { int perf_hint; } V = {0};
static int g_lim = 60;
int dm_fps_cap_get(void) __attribute__((weak));
int nxhost_fps_limit_get(void) __attribute__((weak));
int dm_fps_cap_get(void) { return g_lim; }
int nxhost_fps_limit_get(void) { return g_lim; }
static double g_gpu_ms = 10.0;
double mtl_gpu_ms(uint64_t f) { (void)f; return g_gpu_ms; }

static double VKA_ENVF(const char *k, double d) {
    const char *e = getenv(k);
    return e && *e ? strtod(e, NULL) : d;
}
static int VKA_ENV(const char *k, int d) {
    const char *e = getenv(k);
    return e && *e ? atoi(e) : d;
}
#define VLOG(...) ((void)0)

''' + dev_block + r'''

static void feed_frames(uint64_t from, uint64_t to, double span_ms, double gpu_ms, double pres_ms, int *last_floor) {
    g_gpu_ms = gpu_ms;
    for (uint64_t f = from; f <= to; f++) {
        if (f > 3) vka_floor_span(f - 3, (uint64_t)(span_ms * 1e6));
        if (pres_ms > 0) vka_floor_present((uint64_t)(pres_ms * 1e6));
        *last_floor = floor_auto(100, f);
    }
}

int main(int argc, char **argv) {
    assert(argc == 2);
    const char *sc = argv[1];
    g_kg_host = 1;
    int fl = -1;

    if (!strcmp(sc, "latch_recovery")) {
        // 1. TotK 60 fps: load spike at startup latches 100%, then steady CPU-overlapped 60 fps drops to 0%.
        feed_frames(1, 50, 20.6, 10.0, 25.0, &fl);
        assert(fl == 100);
        feed_frames(51, 100, 15.8, 11.0, 16.5, &fl);
        assert(fl == 0);
    } else if (!strcmp(sc, "cpu_overlap_no_false_boost")) {
        // 2. At 0%, CPU recording overlap pushes span > 17.2 ms while pres=16.5 and gpu=13.8: stay at 0%.
        feed_frames(1, 90, 10.0, 10.0, 16.5, &fl);
        assert(fl == 0);
        feed_frames(91, 180, 17.5, 13.8, 16.5, &fl);
        assert(fl == 0);
    } else if (!strcmp(sc, "genuine_fps_miss_boosts")) {
        // 3. At 0%, genuine frame-rate miss (pres=19.0 > 17.2) boosts immediately to 100%.
        feed_frames(1, 90, 10.0, 10.0, 16.5, &fl);
        assert(fl == 0);
        feed_frames(91, 130, 19.0, 10.0, 19.0, &fl);
        assert(fl == 100);
    } else if (!strcmp(sc, "governor_settle_spike_no_false_boost")) {
        // 4. At 0%, brief governor-settling GPU spike (gpu=16.0) while FPS stays locked (pres=16.5): stay at 0%.
        feed_frames(1, 90, 10.0, 10.0, 16.5, &fl);
        assert(fl == 0);
        feed_frames(91, 130, 17.5, 16.0, 16.5, &fl);
        assert(fl == 0);
    } else if (!strcmp(sc, "heavy_gpu_stays_100")) {
        // 5. Heavy GPU-bound scene at 100% (BotW Thor): stays at 100%.
        feed_frames(1, 160, 18.0, 15.0, 17.9, &fl);
        assert(fl == 100);
    } else if (!strcmp(sc, "tight_gpu_headroom_stays_100")) {
        // 6. Tight GPU headroom (14.5 ms >= 16.67 - 3.33 = 13.33 ms): stays at 100%.
        feed_frames(1, 160, 16.2, 14.5, 16.5, &fl);
        assert(fl == 100);
    } else if (!strcmp(sc, "failed_drop_backoff")) {
        // 7. Drop to 0%, then miss within 300 frames -> backoff holds 100% for 300 frames even if metrics recover.
        feed_frames(1, 100, 10.0, 10.0, 16.5, &fl);
        assert(fl == 0);
        feed_frames(101, 140, 19.0, 16.0, 19.0, &fl);
        assert(fl == 100);
        feed_frames(141, 350, 10.0, 10.0, 16.5, &fl);
        assert(fl == 100);
        feed_frames(351, 450, 10.0, 10.0, 16.5, &fl);
        assert(fl == 0);
    } else if (!strcmp(sc, "fps30_cap")) {
        // 8a. 30 fps cap (per=33.33 ms): 20% headroom -> gpu_lo = 5.0 ms (capped by lo=5.0), drops below 28.33 ms.
        g_lim = 30;
        feed_frames(1, 100, 30.0, 26.0, 33.0, &fl);
        assert(fl == 0);
    } else if (!strcmp(sc, "lo_override")) {
        // 8b. Explicit DM_VK_GPU_FLOOR_LO=1.0 overrides default 20% cap.
        setenv("DM_VK_GPU_FLOOR_LO", "1.0", 1);
        g_lim = 60;
        feed_frames(1, 50, 20.0, 16.0, 20.0, &fl);
        assert(fl == 100);
        feed_frames(51, 130, 16.2, 15.0, 16.5, &fl);
        assert(fl == 0);
    } else if (!strcmp(sc, "no_gpu_ts_no_pres_fallback")) {
        // 9. No GPU timestamps (-1) and no presents (0): falls back to span-only behavior.
        feed_frames(1, 100, 18.0, -1.0, 0.0, &fl);
        assert(fl == 100);
        feed_frames(101, 200, 10.0, -1.0, 0.0, &fl);
        assert(fl == 0);
    } else if (!strcmp(sc, "single_frame_hitch_no_false_boost")) {
        // 10. At 0% (60 fps), 29 frames at 16.5 ms + 1 hitch at 21.8 ms -> pres_avg = 16.68 ms <= 17.17 ms -> stays 0%.
        feed_frames(1, 90, 10.0, 10.0, 16.5, &fl);
        assert(fl == 0);
        feed_frames(91, 119, 17.5, 13.5, 16.5, &fl);
        feed_frames(120, 120, 17.5, 13.5, 21.8, &fl);
        assert(fl == 0);
    } else if (!strcmp(sc, "fps120_scaled_over")) {
        // 11. At 0% (120 fps, per=8.33 ms): default over=0.25 ms (8.58 ms), pres=8.70 boosts to 100%; OVER=0.5 stays 0%.
        g_lim = 120;
        atomic_store(&vka_period_min_ns, 8333333);
        feed_frames(1, 90, 6.0, 5.0, 8.33, &fl);
        assert(fl == 0);
        feed_frames(91, 130, 9.0, 6.0, 8.70, &fl);
        assert(fl == 100);
        setenv("DM_VK_GPU_FLOOR_OVER", "0.5", 1);
        feed_frames(131, 450, 6.0, 5.0, 8.33, &fl);
        assert(fl == 0);
        feed_frames(451, 490, 9.0, 6.0, 8.70, &fl);
        assert(fl == 0);
    } else if (!strcmp(sc, "big_loading_hitch_no_false_boost")) {
        // 12. At 0% (60 fps), 1 big loading hitch (150 ms) with normal frames before/after -> outlier dropped/clamped, stays 0%.
        feed_frames(1, 90, 10.0, 10.0, 16.5, &fl);
        assert(fl == 0);
        feed_frames(91, 119, 17.5, 13.5, 16.5, &fl);
        feed_frames(120, 120, 17.5, 13.5, 150.0, &fl);
        assert(fl == 0);
        feed_frames(121, 130, 17.5, 13.5, 16.5, &fl);
        assert(fl == 0);
    } else if (!strcmp(sc, "cpu_stall_or_cutscene_low_gpu_no_boost")) {
        // 13. At 0% (60 fps), CPU stall / 30 fps cutscene (pres=33.0, gpu=2.5 < 0.40 * per) -> stays 0%.
        feed_frames(1, 90, 10.0, 10.0, 16.5, &fl);
        assert(fl == 0);
        feed_frames(91, 130, 22.0, 2.5, 33.0, &fl);
        assert(fl == 0);
    } else if (!strcmp(sc, "sustained_gpu_saturation_proactive_boost")) {
        // 14. At 0% (60 fps), gpu=16.0 > per - 1.0: brief 40 frames stays 0%, sustained >= 60 frames proactively boosts to 100%.
        feed_frames(1, 90, 10.0, 10.0, 16.5, &fl);
        assert(fl == 0);
        feed_frames(91, 130, 18.0, 16.0, 16.5, &fl);
        assert(fl == 0);
        feed_frames(131, 185, 18.0, 16.0, 16.5, &fl);
        assert(fl == 100);
    } else if (!strcmp(sc, "runtime_boost_min_hold_180")) {
        // 15. Drop at startup (f=60), hold clean 0% past reset_win (f=1350), boost -> holds >= 180 frames before dropping.
        feed_frames(1, 90, 10.0, 10.0, 16.5, &fl);
        assert(fl == 0);
        feed_frames(91, 1350, 10.0, 10.0, 16.5, &fl);
        assert(fl == 0);
        feed_frames(1351, 1390, 19.0, 12.0, 19.0, &fl);
        assert(fl == 100);
        feed_frames(1391, 1500, 6.0, 2.5, 16.5, &fl);
        assert(fl == 100);
        feed_frames(1501, 1580, 6.0, 2.5, 16.5, &fl);
        assert(fl == 0);
    } else if (!strcmp(sc, "medium_interval_pingpong_and_backoff_reset")) {
        // 16. Drop at f=60, miss at f=161..200 (< 180 frame fail_win) -> backoff holds 100% for 300 frames;
        //     then hold clean 0% for > 600 frames so backoff resets and next boost drops after 180 frames.
        feed_frames(1, 160, 10.0, 10.0, 16.5, &fl);
        assert(fl == 0);
        feed_frames(161, 200, 19.0, 16.0, 19.0, &fl);
        assert(fl == 100);
        feed_frames(201, 420, 10.0, 10.0, 16.5, &fl);
        assert(fl == 100);
        feed_frames(421, 520, 10.0, 10.0, 16.5, &fl);
        assert(fl == 0);
        feed_frames(521, 1200, 10.0, 10.0, 16.5, &fl);
        assert(fl == 0);
        feed_frames(1201, 1240, 19.0, 16.0, 19.0, &fl);
        assert(fl == 100);
        feed_frames(1241, 1440, 10.0, 10.0, 16.5, &fl);
        assert(fl == 0);
    } else if (!strcmp(sc, "cap_change_60_30_60")) {
        // 17. Cap change 60 -> 30 -> 60: 25 ms GPU / 33 ms present stays 0% under 30 fps cap,
        //     then boosts to 100% when cap returns to 60 fps and recovers once frames return to 60 fps.
        g_lim = 60;
        feed_frames(1, 90, 10.0, 10.0, 16.5, &fl);
        assert(fl == 0);
        g_lim = 30;
        feed_frames(91, 300, 29.0, 25.0, 33.0, &fl);
        assert(fl == 0);
        g_lim = 60;
        feed_frames(301, 360, 22.0, 14.0, 22.0, &fl);
        assert(fl == 100);
        feed_frames(361, 600, 15.8, 11.0, 16.5, &fl);
        assert(fl == 0);
    } else if (!strcmp(sc, "non_host_stepped_unchanged")) {
        // 18. Non-host-DCVS (g_kg_host=0) stepped floor is unchanged: steps by 25% on span p90 alone.
        g_kg_host = 0;
        feed_frames(1, 90, 10.0, 15.0, 20.0, &fl);
        assert(fl == 75);
        feed_frames(91, 160, 10.0, 15.0, 20.0, &fl);
        assert(fl == 50);
        feed_frames(161, 230, 15.0, 2.0, 16.5, &fl);
        assert(fl == 100);
    } else {
        return 2;
    }
    return 0;
}
'''
        scenarios = [
            'latch_recovery',
            'cpu_overlap_no_false_boost',
            'genuine_fps_miss_boosts',
            'governor_settle_spike_no_false_boost',
            'heavy_gpu_stays_100',
            'tight_gpu_headroom_stays_100',
            'failed_drop_backoff',
            'fps30_cap',
            'lo_override',
            'no_gpu_ts_no_pres_fallback',
            'single_frame_hitch_no_false_boost',
            'fps120_scaled_over',
            'big_loading_hitch_no_false_boost',
            'cpu_stall_or_cutscene_low_gpu_no_boost',
            'sustained_gpu_saturation_proactive_boost',
            'runtime_boost_min_hold_180',
            'medium_interval_pingpong_and_backoff_reset',
            'cap_change_60_30_60',
            'non_host_stepped_unchanged',
        ]
        with tempfile.TemporaryDirectory() as td:
            src, exe = Path(td) / 'floor_auto.c', Path(td) / 'floor_auto'
            src.write_text(harness)
            built = subprocess.run(
                ['cc', '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-Wno-address', str(src), '-o', str(exe)],
                capture_output=True, text=True,
            )
            self.assertEqual(built.returncode, 0, built.stderr)
            for sc in scenarios:
                ran = subprocess.run([str(exe), sc], capture_output=True, text=True)
                self.assertEqual(ran.returncode, 0, f'{sc} failed: {ran.stderr}')


if __name__ == '__main__':
    unittest.main()
