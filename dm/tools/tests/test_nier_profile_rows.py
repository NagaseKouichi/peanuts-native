"""NieR:Automata 1.0.3's frame interval and dynamic resolution as profile rows (game.tsv fps_lock interval_mode_u32 / interval_i32 and drs_floor) against the
build-keyed table they replace, dm/host/hle_fpslock.c's former k_nier_dr.

build.gradle's own fpsLockOf and drsFloorOf (run by Groovy) turn each profile's rows into DM_FPS_LOCK_ROWS and DM_DRS_FLOOR_ROWS; the host's parsers
(dm/host/fpslocker_rows.h fpl_parse and dfl_parse, built here) turn those into rows, which must hold exactly the table's addresses and checks: the frame-interval
mode at main + display + 0x504, the present interval at [main + display] + 0x9c160, the scale bounds at main + minimum with the 0.7 floor, and the four checked
words (the scale clamp, the publish branch, the two fallback floors) in the table's order. Then dfl_parse's refusals, and t_resolution.c (the host's own
test of that path) built on Linux with stand-ins for the platform calls."""
import glob
import os
import platform
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
GRADLE = REPO / 'android/app/build.gradle'
# k_nier_dr as hle_fpslock.c had it: (profile, build, clamp, publish, floor0, floor1, minimum, display)
REMOVED = [
    ('010056B015FE8000', '3c10ec35c5ef4c3686b4053afb0e58e7', 0x9bf568, 0x9bf578, 0x9bf528, 0x9bf534, 0x128e068, 0x192be00),
    ('0100B8E016F76000', '98397a10419894652f372d4dc1b6fc2c', 0x9c0928, 0x9c0938, 0x9c08e8, 0x9c08f4, 0x128f130, 0x192d600),
]
# Rows added since, checked the same way: 1.0.2 (v65536) of 010056B015FE8000 (dm/games/010056B015FE8000/README.md, "Update 1.0.2")
ADDED = [
    ('010056B015FE8000', 'e43525f22282a47785aaed2dfff6e2e9', 0x9bf518, 0x9bf528, 0x9bf4d8, 0x9bf4e4, 0x1290068, 0x192b000),
]
FLOOR_CODE = 0x72a7f00c5280000c
DUMP = r'''
#include <stdio.h>
#include "fpslocker_rows.h"
int main(int argc, char **argv) {
    (void)argc;
    if (argv[1][0] == 'l') {
        struct fpl_rows r; int n = fpl_parse(argv[2], argv[3], &r);
        printf("%d\n", n);
        for (int i = 0; i < n; i++) { const struct fpl_row *p = &r.row[i];
            printf("%s|%llu|%u|%u|%u|%u|%u\n", p->what, (unsigned long long)p->ptr_off, p->field, p->kind, p->copies, p->scale, p->nderef); }
    } else {
        struct dfl_row r; int n = dfl_parse(argv[2], argv[3], &r);
        printf("%d\n", n);
        if (n > 0) { printf("%s|%u|%u", r.what, r.place, r.floor_bits); for (unsigned i = 0; i < r.nchecks; i++) printf("|%u:%u:%llu", r.check[i].off, r.check[i].width, (unsigned long long)r.check[i].want); printf("\n"); }
    }
    return 0;
}
'''
SHIM = r'''
#include <stdint.h>
#include <string.h>
#include <time.h>
int plat_mem_read(uint64_t addr, void *out, size_t len) { memcpy(out, (const void *)(uintptr_t)addr, len); return 0; }
uint64_t now_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec; }
uint64_t plat_abs_time(void) { return now_ns(); }
void plat_wait_until(uint64_t abs) { (void)abs; }
int dm_movie_playing(void) { return 0; }
'''
INTERVAL_I32, INTERVAL_MODE_U32 = 11, 12


def groovy_jar():
    found = sorted(glob.glob(os.path.expanduser('~/.gradle/wrapper/dists/gradle-*/*/gradle-*/lib/groovy-3*.jar')))
    found = [f for f in found if re.search(r'/groovy-3[0-9.]*\.jar$', f)]
    return found[-1] if found else None


class Parsers:
    def __init__(self, tmp):
        self.exe = Path(tmp) / 'rows'
        (Path(tmp) / 'rows.c').write_text(DUMP)
        subprocess.run(['cc', '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-fsanitize=undefined', '-I', str(REPO / 'dm/host'), str(Path(tmp) / 'rows.c'), '-lm',
                        '-o', str(self.exe)], check=True)

    def run(self, which, spec, build):
        out = subprocess.run([str(self.exe), which, spec, build], capture_output=True, text=True, check=True).stdout.splitlines()
        return int(out[0]), [l.split('|') for l in out[1:]]


@unittest.skipUnless(shutil.which('cc'), 'needs a C compiler')
class NierRows(unittest.TestCase):
    @unittest.skipUnless(groovy_jar() and shutil.which('java'), "needs Gradle's Groovy (~/.gradle/wrapper/dists) and a JDK")
    def test_gradle_rows_parse_to_the_removed_table(self):
        src = GRADLE.read_text(encoding='utf-8').splitlines()
        picked = []
        for n in ('tsvRows', 'fpsLockOf', 'drsFloorOf'):
            i = next(k for k, l in enumerate(src) if l.startswith('def ' + n + ' '))
            j = next(k for k in range(i + 1, len(src)) if src[k] == '}') if src[i].rstrip().endswith(('->', '{')) else i
            picked += src[i:j + 1]
        script = ['class GradleException extends RuntimeException { GradleException(String m) { super(m) } }', 'def repo = new File("' + str(REPO) + '")'] + picked
        script.append("args.each { g -> println(g + '|' + fpsLockOf(g) + '|' + drsFloorOf(g)) }")
        with tempfile.TemporaryDirectory() as d:
            (Path(d) / 'rows.groovy').write_text('\n'.join(script), encoding='utf-8')
            r = subprocess.run(['java', '-cp', groovy_jar(), 'groovy.ui.GroovyMain', str(Path(d) / 'rows.groovy')] + sorted({x[0] for x in REMOVED + ADDED}), capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr[-2000:])
            env = {l.split('|')[0]: l.split('|')[1:] for l in r.stdout.splitlines()}
            p = Parsers(d)
            for game, build, clamp, publish, floor0, floor1, minimum, display in REMOVED + ADDED:
                with self.subTest(game=game, build=build):
                    lock, drs = env[game]
                    self.assertEqual(p.run('l', lock, build), (2, [['NieR frame-interval mode', '0', str(display + 0x504), str(INTERVAL_MODE_U32), '1', '0', '0'],
                                                                   ['NieR frame interval', str(display), str(0x9c160), str(INTERVAL_I32), '1', '0', '0']]))
                    checks = [f'{clamp}:4:{0x1e254c80}', f'{publish}:4:{0x54000489}', f'{floor0}:8:{FLOOR_CODE}', f'{floor1}:8:{FLOOR_CODE}']
                    self.assertEqual(p.run('d', drs, build), (1, [['NieR dynamic resolution', str(minimum), str(0x3f333333)] + checks]))
                    self.assertEqual(p.run('l', lock, '0' * 32), (0, []))
                    self.assertEqual(p.run('d', drs, '0' * 32), (0, []))

    def test_drs_floor_refusals(self):
        b = '0123456789abcdef0123456789abcdef'
        ok = f'{b},@0x100,0x3f333333,@0x200=0x1e254c80/@0x204=0x72a7f00c5280000c,x'
        bad = [
            f'{b},0x100,0x3f333333,@0x200=0x1e254c80,x',   # the place is main + offset
            f'{b},@0x102,0x3f333333,@0x200=0x1e254c80,x',   # off a float
            f'{b},@0x100,0x3f800000,@0x200=0x1e254c80,x',   # a floor of 1.0 is no floor
            f'{b},@0x100,0x00000000,@0x200=0x1e254c80,x',
            f'{b},@0x100,0x3f3333,@0x200=0x1e254c80,x',   # eight digits
            f'{b},@0x100,0x3f333333,,x',   # no check
            f'{b},@0x100,0x3f333333,@0x202=0x1e254c80,x',   # an instruction word off 4
            f'{b},@0x100,0x3f333333,@0x200=0x1e254c,x',   # 8 or 16 digits
            f'{b},@0x100,0x3f333333,0x200=0x1e254c80,x',
            f'{b},@0x100,0x3f333333,' + '/'.join(['@0x200=0x1e254c80'] * 9) + ',x',
            f'{b},@0x100,0x3f333333,@0x200=0x1e254c80,',
            f'{b},@0x100,0x3f333333,@0x200=0x1e254c80,a;b',
            f'{b},@0x100,0x3f333333,@0x200=0x1e254c80',
            f'{b.upper()},@0x100,0x3f333333,@0x200=0x1e254c80,x',
            ok,   # the same build twice
        ]
        with tempfile.TemporaryDirectory() as d:
            p = Parsers(d)
            self.assertEqual(p.run('d', ok, b), (1, [['x', str(0x100), str(0x3f333333), f'{0x200}:4:{0x1e254c80}', f'{0x204}:8:{FLOOR_CODE}']]))
            self.assertEqual(p.run('d', '', b), (0, []))
            for spec in bad:
                with self.subTest(spec=spec):
                    self.assertEqual(p.run('d', spec + ';' + ok, b)[0], -1)
            self.assertEqual(p.run('l', f'{b},interval_i32,0x1000/0x8,2,0,x', b)[0], -1)   # the interval kinds take one copy
            self.assertEqual(p.run('l', f'{b},interval_mode_u32,@0x100,2,0,x', b)[0], -1)

    @unittest.skipUnless(platform.system() == 'Linux' and shutil.which('clang'), 'the Linux stand-in build')
    def test_t_resolution_with_the_rows(self):
        """dm/host/tests/t_resolution.c (the Mac Makefile's resolution target), built here against hle_fpslock.c with stand-ins for the platform calls"""
        game = REMOVED[0][0]
        with tempfile.TemporaryDirectory() as d:
            gen = Path(d) / 'gen'
            gen.mkdir()
            r = subprocess.run(['python3', str(REPO / 'dm/games/game.py'), 'header', game, str(gen / 'game_profile.h')], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr[-1000:])
            (Path(d) / 'shim.c').write_text(SHIM)
            exe = Path(d) / 't_resolution'
            b = subprocess.run(['clang', '-O1', '-Wall', '-Werror', '-Wno-unused-function', '-D__ANDROID__=1', '-D__aarch64__=1', '-D_ASM_X86_SIGCONTEXT_H', '-I', str(REPO / 'dm/host'),
                                '-I', str(gen), '-I', str(REPO / 'dm/games' / game), '-o', str(exe), str(REPO / 'dm/host/tests/t_resolution.c'), str(Path(d) / 'shim.c'), '-lm'],
                               capture_output=True, text=True)
            self.assertEqual(b.returncode, 0, b.stderr[-3000:])
            runs = [(m, f, 'native') for f in ('0', '30', '60') for m in ('0', '1', 'unset', 'invalid')] + [('1', '60', 'old'), ('1', '30', 'wrong'), ('1', '30', 'asia'), ('0', '60', 'asia')]
            for args in runs:
                with self.subTest(args=args):
                    r = subprocess.run([str(exe), *args], capture_output=True, text=True)
                    self.assertEqual(r.returncode, 0, r.stdout + r.stderr)


if __name__ == '__main__':
    unittest.main()
