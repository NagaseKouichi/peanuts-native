"""The profile key address_space (dm/games/README.md): the address space type the game's NPDM declares. With 39 the host gives the alias region the Switch's own 64 GB,
reserved without commit, on Android and the Mac (dm/host/guest_layout.h, hle_svc.c mem_init_once); the heap and stack regions stay as the profile has them and the block grows
by the difference. Without the key (or with 36) the alias region is the profile's mem_alias, as before. DM_ALIAS_SIZE sets the size for one run over both.

Checked here: game.py's values and macro, the macro for every real profile, the generic host's runtime profile field (gen_runtime_profile.py), the size rule itself
(dm/host/tests/t_guest_layout.c, compiled and run), and that the shared host code which needs the alias region's range takes the run's region (dm_guest_alias_range), not the
profile's mem_alias."""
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
HOST = ROOT / 'dm/host'
SET = {t: 39 for t in ('01007E301AA90000', '01005EA01C0FC001', '01005EA01C0FC000', '0100B36008F90000', '010014C011146000', '0100429011144000', '0100317013770000', '0100453019AA8000', '010067300059A000', '01006A800016E000', '010074F013262000', '01003DC0144B6000', '01009B50139A8000', '01008C8012920000', '01006C5015E84000', '010043B013C5C000', '0100210019428000', '0100BD400DC52000', '0100B0500FE4E000', '010075001CDAA000', '0100AA400A238000', '01006C5012DCE000', '0100A0902789A000', '0100BB8017F24000', '0100CF401A98E000')}   # title ID: the address_space its profile states
ID = '0100000000F0F000'
TSV = ('title_id\t' + ID + '\nname\tTest\nprogram_id\t' + ID + '\nmodules\tmain\nromfs_marker\tromfs.img\n'
       'mem_reserve\t0x100000\nmem_alias\t0x100000\nmem_stack\t0x100000\napp_pool\t0x100000\n')


def header(rows=None, title=ID):
    """(exit code, output, the DM_GAME_ADDRESS_SPACE lines) of game.py header: a synthetic profile with these rows, or a real one (rows None)"""
    with tempfile.TemporaryDirectory() as d:
        env = dict(os.environ)
        if rows is not None:
            Path(d, title).mkdir()
            (Path(d, title) / 'game.tsv').write_text(TSV + rows)
            env['DM_GAMES_DIR'] = d
        out = Path(d, 'game.h')
        r = subprocess.run([sys.executable, str(GAME), 'header', title, str(out)], env=env, capture_output=True, text=True)
        lines = [ln.split('//')[0].strip() for ln in out.read_text().splitlines() if 'DM_GAME_ADDRESS_SPACE' in ln] if out.exists() else []
    return r.returncode, (r.stderr + r.stdout).strip(), lines


class GameKey(unittest.TestCase):
    def test_unset_is_not_stated(self):
        self.assertEqual(header('')[::2], (0, ['#define DM_GAME_ADDRESS_SPACE 0u']))

    def test_values(self):
        self.assertEqual(header('address_space\t39\n')[::2], (0, ['#define DM_GAME_ADDRESS_SPACE 39u']))
        self.assertEqual(header('address_space\t36\n')[::2], (0, ['#define DM_GAME_ADDRESS_SPACE 36u']))

    def test_rejected(self):
        for v in ('32', '64', '0x27', 'on'):
            rc, out, _ = header(f'address_space\t{v}\n')
            self.assertNotEqual(rc, 0, v)
            self.assertIn('address_space must be 36 or 39', out, v)

    def test_real_profiles(self):
        titles = sorted(p.name for p in (ROOT / 'dm/games').iterdir() if re.fullmatch(r'[0-9A-F]{16}', p.name) and (p / 'game.tsv').exists())
        self.assertGreater(len(titles), 100)
        for t in titles:
            rc, out, lines = header(None, t)
            self.assertEqual(rc, 0, f'{t}: {out}')
            self.assertEqual(lines, [f'#define DM_GAME_ADDRESS_SPACE {SET.get(t, 0)}u'], t)


READ = r'''
#include "profile_rt.h"
#include <stdio.h>
int main(int argc, char **argv) {   // the field at its offset in the host's own struct, from a profile.bin the generator wrote
    static unsigned char b[sizeof(dm_game_profile_t)]; FILE *f = fopen(argv[1], "rb");
    if (!f || fread(b, 1, sizeof b, f) != sizeof b) return 2;
    printf("%u\n", ((const dm_game_profile_t *)b)->address_space); return 0;
}
'''


@unittest.skipUnless(shutil.which('cc'), 'needs a C compiler')
class RuntimeProfile(unittest.TestCase):   # the generic host's profile.bin carries the value (gen_runtime_profile.py; all fields: check-runtime-profile.sh)
    def test_value(self):
        with tempfile.TemporaryDirectory() as d:
            c = Path(d, 'read.c'); c.write_text(READ)
            subprocess.run(['cc', '-std=gnu11', '-Wall', '-Werror', '-I', str(GEN.parent), '-o', str(Path(d, 'read')), str(c)], check=True)
            for title in sorted(SET)[:1] + ['01007EF00011E000']:   # (Breath of the Wild: a 36-bit NPDM, no row: the profile's alias region)
                out = Path(d, title + '.bin')
                subprocess.run([sys.executable, str(GEN), 'profile', title, str(out)], check=True, capture_output=True)
                got = subprocess.run([str(Path(d, 'read')), str(out)], check=True, capture_output=True, text=True).stdout
                self.assertEqual(int(got), SET.get(title, 0), title)


@unittest.skipUnless(shutil.which('cc'), 'needs a C compiler')
class SizeRule(unittest.TestCase):   # guest_layout.h over the profile's sizes, the key, the platform and DM_ALIAS_SIZE
    def test_rule(self):
        with tempfile.TemporaryDirectory() as d:
            b = Path(d, 't_guest_layout')
            subprocess.run(['cc', '-std=gnu11', '-O1', '-Wall', '-Wextra', '-Werror', '-o', str(b), str(HOST / 'tests/t_guest_layout.c')], check=True)
            r = subprocess.run([str(b)], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr + r.stdout)


class RunRegion(unittest.TestCase):   # the host's partition and the code that needs the alias region's range agree on it
    def test_partition_uses_the_rule(self):
        src = (HOST / 'hle_svc.c').read_text()
        self.assertRegex(src, r'guest_alias\(RESERVE, DM_GAME_MEM_ALIAS, DM_GAME_ADDRESS_SPACE, PLAT_IOS, as, pg\)')
        self.assertRegex(src, r'void dm_guest_alias_range\(uint64_t \*base, size_t \*cap\)')

    def test_no_profile_size_for_the_range(self):   # a run's alias region is its own (address_space 39, DM_ALIAS_SIZE), not the profile's mem_alias
        for f in ('hle_cheats.c',):
            src = (HOST / f).read_text()
            self.assertNotIn('DM_GAME_MEM_ALIAS', src, f)
            self.assertIn('dm_guest_alias_range', src, f)


if __name__ == '__main__':
    unittest.main()
