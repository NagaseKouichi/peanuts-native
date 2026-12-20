"""The profile's engine frame-limit rows (game.tsv fps_lock) against the build-keyed rows they replace in dm/host/hle_fpslock.c's former k_locks table.

build.gradle's own fpsLockOf (run by Groovy) turns each profile's rows into the launcher's DM_FPS_LOCK_ROWS string; the host's parser (dm/host/fpslocker_rows.h
fpl_parse, built here for Linux) turns that string into rows; every row must equal, field by field and in order, the k_locks entry it replaces (build, name,
global, field, kind, copies, scale, members), so the host's lock path (lock_find, dm_fps_lock_tick, dm_fps_lock_engine, dm_fps_lock_rates) gets the same rows
as before. Then the parser's refusals: a malformed row turns every row off, as the reviewed FPSLocker rows do."""
import glob
import os
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
GRADLE = REPO / 'android/app/build.gradle'
KINDS = ['FPS_F32', 'VSYNCS_I32', 'MS_F32', 'FPS_I32', 'TICKS_U32', 'SECS_F32', 'MODE_U32', 'FPS_F64', 'MIN_VSYNCS_I32', 'STEPS_I32', 'EXTRA_VSYNCS_U8', 'INTERVAL_I32', 'INTERVAL_MODE_U32']

# The k_locks rows as hle_fpslock.c had them before the move (l2-p5r-lock-dedupe, after Persona 5 Royal's row left): (build, what, ptr_off, field, kind, copies, scale,
# nderef, deref), with the game whose profile now holds each. Donkey Kong Bananza's floor row (e25c90c1c136638885659fd55bf8a03b) has no profile here (a Switch 2 game:
# the app runs Switch 1 games only) and is not carried over; t_fpslock.c keeps the floor kind's tests with its own rows
REMOVED = [
    ('01006BB00C6F0000', '909e904af78ac1b8deefe97ab2ccdb51', 'Grezzo frame controller extra vsyncs', 0x1c97188, 0x4e2, 'EXTRA_VSYNCS_U8', 1, 0, 0, ()),
    ('01008CF01BAAC000', '9f221e1afa65ba5443e955158ab97da8', 'Grezzo frame governor enable', 0, 0x34bd894, 'EXTRA_VSYNCS_U8', 1, 0, 0, ()),
    ('0100ABF008968000', 'a3b75bcd3311385aeed67fbeeb79cbb7', 'Game Freak frame time of interval 2', 0, 0x203eeb8, 'TICKS_U32', 1, 1000000000, 0, ()),
    ('01008DB008C2C000', 'a16802625e7826bf83b6f9708e475b91', 'Game Freak frame time of interval 2', 0, 0x203eeb8, 'TICKS_U32', 1, 1000000000, 0, ()),
    ('0100000011D90000', '94ceae325c205c4b9d6f7235552f28fd', 'Unity targetFrameRate', 0, 0x4afc868, 'FPS_I32', 1, 0, 0, ()),
    ('010018E011D92000', '38f59cbda2eb9c44b72f94c4d25935a2', 'Unity targetFrameRate', 0, 0x4afc868, 'FPS_I32', 1, 0, 0, ()),
    ('0100B04011742000', 'c9a3dd7702075ecd90101f4555389582', 'RE Engine frame limit', 0x1295b3f0, 0x434, 'FPS_F32', 1, 0, 0, ()),
    ('0100DCA0064A6000', '79e5950ffa85acf63e28c9aec051eac2', 'NLG frame limiter target', 0, 0x13c94dc, 'MS_F32', 1, 0, 0, ()),
    ('010029B0118E8000', '799d1061182c1302e08e706b84ce76e5', 'Criterion 60 fps mode', 0, 0xf0043c, 'MODE_U32', 1, 0, 0, ()),
    ('010029B0118E8000', '799d1061182c1302e08e706b84ce76e5', 'Criterion frame ticks', 0xed96a8, 0x30, 'TICKS_U32', 1, 19200000, 0, ()),
    ('010029B0118E8000', '799d1061182c1302e08e706b84ce76e5', 'Criterion frame ticks / 10', 0xed96a8, 0x28, 'TICKS_U32', 1, 1920000, 0, ()),
    ('010029B0118E8000', '799d1061182c1302e08e706b84ce76e5', 'Criterion 2D game step', 0xeffc60, 0x30, 'SECS_F32', 1, 0, 0, ()),
    ('010029B0118E8000', '799d1061182c1302e08e706b84ce76e5', 'Criterion 3D game step', 0xeffc60, 0x50, 'SECS_F32', 1, 0, 0, ()),
    ('0100C49025D3E000', 'a48c0de3bc353efa0e4d359bde05ef24', 'FIFA frame regulator', 0xda20e38, 0x8, 'FPS_F64', 2, 0, 0, ()),
    ('0100C49025D3E000', '570dc9f1750fa7ea9df20b95b482d039', 'FIFA frame regulator', 0xda450d8, 0x8, 'FPS_F64', 2, 0, 0, ()),
    ('0100C49025D3E000', '464512b32a94dd3b6517a5b5d711d0d0', 'FIFA frame regulator', 0xda5d0f8, 0x8, 'FPS_F64', 2, 0, 0, ()),
]
DUMP = r'''
#include <stdio.h>
#include "fpslocker_rows.h"
int main(int argc, char **argv) {
    (void)argc;
    struct fpl_rows r;
    int n = fpl_parse(argv[1], argv[2], &r);
    printf("%d\n", n);
    for (int i = 0; i < n; i++) {
        const struct fpl_row *p = &r.row[i];
        printf("%s|%llu|%u|%u|%u|%u|%u|%u,%u,%u\n", p->what, (unsigned long long)p->ptr_off, p->field, p->kind, p->copies, p->scale, p->nderef, p->deref[0], p->deref[1], p->deref[2]);
    }
    return 0;
}
'''


def groovy_jar():
    found = sorted(glob.glob(os.path.expanduser('~/.gradle/wrapper/dists/gradle-*/*/gradle-*/lib/groovy-3*.jar')))
    found = [f for f in found if re.search(r'/groovy-3[0-9.]*\.jar$', f)]
    return found[-1] if found else None


class Parser:
    def __init__(self, tmp):
        self.exe = Path(tmp) / 'fpl'
        (Path(tmp) / 'fpl.c').write_text(DUMP)
        subprocess.run(['cc', '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-fsanitize=undefined', '-I', str(REPO / 'dm/host'), str(Path(tmp) / 'fpl.c'), '-lm', '-o',
                        str(self.exe)], check=True)

    def rows(self, spec, build):
        out = subprocess.run([str(self.exe), spec, build], capture_output=True, text=True, check=True).stdout.splitlines()
        n = int(out[0])
        got = []
        for l in out[1:]:
            what, ptr, field, kind, copies, scale, nderef, deref = l.split('|')
            nd = int(nderef)
            got.append((what, int(ptr), int(field), KINDS[int(kind)], int(copies), int(scale), nd, tuple(int(x) for x in deref.split(','))[:nd]))
        return n, got


@unittest.skipUnless(shutil.which('cc'), 'needs a C compiler')
class ProfileLockRows(unittest.TestCase):
    @unittest.skipUnless(groovy_jar() and shutil.which('java'), "needs Gradle's Groovy (~/.gradle/wrapper/dists) and a JDK")
    def test_gradle_rows_parse_to_the_removed_k_locks(self):
        """build.gradle's fpsLockOf for each profile, then the host's parser for each build: the rows k_locks held for it, in its order"""
        src = GRADLE.read_text(encoding='utf-8').splitlines()
        picked = []
        for n in ('tsvRows', 'fpsLockOf'):
            i = next(k for k, l in enumerate(src) if l.startswith('def ' + n + ' '))
            if src[i].rstrip().endswith(('->', '{')):
                j = next(k for k in range(i + 1, len(src)) if src[k] == '}')
                picked += src[i:j + 1]
            else:
                picked.append(src[i])
        games = sorted({r[0] for r in REMOVED})
        script = ['class GradleException extends RuntimeException { GradleException(String m) { super(m) } }', 'def repo = new File("' + str(REPO) + '")'] + picked
        script.append("args.each { g -> println(g + '|' + fpsLockOf(g)) }")
        with tempfile.TemporaryDirectory() as d:
            (Path(d) / 'rows.groovy').write_text('\n'.join(script), encoding='utf-8')
            r = subprocess.run(['java', '-cp', groovy_jar(), 'groovy.ui.GroovyMain', str(Path(d) / 'rows.groovy')] + games, capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr[-2000:])
            env = dict(l.split('|', 1) for l in r.stdout.splitlines())
            self.assertEqual(sorted(env), games)
            parser = Parser(d)
            for build in sorted({r[1] for r in REMOVED}):
                want = [r[2:] for r in REMOVED if r[1] == build]
                game = next(r[0] for r in REMOVED if r[1] == build)
                with self.subTest(game=game, build=build):
                    n, got = parser.rows(env[game], build)
                    self.assertEqual(n, len(want))
                    self.assertEqual(got, want)
            for game in games:   # every row of a removed build is one of the removed ones (rows of builds added since, such as FC 27 1.8f.2caf, are the profile's own)
                with self.subTest(game=game):
                    rows = [x for x in env[game].split(';') if x.split(',')[0] in {r[1] for r in REMOVED}]
                    self.assertEqual(len(rows), sum(1 for r in REMOVED if r[0] == game))
                    self.assertEqual(parser.rows(env[game], '0' * 32), (0, []))   # another build: no row

    def test_refusals(self):
        b = '0123456789abcdef0123456789abcdef'
        ok = f'{b},fps_i32,@0x4afc868,1,0,Unity targetFrameRate'
        bad = [
            f'{b},steps_i32,0x1000/0x8/0x214,1,0,step count',   # fps_steps rows, not these
            f'{b},target_i32,@0x100,1,0,x',   # a reviewed FPSLocker kind
            f'{b},fps_i32,@0x4afc86a,1,0,x',   # a field off its width
            f'{b},extra_vsyncs_u8,@0x101,1,0,x',
            f'{b},fps_f64,0x1000/0x4,2,0,x',
            f'{b},fps_i32,0x1004/0x8,1,0,x',   # a global off a pointer's width
            f'{b},fps_i32,0x1000,1,0,x',   # a pointer row without its field
            f'{b},fps_i32,0x1000/0x10000/0x8,1,0,x',   # a member past 16 bits
            f'{b},fps_i32,0x1000/0x1/0x2/0x3/0x4/0x8,1,0,x',   # four members
            f'{b},fps_i32,@0x100/0x8,1,0,x',   # a direct field with members
            f'{b},fps_i32,%0x100,1,0,x',   # the plan's data page
            f'{b},fps_i32,@0x100,3,0,x',
            f'{b},extra_vsyncs_u8,@0x100,2,0,x',
            f'{b},ticks_u32,@0x100,1,0,x',   # ticks without their rate
            f'{b},ticks_u32,@0x100,1,119,x',
            f'{b},ticks_u32,@0x100,1,4294967296,x',
            f'{b},fps_i32,@0x100,1,1,x',   # a scale on a kind without one
            f'{b},fps_i32,@0x100,1,0,',   # no name
            f'{b},fps_i32,@0x100,1,0,a;b',
            f'{b},fps_i32,@0x100,1,0,"x"',
            f'{b},fps_i32,@0x100,1,0,' + 'x' * 48,
            f'{b},fps_i32,@0x100,1,0',
            f'{b.upper()},fps_i32,@0x100,1,0,x',
        ]
        with tempfile.TemporaryDirectory() as d:
            parser = Parser(d)
            self.assertEqual(parser.rows(ok, b), (1, [('Unity targetFrameRate', 0, 0x4afc868, 'FPS_I32', 1, 0, 0, ())]))
            self.assertEqual(parser.rows(f'{b},min_vsyncs_i32,0x26cc208/0x0/0x218/0x0,1,0,sead floor', b),
                             (1, [('sead floor', 0x26cc208, 0, 'MIN_VSYNCS_I32', 1, 0, 2, (0, 0x218))]))
            self.assertEqual(parser.rows(f'{b},ticks_u32,@0x100,1,4294967295,t;' + ok, b)[0], 2)
            self.assertEqual(parser.rows('', b), (0, []))
            for spec in bad:
                with self.subTest(spec=spec):
                    self.assertEqual(parser.rows(spec + ';' + ok, b), (-1, []))   # one malformed row: none applies
            self.assertEqual(parser.rows(';'.join([ok] * 17), b), (-1, []))   # more rows for one build than the host holds


if __name__ == '__main__':
    unittest.main()
