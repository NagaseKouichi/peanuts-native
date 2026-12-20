"""The developer side of build kits (peanuts/scripts/kits.py and release-kits.sh, peanuts-docs/development/BUILD-KITS.md "Making and checking kits").

Runs without Android, a JDK or a phone: kits.py verify on small kits made here the way nxKits makes them, a right one and each broken case; equivalence for
every profile in dm/games (a remote tools.zip with the kit placed holds what a bundled one does); diff's classes; the versions' rules, their notes in
peanuts/kits/games/, next, stamp and the stale check; that every release game's profile has the files the packer reads; install's adb steps; and release-kits.sh --dry-run in a
small repository with a stand-in gh (skipped without sh and git)."""
import hashlib
import io
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
import unittest.mock
import zipfile
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / 'peanuts/scripts'))
import kits  # noqa: E402
sys.path.insert(0, str(REPO / 'dm/tools'))
import env_switches  # noqa: E402

A, B, C = '0100000000000A00', '0100000000000B00', '0100000000000C00'
V = '0.1.10'
FIRST = ('1.0.0', '2026-11-29', [('new', 'Builds version 1.0.0.', 'igawa6')])


def sha(b):
    return hashlib.sha256(b).hexdigest()


def kit_zip(g, files, tsv_edit=None, time=kits.KIT_TIME, comment=b'Developed by @davdxpx'):
    """A kit as nxKits writes it (kit.tsv first, then the files by name, the fixed time, the developer's credit as the zip comment), written here without
    kits.py's code: the zip bytes, the build digest and the play digest"""
    names = sorted(files)
    dig = lambda part: sha(''.join(f'{n}\t{sha(files[n])}\n' for n in names if n.startswith(part) and not n.endswith('/vk_delta.tsv')).encode())   # in no digest
    profile = files.get(f'profiles/{g}.profile.bin', b'')
    tsv = '\n'.join(['format\t1', f'title_id\t{g}', f'profile_schema\t{profile[:8].hex()}', f'build\t{dig(kits.KIT_GAMES)}', f'play\t{dig("profiles/")}',
                     f'shader_inputs\t{chain_inputs(g, files)}'] + [f'file\t{n}\t{sha(files[n])}' for n in names]) + '\n'
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, 'w', zipfile.ZIP_DEFLATED) as z:
        z.comment = comment
        for n, b in [('kit.tsv', (tsv_edit(tsv) if tsv_edit else tsv).encode())] + [(n, files[n]) for n in names]:
            z.writestr(zipfile.ZipInfo(n, time), b, zipfile.ZIP_DEFLATED)
    return buf.getvalue(), dig(kits.KIT_GAMES), dig('profiles/')


def chain_inputs(g, files):
    """The game's shader inputs digest as nxKits names it (dmsh_chain.py's inputs, which build.gradle runs on the tree): the game's folder written out as the
    tree has it, then dmsh_chain read on it"""
    for p in ('dm/games', 'dm/gfx/tools'):
        if str(REPO / p) not in sys.path:
            sys.path.insert(0, str(REPO / p))
    import dmsh_chain
    import game
    with tempfile.TemporaryDirectory() as t:
        d = Path(t) / g
        d.mkdir()
        (d / 'game.tsv').write_bytes(b'')
        for n, b in files.items():
            if n.startswith(f'{kits.KIT_GAMES}{g}/') and n.count('/') == 3:
                (d / n.rsplit('/', 1)[1]).write_bytes(b)
        return dmsh_chain.inputs(game.Game(d))


def game_files(g, shaders=b'k1\nk2\n', builds=('1.0.0',)):
    """A small profile's folder (with a README.md and a vk_prewarm.bin that neither tools.zip nor the kit takes) and its play files"""
    game = ''.join(f'build\tv{i}\t{v}\tmain={i:032x}\n' for i, v in enumerate(builds)).encode()
    return {f'{kits.KIT_GAMES}{g}/game.tsv': b'name\tGame ' + g[-3:].encode() + b'\n' + game, f'{kits.KIT_GAMES}{g}/shader_map.tsv': shaders,
            f'{kits.KIT_GAMES}{g}/README.md': b'notes\n', f'{kits.KIT_GAMES}{g}/vk_prewarm.bin': b'seed', f'profiles/{g}.profile.bin': b'RPNP\x01\x02\x03\x04rest',
            f'profiles/{g}.seed': b'S' * 16}


def delta():
    """dm/gfx/tools/vk_android_delta.py, which writes and reads the shader delta manifest"""
    sys.path.insert(0, str(REPO / 'dm/gfx/tools'))
    import vk_android_delta
    return vk_android_delta


FORM = b'RPNP\x01\x02\x03\x04'.hex()   # the first 8 bytes of game_files' stand-in profile.bin: its magic and schema


def in_kit(g, files):
    return {n: b for n, b in files.items() if not n.endswith(('README.md', 'vk_prewarm.bin'))}


class Tree:
    """A small tree: android/app/build.gradle (this repository's: its real rules), dm/tools/env_switches.py (the default gates' window verify reads), gradle.properties'
    nxGames, the profiles, and build/nxkits"""

    def __init__(self, root, games=(A, B), version=V):
        self.root, self.version, self.rows, self.files = Path(root), version, {}, {}
        app = self.root / 'android/app'
        app.mkdir(parents=True)
        shutil.copy(REPO / 'android/app/build.gradle', app / 'build.gradle')
        (self.root / 'dm/tools').mkdir(parents=True)
        for f in ('env_switches.py', 'nso_match.py'):   # the window verify reads, and the patch table reader whose kinds verify wants in FIRSTS
            shutil.copy(REPO / 'dm/tools' / f, self.root / 'dm/tools' / f)
        (app / 'gradle.properties').write_text('nxGames=' + ','.join(games) + '\n')
        (self.root / 'peanuts/kits').mkdir(parents=True)
        (self.root / 'peanuts/VERSION').write_text(version + '\n')
        # 0.2.0 for all this tree's copy of the reader takes and the form of its stand-in profile.bin files (game_files: RPNP, then four bytes), not the real
        # table: a pull request that adds a kind or schema without its row fails kits.py verify when the line's kits are published, not these tests
        firsts = sorted(kits.reader_knows(self.root)) + [('profile_schema', FORM)]
        (self.root / kits.FIRSTS).write_text('\n'.join([kits.FIRSTS_HEAD] + [f'{w}\t{n}\t0.2.0' for w, n in firsts]) + '\n', encoding='utf-8', newline='\n')
        self.d = self.root / kits.DIR
        self.d.mkdir(parents=True)
        for g in games:
            self.profile(g, game_files(g))

    def profile(self, g, files):
        self.files[g] = files
        shutil.rmtree(self.root / 'dm/games' / g, ignore_errors=True)
        for n, b in files.items():
            if n.startswith(kits.KIT_GAMES):
                dest = self.root / (kits.TOOLS_GAMES + n[len(kits.KIT_GAMES):])
                dest.parent.mkdir(parents=True, exist_ok=True)
                dest.write_bytes(b)

    def kit(self, g, version='1.0.0', files=None, **kw):
        files = files if files is not None else in_kit(g, self.files[g])
        data, build, play = kit_zip(g, files, **kw)
        h = sha(data)
        (self.d / f'kit-{g}-{h[:12]}.zip').write_bytes(data)
        game = files.get(f'{kits.KIT_GAMES}{g}/game.tsv', b'')
        baseline = next((int(line.split(b'\t')[1]) for line in game.splitlines() if line.startswith(b'baseline\t')), 0)
        self.rows[g] = dict(id=g, version=version, file=f'kit-{g}-{h[:12]}.zip', size=len(data), sha256=h, build=build, play=play, baseline=baseline)
        if kits.has_baselines(self.version):
            self.rows[g]['min_app'] = kits.min_app(self.version, kits.kit_holds(g, files), kits.read_firsts(self.root), g)
        return self.rows[g]

    def manifest(self, rows=None, name=None):
        """As nxKits writes it: the baseline and minimum app version columns from 0.2.0 on"""
        rows = self.rows if rows is None else rows
        keys = ('id', 'version', 'file', 'size', 'sha256', 'build', 'play') + (('baseline', 'min_app') if kits.has_baselines(self.version) else ())
        text = '\n'.join([f'# build kits\tformat 1\tapp {self.version}\tcommit 0123456789ab', '# title ID\t' + '\t'.join(keys[1:])]
                         + ['\t'.join(str(r[k]) for k in keys if k in r) for r in rows.values()]) + '\n'
        p = self.d / (name or f'kits-{self.version}.tsv')
        p.write_bytes(text.encode())
        return p

    def index(self, rows=None, head=None):
        """The game index: each game's NX_PROFILES row (title ID, name, shader count, inputs digest, builds, ...)"""
        rows = [f'{g}\tGame {g[-3:]}\t2\tunknown\t1 @1.0.0 main={0:032x}\t\tplayable' for g in self.files] if rows is None else rows
        p = self.d / f'kits-index-{self.version}.tsv'
        p.write_bytes(('\n'.join([head or f'# build kit index\tformat 1\tapp {self.version}'] + rows) + '\n').encode())
        return p

    def notes(self, g, *versions, app=V):
        """The game's notes: (version, date, rows) newest first, rows of (kind, text[, authors[, PRs]])"""
        p = self.root / kits.GAME_NOTES / f'{g}.tsv'
        p.parent.mkdir(parents=True, exist_ok=True)
        lines = [kits.NOTES_HEAD]
        for v, date, rows in versions:
            lines += ['\t'.join(['version', v, date, app])] + ['\t'.join(r) for r in rows]
        p.write_text('\n'.join(lines) + '\n', encoding='utf-8', newline='\n')
        return p

    def build(self):
        """Every game's kit, manifest and index, with its notes: 1.0.0, stamped"""
        for g in self.files:
            self.kit(g)
            self.notes(g, FIRST)
        self.index()
        m = self.manifest()
        kits.stamp(self.root, self.d)
        return m


class ShaderInputs(unittest.TestCase):
    """kit.tsv's shader inputs row, which kits.py makes from the kit's own files (shader_inputs), is what nxKits writes for the game: the game index's column,
    dmsh_chain.py --inputs on the tree (a guest Vulkan game's lock for one)"""

    def test_real_games(self):
        for g in ('0100000000010000', '010008301AA96000', '010056B015FE8000', '0100535012974000'):   # facts and conflicts, pso_pairs and dual_want, geo_mesh, guest_vulkan
            with self.subTest(g=g):
                d = REPO / 'dm/games' / g
                files = {f'{kits.KIT_GAMES}{g}/{p.name}': p.read_bytes() for p in d.iterdir() if p.is_file()}
                lock = [line.split('\t')[1] for line in (d / 'game.tsv').read_text(encoding='utf-8').splitlines() if line.startswith('guest_vulkan\t')]
                want = f'vulkan:{lock[0]}' if lock else subprocess.run([sys.executable, str(REPO / 'dm/gfx/tools/dmsh_chain.py'), '--inputs'], env={**os.environ, 'DM_GAME': g},
                                                                        capture_output=True, text=True, check=True).stdout.strip()
                self.assertRegex(want, r'^([0-9a-f]{12}|vulkan:[0-9a-f]{32})$')
                self.assertEqual(kits.shader_inputs(g, files), want)
                self.assertIn(f'\nshader_inputs\t{want}\n', kits.kit_tsv(g, files)[0])

    def test_gradle(self):
        g = (REPO / 'android/app/build.gradle').read_text(encoding='utf-8')
        self.assertIn('"shader_inputs\\t$inputs"', g, 'nxKits writes the row')
        self.assertIn('[(c[0]): c[3]]', g, 'from the game index column that shaderInputsOf fills')

    def test_digest(self):
        """What a version stands for (kit_digest) is kit.tsv without the row, which the files decide: the row moved no version"""
        files = in_kit(A, game_files(A))
        tsv = kits.kit_tsv(A, files)[0]
        self.assertIn(f'\nshader_inputs\t{chain_inputs(A, files)}\n', tsv)
        self.assertEqual(kits.kit_digest(REPO, A, files), sha(tsv.replace(f'shader_inputs\t{chain_inputs(A, files)}\n', '').encode()))


class CodeKey(unittest.TestCase):
    """The code's key a kit decides (Kits.codeKey: patches.tsv and game.tsv's KEYED_ROWS; KitsJvmTest holds it to that list) covers exactly the profile part
    the packer's code step keys: the rows whose change moves scripts/pack_android.py rewrite_keys, each row of a real profile changed in turn, and the rows its
    variant functions read (a variant's modules are keyed '<key> variant=<name>'). The APK's parts (patches.py, sdk_patches.tsv rows) are no kit's. Animal
    Crossing: New Horizons has a variant; no profile has an fps_decouple row today, so Super Mario Odyssey's gets one"""
    GAMES = (('01006F8002326000', ''), ('0100000000010000', 'fps_decouple\tsead\n'))

    def keyed(self, g, extra):
        """The row names of the profile whose change moves the module's current key, and whether patches.tsv's does"""
        import types
        sys.path.insert(0, str(REPO / 'scripts'))
        import pack_android
        with tempfile.TemporaryDirectory() as t:
            d = Path(t) / g
            d.mkdir()
            for n in ('game.tsv', 'patches.tsv'):
                if (REPO / 'dm/games' / g / n).is_file(): shutil.copy(REPO / 'dm/games' / g / n, d / n)
            mod = Path(t) / 'main'
            mod.write_bytes(bytes(0x100))
            key = lambda: pack_android.rewrite_keys(mod, types.SimpleNamespace(dir=d))[0]
            lines = ((d / 'game.tsv').read_bytes().decode() + extra).split('\n')
            write = lambda ls: (d / 'game.tsv').write_bytes('\n'.join(ls).encode())
            write(lines)
            base, rows = key(), set()
            for i, line in enumerate(lines):
                if line.strip() and not line.startswith('#'):
                    write(lines[:i] + [line + '1'] + lines[i + 1:])
                    if key() != base: rows.add(line.split('\t')[0].strip())
            write(lines)
            tables = d / 'patches.tsv'
            tables.write_bytes((tables.read_bytes() if tables.is_file() else b'') + b'# changed\n')
            return rows, key() != base

    def test_same_rows(self):
        import ast
        tree = ast.parse((REPO / 'scripts/pack_android.py').read_text(encoding='utf-8'))
        fns = {f.name: f for f in tree.body if isinstance(f, ast.FunctionDef)}
        variant = {c.args[0].value for f in ('variants', 'rewrite_variants', 'variant_overlays') for c in ast.walk(fns[f])
                   if isinstance(c, ast.Call) and getattr(c.func, 'attr', '') == 'values' and c.args and isinstance(c.args[0], ast.Constant)}
        java = (REPO / 'android/app/src/main/java/dev/peanuts/build/Kits.java').read_text(encoding='utf-8')
        kit = set(re.findall(r'"([a-z_0-9]+)"', re.search(r'KEYED_ROWS = Arrays\.asList\(([^)]*)\)', java).group(1)))
        packer = set(variant)
        for g, extra in self.GAMES:
            with self.subTest(g=g):
                rows, tables = self.keyed(g, extra)
                self.assertTrue(tables, 'patches.tsv is in the key')
                present = {line.split('\t')[0].strip() for line in ((REPO / 'dm/games' / g / 'game.tsv').read_text(encoding='utf-8') + extra).splitlines()}
                self.assertEqual(rows | (variant & present), kit & present, f'{g}: the rows the packer keys and the ones the kit key covers')
                packer |= rows
        self.assertEqual(packer, kit, 'every row of KEYED_ROWS is one the packer keys, and no other')


class Verify(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.t = Tree(self.tmp.name)
        self.t.build()

    def tearDown(self):
        self.tmp.cleanup()

    def problems(self, **kw):
        return kits.verify(self.t.root, self.t.d, **kw)

    def assertProblem(self, part, **kw):
        p = self.problems(**kw)
        self.assertTrue(any(part in x for x in p), f'no problem with {part!r} in {p}')

    def test_right(self):
        self.assertEqual(self.problems(complete=True), [])

    def test_manifest_row(self):
        r = self.t.rows[A]
        for change, part in ((dict(size=r['size'] + 1), 'bytes, the manifest says'), (dict(sha256='0' * 64), 'the manifest says 0000'),
                             (dict(build='1' * 64), "build or play digest"), (dict(play='2' * 64), "build or play digest")):
            with self.subTest(change=change):
                self.t.manifest({**self.t.rows, A: {**r, **change}})
                self.assertProblem(part)

    def with_baseline(self, g, b):
        """The game's profile with this baseline row, its kit built again and its version stamped again"""
        files = dict(self.t.files[g])
        files[f'{kits.KIT_GAMES}{g}/game.tsv'] = re.sub(rb'(?m)^baseline\t.*\n', b'', files[f'{kits.KIT_GAMES}{g}/game.tsv']) + f'baseline\t{b}\n'.encode()
        self.t.profile(g, files)
        (self.t.d / self.t.rows[g]['file']).unlink()
        self.t.kit(g)
        self.t.manifest()
        kits.stamp(self.t.root, self.t.d, again=True)

    def test_seven_columns_before_0_2(self):
        m = self.t.manifest()
        self.assertEqual({len(line.split('\t')) for line in m.read_text(encoding='utf-8').splitlines() if not line.startswith('#')}, {7}, 'what the kits.py of 0.1.x reads')
        head, rows = kits.read_manifest(m)
        m.write_bytes(kits.manifest_text(head['line'], {g: dict(r, baseline=0) for g, r in rows.items()}).encode())
        self.assertProblem(f'{A}: its manifest row has a baseline, which a manifest of {V} has not')

    def test_baseline_floor(self):
        self.assertEqual(self.problems(), [], 'no default gates: every kit is at 0, the floor')
        (self.t.root / 'peanuts-docs/reference').mkdir(parents=True)
        (self.t.root / 'peanuts-docs/reference/env_switches.tsv').write_text(env_switches.HEAD + 'DM_VK_A\tswitch\tA.\t2\t1\t2027-01-04\nDM_VK_B\tswitch\tB.\n', encoding='utf-8')
        self.with_baseline(A, 2)
        self.assertEqual(self.problems(), [], 'below the newest epoch a game keeps old defaults the app still has')
        # a retired gate: B, at 0 without a baseline row, which game.py lets through, keeps a default the app no longer has
        (self.t.root / env_switches.RETIRED).write_text('name\tepoch\nDM_VK_OLD\t3\n', encoding='utf-8')
        self.assertEqual(self.problems(), [f"{A}: baseline 2 is below this release's default-gate floor 3 ({env_switches.RETIRED}): the old defaults it keeps are gone, "
                                           'raise its baseline in a new version',
                                           f"{B}: baseline 0 is below this release's default-gate floor 3 ({env_switches.RETIRED}): the old defaults it keeps are gone, "
                                           'raise its baseline in a new version'])
        self.with_baseline(A, 3)
        self.assertEqual(self.problems(), [f"{B}: baseline 0 is below this release's default-gate floor 3 ({env_switches.RETIRED}): the old defaults it keeps are gone, "
                                           'raise its baseline in a new version'])
        self.with_baseline(A, 7)
        self.assertIn(f"{A}: its kit's game.tsv: baseline '07' is not an epoch, a whole number from 0", kits.check_baselines(self.t.root, self.t.d, V, {
            A: dict(self.t.rows[A], file=self.t.kit(A, files={**in_kit(A, self.t.files[A]), f'{kits.KIT_GAMES}{A}/game.tsv': b'baseline\t07\n'})['file'])}))

    def test_name_is_its_hash(self):
        r = self.t.rows[A]
        wrong = f'kit-{A}-{"f" * 12}.zip'
        (self.t.d / r['file']).rename(self.t.d / wrong)
        self.t.manifest({**self.t.rows, A: {**r, 'file': wrong}})
        self.assertProblem('is not named')

    def test_larger_than_the_app_takes(self):
        old, kits.MAX_KIT = kits.MAX_KIT, 16
        try:
            self.assertProblem('more than the app takes')
        finally:
            kits.MAX_KIT = old

    def test_delta_manifest(self):
        """The shader delta manifest rides in the kit, in neither digest (a kit that only gains one asks no phone to rebuild), and only as hashes of its own game"""
        manifest = lambda game, extra=b'': delta().format_manifest('0123456789ab', game, '456789abcdef', {'0000000000000001': '00000000000000aa', '0000000000000002': '-'}).encode() + extra
        before = self.t.rows[A]
        (self.t.d / before['file']).unlink()
        self.t.profile(A, {**self.t.files[A], f'{kits.KIT_GAMES}{A}/{kits.DELTA}': manifest(A)})
        row = self.t.kit(A, version='1.0.1')
        self.t.notes(A, ('1.0.1', '2026-12-05', [('shaders', kits.DELTA_TEXT)]), FIRST)
        self.t.manifest()
        kits.stamp(self.t.root, self.t.d)
        self.assertEqual(self.problems(), [])
        self.assertEqual((row['build'], row['play']), (before['build'], before['play']))
        self.assertEqual(kits.classify(before, row), 'delta only')
        for text, part in ((manifest(A, b'<dump folder>/Game.nsp\t1\n'), 'is not hashes only'), (manifest(B), f'is of game {B}')):
            with self.subTest(part=part):
                self.t.profile(A, {**self.t.files[A], f'{kits.KIT_GAMES}{A}/{kits.DELTA}': text})
                self.t.kit(A, version='1.0.1')
                self.t.manifest()
                self.assertProblem(part)

    def test_delta_manifest_of_a_game_the_apk_does_not_list(self):
        """A data-only game a signed index adds (C4) takes its manifest as a release game does: in neither digest, so the same build digest (Kits.fix: a play
        fix), verified, and shown as delta only"""
        t = self.t
        t.profile(C, game_files(C))
        before = t.kit(C)
        t.notes(C, FIRST)
        wide = lambda g: '\t'.join([g, f'Game {g[-3:]}', '2', 'unknown', '1 @1.0.0 main=00'] + [''] * (kits.INDEX_CODE - 5) + [''])   # code column empty
        t.index(rows=[wide(A), wide(B), wide(C)])
        old = t.manifest(name=f'kits-{V}-old.tsv')
        (t.d / before['file']).rename(t.root / before['file'])   # verify wants one manifest and its kits only
        old.rename(t.root / old.name)
        t.profile(C, {**t.files[C], f'{kits.KIT_GAMES}{C}/{kits.DELTA}': delta().format_manifest('0123456789ab', C, '456789abcdef', {'0000000000000001': '00000000000000aa'}).encode()})
        row = t.kit(C, version='1.0.1')
        t.notes(C, ('1.0.1', '2026-12-05', [('shaders', kits.DELTA_TEXT)]), FIRST)
        new = t.manifest()
        kits.stamp(t.root, t.d)
        self.assertEqual(self.problems(complete=True), [])
        self.assertEqual((row['build'], row['play']), (before['build'], before['play']))
        out = kits.diff(t.root, t.root / old.name, new, [t.root, t.d])
        self.assertIn(f'{C}  delta only  1.0.0 to 1.0.1  Game C00', out)
        self.assertIn(f'    added    {kits.KIT_GAMES}{C}/{kits.DELTA}', out, 'the one file that changed')
        self.assertEqual(out[-1], '2 unchanged, 1 delta only')

    def test_code_in_a_kit(self):
        self.t.profile(A, {**self.t.files[A], f'{kits.KIT_GAMES}{A}/patches.py': b'# cuts\n'})
        self.assertEqual(self.problems(), [], 'the profile\'s patches.py is not in its kit, and need not be')
        self.t.kit(A, files={**in_kit(A, self.t.files[A])})
        self.t.manifest()
        self.assertProblem(f'{kits.KIT_GAMES}{A}/patches.py is code, which only the APK brings')

    def test_patch_tables_ride_in_the_kit(self):
        """A profile's patches.tsv is kit data: verify wants it in the kit, as the tree has it, and reads it with the rewriter's own reader"""
        tables = {f'{kits.KIT_GAMES}{A}/patches.tsv': b'format\t1\n# cuts\n'}
        self.t.profile(A, {**self.t.files[A], **tables})
        (self.t.d / self.t.rows[A]['file']).unlink()
        self.t.kit(A, files=in_kit(A, self.t.files[A]))
        self.t.manifest()
        kits.stamp(self.t.root, self.t.d, again=True)
        self.assertEqual(self.problems(), [], 'the kit carries the profile\'s patches.tsv')
        (self.t.d / self.t.rows[A]['file']).unlink()
        self.t.kit(A, files={n: b for n, b in in_kit(A, self.t.files[A]).items() if n not in tables})
        self.t.manifest()
        self.assertProblem(f'{kits.KIT_GAMES}{A}/patches.tsv: only in the tree (tools.zip)')
        bad = {f'{kits.KIT_GAMES}{A}/patches.tsv': b'format\t1\nbogus\trow\n'}
        self.t.profile(A, {**self.t.files[A], **bad})
        (self.t.d / self.t.rows[A]['file']).unlink()
        self.t.kit(A, files=in_kit(A, self.t.files[A]))
        self.t.manifest()
        self.assertProblem(f"{A}: its patches.tsv is not one the rewriter reads (patches.tsv:2: unknown row 'bogus')")

    def test_kit_without_row_and_row_without_kit(self):
        self.t.manifest({B: self.t.rows[B]})
        self.assertProblem('a kit no manifest row names')
        self.t.manifest()
        (self.t.d / self.t.rows[A]['file']).unlink()
        self.assertProblem('which is not there')

    def test_not_a_zip(self):
        data = b'not a zip at all'
        h = sha(data)
        (self.t.d / self.t.rows[A]['file']).unlink()
        (self.t.d / f'kit-{A}-{h[:12]}.zip').write_bytes(data)
        self.t.manifest({**self.t.rows, A: {**self.t.rows[A], 'file': f'kit-{A}-{h[:12]}.zip', 'size': len(data), 'sha256': h}})
        self.assertProblem('not a zip')

    def rekit(self, **kw):
        (self.t.d / self.t.rows[A]['file']).unlink()
        self.t.kit(A, **kw)
        self.t.manifest()

    def test_kit_tsv(self):
        for edit, part in ((lambda s: s.replace('format\t1', 'format\t2'), 'not format 1'), (lambda s: s.replace(f'title_id\t{A}', f'title_id\t{B}'), 'kit.tsv is of'),
                           (lambda s: s.replace(sha(self.t.files[A][f'{kits.KIT_GAMES}{A}/shader_map.tsv']), '3' * 64), 'does not have the SHA-256'),
                           (lambda s: s.replace(f'file\tprofiles/{A}.seed', f'file\tprofiles/{A}.other'), 'in the zip, not in kit.tsv'),
                           (lambda s: re.sub('shader_inputs\t[0-9a-f]{12}', 'shader_inputs\t' + '0' * 12, s), 'not what nxKits writes')):
            with self.subTest(part=part):
                self.rekit(tsv_edit=edit)
                self.assertProblem(part)

    def test_fixed_time(self):
        self.rekit(time=(2026, 11, 29, 12, 0, 0))
        self.assertProblem('fixed time')

    def test_developer_credit(self):
        for comment in (b'', b'Developed by someone else'):
            with self.subTest(comment=comment):
                self.rekit(comment=comment)
                self.assertProblem("nxKits writes b'Developed by @davdxpx'")

    def test_folder_is_what_tools_zip_takes(self):
        files = in_kit(A, self.t.files[A])
        for change, part in (({f'{kits.KIT_GAMES}{A}/shader_map.tsv': None}, 'only in the tree'), ({f'{kits.KIT_GAMES}{A}/README.md': b'notes\n'}, 'only in the kit'),
                             ({f'{kits.KIT_GAMES}{A}/shader_map.tsv': b'other\n'}, 'not the same bytes'), ({f'{kits.KIT_GAMES}{B}/game.tsv': b'x'}, "neither in the game's folder"),
                             ({f'profiles/{A}.profile.bin': None}, f'no profiles/{A}.profile.bin')):
            with self.subTest(change=change):
                f = {**files, **change}
                self.rekit(files={n: b for n, b in f.items() if b is not None})
                self.assertProblem(part)

    def test_release_seed(self):
        (self.t.root / 'peanuts/prewarm-sha256.tsv').write_text(f'{A}\t{"4" * 64}\n')
        self.assertProblem("its seed is not the release's")
        kits.stamp(self.t.root, self.t.d, again=True)
        self.assertEqual(self.problems(allow_dev_seeds=True), [])
        (self.t.root / 'peanuts/prewarm-sha256.tsv').write_text(f'{A}\t{sha(self.t.files[A][f"profiles/{A}.seed"])}\n')
        kits.stamp(self.t.root, self.t.d, again=True)
        self.assertEqual(self.problems(), [])

    def test_programs(self):
        (self.t.root / f'dm/games/{A}/vk_programs.bin').write_bytes(b'\0' * 64)
        self.assertProblem(f'profiles/{A}.programs is not')
        self.rekit(files={**in_kit(A, self.t.files[A]), f'profiles/{A}.programs': b'\0' * 64})
        kits.stamp(self.t.root, self.t.d, again=True)
        self.assertEqual(self.problems(), [])

    def test_complete_and_only(self):
        (self.t.root / 'android/app/gradle.properties').write_text(f'nxGames={A},{B},{C}\n')
        self.assertProblem(f'{C}: a release game without a kit', complete=True)
        self.assertProblem(f'{C}: no kit', only=[C])
        self.assertEqual(self.problems(only=[A]), [])

    def test_index(self):
        row = lambda g: f'{g}\tGame\t2\tunknown\t1 @1.0.0 main=00'
        for kw, part in ((dict(rows=[row(A)]), f'{B}: no row in kits-index-{V}.tsv'), (dict(rows=[row(A), row(B), row(C)]), f'{C}: a row in kits-index-{V}.tsv, no kit'),
                         (dict(rows=[row(A), f'{B}\tGame\t2']), 'at least 5 columns'), (dict(rows=[row(A), row(B), row(A)]), 'has a row already'),
                         (dict(head=f'# build kit index\tformat 1\tapp 0.1.9'), 'is of 0.1.9'), (dict(head='# build kit index\tformat 2\tapp x'), 'not a format 1 game index')):
            with self.subTest(part=part):
                self.t.index(**kw)
                self.assertProblem(part)
        (self.t.d / f'kits-index-{V}.tsv').unlink()
        self.assertProblem('the game index nxKits writes')

    def test_a_game_the_apk_does_not_list(self):
        """C4: a kit and an index row of a game the release APK does not list (the app adds it, Kits.overlay) only for a data-only profile, from a row of the
        APK rows' shape whose code column is empty"""
        t = self.t
        t.profile(C, game_files(C))
        t.kit(C)
        t.notes(C, FIRST)
        wide = lambda g, code='': '\t'.join([g, f'Game {g[-3:]}', '2', 'unknown', '1 @1.0.0 main=00'] + [''] * (kits.INDEX_CODE - 5) + [code])
        t.index(rows=[wide(A), wide(B), wide(C)])
        t.manifest()
        kits.stamp(t.root, t.d)
        self.assertEqual(self.problems(complete=True), [], 'a data-only game the APK does not list')
        t.index(rows=[wide(A), wide(B), wide(C, '1')])
        self.assertProblem(f'{C}: its row in kits-index-{V}.tsv does not say its profile is data only')
        t.index(rows=[wide(A), wide(B), wide(C) + '\tmore'])
        self.assertProblem('rows of 2 shapes')
        t.index(rows=[f'{A}\tGame\t2\tunknown\t1 @1.0.0 main=00', f'{B}\tGame\t2\tunknown\t1 @1.0.0 main=00', f'{C}\tGame\t2\tunknown\t1 @1.0.0 main=00'])
        self.assertProblem(f'{C}: its row in kits-index-{V}.tsv does not say its profile is data only (column {kits.INDEX_CODE})')
        t.index(rows=[wide(A), wide(B), wide(C)])
        (t.root / 'dm/games' / C / 'patches.py').write_text('CUTS = {}\n')
        self.assertProblem(f'{C}: in kits-index-{V}.tsv: its profile has code (patches.py)')
        self.assertProblem(f'{C}: a kit of a game the release does not have, and its profile has code', complete=True)
        self.assertEqual(kits.added_problems(t.root, [C, '0100000000000E00']),
                         [f'{C}: its profile has code (patches.py), which only an app release brings: a build kit cannot add the game', '0100000000000E00: no profile (dm/games/0100000000000E00/game.tsv)'])

    def test_version_is_the_notes_newest(self):
        self.t.manifest({**self.t.rows, A: {**self.t.rows[A], 'version': '1.1.0'}})
        self.assertProblem('the manifest says 1.1.0, its notes 1.0.0')
        self.t.manifest()
        (self.t.root / kits.GAME_NOTES / f'{A}.tsv').unlink()
        self.assertProblem(f'{A}: no versions')

    def test_a_kit_that_changed_is_stale(self):
        files = dict(self.t.files[A], **{f'{kits.KIT_GAMES}{A}/shader_map.tsv': b'k9\n'})
        self.t.profile(A, files)
        (self.t.d / self.t.rows[A]['file']).unlink()
        self.t.kit(A)
        self.t.manifest()
        self.assertProblem('its kit is not the one 1.0.0 stands for')
        self.assertEqual(kits.stamp(self.t.root, self.t.d)[0], 0, 'a version that stands for another kit is left')
        self.t.notes(A, ('1.0.1', '2026-12-01', [('shaders', 'New shader list.')]), FIRST)
        self.t.kit(A, version='1.0.1')
        self.t.manifest()
        self.assertProblem('1.0.1 has no digest yet')
        self.assertEqual(kits.stamp(self.t.root, self.t.d), (1, []))
        self.assertEqual(self.problems(), [])

    def test_the_release_seed_counts_not_the_one_at_hand(self):
        """A kit built without the release's seed has the release kit's digest: it stands for the same version"""
        (self.t.root / 'peanuts/prewarm-sha256.tsv').write_text(f'{A}\t{sha(b"R" * 16)}\n')
        kits.stamp(self.t.root, self.t.d, again=True)
        dev = kits.game_notes(self.t.root, A)[0]['digest']
        self.t.profile(A, {**self.t.files[A], f'profiles/{A}.seed': b'R' * 16})
        (self.t.d / self.t.rows[A]['file']).unlink()
        self.t.kit(A)
        self.t.manifest()
        self.assertEqual(kits.stamp(self.t.root, self.t.d), (0, []))
        self.assertEqual(kits.game_notes(self.t.root, A)[0]['digest'], dev)

    def test_one_manifest(self):
        self.t.manifest(name='kits-1.9.tsv')
        with self.assertRaises(kits.Problem):
            self.problems()


class Baselines(unittest.TestCase):
    """A 0.2.0 manifest, whose rows name each kit's baseline"""

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.t = Tree(self.tmp.name, version='0.2.0')
        self.m = self.t.build()

    def tearDown(self):
        self.tmp.cleanup()

    def test_right(self):
        self.assertEqual(kits.verify(self.t.root, self.t.d, complete=True), [])
        self.assertEqual({len(line.split('\t')) for line in self.m.read_text(encoding='utf-8').splitlines() if not line.startswith('#')}, {9})

    def test_columns(self):
        head, rows = kits.read_manifest(self.m)
        self.assertEqual(rows[A]['baseline'], 0)
        self.assertEqual(kits.manifest_text(head['line'], rows), self.m.read_text(encoding='utf-8'), 'written back as nxKits writes it')
        for bad in ('x', '-1', '', '07', '1000000', '1\tmore'):
            self.t.manifest({**self.t.rows, A: {**self.t.rows[A], 'baseline': bad}})
            with self.assertRaises(kits.Problem, msg=bad):
                kits.read_manifest(self.m)

    def test_row_and_kit(self):
        r = self.t.rows[A]
        self.t.manifest({**self.t.rows, A: {k: v for k, v in r.items() if k not in ('baseline', 'min_app')}})
        self.assertIn(f'{A}: its manifest row has no baseline: run kits.py build again (nxKits writes it from game.tsv)', kits.verify(self.t.root, self.t.d))
        self.t.manifest({**self.t.rows, A: {**r, 'baseline': 1}})
        self.assertIn(f"{A}: the manifest says baseline 1, its kit's game.tsv 0", kits.verify(self.t.root, self.t.d))

    def test_merge_takes_no_mix(self):
        published = self.t.manifest({g: {k: v for k, v in r.items() if k not in ('baseline', 'min_app')} for g, r in self.t.rows.items()}, name='published.tsv')
        with self.assertRaises(kits.Problem):
            kits.merge(published, self.t.manifest(), [A])
        self.assertIn('\tbaseline\tmin_app\n', kits.merge(self.t.manifest(name='published.tsv'), self.t.manifest(), [A]))

    def test_has_baselines(self):
        for app, want in (('0.1.10', False), ('0.1.11.1', False), ('0.1-bringup', False), ('bringup', False), ('0.2.0', True), ('0.2.3-test', True), ('1.0.0', True)):
            self.assertEqual(kits.has_baselines(app), want, app)


class MinApp(unittest.TestCase):
    """A kit's minimum app version (min_app, the manifest's ninth column from 0.2.0 on): the highest of its line's X.Y.0 and the first app versions of what it
    holds (FIRSTS)"""

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()

    def tearDown(self):
        self.tmp.cleanup()

    def tree(self, version):
        t = Tree(Path(self.tmp.name) / version, version=version)
        return t, t.build()

    def holds(self, rows, profile=b'RPNP\x01\x02\x03\x04rest'):
        return kits.kit_holds(A, {f'{kits.KIT_GAMES}{A}/patches.tsv': rows, f'profiles/{A}.profile.bin': profile})

    def test_a_later_tree_of_the_line_still_says_its_first_version(self):
        """A kit fix built on a 0.2.3 tree without a new kind: 0.2.0, so every app of the line keeps taking it"""
        t, m = self.tree('0.2.3')
        self.assertEqual({r['min_app'] for r in kits.read_manifest(m)[1].values()}, {'0.2.0'})
        self.assertEqual(kits.verify(t.root, t.d, complete=True), [])
        self.assertEqual(kits.min_apps(t.root, t.d, '0.2.3'), [f'{g}\t0.2.0' for g in sorted((A, B))], 'kits.py min-app, which nxKits writes')

    def test_what_a_kit_holds_raises_it(self):
        firsts = {**{h: '0.2.0' for h in (('patch_format', '1'), ('patch_row', 'cut'), ('patch_row', 'binding'), ('patch_row', 'rule'), ('patch_rule', 'unity_tsb'))},
                  ('patch_row', 'step_new'): '0.2.2', ('binding_key', 'later'): '0.2.4', ('profile_schema', FORM): '0.2.0'}
        self.assertEqual(self.holds(b'format\t1\n# a note\ncut\tx\nbinding\twhat=a\tnow=b\n'),
                         {('patch_format', '1'), ('patch_row', 'cut'), ('patch_row', 'binding'), ('binding_key', 'what'), ('binding_key', 'now'), ('profile_schema', FORM)})
        self.assertEqual(kits.min_app('0.2.3', self.holds(b'format\t1\ncut\tx\n'), firsts), '0.2.0')
        self.assertEqual(kits.min_app('0.2.3', self.holds(b'format\t1\nstep_new\tx\n'), firsts), '0.2.2', 'a kind 0.2.0 and 0.2.1 cannot read')
        self.assertEqual(kits.min_app('0.2.0', self.holds(b'format\t1\nbinding\tlater=x\n'), firsts), '0.2.4', 'a binding key, above even the building tree')
        self.assertEqual(self.holds(b'format\t1\nrule\tunity_tsb\twhy\n') - self.holds(b'format\t1\n'), {('patch_row', 'rule'), ('patch_rule', 'unity_tsb')})
        self.assertEqual(kits.min_app('0.2.0', self.holds(b'format\t1\nrule\tunity_tsb\twhy\n'), firsts), '0.2.0')
        self.assertEqual(kits.min_app('0.2.0', self.holds(b'format\t1\nrule\tlater\twhy\n'), {**firsts, ('patch_rule', 'later'): '0.2.6'}), '0.2.6', 'a rule')
        self.assertEqual(kits.min_app('0.3.1', self.holds(b'format\t1\ncut\tx\n'), firsts), '0.3.0', 'another line: its own first version')
        newer = {**firsts, ('profile_schema', '52504e5000000001'): '0.2.5'}
        self.assertEqual(kits.min_app('0.2.0', self.holds(b'format\t1\n', b'RPNP\x00\x00\x00\x01'), newer), '0.2.5', 'a profile.bin of a newer schema')
        self.assertEqual(kits.min_app('0.2.1.1', set(), firsts), '0.2.0', 'a hotfix of the line too')
        with self.assertRaisesRegex(kits.Problem, f'{A}: patch_row step_unknown: not in {kits.FIRSTS}'):
            kits.min_app('0.2.0', self.holds(b'format\t1\nstep_unknown\tx\n'), firsts, A)
        with self.assertRaisesRegex(kits.Problem, 'patch_format 2: not in'):
            kits.min_app('0.2.0', self.holds(b'format\t2\n'), firsts)

    def test_verify(self):
        t, m = self.tree('0.2.0')
        rows = dict(t.rows)
        t.manifest({**rows, A: {**rows[A], 'min_app': '0.2.1'}})
        self.assertIn(f'{A}: the manifest says minimum app version 0.2.1, its kit 0.2.0', kits.verify(t.root, t.d))
        t.manifest({**rows, A: {k: v for k, v in rows[A].items() if k != 'min_app'}})
        self.assertIn(f'{A}: its manifest row has no minimum app version: run kits.py build again (nxKits writes it)', kits.verify(t.root, t.d))
        t.manifest(rows)
        # the table names what this tree's reader takes, no more and no less
        firsts = (t.root / kits.FIRSTS).read_text(encoding='utf-8')
        (t.root / kits.FIRSTS).write_text(firsts.replace('patch_row\tcut\t0.2.0\n', '') + 'patch_row\tnope\t0.2.0\n', encoding='utf-8', newline='\n')
        problems = kits.verify(t.root, t.d)
        self.assertIn(f'{kits.FIRSTS}: the patch table reader takes patch_row cut, which has no row: add its first app version', problems)
        self.assertIn(f'{kits.FIRSTS}: patch_row nope, which the patch table reader does not take', problems)
        (t.root / kits.FIRSTS).write_text(firsts.replace(f'profile_schema\t{FORM}\t0.2.0\n', ''), encoding='utf-8', newline='\n')
        self.assertIn(f'{A}: profile_schema {FORM}: not in {kits.FIRSTS}, so no app version is known to read it: add its first app version', kits.verify(t.root, t.d))

    def test_columns_and_merge(self):
        t, m = self.tree('0.2.0')
        head, rows = kits.read_manifest(m)
        self.assertEqual(kits.manifest_text(head['line'], rows), m.read_text(encoding='utf-8'), 'written back as nxKits writes it')
        for bad in ('0.2', 'x', '0.2.0-test', '0.2.0\tmore'):
            t.manifest({**t.rows, A: {**t.rows[A], 'min_app': bad}})
            with self.assertRaises(kits.Problem, msg=bad):
                kits.read_manifest(m)
        published = t.manifest({**t.rows, B: {k: v for k, v in t.rows[B].items() if k != 'min_app'}}, name='published.tsv')
        with self.assertRaisesRegex(kits.Problem, 'rows with and without a minimum app version'):
            kits.merge(published, t.manifest(), [A])

    def test_a_0_1_manifest_has_none(self):
        t, m = self.tree(V)
        self.assertEqual({len(line.split('\t')) for line in m.read_text(encoding='utf-8').splitlines() if not line.startswith('#')}, {7})
        self.assertEqual(kits.verify(t.root, t.d, complete=True), [])


class Equivalence(unittest.TestCase):
    def test_every_profile(self):
        """Every profile in dm/games, not only the release's: a remote tools.zip with the game's kit placed holds what a bundled tools.zip holds"""
        games = sorted(p.name for p in (REPO / 'dm/games').iterdir() if (p / 'game.tsv').is_file())
        self.assertGreater(len(games), 100)
        self.assertEqual(kits.equivalence(REPO, games), [])

    def test_rules_come_from_build_gradle(self):
        r = kits.rules(REPO)
        self.assertEqual(r['skip_top'], {'README.md', 'vk_prewarm.bin', 'vk_programs.bin', 'pc_build.tsv'})
        self.assertEqual(r['skip_part'], {'__pycache__', '.DS_Store', 'bin', 'obj'})
        x = lambda p: any(e.match(p) for e in r['exclude'])
        self.assertTrue(x(f'dm/games/{A}/README.md') and x(f'dm/games/{A}/vk_prewarm.bin') and x(f'dm/games/{A}/obj/a.tsv') and x(f'dm/games/{A}/a/.gitignore'))
        self.assertFalse(x(f'dm/games/{A}/docs/README.md') or x(f'dm/games/{A}/shader_map.tsv'))
        self.assertIn("'" + kits.MANIFEST_COLUMNS.replace('\t', '\\t') + "'", (REPO / 'android/app/build.gradle').read_text(encoding='utf-8'), 'nxKits writes the columns kits.py reads')

    def test_a_difference_is_found(self):
        """nxKits walks the folder itself, so a file Gradle leaves out of tools.zip by default (.gitignore) would reach the kit only"""
        with tempfile.TemporaryDirectory() as d:
            t = Tree(d)
            self.assertEqual(kits.equivalence(t.root, [A, B]), [])
            (t.root / f'dm/games/{A}/.gitignore').write_text('*.tmp\n')
            self.assertEqual(kits.equivalence(t.root, [A, B]), [f'{A}: dm/games/{A}/.gitignore: only in a remote one with the kit placed'])

    def test_code_stays_with_the_apk(self):
        """A profile's patches.py is in no kit: the remote tools.zip carries it, and placing the kit keeps it"""
        with tempfile.TemporaryDirectory() as d:
            t = Tree(d)
            (t.root / f'dm/games/{A}/patches.py').write_text('# cuts\n')
            r = kits.rules(t.root)
            self.assertNotIn(f'{kits.KIT_GAMES}{A}/patches.py', kits.kit_files(t.root, A, r))
            self.assertIn(f'dm/games/{A}/patches.py', kits.tools_files(t.root, A, 'remote', r))
            self.assertEqual(kits.equivalence(t.root, [A, B]), [])


    def test_patch_tables_ride_in_the_kit(self):
        """A profile's patches.tsv is data: in its kit, in a bundled tools.zip, never in a remote one (Kits.place puts the kit's, PackCheck reads it there), and
        no code: the game stays one a kit can add"""
        with tempfile.TemporaryDirectory() as d:
            t = Tree(d)
            (t.root / f'dm/games/{A}/patches.tsv').write_text('format\t1\n')
            r = kits.rules(t.root)
            self.assertIn(f'{kits.KIT_GAMES}{A}/patches.tsv', kits.kit_files(t.root, A, r))
            self.assertIn(f'dm/games/{A}/patches.tsv', kits.tools_files(t.root, A, 'bundled', r))
            self.assertNotIn(f'dm/games/{A}/patches.tsv', kits.tools_files(t.root, A, 'remote', r))
            self.assertEqual(kits.equivalence(t.root, [A, B]), [])
            self.assertFalse(kits.has_code(t.root, A))
            self.assertEqual(kits.added_problems(t.root, [A]), [])

    def test_rules_refuse_tables_in_a_remote_tools_zip(self):
        bundled = "if (nxKits != 'remote') include 'dm/games/*/patches.tsv'"
        with tempfile.TemporaryDirectory() as d:
            t = Tree(d)
            g = t.root / 'android/app/build.gradle'
            text = g.read_text(encoding='utf-8')
            self.assertIn(bundled, text)
            g.write_text(text.replace(bundled, bundled + "\n            include 'dm/games/*/patches.tsv'"), encoding='utf-8')
            with self.assertRaisesRegex(kits.Problem, 'remote tools.zip too'):
                kits.rules(t.root)
            g.write_text(text.replace(bundled, "if (nxKits == 'remote') include 'dm/games/*/patches.tsv'"), encoding='utf-8')
            with self.assertRaisesRegex(kits.Problem, 'remote tools.zip too'):
                kits.rules(t.root)
            g.write_text(text.replace("include 'dm/games/*/patches.py'", "if (nxKits != 'remote') include 'dm/games/*/patches.py'"), encoding='utf-8')
            with self.assertRaisesRegex(kits.Problem, "every profile's patches.py"):
                kits.rules(t.root)

    def test_rules_refuse_a_line_they_cannot_read(self):
        """An include or exclude of nxPackTools in a form kits.py does not read stops it, rather than model less than Gradle zips"""
        with tempfile.TemporaryDirectory() as d:
            t = Tree(d)
            g = t.root / 'android/app/build.gradle'
            text = g.read_text(encoding='utf-8')
            anchor = "            exclude 'dm/games/*/mod_ports/**'"
            for line in ('            nxGames.each { include "dm/games/$it/extra.tsv" }', "            if (nxPackEngine == 'native') include 'dm/games/*/x.tsv'",
                         "            if (nxKits != 'remote') exclude 'dm/games/*/x.tsv'"):
                g.write_text(text.replace(anchor, anchor + '\n' + line), encoding='utf-8')
                with self.assertRaises(kits.Problem, msg=line):
                    kits.rules(t.root)
            g.write_text(text.replace(anchor, anchor + "\n            from(new File(repo, 'dm/games')) { include '*/x.tsv' }"), encoding='utf-8')
            with self.assertRaisesRegex(kits.Problem, 'more than the repository root'):
                kits.rules(t.root)

    def test_includes_come_from_build_gradle(self):
        """tools_files takes nxPackTools' own patterns: a new include of a game's file there (a patch table's data file, say) is in the model with no edit to
        kits.py, in the mode and for the games the line says"""
        with tempfile.TemporaryDirectory() as d:
            t = Tree(d)
            for g in (A, B):
                (t.root / f'dm/games/{g}/patches.tsv').write_text('format\t1\n')
                (t.root / f'dm/games/{g}/frame_step_helpers.tsv').write_text('# moved code\n')
            r = kits.rules(t.root)
            self.assertNotIn(f'dm/games/{A}/frame_step_helpers.tsv', kits.tools_files(t.root, A, 'remote', r))
            g = t.root / 'android/app/build.gradle'
            anchor = "            exclude 'dm/games/*/mod_ports/**'"
            g.write_text(g.read_text(encoding='utf-8').replace(anchor, anchor + "\n            if (nxKits == 'remote') include 'dm/games/*/frame_step_helpers.tsv'"),
                         encoding='utf-8')
            r = kits.rules(t.root)
            self.assertIn(f'dm/games/{A}/frame_step_helpers.tsv', kits.tools_files(t.root, A, 'remote', r))
            self.assertIn(f'dm/games/{B}/frame_step_helpers.tsv', kits.tools_files(t.root, B, 'remote', r, apk=False))
            self.assertNotIn(f'dm/games/{B}/frame_step_helpers.tsv', kits.tools_files(t.root, B, 'bundled', r, apk=False))
            self.assertIn(f'dm/games/{A}/frame_step_helpers.tsv', kits.tools_files(t.root, A, 'bundled', r))

    def test_files_the_tables_name(self):
        """The files a patches.tsv's rows name below the profile folder (variant_rows, variant_pin, step_reloc_block) are data: in the kit and a bundled
        tools.zip, not a remote one; equivalence finds one the folder lacks or build.gradle leaves out, verify a kit that lacks one"""
        tables = ('format\t1\n'
                  f'variant_rows\t60\t{"a" * 32}\tspeedfix60/main.tsv\t{"b" * 64}\tA mod (someone)\n'
                  f'variant_pin\t60\tspeedfix60/romfs.tsv\t{"c" * 64}\n'
                  f'step_reloc_block\t{"a" * 32}\tframe_step_helpers.tsv\t{"d" * 64}\tA mod (someone)\n')
        self.assertEqual(kits.table_files(tables), {'speedfix60/main.tsv': 'b' * 64, 'speedfix60/romfs.tsv': 'c' * 64, 'frame_step_helpers.tsv': 'd' * 64})
        with tempfile.TemporaryDirectory() as d:
            t = Tree(d)
            gd = t.root / f'dm/games/{A}'
            (gd / 'patches.tsv').write_text(tables)
            (gd / 'speedfix60').mkdir()
            for n in ('speedfix60/main.tsv', 'speedfix60/romfs.tsv', 'frame_step_helpers.tsv'):
                (gd / n).write_text('# rows\n')
            r = kits.rules(t.root)
            kit, bundled, remote = kits.kit_files(t.root, A, r), kits.tools_files(t.root, A, 'bundled', r), kits.tools_files(t.root, A, 'remote', r)
            for n in ('patches.tsv', 'speedfix60/main.tsv', 'speedfix60/romfs.tsv', 'frame_step_helpers.tsv'):
                self.assertIn(f'{kits.KIT_GAMES}{A}/{n}', kit)
                self.assertIn(f'dm/games/{A}/{n}', bundled)
                self.assertNotIn(f'dm/games/{A}/{n}', remote)
            self.assertEqual(kits.equivalence(t.root, [A, B]), [])
            files = {n: f.read_bytes() for n, f in kit.items()}
            self.assertFalse(any('the kit lacks' in x for x in kits.table_problems(A, files)), kits.table_problems(A, files))
            del files[f'{kits.KIT_GAMES}{A}/frame_step_helpers.tsv']
            self.assertIn(f'{A}: its patches.tsv names frame_step_helpers.tsv, which the kit lacks', kits.table_problems(A, files))
            (gd / 'speedfix60/romfs.tsv').unlink()
            self.assertEqual(kits.equivalence(t.root, [A]), [f'{A}: its patches.tsv names speedfix60/romfs.tsv, which dm/games/{A}/ lacks'])
            (gd / 'speedfix60/romfs.tsv').write_text('# rows\n')
            (gd / 'patches.tsv').write_text(tables.replace('speedfix60/romfs.tsv', 'obj/romfs.tsv'))
            (gd / 'obj').mkdir()
            (gd / 'obj/romfs.tsv').write_text('# rows\n')
            self.assertEqual(kits.equivalence(t.root, [A]), [f'{A}: its patches.tsv names obj/romfs.tsv, which build.gradle leaves out of a bundled tools.zip'])


class ToolsZipModel(unittest.TestCase):
    """kits.py's model of a game's files in tools.zip and in its kit against build.gradle's lines, spelled out here, for every profile in dm/games: as a
    release game (nxGames.each) and as any other profile (the dm/games/*/ lines only). A tools.zip Gradle made for both modes matched it file for file"""

    def test_every_profile(self):
        r = kits.rules(REPO)
        tools = kits.block((REPO / 'android/app/build.gradle').read_text(encoding='utf-8'), "tasks.register('nxPackTools', Zip)")
        for line in ('nxGames.each { include nxKits == \'remote\' ? "dm/games/$it/game.tsv" : "dm/games/$it/**" }', "include 'dm/games/*/patches.py'",
                     "if (nxKits != 'remote') include 'dm/games/*/patches.tsv'", "exclude 'dm/games/*/mod_ports/**'",
                     "exclude 'dm/games/*/README.md', 'dm/games/*/vk_prewarm.bin', 'dm/games/*/vk_programs.bin', 'dm/games/*/pc_build.tsv'",
                     "exclude 'dm/games/*/thread_cuts.py'"):
            self.assertIn(line, tools, 'a line this test spells out')
        defaults = [kits.ant(p) for p in kits.DEFAULT_EXCLUDES]
        out = lambda sub: (sub in ('README.md', 'vk_prewarm.bin', 'vk_programs.bin', 'pc_build.tsv', 'thread_cuts.py') or sub.startswith('mod_ports/')
                           or bool(set(sub.split('/')[:-1]) & {'bin', 'obj', '__pycache__'}) or sub.split('/')[-1] == '.DS_Store' or any(e.match('x/' + sub) for e in defaults))
        games = sorted(p.name for p in (REPO / 'dm/games').iterdir() if (p / 'game.tsv').is_file())
        self.assertGreater(len(games), 200)
        for g in games:
            files = kits.walk(REPO, g)
            have = lambda *subs: {f'dm/games/{g}/{s}' for s in subs if s in files}
            self.assertEqual(set(kits.tools_files(REPO, g, 'bundled', r, files)), {f'dm/games/{g}/{s}' for s in files if not out(s)}, g)
            self.assertEqual(set(kits.tools_files(REPO, g, 'remote', r, files)), have('game.tsv', 'patches.py'), g)
            self.assertEqual(set(kits.tools_files(REPO, g, 'bundled', r, files, apk=False)), have('patches.py', 'patches.tsv'), g)
            self.assertEqual(set(kits.tools_files(REPO, g, 'remote', r, files, apk=False)), have('patches.py'), g)
            kit = kits.kit_files(REPO, g, r, files)
            self.assertEqual(set(kit), {f'{kits.KIT_GAMES}{g}/{s}' for s in files if not out(s) and not s.endswith('.py')}, g)
            # every file its patch tables name rides in the kit and a bundled tools.zip, with the bytes its row pins
            for n, h in (kits.table_files(files['patches.tsv'].read_text(encoding='utf-8')) if 'patches.tsv' in files else {}).items():
                self.assertIn(f'{kits.KIT_GAMES}{g}/{n}', kit, f'{g}: {n}')
                self.assertEqual(kits.sha(files[n].read_bytes()), h, f'{g}: {n}')


class Gradle(unittest.TestCase):
    def test_index_and_history_in_the_remote_apk(self):
        """The game index is NX_PROFILES' own rows (nxProfiles, the string BuildConfig.NX_PROFILES is made of) with real tabs and line ends, and a remote
        APK carries it, the manifest and the history in assets/kits/"""
        g = (REPO / 'android/app/build.gradle').read_text(encoding='utf-8')
        kits_part = kits.block(g, "tasks.register('nxKits')")
        self.assertIn(r'''def kitIndex = "# build kit index\tformat 1\tapp $nxVersion\n" + nxProfiles.replace('\\t', '\t').replace('\\n', '\n')''', g)
        self.assertIn(r"""buildConfigField 'String', 'NX_PROFILES', 'String.join("\\n", new String[] {' + nxProfiles.split(""", g)
        for line in ('new File(out, "kits-index-${nxVersion}.tsv").setText(kitIndex, \'UTF-8\')', "new File(baked, 'index.tsv').setText(kitIndex, 'UTF-8')",
                     "'history', new File(baked, 'history.tsv').path]", "notes.readLines('UTF-8').find { it.startsWith('version\\t') }.split('\\t')[1] : '1.0.0'", "inputs.property('index', kitIndex)"):
            self.assertIn(line, kits_part)


class AddedGames(unittest.TestCase):
    """kits.py build --add / --only of a game the release APK does not list (C4): nxKits makes its kit and its index row, which is its full NX_PROFILES row
    (build.gradle computes every column for each of nxGames), unless its profile has code"""

    def run_build(self, root, argv):
        ran = []
        real_run, real_repo = kits.subprocess.run, kits.REPO
        kits.subprocess.run = lambda cmd, **kw: ran.append(cmd) or unittest.mock.Mock(returncode=0)
        kits.REPO = root
        try:
            return kits.main(argv), ran
        finally:
            kits.subprocess.run, kits.REPO = real_run, real_repo

    def test_build(self):
        with tempfile.TemporaryDirectory() as d:
            t = Tree(d)
            t.profile(C, game_files(C))
            rc, ran = self.run_build(t.root, ['build', '--add', C, '--version', V])
            self.assertEqual(rc, 0)
            self.assertIn(f'-PnxGames={A},{B},{C}', ran[0], 'the release games and the added one')
            rc, ran = self.run_build(t.root, ['build', '--only', C, '--version', V])
            self.assertEqual((rc, ran[0][-1]), (0, f'-PnxGames={C}'), '--only takes a data-only game the release does not list')
            (t.root / 'dm/games' / C / 'patches.py').write_text('CUTS = {}\n')
            for argv in (['build', '--add', C], ['build', '--only', C]):
                with self.subTest(argv=argv):
                    rc, ran = self.run_build(t.root, argv + ['--version', V])
                    self.assertEqual((rc, ran), (1, []), 'refused before nxKits runs: no kit, no index row')
            with self.assertRaisesRegex(kits.Problem, 'has code'):
                kits.build(t.root, [A, C], V)
            rc, ran = self.run_build(t.root, ['build', '--add', '0100000000000E00', '--version', V])
            self.assertEqual((rc, ran), (1, []), 'no profile')

    def test_index_row_is_the_full_row(self):
        g = (REPO / 'android/app/build.gradle').read_text(encoding='utf-8')
        self.assertIn("def kitIndex = \"# build kit index\\tformat 1\\tapp $nxVersion\\n\" + nxProfiles.replace(", g, 'the index rows are nxProfiles\' own: every computed column')
        self.assertIn("androidThreadTuningOf(g), opModeOf(g), codeOf(g), ", g, 'op_mode and code follow android_thread_tuning (Profile 47, 48); later columns come after them')
        self.assertIn('''def codeOf = { String game -> new File(repo, "dm/games/$game/patches.py").isFile() ? '1' : '' }''', g)
        row = g.split('def nxProfiles =', 1)[1].split('g -> [', 1)[1].split('].join(', 1)[0]
        self.assertEqual([c.strip() for c in re.split(r',\s*(?![^()]*\))', row)].index('codeOf(g)'), kits.INDEX_CODE, 'kits.INDEX_CODE is the code column')
        java = (REPO / 'android/app/src/main/java/dev/peanuts/build/Kits.java').read_text(encoding='utf-8')
        self.assertIn(f'static final int CODE_COLUMN = {kits.INDEX_CODE};', java)
        # the columns the host writes into a game's code, which an unsigned kit's own row may not fill (Kits.unsignedRowProblem), where build.gradle has them
        cols = [c.strip() for c in re.split(r',\s*(?![^()]*\))', row)]
        writes = [cols.index(f) for f in ('fpsLockerPlanOf(g)', 'fpsPlan120Of(g)', 'aspectPlanOf(g)', 'ueMallocOf(g)', 'drsFloorOf(g)')]
        self.assertIn('static final int[] WRITES_COLUMNS = {' + ', '.join(map(str, writes)) + '};', java)
        self.assertIn('static final String[] WRITES_KEYS = {"fpslocker_plan", "fps_plan_120", "aspect_plan", "ue_malloc", "drs_floor"};', java)
        self.assertIn(f'static final int OPTIONS_COLUMN = {cols.index("optionsOf(g)")};', java)
        self.assertIn('([env, label, desc, mode, implies, needs, patches] + ', g, "an option's seventh field is its code words (Kits.unsignedRowProblem)")


class UnsignedKits(unittest.TestCase):
    """kits.py build --unsigned and install --unsigned (BUILD-KITS.md, "Unsigned kits"): a kit no manifest names, for a test of Allow unsigned build kits.
    Its files are nxKits' own; kit.tsv adds the version, the source and the game's index row the app reads (Kits.unsignedInfo); never code; install puts it
    into the phone's Download folder only, never into an app's files"""

    def run_main(self, root, argv):
        ran = []
        real_run, real_repo = kits.subprocess.run, kits.REPO
        kits.subprocess.run = lambda cmd, **kw: ran.append(cmd) or unittest.mock.Mock(returncode=0)
        kits.REPO = root
        try:
            return kits.main(argv), ran
        finally:
            kits.subprocess.run, kits.REPO = real_run, real_repo

    def test_unsigned_kit(self):
        files = in_kit(A, game_files(A))
        data, _, _ = kit_zip(A, files)
        row = f'{A}\tGame A00\t2\tunknown\t1 @1.0.0 main={0:032x}'
        out = kits.unsigned_kit(data, A, row, '1.2.0 unsigned', 'a test')
        self.assertNotEqual(sha(out), sha(data), 'not the signed kit: no manifest names it')
        with zipfile.ZipFile(io.BytesIO(out)) as z:
            got = {i.filename: z.read(i) for i in z.infolist()}
            self.assertEqual(z.comment, kits.KIT_COMMENT)
            self.assertTrue(all(i.date_time == kits.KIT_TIME for i in z.infolist()))
        self.assertEqual({n: b for n, b in got.items() if n != 'kit.tsv'}, files, 'the same files')
        tsv = got['kit.tsv'].decode()
        self.assertIn('version\t1.2.0 unsigned\n', tsv)
        self.assertIn('source\ta test\n', tsv)
        self.assertIn(f'index\t{row}\n', tsv)
        self.assertLess(tsv.index('index\t'), tsv.index('file\t'), 'before the file rows')
        self.assertEqual(kits.unsigned_kit(out, A, row, '1.2.0 unsigned', 'a test'), out, 'the same input makes the same bytes, no row twice')
        code, _, _ = kit_zip(A, dict(files, **{f'{kits.KIT_GAMES}{A}/patches.py': b'CUTS = {}\n'}))
        with self.assertRaisesRegex(kits.Problem, 'code'):
            kits.unsigned_kit(code, A)
        with self.assertRaisesRegex(kits.Problem, 'one line'):
            kits.unsigned_kit(data, A, version='a\nb')

    def test_build_unsigned(self):
        with tempfile.TemporaryDirectory() as d:
            t = Tree(d)
            t.build()
            rc, ran = self.run_main(t.root, ['build', '--unsigned', '--version', V])
            self.assertEqual((rc, ran), (1, []), 'names its games')
            rc, ran = self.run_main(t.root, ['build', '--unsigned', '--only', A, '--version', V])
            self.assertEqual((rc, ran[0][-1]), (0, f'-PnxGames={A}'))
            p = t.root / kits.UNSIGNED_DIR / f'kit-{A}-unsigned.zip'
            with zipfile.ZipFile(p) as z:
                tsv = z.read('kit.tsv').decode()
            self.assertIn('version\t1.0.0 unsigned\n', tsv)
            self.assertIn(f'source\t{kits.UNSIGNED_SOURCE}\n', tsv)
            self.assertIn(f'index\t{A}\tGame A00\t', tsv, 'the game\'s index row: the app adds a game it does not list from it')
            self.assertEqual(sorted(x.name for x in t.d.glob('kit-*.zip')), sorted(r['file'] for r in t.rows.values()), 'nxkits holds only the signed kits')
            self.assertEqual(kits.verify(t.root, t.d), [], 'verify of the release kits is untouched')
            (t.root / 'dm/games' / A / 'patches.py').write_text('CUTS = {}\n')
            rc, ran = self.run_main(t.root, ['build', '--unsigned', '--only', A, '--version', V])
            self.assertEqual((rc, ran), (1, []), 'a profile with code: refused before nxKits runs')

    def test_install_unsigned(self):
        with tempfile.TemporaryDirectory() as d:
            t = Tree(d)
            t.build()
            kits.make_unsigned(t.root, t.d, [A, B])
            calls = []

            def adb(serial, *args):
                calls.append(args)
                if args[:2] == ('shell', 'sha256sum'):
                    return sha((t.root / kits.UNSIGNED_DIR / args[2].rsplit('/', 1)[1]).read_bytes()) + '  ' + args[2] + '\n'
                return ''
            real = kits.adb
            kits.adb = adb
            try:
                self.assertIn('1 unsigned kits', kits.install_unsigned(t.root, 'SERIAL', [A]))
                with self.assertRaisesRegex(kits.Problem, 'no unsigned kit'):
                    kits.install_unsigned(t.root, 'SERIAL', [C])
            finally:
                kits.adb = real
            self.assertIn(('push', str(t.root / kits.UNSIGNED_DIR / f'kit-{A}-unsigned.zip'), f'/sdcard/Download/kit-{A}-unsigned.zip'), calls)
            self.assertFalse(any('run-as' in c or B in ' '.join(c) for c in calls), 'shared storage only, never an app\'s files; --only')
            self.assertTrue(any('MEDIA_SCANNER_SCAN_FILE' in ' '.join(c) for c in calls), 'the picker shows it')


class ReleaseProfiles(unittest.TestCase):
    def test_every_release_game_has_what_the_packer_reads(self):
        """game.tsv (a name and a build row) for every release game, and shader_map.tsv unless the profile says the game has no NVN shaders
        (pack_android.py no_nvn_shaders: a shader_note saying so, or a vk_capture.tsv or gl_capture.tsv)"""
        games = kits.release_games(REPO)
        self.assertEqual(sorted(games), sorted((REPO / 'peanuts/release-titles.txt').read_text(encoding='utf-8').split()))
        for g in games:
            d = REPO / 'dm/games' / g
            with self.subTest(game=g):
                self.assertTrue((d / 'game.tsv').is_file(), f'{g}: no game.tsv')
                rows = [line.split('\t') for line in (d / 'game.tsv').read_text(encoding='utf-8').splitlines()]
                self.assertTrue(any(c[0] == 'name' for c in rows), f'{g}: game.tsv has no name row')
                self.assertTrue(any(c[0] == 'build' for c in rows), f'{g}: game.tsv has no build row')
                note = ' '.join(c[1] for c in rows if c[0] == 'shader_note' and len(c) > 1).lower()
                if 'no nvn shaders' not in note and not any((d / f).is_file() for f in ('vk_capture.tsv', 'gl_capture.tsv')):
                    self.assertTrue((d / 'shader_map.tsv').is_file(), f'{g}: no shader_map.tsv')

    def test_notes_in_the_tree(self):
        """Every release game has versions, by the rule, with a digest at the newest; the history made of them reads as the app reads it"""
        for g in kits.release_games(REPO):
            with self.subTest(game=g):
                versions = kits.game_notes(REPO, g)
                self.assertTrue(versions, 'a release game without versions (kits.py next)')
                self.assertEqual(kits.check_steps(versions), [])
        text = kits.history_text(REPO)
        self.assertTrue(text.startswith(kits.HISTORY_HEAD + '\n'))
        for line in text.split('\n')[1:-1]:
            self.assertRegex(line, r'^(version\t[0-9A-F]{16}\t-\t[0-9.]+\t\d{4}-\d{2}-\d{2}\t[0-9.]+|note\t[0-9A-F]{16}\t-\t[0-9.]+\t[a-z]+\t[^\t]+\.(\t[A-Za-z0-9,-]*(\t[0-9,]+)?)?'
                                   r'|known\t[0-9A-F]{16}\t-\t-\t[^\t]+\.(\t[A-Za-z0-9,-]*(\t[0-9,]+)?)?)$')


class Notes(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.p = Path(self.tmp.name) / 'notes.tsv'

    def tearDown(self):
        self.tmp.cleanup()

    def read(self, text, mod=False):
        self.p.write_text(kits.NOTES_HEAD + '\n' + text, encoding='utf-8', newline='\n')
        return kits.kit_notes(self.p, mod)

    def test_rows(self):
        v = self.read('version\t1.1.0\t2026-12-01\t0.1.10\t' + 'a' * 64 + '\nabout\tFrom nxnative.\ngame\tBuilds version 1.1.0 too. At 60 fps.\tdavdxpx,igawa6\t12,34\nversion\t1.0.0\t2026-11-29\t0.1.9\nnew\tA.\n')
        self.assertEqual((v[0]['app'], v[0]['digest'], v[1]['digest']), ('0.1.10', 'a' * 64, ''))
        self.assertEqual(v[0]['notes'], [('about', 'From nxnative.', '', ''), ('game', 'Builds version 1.1.0 too. At 60 fps.', 'davdxpx,igawa6', '12,34')])
        self.assertEqual(self.read('version\t1.0.0\t2026-11-29\t2\nnot\tIts menus.\tdavdxpx\n', mod=True)[0]['needs'], 2, 'a mod kit: its port level')
        head = 'version\t1.0.0\t2026-11-29\t0.1.9\n'
        for bad in ('', head, 'new\tA.\n' + head, head + 'colour\tA.\n', head + 'new\tBetter \u2013 faster.\n', head + 'new\tNo full stop\n', head + 'new\tA.\tno login!\n', head + 'new\tA.\tigawa6\t#12\n',
                    head + 'new\tA.\tigawa6\t12\tmore\n', head + 'new\tA.\n' + head + 'new\tB.\n', head.replace('0.1.9', '0.1.9\tabc') + 'new\tA.\n', head.replace('1.0.0', '1.0') + 'new\tA.\n'):
            with self.assertRaises(kits.Problem, msg=bad):
                self.read(bad)

    def test_known_issues(self):
        text = 'known\tThe sound stays off after the background.\t\t\nknown\tA pile draws purple.\tigawa6\t12\nversion\t1.0.0\t2026-11-29\t0.1.9\nnew\tA.\n'
        self.assertEqual(self.read(text)[0]['notes'], [('new', 'A.', '', '')], 'known rows are no version\'s notes')
        self.assertEqual(kits.known_notes(self.p), [('The sound stays off after the background.', '', ''), ('A pile draws purple.', 'igawa6', '12')])
        head = 'version\t1.0.0\t2026-11-29\t0.1.9\nnew\tA.\n'
        for bad in (head + 'known\tBelow a version.\n', 'known\tNo full stop\n' + head, 'known\tA \u2013 B.\n' + head):
            with self.assertRaises(kits.Problem, msg=bad):
                self.read(bad)
        with self.assertRaises(kits.Problem):
            self.read('known\tA mod kit has none.\nversion\t1.0.0\t2026-11-29\t2\nnew\tA.\n', mod=True)

    def test_the_version_rule(self):
        def steps(*versions):
            return kits.check_steps([dict(version=v, notes=[(k, 'A.', '', '')]) for v, k in reversed(versions)])
        self.assertEqual(steps(('1.0.0', 'new'), ('1.0.1', 'fixed'), ('1.1.0', 'game'), ('1.1.1', 'shaders'), ('1.1.2', 'changed'), ('1.2.0', 'not'), ('2.0.0', 'not'), ('2.1.0', 'new'), ('3.0.0', 'fixed')), [])
        for bad in ((('1.1.0', 'new'),), (('1.0.0', 'new'), ('1.1.0', 'fixed')), (('1.0.0', 'new'), ('1.0.1', 'new')), (('1.0.0', 'new'), ('1.0.2', 'fixed')), (('1.0.0', 'new'), ('3.0.0', 'not'))):
            self.assertNotEqual(steps(*bad), [], bad)

    def test_a_draft(self):
        game = b'name\tX\nbuild\tv0\t1.0.0\tmain=00\n'
        more = game + b'build\tv65536\t1.1.0\tmain=11\n'
        for changed, old, new, want in ((['shader_map.tsv'], game, game, ('shaders', 'New shader list.')), (['pso_pairs.tsv'], game, game, ('shaders', 'New shader list.')),
                                        (['game.tsv', 'shader_map.tsv'], game, more, ('game', 'Builds version 1.1.0 too.')),
                                        (['game.tsv'], game, more + b'build\tv131072\t1.2.0\tmain=22\n', ('game', 'Builds versions 1.1.0 and 1.2.0 too.')),
                                        (['game.tsv'], more, game, ('not', 'Builds version 1.1.0 no more.')),
                                        (['game.tsv'], more, more + b'android_builds\tv65536\n', ('not', 'Builds version 1.0.0 no more.')),
                                        ([], game, game, ('fixed', 'Changes to how the game runs.')), (['smoke.tsv'], game, game + b'option\tX\n', ('fixed', 'Updated build files.'))):
            with self.subTest(want=want):
                self.assertEqual(kits.change(changed, old, new), want)
                self.assertEqual(kits.player_text(want[1]), '')

    def test_a_raised_baseline(self):
        game, more = b'name\tX\nbuild\tv0\t1.0.0\tmain=00\n', b'name\tX\nbuild\tv0\t1.0.0\tmain=00\nbuild\tv65536\t1.1.0\tmain=11\n'
        changed = ('changed', "Takes the app's newer defaults.")
        self.assertEqual(kits.player_text(changed[1]), '')
        for files, old, new, note, want in ((['game.tsv'], game, game + b'baseline\t2\n', ('fixed', 'Updated build files.'), [changed]),
                                            (['game.tsv'], game + b'baseline\t1\n', game + b'baseline\t3\n', ('fixed', 'Updated build files.'), [changed]),
                                            (['game.tsv'], game, more + b'baseline\t2\n', ('game', 'Builds version 1.1.0 too.'), [('game', 'Builds version 1.1.0 too.'), changed]),
                                            (['game.tsv'], game, game + b'option\tX\nbaseline\t2\n', ('fixed', 'Updated build files.'), [('fixed', 'Updated build files.'), changed]),
                                            (['game.tsv', 'shader_map.tsv'], game, game + b'baseline\t2\n', ('shaders', 'New shader list.'), [('shaders', 'New shader list.'), changed]),
                                            (['game.tsv'], game + b'baseline\t2\n', game + b'baseline\t1\n', ('fixed', 'Updated build files.'), [('fixed', 'Updated build files.')]),
                                            (['game.tsv'], game, game + b'# baseline\t2\n', ('fixed', 'Updated build files.'), [('fixed', 'Updated build files.')])):
            with self.subTest(new=new):
                self.assertEqual(kits.baseline_notes(A, files, old, new, note), want)
        with self.assertRaises(kits.Problem):
            kits.baseline_notes(A, ['game.tsv'], game, game + b'baseline\ttwo\n', ('fixed', 'Updated build files.'))

    def test_player_text(self):
        for bad in ('Faster shaders \u2013 and more.', 'Fixed!', 'No full stop', 'A \u00b7 B.', 'A - B.', ''):
            self.assertNotEqual(kits.player_text(bad), '', bad)
        self.assertEqual(kits.player_text('The water draws right again. So does the sky.'), '')


@unittest.skipUnless(shutil.which('git'), 'no git')
class Versions(unittest.TestCase):
    """kits.py next, history and published on a small tree with its own git"""

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.t = Tree(self.tmp.name)
        self.m = self.t.build()
        self.git('init', '-q')
        self.commit('release')

    def tearDown(self):
        self.tmp.cleanup()

    def git(self, *a):
        env = {k: v for k, v in os.environ.items() if not k.startswith('GIT_')}
        subprocess.run(['git', '-c', 'user.name=t', '-c', 'user.email=t@example.invalid', '-c', 'core.autocrlf=false', *a], cwd=self.t.root, check=True, capture_output=True, env=env)

    def commit(self, text, author='12+igawa6@users.noreply.github.com'):
        self.git('add', '-A')
        self.git('commit', '-qm', text, f'--author=x <{author}>')

    def change(self, files, text='A change (#12)', **kw):
        self.t.profile(A, {**self.t.files[A], **files})
        self.commit(text, **kw)

    def next(self):
        with unittest.mock.patch.object(kits.shutil, 'which', lambda x: None):   # no gh: logins from noreply addresses only
            return kits.next_versions(self.t.root, self.t.d, [A, B], date='2026-12-02')

    def test_nothing_changed(self):
        self.assertEqual(self.next(), [])
        self.change({f'{kits.KIT_GAMES}{A}/README.md': b'notes\nmore\n', f'{kits.KIT_GAMES}{A}/patches.py': b'# a cut\n'})
        self.assertEqual(self.next(), [], 'neither is in a kit')

    def test_a_game_version(self):
        self.change({f'{kits.KIT_GAMES}{A}/game.tsv': self.t.files[A][f'{kits.KIT_GAMES}{A}/game.tsv'] + b'build\tv65536\t1.1.0\tmain=11\n'},
                    'Version 1.1.0 (#12)\n\nCo-authored-by: y <davdxpx@users.noreply.github.com>', author='7+someone-else@users.noreply.github.com')
        self.change({f'{kits.KIT_GAMES}{A}/shader_map.tsv': b'k1\nk2\nk3\n'}, 'Its shaders (#13)', author='7+someone-else@users.noreply.github.com')
        self.assertEqual(self.next(), [f'{A} 1.1.0: Builds version 1.1.0 too. (someone-else, davdxpx)'])
        v = kits.game_notes(self.t.root, A)
        self.assertEqual([x['version'] for x in v], ['1.1.0', '1.0.0'])
        self.assertEqual((v[0]['date'], v[0]['app'], v[0]['digest'], v[0]['notes']), ('2026-12-02', V, '', [('game', 'Builds version 1.1.0 too.', 'someone-else,davdxpx', '12,13')]))
        self.assertEqual(self.next(), [], 'a version that is being written is left alone')

    def test_shaders_and_a_break(self):
        self.change({f'{kits.KIT_GAMES}{A}/shader_map.tsv': b'k1\nk2\nk3\n'})
        self.assertEqual(self.next(), [f'{A} 1.0.1: New shader list. (igawa6)'])
        self.commit('notes')
        self.change({f'{kits.KIT_GAMES}{A}/game.tsv': b'name\tGame\nbuild\tv1\t2.0.0\tmain=22\n'})
        self.assertEqual(self.next(), [f'{A} 2.0.0: Builds version 1.0.0 no more. (igawa6)'])
        self.assertEqual(kits.check_steps(kits.game_notes(self.t.root, A)), [])

    def test_a_failed_gh_call_gives_nothing(self):
        """gh api that fails (no network, no login, a commit GitHub does not know) gives no login and no pull request: stderr says so, and its error output
        never goes into the notes"""
        self.change({f'{kits.KIT_GAMES}{A}/shader_map.tsv': b'k1\nk2\nk3\n'}, 'A change without its number', author='x@example.invalid')
        run, err = subprocess.run, io.StringIO()

        def fake(args, **kw):
            if args[0] == 'gh':   # what gh prints for a commit GitHub does not know: the body on stdout, the error on stderr, exit 1
                return subprocess.CompletedProcess(args, 1, stdout='{"message":"Not Found","status":"404"}\n', stderr='gh: Not Found (HTTP 404)\n')
            return run(args, **kw)
        with unittest.mock.patch.object(kits.shutil, 'which', lambda x: 'gh'), unittest.mock.patch.object(kits.subprocess, 'run', fake), \
                unittest.mock.patch.object(kits.sys, 'stderr', err):
            out = kits.next_versions(self.t.root, self.t.d, [A, B], date='2026-12-02')
        self.assertEqual(out, [f'{A} 1.0.1: New shader list. (no author found)'])
        self.assertEqual([n[2:] for n in kits.game_notes(self.t.root, A)[0]['notes']], [('', '')], 'no login, no pull request')
        self.assertIn('kits.py: gh api repos/{owner}/{repo}/commits/', err.getvalue())
        self.assertIn('failed (gh: Not Found (HTTP 404)): nothing from GitHub for it', err.getvalue())
        self.assertIn('has no known GitHub login: add it by hand', err.getvalue())
        self.assertNotIn('Not Found', (self.t.root / kits.GAME_NOTES / f'{A}.tsv').read_text(encoding='utf-8'))

    def test_a_delta_manifest(self):
        text = delta().format_manifest('0123456789ab', A, '456789abcdef', {'0000000000000001': '00000000000000aa'}).encode()
        self.change({f'{kits.KIT_GAMES}{A}/{kits.DELTA}': text}, 'Shader delta manifest (#14)')
        self.assertEqual(self.next(), [f'{A} 1.0.1: {kits.DELTA_TEXT} (igawa6)'])
        self.assertEqual(kits.game_notes(self.t.root, A)[0]['notes'], [('shaders', kits.DELTA_TEXT, 'igawa6', '14')])

    def test_a_delta_manifest_of_a_game_the_apk_does_not_list(self):
        # a data-only game a signed index adds (C4): next drafts the same shaders version for it
        t = self.t
        t.profile(C, game_files(C))
        t.kit(C)
        t.notes(C, FIRST)
        t.manifest()
        kits.stamp(t.root, t.d)
        self.commit('A game the index adds (#13)')
        text = delta().format_manifest('0123456789ab', C, '456789abcdef', {'0000000000000001': '00000000000000aa'}).encode()
        t.profile(C, {**t.files[C], f'{kits.KIT_GAMES}{C}/{kits.DELTA}': text})
        self.commit('Shader delta manifest (#14)')
        with unittest.mock.patch.object(kits.shutil, 'which', lambda x: None):
            self.assertEqual(kits.next_versions(t.root, t.d, [C], date='2026-12-02'), [f'{C} 1.0.1: {kits.DELTA_TEXT} (igawa6)'])

    def test_only_the_play_files(self):
        (self.t.d / self.t.rows[A]['file']).unlink()
        self.t.kit(A, files=in_kit(A, {**self.t.files[A], f'profiles/{A}.seed': b'T' * 16}))
        self.t.manifest()
        self.assertEqual(self.next(), [f'{A} 1.0.1: Changes to how the game runs. (no author found)'])

    def test_a_raised_baseline(self):
        self.change({f'{kits.KIT_GAMES}{A}/game.tsv': self.t.files[A][f'{kits.KIT_GAMES}{A}/game.tsv'] + b'baseline\t1\n'}, 'Takes epoch 1 (#14)')
        self.assertEqual(self.next(), [f"{A} 1.0.1: Takes the app's newer defaults. (igawa6)"])
        self.assertEqual(kits.game_notes(self.t.root, A)[0]['notes'], [('changed', "Takes the app's newer defaults.", 'igawa6', '14')])

    def test_a_new_game(self):
        (self.t.root / kits.GAME_NOTES / f'{B}.tsv').unlink()
        self.commit('without notes')
        self.assertEqual(self.next(), [f'{B} 1.0.0: Builds version 1.0.0. (igawa6)'])

    def test_known_in_the_history(self):
        p = self.t.root / kits.GAME_NOTES / f'{A}.tsv'
        p.write_text(p.read_text(encoding='utf-8').replace(kits.NOTES_HEAD + '\n', kits.NOTES_HEAD + '\nknown\tThe sky flickers at dusk.\tigawa6\n'), encoding='utf-8', newline='\n')
        h = kits.history_text(self.t.root, [A]).split('\n')
        self.assertEqual(h[1], f'known\t{A}\t-\t-\tThe sky flickers at dusk.\tigawa6', 'first, with no version: an older app leaves it out')
        self.assertTrue(h[2].startswith(f'version\t{A}\t-\t'))

    def test_history(self):
        self.t.notes(A, ('1.0.1', '2026-12-01', [('about', 'From nxnative.'), ('fixed', 'The sky is right.', 'igawa6', '12')]), FIRST)
        self.assertEqual(kits.history_text(self.t.root, [A]), f'{kits.HISTORY_HEAD}\nversion\t{A}\t-\t1.0.1\t2026-12-01\t{V}\nnote\t{A}\t-\t1.0.1\tabout\tFrom nxnative.\n'
                         f'note\t{A}\t-\t1.0.1\tfixed\tThe sky is right.\tigawa6\t12\nversion\t{A}\t-\t1.0.0\t2026-11-29\t{V}\nnote\t{A}\t-\t1.0.0\tnew\tBuilds version 1.0.0.\tigawa6\n')

    def test_a_published_version_never_changes(self):
        old = self.t.d / 'old.tsv'
        old.write_bytes(self.m.read_bytes())
        self.assertEqual(kits.published(self.m, [old], repo=self.t.root), [])
        self.t.kit(A, files=in_kit(A, {**self.t.files[A], f'profiles/{A}.seed': b'T' * 16}))
        self.assertIn('1.0.0 is published with another kit', kits.published(self.t.manifest(), [old], repo=self.t.root)[0])
        self.t.kit(A, version='1.0.1', files=in_kit(A, {**self.t.files[A], f'profiles/{A}.seed': b'T' * 16}))
        self.assertEqual(kits.published(self.t.manifest(), [old], repo=self.t.root), [])

    def change_a(self):
        files = dict(self.t.files[A])
        files[f'{kits.KIT_GAMES}{A}/game.tsv'] += b'build\tv65536\t1.1.0\tmain=11\n'
        self.t.profile(A, files)
        self.old = {g: dict(r) for g, r in self.t.rows.items()}
        (self.t.d / self.t.rows[A]['file']).unlink()   # nxKits empties its folder first
        self.t.kit(A, version='1.1.0')
        return self.t.manifest()

    def test_merge(self):
        published = self.t.manifest(name='published.tsv')
        m = self.change_a()
        merged = kits.merge(published, m, [A])
        head, rows = kits.read_manifest(m)
        self.assertTrue(merged.startswith(head['line'] + '\n'))
        self.assertIn('\t'.join([A, '1.1.0', self.t.rows[A]['file']]), merged)
        self.assertIn('\t'.join([B, '1.0.0', self.old[B]['file']]), merged)

    def test_merge_index(self):
        published = self.t.index()
        (self.t.d / 'published-index.tsv').write_bytes(published.read_bytes())
        new = self.t.index(rows=[f'{A}\tGame A\t3\tunknown\t1 @1.0.0 main=00;2 @1.1.0 main=11', f'{B}\tGame B changed\t2\tunknown\t1 @1.0.0 main=00'])
        head = f'# build kit index\tformat 1\tapp {V}'
        self.assertEqual(kits.merge(self.t.d / 'published-index.tsv', new, [A]),
                         f'{head}\n{A}\tGame A\t3\tunknown\t1 @1.0.0 main=00;2 @1.1.0 main=11\n{B}\tGame {B[-3:]}\t2\tunknown\t1 @1.0.0 main={0:032x}\t\tplayable\n')
        self.assertEqual(kits.merge(None, new, [A]), f'{head}\n{A}\tGame A\t3\tunknown\t1 @1.0.0 main=00;2 @1.1.0 main=11\n', 'none published: only the fixed games\' rows')


@unittest.skipUnless(shutil.which('openssl'), 'no openssl')
class Signing(unittest.TestCase):
    def test_keygen_and_sign(self):
        with tempfile.TemporaryDirectory() as d:
            repo, key = Path(d) / 'repo', Path(d) / 'kits.pem'
            repo.mkdir()
            with self.assertRaises(kits.Problem):
                kits.keygen(repo, repo / 'inside.pem')
            self.assertTrue(kits.keygen(repo, key).is_file() and key.is_file())
            with self.assertRaises(kits.Problem):
                kits.keygen(repo, key)
            f = repo / 'kits-0.1.10.tsv'
            f.write_bytes(b'# build kits\tformat 1\tapp 0.1.10\n')
            self.assertEqual(kits.sign(repo, key, [f]), 1)
            self.assertTrue(Path(f'{f}.sig').is_file())
            other = Path(d) / 'other'
            kits.keygen(other, Path(d) / 'other.pem')
            with self.assertRaises(kits.Problem):
                kits.sign(other, key, [f])   # another repository's public key: not the pair
            self.assertFalse(Path(f'{f}.sig').exists(), 'a signature that does not check is not left')


class Diff(unittest.TestCase):
    def test_classes_and_files(self):
        with tempfile.TemporaryDirectory() as d:
            t = Tree(d, games=(A, B, C))
            t.build()
            old = t.manifest(name='old.tsv')
            files = in_kit(A, t.files[A])
            t.kit(A, version='1.0.1', files={**files, f'{kits.KIT_GAMES}{A}/shader_map.tsv': b'k3\n', f'{kits.KIT_GAMES}{A}/extra.tsv': b'#\n'})
            t.kit(B, version='1.0.1', files={**in_kit(B, t.files[B]), f'profiles/{B}.seed': b'T' * 16})
            del t.rows[C]
            t.kit('0100000000000D00', files=in_kit(A, t.files[A]))
            new = t.manifest(name='new.tsv')
            out = kits.diff(t.root, old, new)
            self.assertEqual([line.split()[:2] for line in out[:4]], [[A, 'build'], [B, 'play'], [C, 'gone'], ['0100000000000D00', 'new']])
            self.assertIn('1.0.0 to 1.0.1', out[0])
            self.assertEqual(out[-1], '1 play only, 1 build, 1 new, 1 gone')
            out = kits.diff(t.root, old, new, [t.d])
            self.assertEqual(out[1:3], [f'    added    {kits.KIT_GAMES}{A}/extra.tsv', f'    changed  {kits.KIT_GAMES}{A}/shader_map.tsv'])
            self.assertEqual(out[4], f'    changed  profiles/{B}.seed')


class Install(unittest.TestCase):
    def test_test_app_only(self):
        with tempfile.TemporaryDirectory() as d:
            t = Tree(d)
            m = t.build()
            calls = []

            def adb(serial, *args):
                calls.append((serial,) + args)
                if args[:2] == ('shell', 'dumpsys'):
                    return f'  versionName={self.version}\n'
                if args[-2:-1] == ('sha256sum',):
                    name = args[-1].rsplit('/', 1)[1]
                    index = t.d / f'kits-index-{V}.tsv'
                    return (sha(m.read_bytes()) if name == 'manifest.tsv' else sha(index.read_bytes()) if name == 'index.tsv' else name[:-4]) + '  ' + args[-1] + '\n'
                return ''
            real = kits.adb
            kits.adb = adb
            try:
                self.version = V
                self.assertIn('1 kits', kits.install(t.root, t.d, 'SERIAL', [A]))
                self.version = '9.9'
                with self.assertRaises(kits.Problem):
                    kits.install(t.root, t.d, 'SERIAL')
            finally:
                kits.adb = real
            self.assertTrue(all(c[0] == 'SERIAL' for c in calls))
            self.assertFalse(any('dev.nxnative.android.peanuts' in c for c in calls), 'never the release app')
            runas = [c for c in calls if 'run-as' in c]
            self.assertTrue(runas and all(c[c.index('run-as') + 1] == kits.TEST_APP for c in runas))
            self.assertIn(('SERIAL', 'shell', 'run-as', kits.TEST_APP, 'cp', f'/data/local/tmp/pn-{t.rows[A]["sha256"]}.zip', f'files/peanuts/kits/{t.rows[A]["sha256"]}.zip'), calls)
            self.assertIn(('SERIAL', 'shell', 'run-as', kits.TEST_APP, 'cp', '/data/local/tmp/pn-manifest.tsv', 'files/peanuts/kits/manifest.tsv'), calls)
            self.assertFalse(any(t.rows[B]['sha256'] in ' '.join(c) for c in calls), '--only puts that game\'s kit only')
            self.assertIn(('SERIAL', 'shell', 'run-as', kits.TEST_APP, 'cp', '/data/local/tmp/pn-index.tsv', 'files/peanuts/kits/index.tsv'), calls,
                          'and the game index, where Kits.refresh keeps a signed one: the games it adds (C4) show from the next start')

    def test_another_test_app(self):
        """--app: a test app of another package (-PnxAppId), never the Peanuts Native app"""
        with tempfile.TemporaryDirectory() as d:
            t = Tree(d)
            t.build()
            for app in (kits.RELEASE_APP, 'com.example.app', 'dev.nxnative.android.'):
                with self.subTest(app=app), self.assertRaisesRegex(kits.Problem, 'test app only'):
                    kits.install(t.root, t.d, 'SERIAL', app=app)
            calls = []
            real = kits.adb
            kits.adb = lambda serial, *args: calls.append(args) or ('versionName=0.0\n' if 'dumpsys' in args else '')
            try:
                with self.assertRaisesRegex(kits.Problem, 'the test app is 0.0'):
                    kits.install(t.root, t.d, 'SERIAL', app='dev.nxnative.android.peanutsdev')
            finally:
                kits.adb = real
            self.assertEqual(calls, [('shell', 'dumpsys', 'package', 'dev.nxnative.android.peanutsdev')])


FAKE_GH = r'''#!/bin/sh
echo "gh $*" >> "$FAKE_GH/log"
case "$1 $2" in
"release view")
    [ -d "$FAKE_GH/assets" ] || exit 1
    case " $* " in *" --json "*) ls "$FAKE_GH/assets" ;; esac ;;
"release download")
    p='' d=''
    while [ $# -gt 0 ]; do case $1 in --pattern) p=$2; shift ;; --dir) d=$2; shift ;; esac; shift; done
    mkdir -p "$d" && cp "$FAKE_GH/assets/$p" "$d/" ;;
*) echo "fake gh: not in a dry run: $*" >&2; exit 3 ;;
esac
'''


@unittest.skipUnless(shutil.which('sh') and shutil.which('git'), 'no sh or git')
class ReleaseDryRun(unittest.TestCase):
    """release-kits.sh --dry-run in a small repository (its own git, a tag v<version>-1) with a stand-in gh that answers reads and fails on any write"""

    SCRIPTS = ('peanuts/scripts/kits.py', 'peanuts/scripts/release-kits.sh', 'dm/games/game.py', 'dm/gfx/tools/dmsh_chain.py')   # and the readers of a kit's shader inputs

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        root = Path(self.tmp.name) / 'repo'
        self.t = Tree(root)
        for f in self.SCRIPTS:
            (root / f).parent.mkdir(parents=True, exist_ok=True)
            shutil.copy(REPO / f, root / f)
        (root / '.gitignore').write_text('android/app/build/\n')
        self.m = self.t.build()
        self.git('init', '-q')
        self.git('add', '-A')
        self.git('commit', '-qm', 'release')
        self.git('tag', f'v{V}-1')
        self.bin = Path(self.tmp.name) / 'bin'
        self.bin.mkdir()
        (self.bin / 'gh').write_text(FAKE_GH, newline='\n')
        (self.bin / 'python3').write_text(f'#!/bin/sh\nexec "{Path(sys.executable).as_posix()}" "$@"\n', newline='\n')
        for f in self.bin.iterdir():
            f.chmod(0o755)
        self.gh = Path(self.tmp.name) / 'gh'
        self.gh.mkdir()

    def tearDown(self):
        self.tmp.cleanup()

    def git(self, *a):
        subprocess.run(['git', '-c', 'user.name=t', '-c', 'user.email=t@example.invalid', '-c', 'core.autocrlf=false', *a], cwd=self.t.root, check=True, capture_output=True)

    def online(self, names):
        """The kits release with these assets, copied from the tree's kits folder or the given bytes"""
        (self.gh / 'assets').mkdir(exist_ok=True)
        for name, data in names.items():
            (self.gh / 'assets' / name).write_bytes(data if data is not None else (self.t.d / name).read_bytes())

    def run_script(self, *args, dry=True, key=None, version=V):
        env = dict(os.environ, PATH=str(self.bin) + os.pathsep + os.environ.get('PATH', ''), FAKE_GH=self.gh.as_posix(), PN_KITS_REPO='owner/kits')
        env.pop('PN_KITS_KEY', None)
        if key:
            env['PN_KITS_KEY'] = str(key)
        r = subprocess.run(['sh', 'peanuts/scripts/release-kits.sh', version, *(['--dry-run'] if dry else []), *args], cwd=self.t.root, env=env, capture_output=True, text=True)
        log = (self.gh / 'log').read_text() if (self.gh / 'log').is_file() else ''
        self.assertNotRegex(log, r'gh release (upload|create|delete-asset)', 'a dry run writes nothing to the release')
        return r

    def test_first_publish(self):
        r = self.run_script()
        self.assertEqual(r.returncode, 0, r.stderr)
        for g in (A, B):
            self.assertIn(f'would run: gh release upload kits android/app/build/nxkits/{self.t.rows[g]["file"]} --repo owner/kits', r.stdout)
        self.assertIn('would run: gh release create kits --repo owner/kits --prerelease', r.stdout)
        self.assertRegex(r.stdout, rf'would run: gh release upload kits \S+/kits-{V}\.tsv \S+/kits-{V}\.tsv\.sig --repo owner/kits --clobber')
        self.assertRegex(r.stdout, rf'would run: gh release upload kits \S+/kits-index-{V}\.tsv \S+/kits-index-{V}\.tsv\.sig --repo owner/kits --clobber')
        self.assertRegex(r.stdout, r'would run: gh release upload kits \S+/kits-history\.tsv \S+/kits-history\.tsv\.sig --repo owner/kits --clobber')
        self.assertIn('2 uploaded', r.stdout)

    def test_a_line_of_its_own(self):
        """From 0.2.0 a version's kits go to its line's release (kits-0.2, what Kits.tag reads); 0.1.x keeps the kits release (test_first_publish)"""
        root = Path(self.tmp.name) / 'line'
        self.t = Tree(root, version='0.2.0')
        for f in self.SCRIPTS:
            (root / f).parent.mkdir(parents=True, exist_ok=True)
            shutil.copy(REPO / f, root / f)
        (root / '.gitignore').write_text('android/app/build/\n')
        self.t.build()
        self.git('init', '-q')
        self.git('add', '-A')
        self.git('commit', '-qm', 'release')
        self.git('tag', 'v0.2.0-1')
        r = self.run_script(version='0.2.0')
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn('would run: gh release create kits-0.2 --repo owner/kits --prerelease --title Build kits 0.2', r.stdout)
        self.assertRegex(r.stdout, r'would run: gh release upload kits-0\.2 \S+/kits-0\.2\.0\.tsv \S+/kits-0\.2\.0\.tsv\.sig --repo owner/kits --clobber')
        self.assertNotRegex(r.stdout, r'gh release \S+ kits ', 'nothing of 0.2.0 goes to the release of 0.1.x')
        self.assertIn('gh release view kits-0.2 --repo owner/kits', (self.gh / 'log').read_text())

    def test_the_tag_of_a_version(self):
        """kits.py tag and Kits.tag (KitsJvmTest) name the same release for a version"""
        for v, tag in (('0.1.11', 'kits'), ('0.1.11.1', 'kits'), ('0.1-bringup', 'kits'), ('', 'kits'), ('0.2.0', 'kits-0.2'), ('0.2.3-test', 'kits-0.2'), ('1.0.0', 'kits-1.0'), ('0.99999999999.0', 'kits')):
            self.assertEqual(kits.release_tag(v), tag, v)

    def test_a_stale_version_stops_before_anything(self):
        files = dict(self.t.files[A], **{f'{kits.KIT_GAMES}{A}/shader_map.tsv': b'k9\n'})
        self.t.profile(A, files)
        self.git('commit', '-qam', 'a new table')
        (self.t.d / self.t.rows[A]['file']).unlink()
        self.t.kit(A)
        self.t.manifest()
        r = self.run_script()
        self.assertNotEqual(r.returncode, 0)
        self.assertIn('kits.py next', r.stderr)
        self.assertNotIn('would run', r.stdout)

    def test_broken_kit_stops_before_anything(self):
        (self.t.d / self.t.rows[A]['file']).write_bytes(b'broken')
        r = self.run_script()
        self.assertNotEqual(r.returncode, 0)
        self.assertNotIn('would run', r.stdout)

    def test_profiles_must_be_committed(self):
        (self.t.root / f'dm/games/{A}/README.md').write_text('notes changed\n')   # in neither tools.zip nor the kit, so verify passes
        r = self.run_script()
        self.assertNotEqual(r.returncode, 0)
        self.assertIn('is not as committed', r.stderr)
        self.assertIn(f'dm/games/{A}/README.md', r.stderr)

    def test_mods_catalogue_must_be_committed(self):
        """--mods publishes the catalogue's entry rows (kits.py mods build reads peanuts/catalog), so an entry must be as committed, as a recipe must"""
        entry = self.t.root / 'peanuts/catalog/0100152000022000/example.tsv'
        entry.parent.mkdir(parents=True)
        entry.write_text('\n'.join([kits.CATALOG_HEAD, 'name\tExample kart', 'by\tExample author', 'license\tdownload-install',
                                    'source\tpage\thttps://example.org/files/kart', 'status\t1.0.0\t4.0.1\tuntested\t2026-12-11\t-\t-']) + '\n', newline='\n')
        r = self.run_script('--mods', version='')
        self.assertNotEqual(r.returncode, 0)
        self.assertIn('or the catalogue, are not as committed', r.stderr)
        self.assertIn('peanuts/catalog/0100152000022000/example.tsv', r.stderr)
        self.assertNotIn('would run', r.stdout)

    def published(self):
        old = {g: dict(r) for g, r in self.t.rows.items()}
        self.online({r['file']: None for r in old.values()} | {f'kits-{V}.tsv': None, 'kits-history.tsv': kits.history_text(self.t.root).encode()})
        files = dict(self.t.files[A], **{f'{kits.KIT_GAMES}{A}/shader_map.tsv': b'k1\nk2\nk3\n'})
        self.t.profile(A, files)
        (self.t.d / old[A]['file']).unlink()
        self.t.kit(A, version='1.0.1')
        self.t.manifest()
        self.t.notes(A, ('1.0.1', '2026-12-01', [('shaders', 'New shader list.')]), FIRST)
        kits.stamp(self.t.root, self.t.d, again=True)
        self.git('commit', '-qam', 'a fix of the table')
        return old

    def test_fix(self):
        old = self.published()
        r = self.run_script()
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn(f'would run: gh release upload kits android/app/build/nxkits/{self.t.rows[A]["file"]}', r.stdout)
        self.assertNotIn(f'upload kits android/app/build/nxkits/{old[B]["file"]}', r.stdout, 'an unchanged kit is not uploaded again')
        self.assertIn('1 uploaded', r.stdout)

    def test_fix_of_a_hotfix_tagged_without_the_dash(self):
        """A hotfix release may be tagged v<version> (v0.1.11.1): a fix compares with that tag"""
        self.git('tag', f'v{V}', f'v{V}-1')
        self.git('tag', '-d', f'v{V}-1')
        self.published()
        r = self.run_script()
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertNotIn('no tag', r.stderr)
        self.assertIn('1 uploaded', r.stdout)

    def test_fix_of_a_version_tagged_again(self):
        """A version tagged again for a re-release (v0.2.0-2 on a later commit): a fix compares with the highest -N, numerically (-10 above -9)"""
        (self.t.root / 'dm/tools/tool.py').write_text('# a tool the re-release brought\n')
        self.git('add', '-A')
        self.git('commit', '-qm', 'the re-release')
        self.git('tag', f'v{V}-10')
        self.git('tag', f'v{V}-9', f'v{V}-1')
        self.published()
        r = self.run_script()
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertNotIn('dm/tools/tool.py', r.stderr)
        self.assertIn('1 uploaded', r.stdout)

    def test_fix_outside_the_profiles(self):
        self.published()
        (self.t.root / 'dm/tools/tool.py').write_text('# a tool\n')
        self.git('add', '-A')
        self.git('commit', '-qm', 'a tool')
        r = self.run_script()
        self.assertNotEqual(r.returncode, 0)
        self.assertIn('dm/tools/tool.py', r.stderr)
        self.assertEqual(self.run_script('--allow').returncode, 0)

    def test_a_publish_needs_the_key(self):
        r = self.run_script(dry=False)
        self.assertNotEqual(r.returncode, 0)
        self.assertIn('PN_KITS_KEY', r.stderr)
        self.assertIn('would sign with PN_KITS_KEY', self.run_script().stdout, 'a dry run without it says what it would sign')

    @unittest.skipUnless(shutil.which('openssl'), 'no openssl')
    def test_signed_with_the_key(self):
        key = Path(self.tmp.name) / 'kits.pem'
        kits.keygen(self.t.root, key)
        r = self.run_script(key=key)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn('signed 3 files', r.stdout)
        self.assertRegex(r.stdout, rf'would run: gh release upload kits \S+/kits-{V}\.tsv \S+/kits-{V}\.tsv\.sig')
        stranger = Path(self.tmp.name) / 'other'
        kits.keygen(stranger, Path(self.tmp.name) / 'other.pem')   # another repository's key: not the pair of this tree's public key
        r = self.run_script(key=Path(self.tmp.name) / 'other.pem')
        self.assertNotEqual(r.returncode, 0)
        self.assertIn('not its pair', r.stderr)
        self.assertNotIn('would run: gh release upload', r.stdout, 'a key that is not the pair stops before anything is uploaded')

    def test_fix_that_changes_code(self):
        self.published()
        (self.t.root / f'dm/games/{A}/patches.py').write_text('# a new cut\n')
        self.git('add', '-A')
        self.git('commit', '-qm', 'a cut')
        r = self.run_script('--only', A)
        self.assertNotEqual(r.returncode, 0)
        self.assertIn(f'dm/games/{A}/patches.py', r.stderr)
        self.assertIn('only an app release brings', r.stderr)

    def test_only(self):
        r = self.run_script('--only', A)
        self.assertNotEqual(r.returncode, 0, 'the first publish of a version takes every game')
        self.assertIn('first publish', r.stderr)
        self.published()
        r = self.run_script('--only', A)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn('1 uploaded', r.stdout)
        self.assertRegex(r.stdout, rf'would run: gh release upload kits \S+/kits-index-{V}\.tsv')
        self.online({f'kits-index-{V}.tsv': (self.t.d / f'kits-index-{V}.tsv').read_bytes()})
        r = self.run_script('--only', A)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn(f'--pattern kits-index-{V}.tsv', (self.gh / 'log').read_text(), 'a published index is the base of a fix\'s')

    def test_every_published_version_stays(self):
        self.published()
        extra = f'version\t{C}\t-\t1.0.0\t2026-11-29\t{V}\n'
        (self.gh / 'assets/kits-history.tsv').write_bytes(kits.history_text(self.t.root).encode() + extra.encode())
        r = self.run_script()
        self.assertNotEqual(r.returncode, 0)
        self.assertIn(C, r.stderr)

    def test_a_published_version_with_another_kit(self):
        self.published()
        self.online({f'kits-{V}.tsv': None})   # 1.0.1 is out, and then the kit changes once more under the same number
        files = dict(self.t.files[A], **{f'{kits.KIT_GAMES}{A}/shader_map.tsv': b'k7\n'})
        self.t.profile(A, files)
        (self.t.d / self.t.rows[A]['file']).unlink()
        self.t.kit(A, version='1.0.1')
        self.t.manifest()
        kits.stamp(self.t.root, self.t.d, again=True)
        self.git('commit', '-qam', 'once more')
        r = self.run_script()
        self.assertNotEqual(r.returncode, 0)
        self.assertIn('1.0.1 is published with another kit', r.stderr)
        self.assertNotIn('would run', r.stdout)

    def test_prune(self):
        """Kits that no manifest of the last three versions names go; this version's manifest counts, and so do the two before it"""
        self.online({r['file']: None for r in self.t.rows.values()})
        gone, kept = f'kit-{C}-{"a" * 12}.zip', f'kit-{C}-{"b" * 12}.zip'
        row = lambda f: f'{C}\t1.0.0\t{f}\t9\t{"0" * 64}\t{"1" * 64}\t{"2" * 64}\n'
        for v, f in (('0.1.7', gone), ('0.1.8', kept), ('0.1.9', kept)):
            self.online({f'kits-{v}.tsv': f'# build kits\tformat 1\tapp {v}\tcommit 0\n{row(f)}'.encode(), f: b'old kit'})
        r = self.run_script()
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn(f'would run: gh release delete-asset kits {gone} --repo owner/kits -y', r.stdout)
        self.assertNotIn(f'delete-asset kits {kept}', r.stdout)
        self.assertIn('1 old ones deleted', r.stdout)

    def test_prune_counts_a_hotfix_as_a_version(self):
        """0.1.9 and 0.1.9.1 are two of the last three versions: 0.1.8's kit goes, both of theirs stay"""
        self.online({r['file']: None for r in self.t.rows.values()})
        gone, k9, k91 = (f'kit-{C}-{c * 12}.zip' for c in 'abc')
        row = lambda f: f'{C}\t1.0.0\t{f}\t9\t{"0" * 64}\t{"1" * 64}\t{"2" * 64}\n'
        for v, f in (('0.1.8', gone), ('0.1.9', k9), ('0.1.9.1', k91)):
            self.online({f'kits-{v}.tsv': f'# build kits\tformat 1\tapp {v}\tcommit 0\n{row(f)}'.encode(), f: b'old kit'})
        r = self.run_script()
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn(f'would run: gh release delete-asset kits {gone} --repo owner/kits -y', r.stdout)
        for kept in (k9, k91):
            self.assertNotIn(f'delete-asset kits {kept}', r.stdout)

    def test_hotfix_publishes_its_own_manifest(self):
        """A hotfix app (0.1.10.1) asks for kits-0.1.10.1.tsv: its first publish writes that manifest and index, the kits 0.1.10 published already stay"""
        self.online({r['file']: None for r in self.t.rows.values()} | {f'kits-{V}.tsv': None, f'kits-index-{V}.tsv': None})
        for f in (f'kits-{V}.tsv', f'kits-index-{V}.tsv'):
            (self.t.d / f).unlink()   # kits.py build leaves one version's manifest in the build folder
        self.t.version = H = f'{V}.1'
        self.t.manifest()
        self.t.index()
        (self.t.root / 'peanuts/VERSION').write_text(H + '\n')
        self.git('commit', '-qam', 'hotfix')
        self.git('tag', f'v{H}')
        r = self.run_script(version=H)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertRegex(r.stdout, rf'would run: gh release upload kits \S+/kits-{re.escape(H)}\.tsv \S+/kits-{re.escape(H)}\.tsv\.sig')
        self.assertRegex(r.stdout, rf'would run: gh release upload kits \S+/kits-index-{re.escape(H)}\.tsv \S+/kits-index-{re.escape(H)}\.tsv\.sig')
        self.assertIn('0 uploaded', r.stdout, 'the kits are the release\'s already')
        self.assertNotIn('delete-asset', r.stdout)


class RepoFirstVersions(unittest.TestCase):
    def test_every_rule_and_row_the_reader_takes_has_a_first_version(self):
        """A new patch rule or row the reader takes needs its first-versions.tsv row, or the release kit check refuses it"""
        import inspect
        firsts = kits.read_firsts(REPO) if inspect.signature(kits.read_firsts).parameters else kits.read_firsts()
        self.assertEqual(sorted(set(kits.reader_knows(REPO)) - set(firsts)), [])


if __name__ == '__main__':
    unittest.main()
