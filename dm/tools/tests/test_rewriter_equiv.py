"""The earlier rewriter files of dm/tools/rewriter_equiv (scripts/pack_android.py EQUIV, the launcher's RewriteKey): proof and cap.

A pack's code key counts as current when it was made with the current REWRITER files or with any of them replaced by a kept copy. The key of a pack
some commit's tools made is one of those only when every REWRITER file of that commit is the current file or a kept copy (a covered tool set).

Proof: each covered tool set of the window (below), and each copy alone in the current file's place, rewrites the synthetic modules here byte for byte as
the current files do (every output file but build_src.sha256, which names the files). A copy whose tool set rewrites them differently is not an equivalent:
its packs must rewrite. The modules cover each rule a rewriter change has moved since (a Unity 2018 module for the ThreadedStreamBuffer rule, which
runs on every such module since that change: the copies of patch_nso.py from before it went then, with the companions and copies no tool set used after;
a module with both halves of the task ring for the ue3_task_ring rule, with which the copy of patch_nso.py from before it went;
a main with Unreal Engine 3's GMalloc setup for the ue3_gmalloc rule)

Cap: a copy stays only while it completes a covered tool set of the window: the tools of the newest WINDOW releases (tags v<x>.<y>.<z>-<n>) and of
every commit since the oldest of them. A copy no such tool set uses completes the key of no pack those tools made: it only makes the launcher and the
packer hash each module once more per variant (RewriteKey.keys hashes the module into every combination of copies). After a release the test names
the copies that left the window: delete them. Also at most MAX_PER_FILE copies of one file and MAX_VARIANTS combinations. Needs the git history;
skipped in a shallow clone or without release tags.

Companion: sdk_patches.tsv.<commit> is no REWRITER file but the data of sdk_patches.py.<commit>, the same commit's whole file from the time the SDK rows were in
it (pack_android.py sdk_legacy): the pair is one copy. It is counted once, kept and deleted together, and its key counts only with the tool sets its `with`
rows name, so those rows are in the window too: each names a covered tool set of the window that has the copy, and each such tool set has its row."""
import hashlib
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
TOOLS = REPO / 'dm/tools'
EQUIV = TOOLS / 'rewriter_equiv'
sys.path.insert(0, str(REPO / 'scripts'))
sys.path.insert(0, str(Path(__file__).resolve().parent))
import pack_android  # noqa: E402

WINDOW = 3          # releases whose packs keep their code keys through an equivalent rewriter edit
MAX_PER_FILE = 8    # copies of one REWRITER file
MAX_VARIANTS = 256  # combinations of copies: RewriteKey.keys and rewrite_keys hash each module once per combination
RELEASE = re.compile(r'v\d+\.\d+\.\d+-\d+')

try:
    import capstone
    HAVE_REWRITER = capstone.cs_version()[0] == 5
except ImportError: HAVE_REWRITER = False


def git(*a, inp=None):
    r = subprocess.run(['git', '-C', str(REPO), *a], input=inp, capture_output=True, text=True)
    return r.stdout if r.returncode == 0 else None


def copies():
    """{blob id: copy name} of the folder's <REWRITER file>.<commit> files (a companion's code copy among them, not the companion)"""
    out = {}
    for p in sorted(EQUIV.iterdir()) if EQUIV.is_dir() else []:
        if p.name.rsplit('.', 1)[0] in pack_android.REWRITER:
            out[hashlib.sha1(b'blob %d\0' % p.stat().st_size + p.read_bytes()).hexdigest()] = p.name
    return out


def companion(name):
    """The data companion's name of copy name (sdk_patches.py.<commit>: sdk_patches.tsv.<commit>), None for a copy without one"""
    f, _, c = name.rpartition('.')
    if f != pack_android.SDK_CODE: return None
    d = f'{pack_android.SDK_DATA}.{c}'
    return d if (EQUIV / d).is_file() else None


def code_of(name):
    """The code copy a companion's name belongs to (sdk_patches.tsv.<commit>: sdk_patches.py.<commit>), None for any other name"""
    f, _, c = name.rpartition('.')
    return f'{pack_android.SDK_CODE}.{c}' if f == pack_android.SDK_DATA else None


def with_rows(name):
    """[{REWRITER file: SHA-256}] of the `with` rows of a code copy's companion"""
    out = []
    for row in (EQUIV / companion(name)).read_bytes().split(b'\n'):
        c = row.split(b'\t')
        if c[0] == b'with': out.append(dict(x.decode('latin-1').partition('=')[::2] for x in c[1:]))
    return out


def variants(names):
    """How many tool sets the copies names (folder names) make the key hash: every combination of the plain copies, and one per `with` row of a companion
    pair (pack_android.py rewrite_keys)"""
    per, extra = {}, 0
    for n in names:
        if code_of(n): continue
        if companion(n): extra += len(with_rows(n)); continue
        per[n.rsplit('.', 1)[0]] = per.get(n.rsplit('.', 1)[0], 0) + 1
    out = 1
    for k in per.values(): out *= 1 + k
    return out + extra


_WINDOW = []
def window_sets():
    """[(tool set as {file: copy name or None for the current file}, the commits that have it)] of the covered tool sets of the window, or a reason
    to skip"""
    if _WINDOW: return _WINDOW[0]
    if git('rev-parse', '--is-shallow-repository') != 'false\n': _WINDOW.append('no full git history'); return _WINDOW[0]
    tags = [t for t in (git('tag', '--list', 'v*') or '').split() if RELEASE.fullmatch(t)]
    times = {t: int(git('log', '-1', '--format=%ct', t) or 0) for t in tags}
    newest = sorted(tags, key=lambda t: times[t])[-WINDOW:]
    if len(newest) < WINDOW: _WINDOW.append(f'fewer than {WINDOW} release tags'); return _WINDOW[0]
    since = min(times[t] for t in newest)
    commits = [l.split()[0] for l in (git('log', '--format=%H %ct', 'HEAD') or '').splitlines() if int(l.split()[1]) >= since]
    commits += [git('rev-parse', f'{t}^{{commit}}').strip() for t in newest]
    commits = list(dict.fromkeys(commits))
    names = pack_android.REWRITER
    asked = ''.join(f'{c}:dm/tools/{f}\n' for c in commits for f in names)
    got = (git('cat-file', '--batch-check=%(objectname)', inp=asked) or '').splitlines()
    cur = {f: git('rev-parse', f'HEAD:dm/tools/{f}').strip() for f in names}
    kept, sets = copies(), {}
    for i, c in enumerate(commits):
        blobs = got[i * len(names):(i + 1) * len(names)]
        if len(blobs) != len(names) or any(b.endswith('missing') for b in blobs): continue
        if all(b == cur[f] or b in kept for f, b in zip(names, blobs)):
            sets.setdefault(tuple(None if b == cur[f] else kept[b] for f, b in zip(names, blobs)), []).append(c)
    _WINDOW.append([(dict(zip(names, s)), cs) for s, cs in sets.items()])
    return _WINDOW[0]


class Cap(unittest.TestCase):
    def test_count(self):
        per = {}
        for name in copies().values(): per[name.rsplit('.', 1)[0]] = per.get(name.rsplit('.', 1)[0], 0) + 1   # a companion pair once, as its code copy
        for f, n in per.items(): self.assertLessEqual(n, MAX_PER_FILE, f'{n} copies of {f}: delete the oldest that left the window (test_every_copy_is_in_the_window)')
        v = variants(p.name for p in EQUIV.iterdir()) if EQUIV.is_dir() else 1
        self.assertLessEqual(v, MAX_VARIANTS, f'{v} combinations of copies: every module is hashed once per combination')

    def test_every_copy_is_in_the_window(self):
        sets = window_sets()
        if isinstance(sets, str): self.skipTest(sets)
        used = {n for s, _ in sets for n in s.values() if n}
        stale = sorted(set(copies().values()) - used)
        stale += sorted(d for d in map(companion, stale) if d)   # a companion goes with its code copy
        self.assertEqual(stale, [], f'kept copies that complete no tool set of the newest {WINDOW} releases or of a commit since: delete them'
                                    ' (no pack those tools made has a key they make count)')

    def test_companion_with_rows_are_the_window(self):
        sets = window_sets()
        if isinstance(sets, str): self.skipTest(sets)
        for name in filter(companion, copies().values()):
            sha = {f: {hashlib.sha256((TOOLS / f).read_bytes()).hexdigest(): None} for f in pack_android.REWRITER}
            for n in copies().values():
                if n != name and not companion(n): sha[n.rsplit('.', 1)[0]][hashlib.sha256((EQUIV / n).read_bytes()).hexdigest()] = n
            rows = [tuple(sha[f].get(r.get(f, ''), '?') if f != pack_android.SDK_CODE else name for f in pack_android.REWRITER) for r in with_rows(name)]
            want = {tuple(s[f] for f in pack_android.REWRITER) for s, _ in sets if s[pack_android.SDK_CODE] == name}
            self.assertEqual(sorted(set(rows) - want, key=str), [], f'{companion(name)}: `with` rows of no covered tool set of the window (a copy they'
                                                                    ' name is gone, or the tools left the window): delete them')
            self.assertEqual(sorted(want - set(rows), key=str), [], f'{companion(name)}: covered tool sets of the window with {name} and no `with` row:'
                                                                    ' the keys their packs carry do not count; add the rows')
            self.assertEqual(len(rows), len(set(rows)), f'{companion(name)}: a `with` row twice')

    def test_folder_names(self):
        for p in EQUIV.iterdir() if EQUIV.is_dir() else []:
            self.assertRegex(p.name, r'^(.+)\.[0-9a-f]{12}$')
            if code_of(p.name):   # a companion: only beside its code copy, which is a copy of a REWRITER file
                self.assertTrue((EQUIV / code_of(p.name)).is_file(), f'{p.name} without {code_of(p.name)}: delete it with its code copy, never alone')
                self.assertIn(pack_android.SDK_CODE, pack_android.REWRITER, p.name)
            else: self.assertIn(p.name.rsplit('.', 1)[0], pack_android.REWRITER, p.name)

    def test_companion_rule(self):   # the pairing on a scratch folder: one copy, counted once, its rows add tool sets, never multiply them
        global EQUIV
        saved, d = EQUIV, Path(tempfile.mkdtemp(prefix='rwequiv_cmp_'))
        try:
            EQUIV = d
            (d / 'patch_nso.py.aaaaaaaaaaaa').write_text('a\n')
            (d / 'patch_nso.py.bbbbbbbbbbbb').write_text('b\n')
            (d / 'sdk_patches.py.cccccccccccc').write_text('c\n')
            self.assertIsNone(companion('sdk_patches.py.cccccccccccc'))   # alone: a plain copy of sdk_patches.py
            self.assertEqual(variants(p.name for p in d.iterdir()), 3 * 2)
            (d / 'sdk_patches.tsv.cccccccccccc').write_text('format\t1\nwith\tpatch_nso.py=1\nwith\tpatch_nso.py=2\n')
            self.assertEqual(companion('sdk_patches.py.cccccccccccc'), 'sdk_patches.tsv.cccccccccccc')
            self.assertEqual(code_of('sdk_patches.tsv.cccccccccccc'), 'sdk_patches.py.cccccccccccc')
            self.assertIsNone(companion('patch_nso.py.aaaaaaaaaaaa'))
            self.assertNotIn('sdk_patches.tsv.cccccccccccc', copies().values())   # no copy of its own: no per-file count, no window entry
            self.assertEqual(len(with_rows('sdk_patches.py.cccccccccccc')), 2)
            self.assertEqual(variants(p.name for p in d.iterdir()), 3 + 2)
        finally:
            EQUIV = saved
            shutil.rmtree(d, ignore_errors=True)


# ---- the synthetic modules: each rewritten by the current files and by each covered tool set of the window ----
NOP, RET = 0xd503201f, 0xd65f03c0


def corpus():
    from test_nso import make_nso
    from test_nso_match import image, caller
    from test_exclusive_window import WORDS as EXCLUSIVE
    x18 = [0xaa0003f2, 0xf9400641, 0x91000652, 0xf9000252, RET]   # mov x18, x0; ldr x1, [x18, #8]; add x18, x18, #1; str x18, [x18]; ret
    tls = [0xd53bd060, 0xf9400000, 0xd4000a01, RET]               # mrs x0, tpidrro_el0; ldr x0, [x0]; svc #0x50; ret
    from test_unity_tsb import unity_2018_module
    mods = {'exclusive': {0x100: list(EXCLUSIVE)}, 'x18': {0x100: x18, 0x200: caller(0x200, 0x100)}, 'tls': {0x100: tls, 0x300: [NOP, 0xd53bd040, RET]}}
    raws = {name: image(fns) for name, fns in mods.items()}
    raws['unity2018'] = unity_2018_module()[0]   # the ThreadedStreamBuffer rule on a Unity 2018 module with no profile row (test_unity_tsb.py)
    from test_ue3_task_ring import ring_module
    raws['ue3_ring'] = ring_module()   # the task ring rule on a module with both halves of the ring, no profile row (test_ue3_task_ring.py)
    from test_ue3_gmalloc import gmalloc_module
    raws['ue3_gmalloc'] = gmalloc_module()   # the GMalloc setup rule on a main with UE3's setup, no profile row (test_ue3_gmalloc.py)
    return {name: make_nso((raw[:0x1000], raw[0x1000:0x3000], raw[0x3000:])) for name, raw in raws.items()}


def rewrite(tools, name, nso, work):
    """{output file: bytes} of patch_nso.py in tools on the module (build_src.sha256 left out: it names the files), or the error"""
    src = work / f'{name}.nso'; src.write_bytes(nso)
    out = work / name; out.mkdir()
    r = subprocess.run([sys.executable, str(tools / 'patch_nso.py'), str(src), str(out), 'main', '--target', 'android'],
                       env=dict(os.environ, DM_GAME='', DM_REWRITE_J='1'), capture_output=True, text=True, timeout=300)
    if r.returncode: return f'exit {r.returncode}: {(r.stdout + r.stderr)[-400:]}'
    return {p.name: p.read_bytes() for p in sorted(out.iterdir()) if p.name != 'build_src.sha256'}


@unittest.skipUnless(HAVE_REWRITER, 'the rewriter needs Capstone 5')
class Proof(unittest.TestCase):
    def setUp(self):
        self.t = Path(tempfile.mkdtemp(prefix='rwequiv_'))
        self.mods = corpus()

    def tearDown(self): shutil.rmtree(self.t, ignore_errors=True)

    def current(self):
        w = self.t / 'current'; w.mkdir()
        return {n: rewrite(TOOLS, n, b, w) for n, b in self.mods.items()}

    def test_the_modules_are_rewritten(self):
        for n, got in self.current().items():
            self.assertIsInstance(got, dict, f'{n}: {got}')
            self.assertNotEqual(got['main.patched.bin'], got['main.orig.bin'], f'{n}: nothing rewritten, the module proves nothing')
            rows = [l for l in got['main.changed.tsv'].splitlines() if l and not l.startswith(b'#')]   # a word changed in place (unity2018's ldar) has no site row
            self.assertTrue(got['main.sites.tsv'].strip() or rows, n)

    def test_every_covered_tool_set_rewrites_the_same(self):
        sets = window_sets()
        sets = [] if isinstance(sets, str) else list(sets)
        # and each copy alone in the current file's place, a combination the key takes too (rewrite_keys hashes every combination of copies): a copy no
        # covered tool set uses (Cap names it) still fails here when it rewrites differently. Without history these are the only sets
        alone = {tuple(sorted((f, n) for f, n in s.items() if n)) for s, _ in sets}
        sets += [({n.rsplit('.', 1)[0]: n}, []) for n in copies().values() if ((n.rsplit('.', 1)[0], n),) not in alone]
        want = self.current()
        for i, (s, cs) in enumerate(sets):
            swap = {f: n for f, n in s.items() if n}
            if not swap: continue
            root = self.t / f'set{i}'
            shutil.copytree(TOOLS, root / 'dm/tools', ignore=shutil.ignore_patterns('tests', '__pycache__', 'rewriter_equiv'))
            os.symlink(REPO / 'dm/games', root / 'dm/games')
            for f, n in swap.items(): shutil.copyfile(EQUIV / n, root / 'dm/tools' / f)
            w = root / 'work'; w.mkdir()
            for name, nso in self.mods.items():
                with self.subTest(tools=sorted(swap.values()), module=name, commit=cs[0][:12] if cs else None):
                    self.assertEqual(rewrite(root / 'dm/tools', name, nso, w), want[name],
                                     'this tool set rewrites differently from the current files: it is no equivalent, delete its copy')


if __name__ == '__main__':
    unittest.main()
