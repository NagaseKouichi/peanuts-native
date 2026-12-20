"""PEANUTS(upstream-candidate): scripts/pack_android.py hands the add-ons' RomFS roots to the shader split for program 0 too, not only for a program n > 0
(Mario + Rabbids Sparks of Hope: DLC 5 to 7 keep 4,821 shaders in their own Snowdrop .sdfdata slices). pack_shaders runs with a made-up DLC root and the
split's command line (shader_split.py's last argument, each add-on as <index>=<root>, joined by LIST_SEP: indexed_aoc, #2857) is checked; nothing is split and no shader_split.py runs."""
import subprocess
import sys
import tempfile
import types
import unittest
from pathlib import Path
from unittest import mock

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / 'dm/tools')); sys.path.insert(0, str(REPO / 'scripts'))
import pack_android   # noqa: E402


class PackDlcShaders(unittest.TestCase):
    def split_argv(self, aoc):
        """pack_shaders of a game with no library and no shader package yet, with these add-on roots: shader_split.py's command line"""
        with tempfile.TemporaryDirectory(prefix='dlcsplit_') as t:
            t = Path(t)
            romfs, exefs, work, out, gdir = t / 'romfs', t / 'exefs', t / 'work', t / 'out', t / 'profile'
            for d in (romfs, exefs, work, out, gdir): d.mkdir()
            a = types.SimpleNamespace(shader_cache=None, shader_pkg=None, shader_python=None, in_process=False, J=1)
            g = types.SimpleNamespace(id='0100317013770000', dir=gdir)
            seen = []

            def run(argv, **kw):
                seen.append([str(x) for x in argv])
                return subprocess.CompletedProcess(argv, 1)   # the split "fails": pack_shaders stops there, before any build

            with mock.patch.object(pack_android, 'library_current', return_value=False), \
                 mock.patch.object(pack_android, 'shader_python', return_value=sys.executable), \
                 mock.patch.object(pack_android.subprocess, 'run', run):
                with self.assertRaises(pack_android.Error):
                    pack_android.pack_shaders(a, g, work, out, t / 'v0', (romfs, exefs), aoc)
            self.assertEqual(len(seen), 1, 'one shader_split.py run')
            self.assertEqual(seen[0][1], str(pack_android.SPLIT))
            self.assertEqual(seen[0][2:4], [str(romfs), str(exefs / 'main')])
            return seen[0], t

    def test_dlc_roots_reach_the_split(self):
        argv, t = self.split_argv([(5, Path('/dlc/aoc5/romfs')), (6, Path('/dlc/aoc6/romfs'))])
        self.assertEqual(argv[-1], pack_android.AOC_SEP.join(f'{i}={p}' for i, p in ((5, Path('/dlc/aoc5/romfs')), (6, Path('/dlc/aoc6/romfs')))),
                         'the add-ons with their indices, <index>=<root> joined by LIST_SEP, are the split\'s last argument')

    def test_no_dlc_no_root_argument(self):
        argv, t = self.split_argv([])
        self.assertTrue(argv[-1].endswith('pso_pairs.tsv'), 'no add-on argument without add-ons: ' + argv[-1])

    def test_main_passes_the_dlc_for_program_zero(self):
        src = (REPO / 'scripts/pack_android.py').read_text(encoding='utf-8')
        call = next(line for line in src.splitlines() if 'shaders = None if' in line and 'pack_shaders(' in line)
        self.assertIn(', indexed_aoc(dlc, app))', call, 'main hands the add-ons, with their indices, to pack_shaders for every program')
        self.assertNotIn('if a.program else ())', call, 'not only for a program n > 0')


if __name__ == '__main__':
    unittest.main()
