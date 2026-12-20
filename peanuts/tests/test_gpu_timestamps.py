"""The profile key gpu_timestamps (dm/games/README.md) and the host's default (dm/gfx/nvn/nvn_gpu_ts.h): timestamp reports per segment for every game, what the
console records. A row forces one mode: game.py writes DM_GAME_GPU_TS_SEGMENT 0 without the row (the host's default), 1 for segment and 2 for submission, and both
replays (vka_exec.c) decide through nvn_gpu_ts_segment, with DM_NVN_GPU_TS winning for one run. The launcher's "Game default" names segment without a row."""
from pathlib import Path
import os
import re
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
GAME = ROOT / 'dm/games/game.py'
ID = '0100000000F0F000'
TSV = ('title_id\t' + ID + '\nname\tTest\nprogram_id\t' + ID + '\nmodules\tmain\nromfs_marker\tromfs.img\n'
       'mem_reserve\t0x100000\nmem_alias\t0x100000\nmem_stack\t0x100000\napp_pool\t0x100000\n')
SEGMENT_ROWS = ()   # the five profiles that set segment dropped the row once it was the host's default


def header(rows=None, title=ID):
    """(exit code, output, the DM_GAME_GPU_TS_SEGMENT lines) of game.py header for a synthetic profile with these rows, or a real one (rows None)"""
    with tempfile.TemporaryDirectory() as d:
        env = dict(os.environ)
        if rows is not None:
            Path(d, title).mkdir()
            (Path(d, title) / 'game.tsv').write_text(TSV + rows)
            env['DM_GAMES_DIR'] = d
        out = Path(d, 'game.h')
        r = subprocess.run([sys.executable, str(GAME), 'header', title, str(out)], env=env, capture_output=True, text=True)
        lines = [ln.split('#')[1].split('  ')[0].strip() for ln in out.read_text().splitlines() if 'GPU_TS' in ln] if out.exists() else []
    return r.returncode, (r.stderr + r.stdout).strip(), lines


class GameKey(unittest.TestCase):
    def test_values(self):
        for rows, v in (('', 0), ('gpu_timestamps\tsegment\n', 1), ('gpu_timestamps\tsubmission\n', 2)):
            rc, out, lines = header(rows)
            self.assertEqual((rc, lines), (0, [f'define DM_GAME_GPU_TS_SEGMENT {v}']), (rows, out))

    def test_rejected(self):
        rc, out, _ = header('gpu_timestamps\tframe\n')
        self.assertNotEqual(rc, 0)
        self.assertIn('gpu_timestamps must be submission or segment', out)

    def test_real_profiles(self):   # a row only where a profile still sets one; no profile asks for the old timestamps
        titles = sorted(p.name for p in (ROOT / 'dm/games').iterdir() if re.fullmatch(r'[0-9A-F]{16}', p.name) and (p / 'game.tsv').exists())
        for t in titles:
            rc, out, lines = header(None, t)
            self.assertEqual(rc, 0, f'{t}: {out}')
            self.assertEqual(lines, [f'define DM_GAME_GPU_TS_SEGMENT {1 if t in SEGMENT_ROWS else 0}'], t)


class HostDefault(unittest.TestCase):
    def test_the_replay_uses_the_rule(self):
        for f in ('dm/gfx/vk_android/vka_exec.c',):
            src = (ROOT / f).read_text()
            self.assertIn('#include', src)
            self.assertIn('nvn_gpu_ts_segment(getenv("DM_NVN_GPU_TS"), DM_GAME_GPU_TS_SEGMENT', src, f)
            self.assertNotIn('!strcmp(e, "segment") : DM_GAME_GPU_TS_SEGMENT', src, f)

    def test_rule(self):   # the pure header compiled and run: no row, no switch = segment
        h = ROOT / 'dm/gfx/nvn/nvn_gpu_ts.h'
        with tempfile.TemporaryDirectory() as d:
            c = Path(d, 't.c')
            c.write_text(f'#include "{h}"\n#include <stdio.h>\nint main(void) {{ int f = -1, s = nvn_gpu_ts_segment(0, 0, &f); printf("%d %d %d %d %d\\n", s, f, '
                         'nvn_gpu_ts_segment(0, 2, 0), nvn_gpu_ts_segment("submission", 1, 0), nvn_gpu_ts_segment("segment", 2, 0)); return 0; }\n')
            cc = os.environ.get('CC', 'cc')
            r = subprocess.run([cc, '-std=c11', '-o', str(Path(d, 't')), str(c)], capture_output=True, text=True)
            if r.returncode: self.skipTest(f'no C compiler: {r.stderr[:200]}')
            self.assertEqual(subprocess.run([str(Path(d, 't'))], capture_output=True, text=True).stdout.split(), ['1', '0', '0', '0', '1'])

    def test_launcher_default(self):
        self.assertIn("rs[0].size() < 2 ? 'segment'", (ROOT / 'android/app/build.gradle').read_text())
        self.assertIn('String gpuTs = "segment";', (ROOT / 'android/app/src/main/java/dev/nxnative/android/Profile.java').read_text())


if __name__ == '__main__':
    unittest.main()
