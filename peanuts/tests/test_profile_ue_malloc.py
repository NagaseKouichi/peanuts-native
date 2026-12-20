"""Every profile's ue_malloc rows: what the launcher passes as DM_UE_MALLOC (android/app/build.gradle ueMallocOf), through the host's own parser (dm/host/ue_malloc_row.h).

Batman: Arkham Knight 1.0.5's allocator row was compiled into hle_uemalloc.c (k_ue) until it moved to its profile. These checks hold the move to "no change": the string the
launcher builds from its game.tsv parses, for that main build, to exactly the values the compiled row had; no other profile gets the environment line; and each row's cut is
the one its patch tables make (patches.tsv, or patches.py), leaving the instruction the host checks for."""
import glob
import importlib.util
import os
import pathlib
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
GAMES = ROOT / 'dm/games'
GRADLE = ROOT / 'android/app/build.gradle'
BATMAN, BATMAN_MAIN = '0100ACD0163D0000', 'feae83dc9e9fb34c77d0a62f1fa9ae9f'
# hle_uemalloc.c's k_ue row before the move: layout UE3, object, vtable, cut, the instruction the cut leaves
OLD_K_UE = ('UE3', 0x51818c0, 0x329a408, 0x192ec14, 0x140004a4)
LAYOUTS = ('UE5', 'UE4_27', 'UE5_6', 'UE3', 'UE4_20')   # ue_malloc_row.h's enum order


def ue_malloc_of(gid):
    """build.gradle ueMallocOf, in Python: the profile's ue_malloc rows as "<build>,<layout>,<obj>,<vtable>,<cut>,<cut_insn>", ';' between them"""
    out = []
    for line in (GAMES / gid / 'game.tsv').read_text(encoding='utf-8').splitlines():
        if not line.startswith('ue_malloc\t'): continue
        c = [x.strip() for x in line.split('\t')]
        if len(c) != 7 or not re.fullmatch(r'[0-9a-f]{32}', c[1]) or c[2] not in LAYOUTS or not all(re.fullmatch(r'0x[0-9a-f]{1,16}', x) for x in c[3:6]) \
                or not re.fullmatch(r'0x[0-9a-f]{1,8}', c[6]):
            raise ValueError(f'{gid}: invalid ue_malloc row')
        out.append(','.join(c[1:7]))
    return ';'.join(out)


def games():
    return sorted(p.parent.name for p in GAMES.glob('*/game.tsv'))


def groovy_jar():
    found = sorted(glob.glob(os.path.expanduser('~/.gradle/wrapper/dists/gradle-*/*/gradle-*/lib/groovy-3*.jar')))
    found = [f for f in found if re.search(r'/groovy-3[0-9.]*\.jar$', f)]
    return found[-1] if found else None


def parse_c(cases):
    """[(spec, build)] through uem_parse: [(result, layout, obj, vtable, cut, cut_insn)]"""
    body = '\n'.join(f'    n = uem_parse("{s}", "{b}", &r); printf("%d %d %llx %llx %llx %x\\n", n, n == 1 ? r.layout : -1, (unsigned long long)r.obj,'
                     f' (unsigned long long)r.vtable, (unsigned long long)r.cut, r.cut_insn); r = (struct uem_row){{0}};' for s, b in cases)
    src = '#include <stdio.h>\n#include "ue_malloc_row.h"\nint main(void) {\n    struct uem_row r = {0}; int n;\n' + body + '\n    return 0;\n}\n'
    with tempfile.TemporaryDirectory() as tmp:
        c, exe = pathlib.Path(tmp, 'p.c'), pathlib.Path(tmp, 'p')
        c.write_text(src)
        subprocess.run(['cc', '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-fsanitize=undefined', '-fno-sanitize-recover=all',
                        '-I', str(ROOT / 'dm/host'), str(c), '-o', str(exe)], check=True)
        out = subprocess.run([str(exe)], capture_output=True, text=True, check=True).stdout.split('\n')
    return [(int(a), int(b), int(c, 16), int(d, 16), int(e, 16), int(f, 16)) for a, b, c, d, e, f in (l.split() for l in out if l)]


class Environment(unittest.TestCase):
    def test_only_batman_gets_a_line(self):
        got = {g: ue_malloc_of(g) for g in games()}
        self.assertGreaterEqual(len(got), 218)
        self.assertEqual(sorted(g for g, v in got.items() if v), [BATMAN], 'every other profile: no DM_UE_MALLOC, nothing changes for it')

    @unittest.skipUnless(shutil.which('cc'), 'needs a C compiler')
    def test_batman_parses_to_the_old_compiled_row(self):
        spec = ue_malloc_of(BATMAN)
        (n, layout, obj, vt, cut, insn), (other, *_) = parse_c([(spec, BATMAN_MAIN), (spec, '0' * 32)])
        self.assertEqual(n, 1)
        self.assertEqual((LAYOUTS[layout], obj, vt, cut, insn), OLD_K_UE)
        self.assertEqual(other, 0, 'another main build gets no row')

    @unittest.skipUnless(shutil.which('cc'), 'needs a C compiler')
    def test_every_profile_row_parses_for_its_build(self):
        cases = [(ue_malloc_of(g), r.split(',')[0]) for g in games() if ue_malloc_of(g) for r in ue_malloc_of(g).split(';')]
        self.assertTrue(cases)
        for (spec, build), res in zip(cases, parse_c(cases)):
            self.assertEqual(res[0], 1, f'{build}: {spec}')

    @unittest.skipUnless(groovy_jar() and shutil.which('java'), "needs Gradle's Groovy (~/.gradle/wrapper/dists) and Java")
    def test_build_gradle_closure_matches(self):
        """build.gradle's own tsvRows and ueMallocOf, run by Groovy for every profile, give what the emulation above gives"""
        src = GRADLE.read_text(encoding='utf-8').splitlines()
        picked = []
        for n in ('tsvRows', 'ueMallocOf'):
            i = next(k for k, l in enumerate(src) if l.startswith('def ' + n + ' '))
            if src[i].rstrip().endswith(('->', '{')):
                j = next(k for k in range(i + 1, len(src)) if src[k] == '}')
                picked += src[i:j + 1]
            else:
                picked.append(src[i])
        script = ['class GradleException extends RuntimeException { GradleException(String m) { super(m) } }', 'def repo = new File(args[0])'] + picked
        script.append("args.drop(1).each { g -> println(g + '|' + ueMallocOf(g)) }")
        with tempfile.TemporaryDirectory() as d:
            (pathlib.Path(d) / 'ue.groovy').write_text('\n'.join(script), encoding='utf-8')
            r = subprocess.run(['java', '-cp', groovy_jar(), 'groovy.ui.GroovyMain', str(pathlib.Path(d) / 'ue.groovy'), str(ROOT)] + games(),
                               capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stderr[-2000:])
        lines = dict(l.split('|', 1) for l in r.stdout.splitlines() if '|' in l)
        self.assertEqual(sorted(lines), games())
        for g, v in lines.items():
            with self.subTest(game=g):
                self.assertEqual(v, ue_malloc_of(g))


def profile_cuts(g):
    """The profile's CUTS as the rewriter reads them: its patches.tsv rows (dm/tools/nso_match.py read_patch_table), and the CUTS of its patches.py if it has one"""
    import sys
    sys.path.insert(0, str(ROOT / 'dm/tools'))
    from nso_match import read_patch_table
    cuts = {}
    if (GAMES / g / 'patches.tsv').is_file():
        for b, rows in read_patch_table(str(GAMES / g / 'patches.tsv')).get('CUTS', {}).items(): cuts.setdefault(b, []).extend(rows)
    if (GAMES / g / 'patches.py').is_file():
        mod = importlib.util.module_from_spec(s := importlib.util.spec_from_file_location(f'patches_{g}', GAMES / g / 'patches.py'))
        s.loader.exec_module(mod)
        for b, rows in getattr(mod, 'CUTS', {}).items(): cuts.setdefault(b, []).extend(rows)
    return cuts


class CutMatchesPatches(unittest.TestCase):
    def test_row_cut_is_the_patches_py_cut(self):
        """Each row's cut is one its patch tables make, with the instruction the host checks; or, for a profile that names rule ue3_gmalloc and has no cut there, the rule's
        (patch_nso.py ue3_gmalloc_sites: a b from the setup's first word; the word against the game's main: dm/tools/tests/test_ue3_gmalloc.py ListedSites)"""
        import sys
        sys.path.insert(0, str(ROOT / 'dm/tools'))
        from nso_match import read_patch_table
        for g in games():
            spec = ue_malloc_of(g)
            if not spec: continue
            table = profile_cuts(g)
            rules = read_patch_table(str(GAMES / g / 'patches.tsv')).get('RULES', {}) if (GAMES / g / 'patches.tsv').is_file() else {}
            for row in spec.split(';'):
                build, layout, _, _, cut, insn = row.split(',')
                with self.subTest(game=g, build=build):
                    cuts = {off: new for off, _, new, _ in table.get(build, [])}
                    if int(cut, 16) not in cuts and 'ue3_gmalloc' in rules:
                        self.assertEqual((layout, int(insn, 16) >> 26), ('UE3', 0x05), "the rule's cut is a b, of the UE3 layout")
                        continue
                    self.assertIn(int(cut, 16), cuts, 'the row names a cut its patches.tsv / patches.py does not make, and the profile names no rule ue3_gmalloc')
                    self.assertEqual(int.from_bytes(bytes.fromhex(cuts[int(cut, 16)]), 'little'), int(insn, 16), "the instruction the host checks is the cut's new word")

if __name__ == '__main__':
    unittest.main()
