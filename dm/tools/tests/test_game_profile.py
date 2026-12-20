# dm/games/game.py's profile-key validation, on a synthetic profile: pso_gpu (the GPU architectures the app's offline pipeline archive is made for, beside pso_mtl4) takes, none and no others,
# and a profile without the key generates its header unchanged; romfs_check (a RomFS file line that tells a version's data apart) takes <path> <line> <expected | main>;
# scene_arg (a 3D scene choice passed as game arguments) takes <name> <scale | -> <arguments> <label>;
# graphics_scale and window_fn exclude each other; baseline takes one epoch; device_api is retired (the NVN API version follows the SDK)
from pathlib import Path
import os
import subprocess
import sys
import tempfile
import unittest

REPO = Path(__file__).resolve().parents[3]
GAME = REPO / 'dm/games/game.py'
ID = '0100000000F0F000'
TSV = ('title_id\t' + ID + '\nname\tTest\nprogram_id\t' + ID + '\nmodules\tmain\nromfs_marker\tromfs.img\n'   # what a header needs beside the keys under test
       'mem_reserve\t0x100000\nmem_alias\t0x100000\nmem_stack\t0x100000\napp_pool\t0x100000\n')


def header(rows):
    """game.py header of a synthetic profile with these extra rows: (exit code, its output)"""
    with tempfile.TemporaryDirectory() as d:
        Path(d, ID).mkdir()
        (Path(d, ID) / 'game.tsv').write_text(TSV + rows)
        r = subprocess.run([sys.executable, '-X', 'utf8', str(GAME), 'header', ID, str(Path(d, ID) / 'game.h')],
                           env={**os.environ, 'DM_GAMES_DIR': d}, capture_output=True, encoding='utf-8')
    return r.returncode, (r.stderr + r.stdout).strip()


class PsoGPU(unittest.TestCase):
    def test_valid_tokens(self):
        for rows in ('', 'pso_mtl4\ton\npso_gpu\tg18p\n', 'pso_mtl4\ton\npso_gpu\tapplegpu_g19p\n',   # without the key: the header is made as before, no message
                     'pso_mtl4\ton\npso_gpu\tg18p g19p\n', 'pso_mtl4\ton\npso_gpu\tg14s g15s g16s g17p\n'):
            rc, out = header(rows)
            self.assertEqual((rc, out), (0, ''), rows)

    def test_rejected_tokens(self):
        for rows in ('pso_gpu\tnone\n',                     # none is not a value: absence of the key says no archive of its own
                     'pso_mtl4\ton\npso_gpu\tg18p none\n', 'pso_gpu\tx g18p!\n', 'pso_gpu\tg14s g15s g16s g17p g18p\n',
                     'pso_gpu\tapplegpu_g19p,x\n'):
            rc, out = header(rows)
            self.assertNotEqual(rc, 0, rows)
            self.assertIn(': pso_gpu takes 1-4 whitespace-separated GPU architectures', out, rows)


class RomfsCheck(unittest.TestCase):
    def test_valid_rows(self):
        for rows in ('romfs_check\tSystem/RegionLangMask.txt\t4\tmain\n', 'romfs_check\tSystem/RegionLangMask.txt\t2\tNormal\nromfs_check\ta/b.txt\t1\tJPja USen\n'):
            self.assertEqual(header(rows), (0, ''), rows)

    def test_rejected_rows(self):
        for rows in ('romfs_check\tSystem/RegionLangMask.txt\t4\n', 'romfs_check\t/abs.txt\t1\tmain\n', 'romfs_check\ta/../b.txt\t1\tmain\n',
                     'romfs_check\ta.txt\t0\tmain\n', 'romfs_check\ta.txt\tx\tmain\n', 'romfs_check\ta.txt\t1\ta|b\n', 'romfs_check\ta.txt\t1\t \n'):
            rc, out = header(rows)
            self.assertNotEqual(rc, 0, rows)
            self.assertIn(': romfs_check takes <path in the RomFS> <line, from 1>', out, rows)



class SceneArg(unittest.TestCase):
    def test_valid_rows(self):
        for rows in ('scene_arg\ts075\t0.75\t-a={s} -b={s}\t75%: 3D 1440x810\n', 'scene_arg\tfixed\t-\t-no_render_dynres_enabled\tNo dynamic resolution\n'):
            self.assertEqual(header(rows), (0, ''), rows)

    def test_rejected_rows(self):
        for rows, msg in (('scene_arg\tx\t0.75\t-a={s}\n', 'scene_arg takes'),                     # no label
                          ('scene_arg\ta/b\t0.75\t-a={s}\tX\n', 'scene_arg takes'),
                          ('scene_arg\tx\t0.75\ta={s}\tX\n', 'scene_arg takes'),                   # not an argument
                          ('scene_arg\tx\t0.75\t-a={s}|b\tX\n', 'scene_arg takes'),
                          ('scene_arg\tx\tbig\t-a={s}\tX\n', 'scene_arg takes'),
                          ('scene_arg\tx\t0.75\t-a=1\tX\n', 'goes into the arguments'),             # a scale it does not use
                          ('scene_arg\tx\t5\t-a={s}\tX\n', 'goes into the arguments'),
                          ('scene_arg\tx\t-\t-a={s}\tX\n', 'needs a scale'),
                          ('scene_arg\tx\t0.5\t-a={s}\tX\nscene_arg\tx\t0.6\t-a={s}\tY\n', 'the name is taken')):
            rc, out = header(rows)
            self.assertNotEqual(rc, 0, rows)
            self.assertIn(msg, out, rows)


class GraphicsScale(unittest.TestCase):   # graphics_scale and window_fn are two levers for one setting
    def test_excluded_keys(self):
        rc, out = header('graphics_scale\t1920x1080\t0\thandheld\nwindow_fn\t0123456789abcdef0123456789abcdef\t0x10\t0x20\t1920x1080\n')
        self.assertNotEqual(rc, 0)
        self.assertIn(': graphics_scale and window_fn are two levers for one setting: keep one', out)


class Baseline(unittest.TestCase):
    """baseline: one epoch, a whole number from 0, inside env_switches.window() (the newest retired epoch to the newest epoch); every header carries
    DM_GAME_BASELINE (0 without the row), which the runtime profile packs"""

    def text(self, rows, window=None):
        with tempfile.TemporaryDirectory() as d:
            Path(d, ID).mkdir()
            (Path(d, ID) / 'game.tsv').write_text(TSV + rows)
            out = str(Path(d, ID) / 'game.h')
            if window is None: cmd = [sys.executable, '-X', 'utf8', str(GAME), 'header', ID, out]
            else:   # the same header with env_switches.window() giving these epochs, for a gate table that has default gates
                cmd = [sys.executable, '-X', 'utf8', '-c', 'import runpy, sys, types; m = types.ModuleType("env_switches"); m.window = lambda: ' + repr(window)
                       + '; sys.modules["env_switches"] = m; sys.argv = sys.argv[1:]; runpy.run_path(sys.argv[0], run_name="__main__")', str(GAME), 'header', ID, out]
            r = subprocess.run(cmd, env={**os.environ, 'DM_GAMES_DIR': d}, capture_output=True, encoding='utf-8')
            if r.returncode: return r.returncode, r.stdout + r.stderr
            return 0, Path(out).read_text().split('\n', 1)[1]   # without the line naming the temporary folder

    def test_rows(self):
        rc, plain = self.text('')
        self.assertEqual(rc, 0, plain)
        self.assertIn('#define DM_GAME_BASELINE 0u', plain)
        self.assertEqual(self.text('baseline\t0\n'), (0, plain))
        for rows in ('baseline\t-1\n', 'baseline\t07\n', 'baseline\t1.5\n', 'baseline\t1000000\n', 'baseline\n', 'baseline\t1\t2\n', 'baseline\t1\nbaseline\t2\n'):
            rc, out = header(rows)
            self.assertNotEqual(rc, 0, rows)
            self.assertIn(': baseline takes one row with one epoch', out, rows)

    def test_window(self):
        rc, out = self.text('baseline\t1\n', window=(0, 0))
        self.assertNotEqual(rc, 0)
        self.assertIn(': baseline 1: outside the epochs 0 to 0', out)
        rc, out = self.text('baseline\t2\n', window=(1, 3))
        self.assertEqual(rc, 0, out)
        self.assertIn('#define DM_GAME_BASELINE 2u', out)
        rc, plain = self.text('', window=(1, 3))   # a game without the row is at 0: the epochs are checked only for a row above 0
        self.assertEqual(rc, 0, plain)
        self.assertEqual(self.text('baseline\t1\n', window=(1, 3))[0], 0)
        rc, out = self.text('baseline\t4\n', window=(1, 3))
        self.assertNotEqual(rc, 0)
        self.assertIn('outside the epochs 1 to 3', out)

    def test_real_window(self):
        # with the repository's own gate tables: a baseline at the newest epoch is accepted, one above it refused
        sys.path.insert(0, str(REPO / 'dm/tools'))
        import env_switches
        lo, hi = env_switches.window()
        rc, out = header(f'baseline\t{hi + 1}\n')
        self.assertNotEqual(rc, 0)
        self.assertIn(f': baseline {hi + 1}: outside the epochs {lo} to {hi}', out)
        if hi:
            rc, out = self.text(f'baseline\t{hi}\n')
            self.assertEqual(rc, 0, out)


class DeviceApi(unittest.TestCase):   # the NVN API version is one rule for every game, from its SDK (hle_nvn.c nvn_api): no profile key sets it
    def test_retired_key_refused(self):
        for rows in ('device_api\t53.313\n', 'device_api\t55.15\n'):
            rc, out = header(rows)
            self.assertNotEqual(rc, 0, rows)
            self.assertIn(': device_api is retired', out, rows)

    def test_no_version_macro(self):   # neither header form carries a version: the per-game header and the generic host's profile layout
        with tempfile.TemporaryDirectory() as d:
            Path(d, ID).mkdir()
            (Path(d, ID) / 'game.tsv').write_text(TSV)
            subprocess.run([sys.executable, '-X', 'utf8', str(GAME), 'header', ID, str(Path(d, ID) / 'game.h')], env={**os.environ, 'DM_GAMES_DIR': d}, check=True)
            self.assertNotIn('NVN_API', (Path(d, ID) / 'game.h').read_text())
        sys.path.insert(0, str(REPO / 'dm/peanuts/profile')); import gen_runtime_profile as gen
        self.assertFalse([n for n, _ in gen.LAYOUT if 'nvn_api' in n])
        self.assertFalse([m for m in gen.KNOWN if 'NVN_API' in m])


class FpsModes(unittest.TestCase):
    def test_checked_modes(self):
        for rows in ('fps_modes\t30,60,120\n', 'fps_modes\t20,30,40,60,90,120\n'):
            self.assertEqual(header(rows), (0, ''))

    def test_reject_unsupported_or_ambiguous_modes(self):
        for modes in ('30,120', '60,30,120', '30,60,60,120', '30,60,144', '30 60 120'):
            rc, out = header('fps_modes\t' + modes + '\n')
            self.assertNotEqual(rc, 0)
            self.assertIn('fps_modes must be unique ascending', out)

    def test_static_plan_requires_selected_mode(self):
        plan = 'fps_plan_120\t909e904af78ac1b8deefe97ab2ccdb51\tm0xdb8544\t00102e1e\t00102c1e\n'
        self.assertEqual(header('fps_modes\t30,60,120\n' + plan), (0, ''))
        rc, out = header(plan)
        self.assertNotEqual(rc, 0)
        self.assertIn('requires fps_modes including 120', out)


class OptionGroups(unittest.TestCase):   # PEANUTS: option_group rows and group=<name> (one radio choice); a shared code word only inside one group
    B = 'c55f6b8aefa54324c8e3debe0912c57c'
    BASE = 'build\tv1\t1.0\tmain=' + B + '\n' + 'option_group\tdraw\tDraw distance\tHow far detail reaches.\n'

    def rows(self, a='restart group=draw', b='restart group=draw', words=('0x100\t11111111\t22222222', '0x100\t11111111\t33333333')):
        return (self.BASE + f'option\tDM_A\tHigh\tFar.\t{a}\n' + f'option\tDM_B\tUltra\tFarther.\t{b}\n'
                + f'option_patch\tDM_A\t{self.B}\t{words[0]}\n' + f'option_patch\tDM_B\t{self.B}\t{words[1]}\n')

    def test_group_shares_word(self):
        self.assertEqual(header(self.rows()), (0, ''))

    def test_shared_word_outside_group(self):
        rc, out = header(self.rows(b='restart') + 'option\tDM_C\tX\tY.\trestart group=draw\n')
        self.assertNotEqual(rc, 0)
        self.assertIn('repeats a main code word', out)

    def test_shared_word_other_expected(self):
        rc, out = header(self.rows(words=('0x100\t11111111\t22222222', '0x100\t44444444\t33333333')))
        self.assertNotEqual(rc, 0)
        self.assertIn('repeats a main code word', out)

    def test_same_option_twice(self):
        rc, out = header(self.rows() + f'option_patch\tDM_A\t{self.B}\t0x100\t11111111\t55555555\n')
        self.assertNotEqual(rc, 0)
        self.assertIn('repeats a main code word', out)

    def test_group_rules(self):
        for rows, msg in ((self.rows(a='restart group=other'), 'without an option_group row'),
                          (self.rows(a='live group=draw'), 'must be a restart option'),
                          (self.rows(a='restart group=draw implies=DM_X'), 'must be a restart option'),
                          (self.rows(b='restart'), 'needs at least two options'),
                          (self.rows() + 'option_group\tdraw\tAgain\tAgain.\n', 'option_group takes'),
                          (self.rows() + 'option\tDM_C\tC\tC.\trestart implies=DM_A\n', 'a member of group'),
                          (self.rows(a='restart group=Draw'), 'option group takes')):
            with self.subTest(msg=msg):
                rc, out = header(rows)
                self.assertNotEqual(rc, 0)
                self.assertIn(msg, out)


class UeMalloc(unittest.TestCase):   # PEANUTS: ue_malloc <main build> <layout> <object> <vtable> <cut> <cut instruction> (hle_uemalloc.c, ue_malloc_row.h)
    MAIN = '0123456789abcdef0123456789abcdef'
    BUILD = f'build\tv0\t1.0.0\tmain={MAIN}\n'
    OK = f'ue_malloc\t{MAIN}\tUE3\t0x51818c0\t0x329a408\t0x192ec14\t0x140004a4\n'

    def test_valid_row(self):
        self.assertEqual(header(self.BUILD), (0, ''))   # without the key: as before
        self.assertEqual(header(self.BUILD + self.OK), (0, ''))

    def test_rejected_rows(self):
        m = self.MAIN
        for rows in (f'ue_malloc\t{"f" * 32}\tUE3\t0x51818c0\t0x329a408\t0x192ec14\t0x140004a4\n',   # a build no build row registers
                     self.OK + self.OK,                                                                   # two rows for one build
                     f'ue_malloc\t{m}\tUE9\t0x51818c0\t0x329a408\t0x192ec14\t0x140004a4\n',          # an unknown layout
                     f'ue_malloc\t{m}\tUE3\t0x51818c4\t0x329a408\t0x192ec14\t0x140004a4\n',          # object not 8-aligned
                     f'ue_malloc\t{m}\tUE3\t0x51818c0\t0x329a404\t0x192ec14\t0x140004a4\n',          # vtable not 8-aligned
                     f'ue_malloc\t{m}\tUE3\t0x51818c0\t0x329a408\t0x192ec12\t0x140004a4\n',          # cut not 4-aligned
                     f'ue_malloc\t{m}\tUE3\t0x51818c0\t0x329a408\t0x192ec14\t0x0\n',                 # no instruction
                     f'ue_malloc\t{m}\tUE3\t0x51818c0\t0x329a408\t0x192ec14\t0x1140004a4\n',         # wider than 32 bits
                     f'ue_malloc\t{m}\tUE3\t51818c0\t0x329a408\t0x192ec14\t0x140004a4\n',            # not 0x…
                     f'ue_malloc\t{m}\tUE3\t0x51818c0\t0x329a408\t0x192ec14\n'):                      # a field short
            rc, out = header(self.BUILD + rows)
            self.assertNotEqual(rc, 0, rows)
            self.assertIn(': ue_malloc takes <registered main build, once>', out, rows)


if __name__ == '__main__':
    unittest.main()
