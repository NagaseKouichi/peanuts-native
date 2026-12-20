"""SPARSE textures in CPU-accessible plain pools (dm/gfx/vk_android/vka_sparse_plain.h, DM_VK_SPARSE_PLAIN_ALL): the Android replay tracks the uncompressed
ones as well as the block-compressed ones and mirrors 2D_ARRAY / SPARSE plain mip copies for every game since 0.1.11. It was the profile key
sparse_plain_all on (OCTOPATH TRAVELER's stretched terrain walls, #1047). game.py writes the key as 0 not set (the replay's default, on), 1 on, 2 off, so a
profile.bin built before the change (0 for every game without the key) takes the new default, and `sparse_plain_all off` still turns it off for one game.
The decision helpers are unit-tested in dm/host/tests/t_android_sparse_plain.c.

Checked here: game.py's values, that both replay reads go through sparse_plain_all_default, the docs row, and that the C enum matches game.py."""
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


def header(rows):
    """(exit code, the DM_GAME_SPARSE_PLAIN_ALL lines) of game.py header for a synthetic profile with these rows"""
    with tempfile.TemporaryDirectory() as d:
        Path(d, ID).mkdir()
        (Path(d, ID) / 'game.tsv').write_text(TSV + rows)
        out = Path(d, 'game.h')
        r = subprocess.run([sys.executable, str(GAME), 'header', ID, str(out)], env=dict(os.environ, DM_GAMES_DIR=d), capture_output=True, text=True)
        lines = [re.sub(r'\s*//.*', '', ln) for ln in out.read_text().splitlines() if 'DM_GAME_SPARSE_PLAIN_ALL' in ln] if out.exists() else []
    return r.returncode, lines


class Keys(unittest.TestCase):
    def test_unset_is_zero(self):   # the replay's default: on (sparse_plain_all_default)
        self.assertEqual(header(''), (0, ['#define DM_GAME_SPARSE_PLAIN_ALL 0']))

    def test_on(self):
        self.assertEqual(header('sparse_plain_all\ton\n'), (0, ['#define DM_GAME_SPARSE_PLAIN_ALL 1']))

    def test_off(self):
        self.assertEqual(header('sparse_plain_all\toff\n'), (0, ['#define DM_GAME_SPARSE_PLAIN_ALL 2']))

    def test_other_value_refused(self):
        self.assertNotEqual(header('sparse_plain_all\tauto\n')[0], 0)


class Replay(unittest.TestCase):
    def test_reads_take_the_default(self):   # both reads (storage_mode, vka_tex_mirror_mip) fall back to the profile through sparse_plain_all_default, no default gate
        src = (ROOT / 'dm/gfx/vk_android/vka_tex.c').read_text(encoding='utf-8')
        reads = re.findall(r'VKA_ENV\("DM_VK_SPARSE_PLAIN_ALL", ([^)]*\)?)\)', src)
        self.assertEqual(reads, ['sparse_plain_all_default(DM_GAME_SPARSE_PLAIN_ALL)'] * 2)

    def test_enum_matches_game_py(self):
        h = (ROOT / 'dm/gfx/vk_android/vka_sparse_plain.h').read_text(encoding='utf-8')
        m = re.search(r'VKA_SPARSE_PLAIN_UNSET = (\d+), VKA_SPARSE_PLAIN_ON = (\d+), VKA_SPARSE_PLAIN_OFF = (\d+)', h)
        self.assertIsNotNone(m)
        sys.path.insert(0, str(GAME.parent))
        import game
        self.assertEqual(tuple(int(x) for x in m.groups()), (game.SPARSE_PLAIN_VALUE[''], game.SPARSE_PLAIN_VALUE['on'], game.SPARSE_PLAIN_VALUE['off']))

    def test_docs_row(self):
        rows = [ln for ln in (ROOT / 'peanuts-docs/reference/env_switches.tsv').read_text(encoding='utf-8').splitlines() if ln.startswith('DM_VK_SPARSE_PLAIN_ALL\t')]
        self.assertEqual(len(rows), 1)
        self.assertIn('on for every game since 0.1.11', rows[0])
        self.assertEqual(len(rows[0].split('\t')), 3, 'no default gate columns: the new default reaches every game at once')


if __name__ == '__main__':
    unittest.main()
