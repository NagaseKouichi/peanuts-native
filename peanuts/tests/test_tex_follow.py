"""Texture follow (dm/gfx/vk_android/vka_texfollow.h, DM_VK_TEX_FOLLOW): the Android replay takes the textures the profile keys tex_flush_upload and
tex_dirty_upload took (a flush over a registered texture, a first use as a sample or copy source with the storage still empty) for every game, kept off storage a
GPU-written image lies over. It is the default (mode 1) after A/B runs on the AYN Thor; a profile that still sets a key keeps that key's old path, and
DM_VK_TEX_FOLLOW=0 is the old path with the keys alone, for measurement. The rule's own logic is unit-tested in dm/host/tests/t_android_texfollow.c.

Checked here: the replay's default and its docs row, that no release profile sets either key except those listed in KEPT (a profile that needs a key's old path),
and that game.py still builds both keys (profiles that set them keep working)."""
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
    """(exit code, output, the DM_GAME_TEX_*_UPLOAD lines) of game.py header for a synthetic profile with these rows"""
    with tempfile.TemporaryDirectory() as d:
        Path(d, ID).mkdir()
        (Path(d, ID) / 'game.tsv').write_text(TSV + rows)
        out = Path(d, 'game.h')
        r = subprocess.run([sys.executable, str(GAME), 'header', ID, str(out)], env=dict(os.environ, DM_GAMES_DIR=d), capture_output=True, text=True)
        lines = [ln for ln in out.read_text().splitlines() if re.search(r'DM_GAME_TEX_(FLUSH|DIRTY)_UPLOAD', ln)] if out.exists() else []
    return r.returncode, (r.stderr + r.stdout).strip(), lines


class Default(unittest.TestCase):
    def test_replay_default_is_on(self):   # one reader, default 1 (no default gate: a proven core fix, peanuts-docs/development/development.md "Default gates")
        src = (ROOT / 'dm/gfx/vk_android/vka_tex.c').read_text(encoding='utf-8')
        self.assertEqual(re.findall(r'VKA_ENV\("DM_VK_TEX_FOLLOW", (\d+)\)', src), ['1'])

    def test_docs_row(self):
        rows = [ln for ln in (ROOT / 'peanuts-docs/reference/env_switches.tsv').read_text(encoding='utf-8').splitlines() if ln.startswith('DM_VK_TEX_FOLLOW\t')]
        self.assertEqual(len(rows), 1)
        self.assertIn('default 1', rows[0])
        self.assertEqual(len(rows[0].split('\t')), 3, 'no default gate columns: the new default reaches every game at once')


# Release profiles that keep both keys, and why: the rule takes their textures too, but an image it alone tracks gets no block-linear write-back of its rendered mips
# (vka_texfollow.h vka_tf_wb_tracked), and these games read that back with the CPU
KEPT = {
    '0100F2C0115B6000': "Tears of the Kingdom: the terrain tiles' rendered mips, moved by the game's memcpy (0.2.0 without the rows: dark ground, black tiles, #2595 #2556)",
}


class Profiles(unittest.TestCase):   # the release profiles' rows went with the default, the other profiles' after, except KEPT; a new profile off the release list may still set a key
    def test_kept_profiles_set_both_keys(self):
        for t in KEPT:
            rows = {tuple(ln.split('\t')[:2]) for ln in (ROOT / 'dm/games' / t / 'game.tsv').read_text(encoding='utf-8').splitlines() if ln and not ln.startswith('#')}
            self.assertTrue({('tex_flush_upload', 'on'), ('tex_dirty_upload', 'on')} <= rows, t)

    def test_no_release_profile_sets_a_key(self):
        release = {ln.strip() for ln in (ROOT / 'peanuts/release-titles.txt').read_text(encoding='utf-8').splitlines() if len(ln.strip()) == 16 and not ln.startswith('#')}
        self.assertGreater(len(release), 100)
        for t in sorted(release):
            tsv = ROOT / 'dm/games' / t / 'game.tsv'
            if not tsv.is_file() or t in KEPT: continue
            keys = {ln.split('\t')[0] for ln in tsv.read_text(encoding='utf-8', errors='replace').splitlines() if ln and not ln.startswith('#')}
            self.assertFalse(keys & {'tex_flush_upload', 'tex_dirty_upload'}, t)


class Keys(unittest.TestCase):   # the keys still build: a profile that sets one keeps its old path (mode 1)
    def test_unset(self):
        self.assertEqual(header('')[::2], (0, ['#define DM_GAME_TEX_FLUSH_UPLOAD 0', '#define DM_GAME_TEX_DIRTY_UPLOAD 0']))

    def test_both_on(self):
        self.assertEqual(header('tex_flush_upload\ton\ntex_dirty_upload\ton\n')[::2], (0, ['#define DM_GAME_TEX_FLUSH_UPLOAD 1', '#define DM_GAME_TEX_DIRTY_UPLOAD 1']))

    def test_dirty_needs_flush(self):
        self.assertNotEqual(header('tex_dirty_upload\ton\n')[0], 0)


if __name__ == '__main__':
    unittest.main()
