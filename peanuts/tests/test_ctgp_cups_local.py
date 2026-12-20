"""CTGP Deluxe's extra cups in Mario Kart 8 Deluxe 4.0.1 and local wireless (dm/mods/ctgp/mk8_cups.c pages(), GitHub issue #2546).

The library leaves the extra cups' pages out while a console without the same mods may join: it has no track 123. Since 0.2.0 every plain start of a
game with Play together carries DM_COOP=auto (Peanuts Local's ready start), so "DM_COOP is set" no longer says that, and the pages were gone in every
start. The rule now: the pages stay while local wireless is off as dm/host/hle_coop.c node_make reads DM_COOP, or while the start has a mods value that
is not zero as hle_coop.c c_mods reads DM_COOP_MODS (the co-op module lets in only a console with the same value).

GitHub CI runs peanuts/tests, not dm/mods/ctgp/tests, so this file runs the library's own unit tests too. The contract test builds the host's reading
from the production lines of hle_coop.c and holds pages() to it over a table of values, so a change on either side fails here, not on a player's cup
select."""
from pathlib import Path
import os
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
CTGP = ROOT / 'dm/mods/ctgp'
HLE_COOP = ROOT / 'dm/host/hle_coop.c'
ARMED_START = ROOT / 'android/app/src/main/java/dev/peanuts/local/ArmedStart.java'
CC = shutil.which('clang') or shutil.which('cc')
POSIX = os.name == 'posix'   # the library's tests use pthread and setenv


def host_reading(src):
    """hle_coop.c's two readings as C expressions over `e`: node_make's "local wireless is off" and c_mods' value"""
    off = re.search(r'static void node_make\(void\) \{\s*const char \*e = getenv\("DM_COOP"\);\s*if \((.+?)\) return;', src)
    mods = re.search(r'const char \*e = getenv\("DM_COOP_MODS"\);\s*uint64_t v = (.+?);\n', src)
    return off and off.group(1), mods and mods.group(1)


class HostReading(unittest.TestCase):
    def test_found(self):
        off, mods = host_reading(HLE_COOP.read_text(encoding='utf-8'))
        self.assertTrue(off and mods, 'hle_coop.c no longer reads DM_COOP in node_make or DM_COOP_MODS in c_mods as this test expects: '
                                      'make dm/mods/ctgp/mk8_cups.c pages() read them the same way, then update host_reading()')


@unittest.skipUnless(POSIX and CC and shutil.which('make'), 'a C compiler and make on Linux or macOS required')
class Library(unittest.TestCase):
    def test_unit_tests(self):
        with tempfile.TemporaryDirectory(prefix='ctgp-tests-') as td:
            r = subprocess.run(['make', '-s', '-C', str(CTGP / 'tests'), f'B={td}', f'CLANG={CC}', 'run'], capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn('t_mk8_cups: ok', r.stdout)

    def test_pages_follow_the_host(self):
        off, mods = host_reading(HLE_COOP.read_text(encoding='utf-8'))
        self.assertTrue(off and mods, 'see HostReading')
        coop = ['NULL', '""', '"off"', '"0"', '"auto"', '"auto:11452"', '"host:11452"', '"join:127.0.0.1"', '"OFF"', '"1"', '" off"', '"no"', '"false"',
                '"none"']   # the last ones: values a later off rule might take
        values = ['NULL', '""', '"0000000000000000"', '"5f1d3c2b9a8e7d60"', '"5F1D3C2B9A8E7D60"', '"5f1d3c2b9a8e7d6"', '"5f1d3c2b9a8e7d6g"',
                  '"unreadable"', '"ffffffffffffffff"']
        harness = f'''#include "{(CTGP / 'tests/t_host.h').as_posix()}"
#include "{(CTGP / 'mk8_cups.c').as_posix()}"
static int host_off(const char *e) {{ return {off}; }}
static uint64_t host_mods(const char *e) {{ return {mods}; }}
static void put(const char *k, const char *v) {{ if (v) setenv(k, v, 1); else unsetenv(k); }}
int main(void) {{
    const char *coop[] = {{{", ".join(coop)}}}, *values[] = {{{", ".join(values)}}};
    int bad = 0;
    g.ncups = 1;   /* a cups table: the pages exist */
    for (size_t i = 0; i < sizeof coop / sizeof *coop; i++)
        for (size_t j = 0; j < sizeof values / sizeof *values; j++) {{
            put("DM_COOP", coop[i]); put("DM_COOP_MODS", values[j]);
            int want = host_off(coop[i]) || host_mods(values[j]) != 0;
            if (pages() != want) {{ printf("DM_COOP=%s DM_COOP_MODS=%s: pages %d, the host's reading says %d\\n", coop[i] ? coop[i] : "(unset)",
                                         values[j] ? values[j] : "(unset)", pages(), want); bad = 1; }}
        }}
    g.ncups = 0; put("DM_COOP", NULL); put("DM_COOP_MODS", NULL);
    if (pages()) {{ puts("no cups table: no pages"); bad = 1; }}
    return bad;
}}
'''
        with tempfile.TemporaryDirectory(prefix='ctgp-pages-') as td:
            src, exe = Path(td) / 'pages.c', Path(td) / 'pages'
            src.write_text(harness, encoding='utf-8')
            subprocess.run([CC, '-O1', '-Wall', '-Wno-unused-function', '-D_GNU_SOURCE', f'-I{(ROOT / "dm/host").as_posix()}', '-o', str(exe), str(src),
                            '-lpthread'], check=True)
            r = subprocess.run([str(exe)], capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, 'mk8_cups.c pages() and hle_coop.c read local wireless differently:\n' + r.stdout)


class Launcher(unittest.TestCase):
    def test_ready_start_lines(self):
        # the two lines pages() reads, written by every Peanuts Local start (ArmedStart.lines; test_local_start.py checks the lines themselves)
        src = ARMED_START.read_text(encoding='utf-8')
        self.assertIn('"DM_COOP=auto"', src, 'a Local start no longer writes DM_COOP=auto: check dm/mods/ctgp/mk8_cups.c pages()')
        self.assertIn('DM_COOP_MODS', src, 'a Local start no longer writes DM_COOP_MODS: CTGP extra cups (mk8_cups.c pages()) would be gone again')


if __name__ == '__main__':
    unittest.main()
