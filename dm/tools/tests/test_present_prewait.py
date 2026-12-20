"""The present thread's CPU wait before the queue lock (dm/gfx/vk_android/vka_present.c present_one): Trails in the Sky 2nd Chapter's host branch (its title ID,
Turnip, driverVersion 0x06802063, a GPU named "Adreno (TM) 650", host-signalled timelines) became the profile's option DM_VK_PRESENT_TL_NO_PREWAIT, which its
recommend row turns on for that driver build on an Adreno 650 (gpu.device, the Adreno chip ID 6.5.0.x: what the readiness check reports, not the name).

The launcher's own Recommend.java (built here when a JDK is present) evaluates the profile's row on a table of drivers; with the option's value the host's
expression gives the wait, and the result must equal the removed branch's on every row, with frame generation on and off and with DM_VK_PRESENT_PREWAIT unset,
0 and 1. The one assumption, stated in the profile's note: on Turnip the GPU named Adreno (TM) 650 reports a chip ID 0x0605000x."""
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(REPO / 'dm/tools')); sys.path.insert(0, str(REPO / 'dm/games'))
import game   # noqa: E402
import recommend   # noqa: E402

SRC = REPO / 'android/app/src/main/java/dev/nxnative/android'
PRESENT = REPO / 'dm/gfx/vk_android/vka_present.c'
TRAILS = '01007A2027548000'
OPTION = 'DM_VK_PRESENT_TL_NO_PREWAIT'
STUB = 'package dev.nxnative.android;\npublic final class BuildConfig {\n    public static final String NX_PROFILES = "";\n}\n'
MAIN = '''package dev.nxnative.android;
import java.util.*;
public final class PrewaitProbe {
    public static void main(String[] a) {
        List<Recommend.Row> rows = Recommend.parse(a[0]);
        for (int i = 1; i < a.length; i++) {
            Map<String, String> f = new LinkedHashMap<>();
            for (String kv : a[i].split(";")) { String[] p = kv.split("=", 2); f.put(p[0], p[1]); }
            System.out.println(Recommend.values(rows, f).getOrDefault("option.''' + OPTION + '''", "-"));
        }
    }
}
'''
# (GPU name as Vulkan reports it, the readiness facts) of drivers the row must and must not match
DRIVERS = [
    ('Turnip Adreno (TM) 650', {'gpu.vendor': '0x5143', 'gpu.device': '0x06050002', 'driver.id': '18', 'driver.version': '0x06802063'}),   # the measured Flip 2
    ('Turnip Adreno (TM) 650', {'gpu.vendor': '0x5143', 'gpu.device': '0x06050001', 'driver.id': '18', 'driver.version': '0x06802063'}),
    ('Turnip Adreno (TM) 650', {'gpu.vendor': '0x5143', 'gpu.device': '0x06050002', 'driver.id': '18', 'driver.version': '0x06802064'}),   # another Turnip build
    ('Turnip Adreno (TM) 740', {'gpu.vendor': '0x5143', 'gpu.device': '0x43050a01', 'driver.id': '18', 'driver.version': '0x06802063'}),   # the same build, AYN Thor's GPU
    ('Turnip Adreno (TM) 660', {'gpu.vendor': '0x5143', 'gpu.device': '0x06060001', 'driver.id': '18', 'driver.version': '0x06802063'}),
    ('Adreno (TM) 650', {'gpu.vendor': '0x5143', 'gpu.device': '0x06050002', 'driver.id': '8', 'driver.version': '0x06802063'}),   # Qualcomm's own driver
    ('Mali-G720', {'gpu.vendor': '0x13b5', 'gpu.device': '0x06050002', 'driver.id': '9', 'driver.version': '0x06802063'}),
]


def old_prewait(name, facts, title, tl_host):
    """The removed branch: prewait 0 only for Trails on Turnip 0x06802063 with a GPU named Adreno (TM) 650 and host-signalled timelines"""
    return 0 if (tl_host and facts['driver.id'] == '18' and int(facts['driver.version'], 16) == 0x06802063 and 'Adreno (TM) 650' in name and title == TRAILS) else 1


def new_prewait(option_on, tl_host):
    return int(not (tl_host and option_on))   # vka_present.c: prewait = !(V.tl_host && VKA_ENV("DM_VK_PRESENT_TL_NO_PREWAIT", 0))


def waits(prewait, fg, env):
    return env if env is not None else int(bool(prewait or fg))   # pw = pw_env >= 0 ? pw_env : (prewait || g_fg_on)


class Host(unittest.TestCase):
    def test_no_title_branch_and_the_expression(self):
        src = PRESENT.read_text(encoding='utf-8')
        self.assertNotIn(TRAILS, src)
        self.assertNotIn('Adreno (TM) 650', src)
        self.assertIn('if (prewait < 0) prewait = !(V.tl_host && VKA_ENV("DM_VK_PRESENT_TL_NO_PREWAIT", 0));', src)
        self.assertRegex(src, r'pw_env = VKA_ENV\("DM_VK_PRESENT_PREWAIT", -1\), pw = pw_env >= 0 \? pw_env : \(prewait \|\| g_fg_on\);')

    def test_the_profile_offers_and_recommends_it(self):
        g = game.load(str(REPO / 'dm/games' / TRAILS))
        text = (REPO / 'dm/games' / TRAILS / 'game.tsv').read_text(encoding='utf-8')
        self.assertRegex(text, r'(?m)^option\t' + OPTION + r'\t[^\t]+\t[^\t]+\trestart$')
        self.assertIn('option.' + OPTION + '=on', recommend.column(g))
        others = [p for p in (REPO / 'dm/games').glob('*/game.tsv') if p.parent.name != TRAILS and OPTION in p.read_text(encoding='utf-8')]
        self.assertEqual(others, [], 'only the game whose branch it was')


@unittest.skipUnless(shutil.which('javac') and shutil.which('java'), 'no JDK')
class Equivalence(unittest.TestCase):
    def recommended(self, column):
        with tempfile.TemporaryDirectory() as d:
            d = Path(d); (d / 'stub').mkdir()
            (d / 'stub/BuildConfig.java').write_text(STUB); (d / 'PrewaitProbe.java').write_text(MAIN)
            srcs = [SRC / f'{n}.java' for n in ('Recommend', 'Readiness', 'Profile')] + [REPO / 'android/app/src/main/java/dev/peanuts/online/OnlineEnv.java']   # PEANUTS: Readiness reads OnlineEnv
            r = subprocess.run(['javac', '-encoding', 'UTF-8', '-d', str(d / 'classes'), *map(str, srcs), str(d / 'PrewaitProbe.java'), str(d / 'stub/BuildConfig.java')],
                               capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            args = [';'.join(f'{k}={v}' for k, v in f.items()) for _, f in DRIVERS]
            r = subprocess.run(['java', '-cp', str(d / 'classes'), 'dev.nxnative.android.PrewaitProbe', column, *args], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            return [v == 'on' for v in r.stdout.split()]

    def test_same_wait_as_the_removed_branch(self):
        trails = self.recommended(recommend.column(game.load(str(REPO / 'dm/games' / TRAILS))))
        self.assertEqual(trails, [True, True, False, False, False, False, False])
        other = [False] * len(DRIVERS)   # any other game: no row, no option
        n = 0
        for title, on in ((TRAILS, trails), ('0100000000010000', other)):
            for (name, facts), option in zip(DRIVERS, on):
                for tl_host in (0, 1):
                    for fg in (0, 1):
                        for env in (None, 0, 1):
                            with self.subTest(title=title, gpu=name, facts=facts, tl_host=tl_host, fg=fg, env=env):
                                self.assertEqual(waits(new_prewait(option, tl_host), fg, env), waits(old_prewait(name, facts, title, tl_host), fg, env))
                            n += 1
        self.assertEqual(n, 2 * len(DRIVERS) * 12)


if __name__ == '__main__':
    unittest.main()
