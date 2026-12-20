"""A sized storage buffer's stores as pending GPU writes (dm/games/README.md, sb_gw): the Android replay counts the stores of a storage buffer bound with a size of
its own as pending GPU writes for buffer textures, as stores through storage texel buffers are (dm/gfx/vk_android/vka_draw.c stage_writes, vka_tbuf.h
vka_tbuf_sb_tb), for every game. It was the profile key sb_gw first: Hyrule Warriors: Age of Calamity (#936: its light list, stored by a dispatch and read by the
lit draws of the same submission, hung the GPU entering the save menu at 60 fps) and Fire Emblem: Three Houses (#281); no profile sets it now. The key stays
readable (`on` only) and changes nothing; profile.bin keeps its field (dropping it would change every game's profile.bin). DM_VK_SB_GW=0 (env.txt, Extra environment) turns it off for a diagnostic run.

Checked here: game.py's values and macro, the macro for every real profile, the generic host's runtime profile field (gen_runtime_profile.py), and the stage_writes
line cut from vka_draw.c and compiled with vka_tbuf.h over sizes, profile values and DM_VK_SB_GW set, unset and empty."""
from pathlib import Path
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
GAME = ROOT / 'dm/games/game.py'
GEN = ROOT / 'dm/peanuts/profile/gen_runtime_profile.py'
DRAW = ROOT / 'dm/gfx/vk_android/vka_draw.c'
TBUF = ROOT / 'dm/gfx/vk_android/vka_tbuf.h'
ID = '0100000000F0F000'
TSV = ('title_id\t' + ID + '\nname\tTest\nprogram_id\t' + ID + '\nmodules\tmain\nromfs_marker\tromfs.img\n'
       'mem_reserve\t0x100000\nmem_alias\t0x100000\nmem_stack\t0x100000\napp_pool\t0x100000\n')


def header(rows=None, title=ID):
    """(exit code, output, the DM_GAME_SB_GW lines) of game.py header: a synthetic profile with these rows, or a real one (rows None)"""
    with tempfile.TemporaryDirectory() as d:
        env = dict(os.environ)
        if rows is not None:
            Path(d, title).mkdir()
            (Path(d, title) / 'game.tsv').write_text(TSV + rows)
            env['DM_GAMES_DIR'] = d
        out = Path(d, 'game.h')
        r = subprocess.run([sys.executable, str(GAME), 'header', title, str(out)], env=env, capture_output=True, text=True)
        lines = [ln for ln in out.read_text().splitlines() if 'DM_GAME_SB_GW' in ln] if out.exists() else []
    return r.returncode, (r.stderr + r.stdout).strip(), lines


class GameKey(unittest.TestCase):
    def test_unset_is_off(self):
        self.assertEqual(header('')[::2], (0, ['#define DM_GAME_SB_GW 0']))

    def test_values(self):   # `on` still builds (the field as written; the replay no longer reads it)
        self.assertEqual(header('sb_gw\ton\n')[::2], (0, ['#define DM_GAME_SB_GW 1']))

    def test_rejected(self):   # `off` included: it would read as an opt-out that the replay does not have
        for v in ('off', '0', '1', 'yes', 'ON'):
            rc, out, _ = header(f'sb_gw\t{v}\n')
            self.assertNotEqual(rc, 0, v)
            self.assertIn('sb_gw is on for every game', out, v)

    def test_real_profiles(self):   # no profile sets the key: 0 for every game
        titles = sorted(p.name for p in (ROOT / 'dm/games').iterdir() if re.fullmatch(r'[0-9A-F]{16}', p.name) and (p / 'game.tsv').exists())
        self.assertGreater(len(titles), 100)
        for t in titles:
            rc, out, lines = header(None, t)
            self.assertEqual(rc, 0, f'{t}: {out}')
            self.assertEqual(lines, ['#define DM_GAME_SB_GW 0'], t)


READ = r'''
#include "profile_rt.h"
#include <stdio.h>
int main(int argc, char **argv) {   // the field at its offset in the host's own struct, from a profile.bin the generator wrote
    static unsigned char b[sizeof(dm_game_profile_t)]; FILE *f = fopen(argv[1], "rb");
    if (!f || fread(b, 1, sizeof b, f) != sizeof b) return 2;
    printf("%u\n", ((const dm_game_profile_t *)b)->sb_gw); return 0;
}
'''


@unittest.skipUnless(shutil.which('cc'), 'needs a C compiler')
class RuntimeProfile(unittest.TestCase):   # the generic host's profile.bin carries the value (gen_runtime_profile.py; all fields: check-runtime-profile.sh)
    def test_value(self):
        with tempfile.TemporaryDirectory() as d:
            c = Path(d, 'read.c'); c.write_text(READ)
            subprocess.run(['cc', '-std=gnu11', '-Wall', '-Werror', '-I', str(GEN.parent), '-o', str(Path(d, 'read')), str(c)], check=True)
            Path(d, 'games', ID).mkdir(parents=True); (Path(d, 'games', ID) / 'game.tsv').write_text(TSV + 'sb_gw\ton\n')
            env = dict(os.environ, DM_GAMES_DIR=str(Path(d, 'games')))
            for title, want in ((ID, 1), ('01007EF00011E000', 0)):   # (a synthetic profile that sets the key; Breath of the Wild: no row)
                out = Path(d, title + '.bin')
                subprocess.run([sys.executable, str(GEN), 'profile', title, str(out)], check=True, capture_output=True, env=env)
                got = subprocess.run([str(Path(d, 'read')), str(out)], check=True, capture_output=True, text=True).stdout
                self.assertEqual(int(got), want, title)


PROG = r'''
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "vka_tbuf.h"
#define VKA_ENV(k, def) (getenv(k) && *getenv(k) ? atoi(getenv(k)) : (def))
static int tb;   // 1: the store was kept as a storage texel buffer's (vka_tex_gw_tbuf), 0: as an opaque write (vka_tex_gw_opaque)
static uint64_t tracked;
static void vka_tex_gw_tbuf(uint64_t a, uint64_t n) { (void)a; tracked = n; tb = 1; }
static void vka_tex_gw_opaque(uint64_t a, uint64_t n) { (void)a; tracked = n; tb = 0; }
static void now(uint64_t size) {
    struct { uint64_t addr, size; } r_[1] = {{0x1000, size}}, *r = r_;
    struct { uint64_t range; } bi_ = {4038272}, *bi = &bi_; int i = 0;
    tb = -1; tracked = 0;
    %(BLOCK)s
    printf("%%llu %%d %%llu\n", (unsigned long long)size, tb, (unsigned long long)tracked);
}
int main(void) { now(0); now(16); now(4038272); now(1ull << 30); return 0; }
'''


@unittest.skipUnless(shutil.which('cc'), 'needs a C compiler')
class StageWrites(unittest.TestCase):   # vka_draw.c stage_writes' writable storage buffer block as it is in the production file
    @classmethod
    def setUpClass(cls):
        m = re.search(r'if \(ok && storage && \(r\[i\]\.flags & DMSH_VK_BF_RW\)\) \{(.*?)\n\s*\}', DRAW.read_text(), re.S)
        assert m, 'writable storage buffer block not found in vka_draw.c'
        cls.tmp = tempfile.TemporaryDirectory()
        cls.bins = {}
        for prof in (0, 1):
            c = Path(cls.tmp.name, f'p{prof}.c')
            c.write_text(f'#define DM_GAME_SB_GW {prof}\n' + PROG % {'BLOCK': m[1]})
            b = Path(cls.tmp.name, f'p{prof}')
            subprocess.run(['cc', '-std=gnu11', '-Wall', '-Werror', '-I', str(TBUF.parent), '-o', str(b), str(c)], check=True)
            cls.bins[prof] = b

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def rows(self, prof, player=None):
        env = {k: v for k, v in os.environ.items() if k != 'DM_VK_SB_GW'}
        if player is not None: env['DM_VK_SB_GW'] = player
        out = subprocess.run([str(self.bins[prof])], env=env, capture_output=True, text=True, check=True).stdout
        return [tuple(int(x) for x in ln.split()) for ln in out.splitlines()]

    # (declared size, texel-buffer flag, bytes tracked): a widened descriptor (DM_VK_SB_UNBOUNDED) tracks only the declared size when non-zero
    ON = [(0, 0, 4038272), (16, 1, 16), (4038272, 1, 4038272), (1 << 30, 1, 4038272)]
    OFF = [(0, 0, 4038272), (16, 0, 16), (4038272, 0, 4038272), (1 << 30, 0, 4038272)]

    def test_every_game(self):   # on whatever the profile's field says
        for prof in (0, 1):
            self.assertEqual(self.rows(prof), self.ON, prof)

    def test_switch(self):
        for prof in (0, 1):
            self.assertEqual(self.rows(prof, '0'), self.OFF, prof)   # the diagnostic off, for any game
            self.assertEqual(self.rows(prof, '1'), self.ON, prof)
            self.assertEqual(self.rows(prof, ''), self.ON, prof)   # empty = unset: the default


if __name__ == '__main__':
    unittest.main()
