"""The Android shader library's delta update (peanuts-docs/development/android/SHADERS.md#delta-updates): vk_android_delta.py's entry hash, manifest and ABI digest, the profiles' committed
manifests (hashes only: the leak check), and the launcher's side of it on the JVM (ShaderLibs.java with android/app/src/jvmtest's ShaderLibsJvmTest: which older library
plays while the update runs, how many shaders an update translates). The libraries here are small ones written with the header layout of dmsh_abi_vk.h. No game files;
the JVM part is skipped without a JDK. The whole delta (a version A library upgraded to B, byte-identical to a full B build) is the Mac simulation in SHADERS.md."""
import ast
import collections
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path
from typing import Any   # PEANUTS(upstream-candidate): exec populates this fixture namespace with functions.

REPO = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(REPO / 'dm/gfx/tools'))
import vk_android_delta as delta   # noqa: E402

try: from compression import zstd
except ImportError:
    try: from backports import zstd   # pyright: ignore[reportMissingImports]
    except ImportError: zstd = None

SRC = REPO / 'android/app/src/main/java/dev/nxnative/android/ShaderLibs.java'
TEST = REPO / 'android/app/src/jvmtest/java/dev/nxnative/android/ShaderLibsJvmTest.java'
VK = delta.VK
GAME = '040074A01BF12000'


def spirv(n, seed):   # a SPIR-V-looking module of n words
    return struct.pack('<5I', 0x07230203, 0x00010300, 0, 8, 0) + bytes((seed * 7 + i) & 0xff for i in range(4 * n - 20))


def entry(key, stage=4, nmods=1, nb=1, c1=b'', m0=0, b0=0, c1_off=0):
    return delta.ENTRY.pack(int(key, 16), 0, stage, nmods, 0x40, m0, b0, nb, 0, 1, 1, 1, 1, 0, 0, c1_off, len(c1), 0)


def bind(n): return struct.pack('<BBHBBHhHBBhHHI', 1, 6, 4 * 64 + n, 0, 0, 1, n, 0, 0, 0, -1, 0xFFFF, 0, 0)


def borrowed(*names):
    """Functions of dmsh_build.py by name (vk_android_build.py takes them the same way: borrow)"""
    src = (REPO / 'dm/gfx/tools/dmsh_build.py').read_text()
    ns: dict[str, Any] = {'os': os, 'collections': collections, 'struct': struct, 'sys': sys}   # PEANUTS(upstream-candidate): extracted functions join these modules.
    exec(compile(ast.Module(body=[n for n in ast.parse(src).body if isinstance(n, ast.FunctionDef) and n.name in names], type_ignores=[]), 'dmsh_build.py', 'exec'), ns)
    return [ns[n] for n in names]


class VertexAB(unittest.TestCase):
    def test_keeps_vertex_a_constants_before_aligned_vertex_b(self):
        (vertex_ab,) = borrowed('vertex_ab')
        code, control = bytearray(0x300), bytearray(0x880)
        struct.pack_into('<I', code, 0, 0x12345678)
        struct.pack_into('<I', code, 0x30, 1)
        struct.pack_into('<I', code, 0x230, 1 | (1 << 10))
        code[0x100:0x104] = b'abcd'
        struct.pack_into('<2I', control, 0x700, 0x100, 0x300)
        struct.pack_into('<6I', control, 0x748, 0x30, 0x70, 0, 0x230, 0x70, 0)
        joined, constants = vertex_ab('example', bytes(code), bytes(control))
        self.assertEqual(len(joined), 0xc0)
        self.assertEqual(constants, b'abcd' + bytes(0xfc))

        code[-1] = 1  # not alignment padding: the recognized layout has no VertexB constants
        with self.assertRaisesRegex(SystemExit, 'without a VertexB part in the expected place'):
            vertex_ab('example', bytes(code), bytes(control))


def profile_keys(prof):
    """The keys a phone builds for a profile folder: delta.phone_keys with the profile's map, selected set and pairs"""
    load_pairs, build_keys = borrowed('load_pairs', 'build_keys')
    mapk = {c[3] for c in (l.rstrip('\n').split('\t') for l in (prof / 'shader_map.tsv').read_text().splitlines()) if len(c) > 4 and c[0].endswith('.bin')}
    seen = prof / delta.SELECTED
    g = type('G', (), {'table': lambda self, t: prof / t})()
    return delta.phone_keys(mapk, seen.read_text() if seen.exists() else None, load_pairs(g, str(prof / 'shader_map.tsv')), build_keys)


def write_lib(path, version, game=GAME, abi='', shaders=(), codec=1):
    """A library with shaders [(key, [SPIR-V modules], c1)], as write_library lays it out (entries sorted, then bindings, modules, the blob 16-aligned)"""
    entries, binds, mods, blob = bytearray(), bytearray(), bytearray(), bytearray()
    nb = nm = 0
    def put(b):
        nonlocal blob
        blob += b'\0' * (-len(blob) % 16); o = len(blob); blob += b; return o
    for key, ms, c1 in sorted(shaders):
        c1o = put(c1) if c1 else 0; m0, b0 = nm, nb
        for v, s in enumerate(ms):
            # PEANUTS(upstream-candidate): compressed fixture modules require the optional codec.
            if codec == 1:
                assert zstd is not None
                st = zstd.compress(s)
            else: st = s
            mods += delta.MOD.pack(put(st), len(s), len(st), v, codec, 0); nm += 1
        binds += bind(0); nb += 1
        entries += entry(key, nmods=len(ms), c1=c1, m0=m0, b0=b0, c1_off=c1o)
    eo = 128; bo = eo + len(entries); mo = bo + len(binds); blo = (mo + len(mods) + 15) // 16 * 16
    pad = lambda s: s.encode().ljust(16, b'\0')
    head = delta.HEAD.pack(VK['LIB_MAGIC'], VK['LIB_VERSION'], pad('a139922bad5c'), pad(version), pad(game), pad('5dd843bed8d1'), len(shaders), eo, nb, bo, nm, mo,
                           blo, len(blob), 64, 64, abi.encode().ljust(12, b'\0'))
    data = head + entries + binds + mods
    data += b'\0' * (blo - len(data)) + blob
    Path(path).parent.mkdir(parents=True, exist_ok=True)
    Path(path).write_bytes(data)


@unittest.skipIf(zstd is None, 'no zstd in this Python')
class EntryHash(unittest.TestCase):
    def setUp(self): self.tmp = Path(tempfile.mkdtemp(prefix='vkdelta_'))
    def tearDown(self): shutil.rmtree(self.tmp, ignore_errors=True)

    def test_hash_ignores_positions_codec_and_header(self):
        a, b = spirv(40, 1), spirv(60, 2)
        sh = [('00000000000000aa', [a], b'\x01' * 16), ('00000000000000bb', [b, spirv(60, 3)], b'')]
        write_lib(self.tmp / 'A.lib', '111111111111', shaders=sh)
        write_lib(self.tmp / 'B.lib', '222222222222', abi='0123456789ab', shaders=sh[::-1] + [('0000000000000001', [spirv(10, 9)], b'\x02' * 8)], codec=0)   # another order of the blob, raw
        _, ha = delta.library_hashes(str(self.tmp / 'A.lib'), zstd)
        L, hb = delta.library_hashes(str(self.tmp / 'B.lib'), zstd)
        self.assertEqual((L.version, L.game, L.abi), ('222222222222', GAME, '0123456789ab'))
        self.assertEqual(ha['00000000000000aa'], hb['00000000000000aa'])
        self.assertEqual(ha['00000000000000bb'], hb['00000000000000bb'])
        self.assertEqual(delta.to_translate(ha, hb), ['0000000000000001'])
        self.assertEqual(delta.Library(str(self.tmp / 'A.lib')).abi, '', 'a library made before the field has no ABI')

    def test_damaged_module_is_a_value_error(self):
        """A damaged module in an older library makes that entry one to translate, never a stop: a frame zstd refuses is a ValueError (ZstdError is none), and one it
        decodes anyway (the frames carry no checksum) gives other SPIR-V, so another hash"""
        write_lib(self.tmp / 'A.lib', '111111111111', shaders=[('00000000000000aa', [spirv(400, 1)], b'')])
        L = delta.Library(str(self.tmp / 'A.lib')); good = L.hash_of(0, zstd)[1]
        off, size, stored, *_ = delta.MOD.unpack_from(L.m, L.mo); L.close()
        outcomes = set()
        # PEANUTS(upstream-candidate): initialize the corruption buffer before its first loop use.
        d = bytearray((self.tmp / 'A.lib').read_bytes())
        for at in range(stored):
            d0 = bytes(d); d[L.blob_off + off + at] ^= 0x5a; (self.tmp / 'B.lib').write_bytes(bytes(d)); d = bytearray(d0)
            L2 = delta.Library(str(self.tmp / 'B.lib'))
            try: outcomes.add('other hash' if L2.hash_of(0, zstd)[1] != good else 'SAME')
            except ValueError: outcomes.add('refused')
            finally: L2.close()
        self.assertNotIn('SAME', outcomes)
        self.assertIn('refused', outcomes)

    def test_hash_sees_every_part(self):
        e, bd, c1, m = entry('00000000000000aa'), bind(0), b'\x01' * 16, [(0, spirv(40, 1))]
        h = delta.entry_hash(e, bd, c1, m)
        self.assertEqual(h, delta.entry_hash(entry('00000000000000aa', m0=7, b0=9, c1_off=48), bd, c1, m), 'positions in the file are not part of an entry')
        for other in (delta.entry_hash(entry('00000000000000aa', stage=0), bd, c1, m), delta.entry_hash(e, bind(1), c1, m), delta.entry_hash(e, bd, b'\x02' * 16, m),
                      delta.entry_hash(e, bd, c1, [(1, m[0][1])]), delta.entry_hash(e, bd, c1, [(0, spirv(40, 2))]), delta.entry_hash(e, bd, c1, m + [(1, spirv(8, 1))])):
            self.assertNotEqual(h, other)

    def test_high_offset_bits(self):
        """Offsets past 4 GiB (a blob as Pokemon Pokopia's, 9.8 GB) keep their high bits in the module's off_hi and the entry's c1_off_hi: read as part of the offset
        (here they point past this small blob, so the entry is refused), and not part of the hash, as the low bits are not"""
        write_lib(self.tmp / 'A.lib', '111111111111', shaders=[('00000000000000aa', [spirv(40, 1)], b'\x01' * 16)])
        L = delta.Library(str(self.tmp / 'A.lib')); L.entry(0); mo, eo = L.mo, L.eo; L.close()
        for at in (mo + 14, eo + 56):   # off_hi, c1_off_hi
            d = bytearray((self.tmp / 'A.lib').read_bytes()); struct.pack_into('<H', d, at, 1); (self.tmp / 'B.lib').write_bytes(bytes(d))
            L2 = delta.Library(str(self.tmp / 'B.lib'))
            with self.assertRaises(ValueError): L2.entry(0)
            L2.close()
        self.assertEqual(delta.mod_off(0x10, 2), 0x200000010)
        e = bytearray(entry('00000000000000aa', c1_off=0x20)); struct.pack_into('<I', e, 56, 3)
        self.assertEqual(delta.c1_off(e), 0x300000020)
        self.assertEqual(delta.entry_hash(bytes(e), bind(0), b'', []), delta.entry_hash(entry('00000000000000aa'), bind(0), b'', []), 'c1_off_hi is a position in the file')


class Manifest(unittest.TestCase):
    H = {'00000000000000aa': '0123456789abcdef', '00000000000000bb': '-'}

    def setUp(self): self.tmp = Path(tempfile.mkdtemp(prefix='vkmanifest_'))
    def tearDown(self): shutil.rmtree(self.tmp, ignore_errors=True)

    def test_round_trip(self):
        t = delta.format_manifest('76b097613f15', GAME, '5dd843bed8d1', self.H, [('66d1dd2cd5ff', 2322)])
        m = delta.parse_manifest(t)
        self.assertEqual((m['version'], m['game'], m['inputs'], m['from'], m['hashes']), ('76b097613f15', GAME, '5dd843bed8d1', {'66d1dd2cd5ff': 2322}, self.H))

    def test_stamp_rows(self):
        o, n = 'a' * 64, 'b' * 64
        t = delta.format_manifest('76b097613f15', GAME, '5dd843bed8d1', self.H, [('66d1dd2cd5ff', 0)], [('66d1dd2cd5ff', o, n)])
        self.assertEqual(delta.parse_manifest(t)['stamp'], {'66d1dd2cd5ff': (o, n)})
        for bad in (f'stamp\t66d1dd2cd5ff\t{o}', f'stamp\t66d1dd2cd5ff\t{o}\t{n}\t1', f'stamp\t66d1dd2cd5ff\t{o[:-1]}g\t{n}', f'stamp\t/home/x\t{o}\t{n}'):
            self.assertTrue(delta.manifest_problems(t + bad + '\n'), bad)

    def test_stamp_only(self):
        sh = [('00000000000000aa', [spirv(10, 1)], b''), ('00000000000000bb', [spirv(12, 2)], b'')]
        a, b, c = self.tmp / 'a.lib', self.tmp / 'b.lib', self.tmp / 'c.lib'
        write_lib(a, '66d1dd2cd5ff', shaders=sh)
        write_lib(b, '6607c8d19abc', abi='01b52a48538b', shaders=sh)
        self.assertTrue(delta.stamp_only(a, b))
        self.assertEqual(delta.restamped_header(a.read_bytes()[:128], '6607c8d19abc', '01b52a48538b'), b.read_bytes()[:128])
        write_lib(c, '6607c8d19abc', abi='01b52a48538b', shaders=sh[:1] + [('00000000000000bb', [spirv(12, 3)], b'')])
        self.assertFalse(delta.stamp_only(a, c), 'a module differs')
        write_lib(c, '6607c8d19abc', game='0100000000001000', abi='01b52a48538b', shaders=sh)
        self.assertFalse(delta.stamp_only(a, c), 'another game in the header')

    def test_leaks_refused(self):
        t = delta.format_manifest('76b097613f15', GAME, '5dd843bed8d1', self.H)
        for extra in ('/data/someone/game\t1', 'name\tDonkey', '00000000000000cc\t0123456789abcdeg', '00000000000000cc\t0123', 'version\t76b097613f15', 'from\tabc\t1'):   # PEANUTS: /data/someone, not a home folder's path (the publish check reads one as private data)
            self.assertTrue(delta.manifest_problems(t + extra + '\n'), extra)
        self.assertTrue(delta.manifest_problems(t.replace('# The Android', '# /home/x The Android')))
        self.assertTrue(delta.manifest_problems(t.replace(f'game\t{GAME}\n', '')))
        with self.assertRaises(ValueError): delta.format_manifest('76b097613f15', GAME, '/data/x/inputs', self.H)   # PEANUTS: /data/x (as above)

    def test_committed_manifests(self):
        """Every profile's vk_delta.tsv holds keys and hashes only, of that profile's shader map. One of an older version than this tree's is stale (a full build of this
        version gives it again: vk_android_build.py --publish-delta), which a phone takes as no manifest: a full build"""
        found = 0
        for f in sorted(REPO.glob('dm/games/*/vk_delta.tsv')):
            found += 1
            text = f.read_text()
            self.assertEqual(delta.manifest_problems(text), [], f)
            m = delta.parse_manifest(text)
            self.assertEqual(m['game'], f.parent.name, f)
            hdr = (REPO / 'dm/gfx/nvn/dmsh_chain_vk.h').read_text()
            # only a manifest of this tree's version must hold exactly the keys a phone builds: an older one serves no phone (it is a full build until it is published again),
            # and its profile may have gained keys since (shader_seen.tsv) that only a build of that older version could hash
            # (an excuse-only manifest, hashes none and every row "-": it names the shaders that do not build, so the phone's REQUIRE_ALL step excuses them, and gives no entry to
            # reuse; written for a version whose full Mac build was not made, Forgejo #339. It is not a published delta, and a phone translates everything else as before)
            excuse_only = bool(m['hashes']) and set(m['hashes'].values()) == {'-'}
            if f'"{m["version"]}"' in hdr and not excuse_only:
                self.assertEqual(set(m['hashes']), profile_keys(f.parent), f'{f}: not the keys a phone builds (its shader_map.tsv, or its shader_seen.tsv with their pairs)')
            if f'"{m["version"]}"' not in hdr: print(f'\n{f} is of version {m["version"]}, older than this tree\'s: phones make a full build until it is published again', file=sys.stderr)
            self.assertNotIn(m['version'], m['from'])


@unittest.skipIf(zstd is None, 'no zstd in this Python')
class KeyList(unittest.TestCase):
    """A key-list build (a profile's selected set, as the phone passes it) with the profile's manifest: what it keeps from older libraries, what it translates and what
    its end checks, for a manifest of the same selection, of another (a shader_seen.tsv changed since it was published) and for older libraries of either"""
    A, B, C, D, E = (f'00000000000000{x}' for x in ('aa', 'bb', 'cc', 'dd', 'ee'))

    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp(prefix='vkkeys_'))
        self.mod = {k: [spirv(20 + i, i)] for i, k in enumerate((self.A, self.B, self.C, self.D, self.E))}
        write_lib(self.tmp / 'new.lib', '222222222222', shaders=[(k, m, b'') for k, m in self.mod.items()])   # the Mac's library of this version
        _, self.h = delta.library_hashes(str(self.tmp / 'new.lib'), zstd)
        # the profile's manifest: its selection A, B, C (D, E are other shaders of the map); C did not build on the Mac
        self.man = delta.parse_manifest(delta.format_manifest('222222222222', GAME, '5dd843bed8d1', {self.A: self.h[self.A], self.B: self.h[self.B], self.C: '-'}))

    def tearDown(self): shutil.rmtree(self.tmp, ignore_errors=True)

    def lib(self, name, version, shaders):
        write_lib(self.tmp / name, version, shaders=shaders)
        return delta.Library(str(self.tmp / name))

    def test_reuse(self):
        """The selection's keys whose entry an older library has as the manifest has it are kept; one whose entry changed is translated; "-" is never taken"""
        old = self.lib('old.lib', '111111111111', [(self.A, self.mod[self.A], b''), (self.B, [spirv(9, 9)], b''), (self.C, self.mod[self.C], b'')])
        keys = [self.A, self.B, self.C]
        cand = delta.reuse_candidates(self.man, keys, set())
        self.assertEqual(cand, [self.A, self.B], 'C did not build on the Mac: translated, never taken')
        got = {k: delta.find_entry(self.man, k, [old], zstd)[0] for k in cand}
        reused = got[self.A]
        assert reused is not None   # PEANUTS(upstream-candidate): unchanged A is reusable.
        self.assertEqual(reused.version, '111111111111')
        self.assertIsNone(got[self.B], 'B changed in this version: translated')
        L, ent, errs = delta.find_entry(self.man, self.A, [old], zstd)
        assert ent is not None   # PEANUTS(upstream-candidate): unchanged A has an entry.
        self.assertEqual((ent[0], errs), (self.A, []))
        self.assertEqual(delta.reuse_candidates(self.man, keys, {self.A}), [self.B], 'a key with a result already (an earlier run) is not taken again')
        old.close()

    def test_partial_reuse_newest_first(self):
        """Two older libraries: each key from the newest that has it as the manifest has it; a damaged entry is passed over for an older one"""
        new_old = self.lib('v2.lib', '111111111112', [(self.A, [spirv(9, 9)], b''), (self.B, self.mod[self.B], b'')])
        old_old = self.lib('v1.lib', '111111111111', [(self.A, self.mod[self.A], b''), (self.B, self.mod[self.B], b'')])
        libs = [new_old, old_old]
        reused_a = delta.find_entry(self.man, self.A, libs, zstd)[0]
        assert reused_a is not None   # PEANUTS(upstream-candidate): one older library holds this fixture entry.
        self.assertEqual(reused_a.version, '111111111111', 'A changed in the newer one: the older one\'s is as the manifest has it')
        reused_b = delta.find_entry(self.man, self.B, libs, zstd)[0]
        assert reused_b is not None   # PEANUTS(upstream-candidate): one older library holds this fixture entry.
        self.assertEqual(reused_b.version, '111111111112', 'newest first')
        for L in libs: L.close()
        d = bytearray((self.tmp / 'v2.lib').read_bytes()); L = delta.Library(str(self.tmp / 'v2.lib'))
        _, _, _, _, mods = L.entry(L.index[self.B]); off = delta.MOD.unpack_from(L.m, L.mo + delta.MOD.size * 1)[0]; L.close()
        d[L.blob_off + off:L.blob_off + off + 8] = b'\xff' * 8; (self.tmp / 'v2.lib').write_bytes(bytes(d))
        libs = [delta.Library(str(self.tmp / 'v2.lib')), delta.Library(str(self.tmp / 'v1.lib'))]
        L, _, errs = delta.find_entry(self.man, self.B, libs, zstd)
        assert L is not None   # PEANUTS(upstream-candidate): the undamaged older library remains reusable.
        self.assertEqual(L.version, '111111111111', 'the damaged newest entry passed over')
        for L in libs: L.close()

    def test_selection_changed(self):
        """A build of another selection than the manifest's (shader_seen.tsv changed, the manifest not published again): only the keys both have are kept and checked;
        a key the manifest lacks is translated and not checked, whatever an older library holds for it; the manifest's other keys do not count"""
        old = self.lib('old.lib', '111111111111', [(k, m, b'') for k, m in self.mod.items()])   # an older library holding every key unchanged
        keys = [self.A, self.E]
        self.assertEqual(delta.coverage(self.man, keys), ([self.A], [self.E]))
        self.assertEqual(delta.reuse_candidates(self.man, keys, set()), [self.A], 'E is not in the manifest: never kept, even with an entry in an older library')
        inm, outm, diff = delta.check(self.man, keys, {self.A: self.h[self.A], self.E: self.h[self.E]})
        self.assertEqual((inm, outm, diff), ([self.A], [self.E], []), 'E built here is not a difference; B (in the manifest, not in this build) is not missing')
        self.assertEqual(delta.not_built_there(self.man, [self.E]), set(), 'a failure of E is not excused by the manifest')
        self.assertEqual(delta.coverage(None, keys), ([], keys))
        old.close()

    def test_check(self):
        """The end of the build: an entry not as the manifest has it, one the manifest has and the library lacks, and "-" not built: as the manifest has it"""
        keys = [self.A, self.B, self.C]
        self.assertEqual(delta.check(self.man, keys, {self.A: self.h[self.A], self.B: self.h[self.B]})[2], [])
        self.assertEqual(delta.check(self.man, keys, {self.A: self.h[self.A]})[2], [(self.B, self.h[self.B], None)])
        self.assertEqual(delta.check(self.man, keys, {self.A: self.h[self.B], self.B: self.h[self.B], self.C: self.h[self.C]})[2],
                         [(self.A, self.h[self.A], self.h[self.B]), (self.C, '-', self.h[self.C])])

    def test_phone_keys(self):
        """The keys a published manifest must hold: the map without a selected set; with one, its keys in the map and their paired pixel shaders in the map"""
        load_pairs, build_keys = borrowed('load_pairs', 'build_keys')
        mapk = {self.A, self.B, self.C, self.D}
        pairs = collections.defaultdict(set, {self.A: {self.D, self.E}})
        self.assertEqual(delta.phone_keys(mapk, None, pairs, build_keys), mapk)
        seen = f'key\tstage\n{self.A}\tvertex\n{self.E}\tvertex\n{self.A}\tvertex\n'
        self.assertEqual(delta.selection(seen, mapk), [self.A], 'only keys of the map, once')
        self.assertEqual(delta.phone_keys(mapk, seen, pairs, build_keys), {self.A, self.D}, 'A with its pixel shader D (E is no shader of the map)')
        with self.assertRaises(ValueError): delta.phone_keys(mapk, 'key\tstage\n', pairs, build_keys)

    def test_version_exclusions_survive_pair_expansion(self):
        # PEANUTS: the three one-version splits reported at the start of shader translation.
        load_pairs, build_keys = borrowed('load_pairs', 'build_keys')
        cases = (('010015100B514000', 'v327680', 12817),
                 ('0100152000022000', 'v1441792', 29650),
                 ('0100152000022000', 'v1507328', 29651))
        for title, version, count in cases:
            with self.subTest(title=title, version=version):
                profile = REPO / 'dm/games' / title
                rows = (profile / 'shader_map.tsv').read_text().splitlines()
                locations = {c[3]: c[4] for c in (r.split('\t') for r in rows) if c[0].endswith('.bin')}
                if version == 'v1441792':
                    absent = {k for k, src in locations.items() if src.startswith('/v1507328/')}
                else:
                    optional = (profile / 'shader_optional.tsv').read_text().splitlines()
                    absent = {r.split('\t')[0] for r in optional if r and not r.startswith('#') and version not in r}
                game = type('Game', (), {'table': lambda self, t: profile / t})()
                pairs = load_pairs(game, str(profile / 'shader_map.tsv'))
                wanted = locations.keys() - absent
                self.assertEqual(len(wanted), count)
                self.assertTrue(set(build_keys(wanted, locations, pairs)) & absent)
                self.assertEqual(set(delta.package_keys(wanted, locations, pairs, absent, build_keys)), wanted)
                self.assertEqual(set(delta.package_keys(set(), locations, pairs, absent, build_keys)), wanted)

    def test_selected_vertex_keeps_required_pixel(self):
        # PEANUTS: a missing optional pixel must not suppress its required sibling.
        build_keys, = borrowed('build_keys')
        locations = dict.fromkeys(('vertex', 'required', 'optional', 'unrelated'))
        pairs = {'vertex': {'optional', 'required'}}
        self.assertEqual(delta.package_keys({'vertex'}, locations, pairs, {'optional'}, build_keys),
                         ['required', 'vertex'])
        self.assertEqual(delta.package_keys({'vertex'}, locations, pairs, set(), build_keys),
                         ['optional', 'required', 'vertex'])
        with self.assertRaises(ValueError):
            delta.package_keys({'optional'}, locations, pairs, {'optional'}, build_keys)

    def test_all_runtime_first_pass(self):
        # PEANUTS: a profile whose every shader is a run-time capture (The Binding of Isaac: Afterbirth+): the phone's first pass, all of them validated absent,
        # builds an empty library; any file-based key, or a selection left with a key, keeps the stop
        build_keys, = borrowed('build_keys')
        # a map of 43 run-time keys, as the game's (every row's source a /glslc_capture/ output)
        src = {f'{i:016x}': f'/glslc_capture/{i:016x}.glslc#GLSLC@0x0' for i in range(1, 44)}
        runtime = {k for k, s in src.items() if s.startswith('/glslc_capture/')}
        self.assertEqual(runtime, set(src))
        locations = dict.fromkeys(src)
        self.assertEqual(delta.package_keys(set(), locations, {}, set(src), build_keys, runtime), [])
        self.assertEqual(delta.package_keys(set(src), locations, {}, set(src), build_keys, runtime), [])
        with self.assertRaises(ValueError):   # the runtime keys not passed: as before
            delta.package_keys(set(), locations, {}, set(src), build_keys)
        with self.assertRaises(ValueError):   # one file-based key in the map
            delta.package_keys(set(), {**locations, 'file': None}, {}, set(src) | {'file'}, build_keys, runtime)
        with self.assertRaises(ValueError):   # nothing in the map at all: not this case
            delta.package_keys(set(), {}, {}, {'x'}, build_keys, runtime)
        some = sorted(src)[:3]   # some absent only: the others are built, as before
        self.assertEqual(set(delta.package_keys(set(), locations, {}, set(some), build_keys, runtime)), set(src) - set(some))

    def test_selected_profiles(self):
        """Every profile with a selected set: its phone keys are the selection with the pixel shaders its pairs name (Pokopia: 8,161)"""
        for seen in sorted((REPO / 'dm/games').glob('*/' + delta.SELECTED)):
            k = profile_keys(seen.parent)
            self.assertTrue(k and k <= {c[3] for c in (l.split('\t') for l in (seen.parent / 'shader_map.tsv').read_text().splitlines()) if len(c) > 4 and c[0].endswith('.bin')}, seen.parent.name)


class Abi(unittest.TestCase):
    def test_header_current(self):
        self.assertIn(f'#define DMSH_VK_ABI "{delta.abi_digest()}"', (REPO / 'dm/gfx/nvn/dmsh_chain_vk.h').read_text(),
                      'dm/gfx/nvn/dmsh_chain_vk.h is stale: run dm/gfx/tools/vk_android_build.py --header and commit it')

    def test_comments_do_not_count(self):
        d = Path(tempfile.mkdtemp(prefix='vkabi_'))
        try:
            a, b = d / 'dmsh_abi_vk.h', d / 'dmsh_abi.h'
            shutil.copy(delta.ABI_VK, a); shutil.copy(delta.ABI, b)
            base = delta.abi_digest((str(a), str(b)))
            self.assertEqual(base, delta.abi_digest(), 'the digest of a copy is the digest')
            a.write_text(a.read_text().replace('// The Vulkan shader library ABI', '/* a note */\n//   The   Vulkan shader library ABI, reflowed'))
            self.assertEqual(delta.abi_digest((str(a), str(b))), base)
            a.write_text(a.read_text().replace('#define DMSH_VK_ABI_REV 1', '#define DMSH_VK_ABI_REV 2'))
            self.assertNotEqual(delta.abi_digest((str(a), str(b))), base, 'DMSH_VK_ABI_REV moves it')
            shutil.copy(delta.ABI_VK, a); b.write_text(b.read_text() + '\n#define DMSH_SOMETHING_NEW 4\n')
            self.assertNotEqual(delta.abi_digest((str(a), str(b))), base, 'dmsh_abi.h is part of it')
        finally: shutil.rmtree(d, ignore_errors=True)

    def test_compat_table_is_for_this_abi(self):
        """dm/gfx/vk_android/vka_abi_compat.h: the older ABIs the replay and the launcher also play were checked against this tree's ABI (VKA_ABI_COMPAT_FOR), none of
        them is this ABI, and the file is not one the digest reads (a row moves no version)"""
        h = (REPO / 'dm/gfx/vk_android/vka_abi_compat.h').read_text()
        # PEANUTS(upstream-candidate): required ABI definitions must match before their values are read.
        def define(n):
            match = re.search(rf'#define\s+{n}\s+"([^"]*)"', h)
            assert match is not None
            return match.group(1)
        self.assertEqual(define('VKA_ABI_COMPAT_FOR'), delta.abi_digest(),
                         'DMSH_VK_ABI moved: check vka_abi_compat.h\'s rows against the ABI headers\' diff, then raise VKA_ABI_COMPAT_FOR (peanuts-docs/reference/shaders.md)')
        rows = re.findall(r'\{"([0-9a-f]{12})",', h)
        self.assertEqual(define('DMSH_VK_ABI_COMPAT').split(), rows, 'DMSH_VK_ABI_COMPAT (the launcher\'s list) is the table\'s ABIs in order')
        self.assertNotIn(delta.abi_digest(), rows)
        self.assertNotIn('vka_abi_compat', ' '.join(map(os.path.basename, (delta.ABI_VK, delta.ABI))))
        self.assertIn('674db0a4ff79', rows, 'the ABI before a319e773 (the write log of pages): libraries of it play while their update runs')

    def test_build_uses_these(self):
        src = (REPO / 'dm/gfx/tools/vk_android_build.py').read_text()
        self.assertIn("'tools/vk_android_delta.py'", src, 'vk_android_delta.py decides what a build reuses: it is one of DMSH_VK_CHAIN\'s files')
        self.assertIn('delta.HEAD.pack(', src)


@unittest.skipUnless(shutil.which('javac') and shutil.which('java'), 'no JDK')
@unittest.skipIf(zstd is None, 'no zstd in this Python')
class Launcher(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = Path(tempfile.mkdtemp(prefix='shlibs_'))
        subprocess.run(['javac', '-Xlint:all', '-Werror', '-d', str(cls.tmp / 'classes'), str(SRC), str(TEST)], check=True, capture_output=True, text=True)

    @classmethod
    def tearDownClass(cls): shutil.rmtree(cls.tmp, ignore_errors=True)

    def java(self, *a):
        r = subprocess.run(['java', '-Dstdout.encoding=UTF-8', '-cp', str(self.tmp / 'classes'), 'dev.nxnative.android.ShaderLibsJvmTest', *map(str, a)],
                           capture_output=True, text=True, encoding='utf-8')
        self.assertEqual(r.returncode, 0, r.stderr)
        return r.stdout.rstrip('\n').split(' ', 1)[1]

    def test_card_updating_text(self):
        # the game card's state while the background shader update runs (MainActivity.updateTick)
        self.assertEqual(self.java('updating', 1234, 22852, 'about 12 min left', 0), 'Ready \u00b7 updating shaders 1,234 / 22,852 \u00b7 about 12 min left')
        self.assertEqual(self.java('updating', 1234, 22852, '-', 0), 'Ready \u00b7 updating shaders 1,234 / 22,852')
        self.assertEqual(self.java('updating', 0, 0, '-', 0), 'Ready \u00b7 updating shaders')                      # no count from the job yet
        self.assertEqual(self.java('updating', 500, 400, '-', 0), 'Ready \u00b7 updating shaders 400 / 400')         # never more than the total
        self.assertEqual(self.java('updating', 1234, 22852, 'about 12 min left', 1), 'Ready \u00b7 shader update paused 1,234 / 22,852')

    def test_header_as_python_reads_it(self):
        p = self.tmp / 'h/v-222222222222/dmsh_vk.lib'
        write_lib(p, '222222222222', abi='0123456789ab', shaders=[('00000000000000aa', [spirv(10, 1)], b'')])
        L = delta.Library(str(p))
        self.assertEqual(self.java('header', p), '\t'.join([L.chain, L.version, L.game, L.inputs, L.abi]))
        write_lib(p, '222222222222', shaders=[])
        self.assertEqual(self.java('header', p).split('\t')[4], '')
        p.write_bytes(b'not a library' * 20)
        self.assertEqual(self.java('header', p), 'null')

    def test_playable(self):
        pack = self.tmp / 'pack'; abi = delta.abi_digest(); cur = '76b097613f15'
        sh = [('00000000000000aa', [spirv(10, 1)], b'')]
        write_lib(pack / 'shaders/v-111111111111/dmsh_vk.lib', '111111111111', abi=abi, shaders=sh)
        self.assertEqual(self.java('playable', pack, GAME, cur, abi), 'v-111111111111')
        time.sleep(0.02); os.utime(pack / 'shaders/v-111111111111/dmsh_vk.lib', (time.time() - 100, time.time() - 100))
        write_lib(pack / 'shaders/v-222222222222/dmsh_vk.lib', '222222222222', abi=abi, shaders=sh)
        write_lib(pack / 'shaders/v-333333333333/dmsh_vk.lib', '333333333333', abi='0123456789ab', shaders=sh)   # another ABI
        write_lib(pack / 'shaders/v-444444444444/dmsh_vk.lib', '444444444444', shaders=sh)                         # made before the field
        write_lib(pack / 'shaders/v-555555555555/dmsh_vk.lib', '555555555555', game='0100000000001000', abi=abi, shaders=sh)   # another game
        self.assertEqual(self.java('playable', pack, GAME, cur, abi), 'v-222222222222', 'the newest of this game with this ABI')
        self.assertEqual(self.java('playable', pack, GAME, '222222222222', abi), 'v-111111111111', 'never the current version (that is the usual check)')
        self.assertEqual(self.java('playable', pack, GAME, cur, 'unknown'), 'none', 'an APK built without the ABI plays its own version only')
        self.assertEqual(self.java('older', pack, GAME, '222222222222'), '111111111111,333333333333,444444444444')
        self.assertEqual(self.java('playable', self.tmp / 'nothing', GAME, cur, abi), 'none')
        # made before the abi field: not playable by the ABI rule, but the last resort the launcher does not block (with a warning) and the replay loads
        self.assertEqual(self.java('legacy', pack, GAME, cur), 'v-444444444444')
        self.assertEqual(self.java('legacy', pack, GAME, '444444444444'), 'none', 'never the current version')
        self.assertEqual(self.java('legacy', pack, '0100000000001000', cur), 'none', 'never another game\'s')

    def test_playable_older_abi(self):
        """A library of an older ABI the host also plays (vka_abi_compat.h DMSH_VK_ABI_COMPAT): taken only when the pack has none of the APK's own ABI, the newest of them;
        never another game's or the current version; an APK without the list (or with an empty one) does not take it"""
        pack = self.tmp / 'compat'; abi = delta.abi_digest(); cur = '76b097613f15'; old = '674db0a4ff79'; compat = f'{old} 0a0a0a0a0a0a'
        sh = [('00000000000000aa', [spirv(10, 1)], b'')]
        write_lib(pack / 'shaders/v-d64f157175fd/dmsh_vk.lib', 'd64f157175fd', abi=old, shaders=sh)
        write_lib(pack / 'shaders/v-999999999999/dmsh_vk.lib', '999999999999', game='0100000000001000', abi=old, shaders=sh)   # another game
        self.assertEqual(self.java('playable', pack, GAME, cur, abi, compat), 'v-d64f157175fd')
        self.assertEqual(self.java('playable', pack, GAME, cur, abi), 'none', 'without the list')
        self.assertEqual(self.java('playable', pack, GAME, cur, abi, ''), 'none', 'with an empty list (an APK whose table is for another ABI)')
        self.assertEqual(self.java('playable', pack, GAME, cur, abi, '0123456789ab'), 'none', 'another older ABI')
        self.assertEqual(self.java('playable', pack, GAME, 'd64f157175fd', abi, compat), 'none', 'never the current version')
        self.assertEqual(self.java('playable', pack, GAME, cur, 'unknown', compat), 'none', 'an APK built without the ABI plays its own version only')
        os.utime(pack / 'shaders/v-d64f157175fd/dmsh_vk.lib', (time.time() - 200, time.time() - 200))
        write_lib(pack / 'shaders/v-114c794bab3e/dmsh_vk.lib', '114c794bab3e', abi=old, shaders=sh)
        self.assertEqual(self.java('playable', pack, GAME, cur, abi, compat), 'v-114c794bab3e', 'the newest of the older ABI')
        os.utime(pack / 'shaders/v-114c794bab3e/dmsh_vk.lib', (time.time() - 100, time.time() - 100))
        write_lib(pack / 'shaders/v-111111111111/dmsh_vk.lib', '111111111111', abi=abi, shaders=sh)
        os.utime(pack / 'shaders/v-111111111111/dmsh_vk.lib', (time.time() - 300, time.time() - 300))
        self.assertEqual(self.java('playable', pack, GAME, cur, abi, compat), 'v-111111111111', 'one of the APK\'s own ABI first, even when older')
        self.assertEqual(self.java('legacy', pack, GAME, cur), 'none', 'a library of an older ABI is no legacy one')

    def test_restamp(self):
        pack = self.tmp / 'rs'; cur = '6607c8d19abc'; abi = '01b52a48538b'
        sh = [('00000000000000aa', [spirv(10, 1)], b''), ('00000000000000bb', [spirv(40, 2)], b'x' * 33)]
        old = pack / 'shaders/v-66d1dd2cd5ff'; write_lib(old / 'dmsh_vk.lib', '66d1dd2cd5ff', shaders=sh); (old / 'inputs.tsv').write_text('game\t040074A01BF12000\ninputs\t5dd843bed8d1\n')
        mac = self.tmp / 'mac.lib'; write_lib(mac, cur, abi=abi, shaders=sh)
        o, n = delta.sha256_file(old / 'dmsh_vk.lib'), delta.sha256_file(mac)
        self.assertEqual(self.java('restamp', pack, GAME, cur, abi, f'66d1dd2cd5ff:{o}:{"0" * 64}'), 'none', 'a copy that is not the Mac library is never taken')
        self.assertFalse((pack / f'shaders/v-{cur}').exists() or (pack / f'shaders/.restamp-{cur}').exists(), 'and leaves nothing behind')
        self.assertEqual(self.java('restamp', pack, GAME, cur, abi, f'66d1dd2cd5ff:{"0" * 64}:{n}'), 'none', 'an older library that is not the one compared')
        self.assertEqual(self.java('restamp', pack, '0100000000001000', cur, abi, f'66d1dd2cd5ff:{o}:{n}'), 'none', 'another game')
        self.assertEqual(self.java('restamp', pack, GAME, cur, abi, f'111111111111:{o}:{n};66d1dd2cd5ff:{o}:{n}'), '66d1dd2cd5ff')
        new = pack / f'shaders/v-{cur}'
        self.assertEqual((new / 'dmsh_vk.lib').read_bytes(), mac.read_bytes(), 'the Mac library byte for byte')
        self.assertEqual((new / 'inputs.tsv').read_text(), (old / 'inputs.tsv').read_text())
        self.assertTrue((old / 'dmsh_vk.lib').is_file(), 'the older library stays')
        self.assertEqual(self.java('restamp', pack, GAME, cur, abi, f'66d1dd2cd5ff:{o}:{n}'), 'none', 'once only: this version has its library')
        self.assertEqual(self.java('restamp', pack, GAME, cur, abi, ''), 'none')

    def test_selection(self):
        """A profile's shader_seen.tsv: its keys that the map has, sorted, each once (the Mac's selected build: grep the keys, comm with the map's column 4)"""
        d = self.tmp / 'sel'; d.mkdir(exist_ok=True)
        (d / 'shader_map.tsv').write_text('# kind: evidence\npackage\tindex\tstage\tdm_ctl_sha16\tsource\n'
                                          'vs_0.bin\t0\tvs\t00000000000000bb\tx\nps_0.bin\t0\tps\t00000000000000aa\tx\ncs_0.bin\t0\tcs\t00000000000000cc\tx\n')
        self.assertEqual(self.java('selection', d), 'none', 'no shader_seen.tsv: the whole map')
        (d / 'shader_seen.tsv').write_text('# a comment 00000000000000cc\nkey\tstage\n00000000000000bb\tvertex\n00000000000000aa\tpixel\n00000000000000dd\tpixel\n00000000000000bb\tvertex\n')
        self.assertEqual(self.java('selection', d), '00000000000000aa,00000000000000bb', 'only keys of the map, sorted, once')

    def test_mac_pack_builds_the_phones_selection(self):
        """scripts/pack_android.py builds the keys the phone builds (issue 178: it built Pokopia's whole map, 131,426 shaders, where its manifest and the phone hold
        the selected set, so a new version translated every other shader from scratch): pack_android.selected_keys is ShaderLibs.selection, on a fixture and on
        every profile with a shader_seen.tsv"""
        sys.path.insert(0, str(REPO / 'scripts'))
        import pack_android
        d = self.tmp / 'sel_mac'; d.mkdir(exist_ok=True)
        (d / 'shader_map.tsv').write_text('# kind: evidence\npackage\tindex\tstage\tdm_ctl_sha16\tsource\n'
                                          'vs_0.bin\t0\tvs\t00000000000000bb\tx\nps_0.bin\t0\tps\t00000000000000aa\tx\n')
        self.assertIsNone(pack_android.selected_keys(d), 'no shader_seen.tsv: the whole map')
        (d / 'shader_seen.tsv').write_text('key\tstage\n00000000000000bb\tvertex\n00000000000000dd\tpixel\n')
        selected = pack_android.selected_keys(d)
        assert selected is not None   # PEANUTS(upstream-candidate): the fixture has shader_seen.tsv.
        self.assertEqual(','.join(selected), self.java('selection', d))
        seen = sorted(p.parent for p in (REPO / 'dm/games').glob('*/shader_seen.tsv') if (p.parent / 'shader_map.tsv').is_file())
        # PEANUTS: upstream asserts Pokopia (0400A3A01EE4C000) has a selected set; that Switch 2 profile is not carried and no Switch 1 profile has one yet: the
        # fixture above is the check then, and any profile with a shader_seen.tsv is checked below
        for p in seen:
            with self.subTest(profile=p.name):
                selected = pack_android.selected_keys(p)
                assert selected is not None   # PEANUTS(upstream-candidate): these profiles have shader_seen.tsv.
                self.assertEqual(','.join(selected), self.java('selection', p))

    def test_windows_wrapper_reads_a_keys_file(self):
        """vk_android_win.py "@<file>": the keys of the file, one a line (pack_android.py passes a selected set so on Windows); other arguments as they are"""
        sys.path.insert(0, str(REPO / 'dm/gfx/tools'))
        import vk_android_win
        f = self.tmp / 'keys.txt'; f.write_text('00000000000000aa\n\n00000000000000bb\n')
        self.assertEqual(vk_android_win.expand_args(['--target', 'vulkan', 'pkg', 'out', '@' + str(f)]),
                         ['--target', 'vulkan', 'pkg', 'out', '00000000000000aa', '00000000000000bb'])

    def test_absent_optional(self):
        """A split that lacks only keys of the profile's shader_optional.tsv is the profile's (PackService splitMatchesProfile), and the shaders step leaves those out;
        a missing key that is not optional, a key the profile lacks, or no shader_optional.tsv is not"""
        d = self.tmp / 'opt'; d.mkdir(exist_ok=True)
        head = '# kind: evidence\npackage\tindex\tstage\tdm_ctl_sha16\tsource\n'
        rows = lambda *ks: head + ''.join(f'cs_0.bin\t{i}\tcompute\t{k}\tsrc\n' for i, k in enumerate(ks))
        (d / 'shader_map.tsv').write_text(rows('00000000000000aa', '00000000000000bb', '00000000000000cc'))
        split = self.tmp / 'split_map.tsv'
        split.write_text(rows('00000000000000aa', '00000000000000bb'))
        self.assertEqual(self.java('absent', d, split), 'none', 'no shader_optional.tsv')
        (d / 'shader_optional.tsv').write_text('# keys\n00000000000000cc\t1.8.0 as version 0 only\n')
        self.assertEqual(self.java('absent', d, split), '00000000000000cc')
        split.write_text(rows('00000000000000aa'))
        self.assertEqual(self.java('absent', d, split), 'none', 'bb is not optional')
        split.write_text(rows('00000000000000aa', '00000000000000bb', '00000000000000dd'))
        self.assertEqual(self.java('absent', d, split), 'none', 'a key the profile does not have')
        split.write_text(rows('00000000000000aa', '00000000000000bb', '00000000000000cc'))
        self.assertEqual(self.java('absent', d, split), 'none', 'nothing lacking: the byte comparison decides')

    def test_other_versions_shaders(self):   # PEANUTS: tables that are the union of two versions (shader_versions), a dump of one (Mario Kart 8 Deluxe 4.0.0: 135 of 29,785 are 4.0.1's)
        d = self.tmp / 'union'; d.mkdir(exist_ok=True)
        head = '# kind: evidence\npackage\tindex\tstage\tdm_ctl_sha16\tsource\n'
        A, B, C, D = ('00000000000000' + k for k in ('aa', 'bb', 'cc', 'dd'))
        srcs = {A: '/Common/a.ptcl#BNSH@0x1000#var0', B: 'main#BNSH@0x12#var0', C: '/v200/Common/a.ptcl#BNSH@0x7e3000#var113', D: 'main@v200#BNSH@0x12#var0'}
        rows = lambda *ks: head + ''.join(f'cs_0.bin\t{i}\tcompute\t{k}\t{srcs.get(k, "src")}\n' for i, k in enumerate(ks))
        (d / 'shader_map.tsv').write_text(rows(A, B, C, D))
        (d / 'game.tsv').write_text('# a profile\ntitle_id\t0100000000000000\nshader_versions\tv100 v200\n')
        split = self.tmp / 'union_split.tsv'
        split.write_text(rows(A, B))
        line = '2 of 4 shaders in this app\'s table belong to other versions of the game (v200): not needed for v100'
        self.assertEqual(self.java('versions', d, split, 100), f'{C},{D} | v200 | {C},{D} | {line}', 'a dump of the first version lacks the second\'s own: no failure')
        self.assertEqual(self.java('absent', d, split), 'none', 'without the dump\'s version nothing is optional')
        self.assertEqual(self.java('versions', d, split, 300), 'none |  |  | none', 'a version the tables were not made from: as before')
        split.write_text(rows(A, C))
        self.assertEqual(self.java('versions', d, split, 100), f'none | v200 | {C},{D} | none', 'an untagged shader missing too: not explained by the versions, as before')
        self.assertEqual(self.java('versions', d, split, 200), 'none | v100 |  | none', 'the tags do not say what a later version dropped: as before')
        split.write_text(rows(A, B, C, D))
        self.assertEqual(self.java('versions', d, split, 100), f'none | v200 | {C},{D} | none', 'nothing lacking: the byte comparison decides, all keys required')
        split.write_text(rows(A, B, C))
        self.assertEqual(self.java('versions', d, split, 100), f'{D} | v200 | {C},{D} | 1 of 4 shaders in this app\'s table belong to other versions of the game (v200): not needed for v100')
        (d / 'shader_optional.tsv').write_text(B + '\tv100 only\n')   # what the tags cannot say, said by the profile (Super Mario Bros. Wonder)
        split.write_text(rows(A, C, D))
        self.assertEqual(self.java('versions', d, split, 200), f'{B} | v100 |  | none')
        (d / 'shader_optional.tsv').unlink()
        (d / 'game.tsv').write_text('shader_versions\tv100\n')   # one version: every shader of the map is needed
        split.write_text(rows(A, B))
        self.assertEqual(self.java('versions', d, split, 100), 'none |  |  | none')
        (d / 'game.tsv').write_text('shader_versions\tv100 v2000\n')   # v200 is not v2000
        self.assertEqual(self.java('versions', d, split, 100), 'none | v2000 |  | none')

    def test_mario_kart_8_deluxe_is_two_versions(self):   # PEANUTS: the profile as it is: 135 rows are 4.0.1's own, which a dump of 4.0.0 alone may lack
        prof = REPO / 'dm/games/0100152000022000'
        split = self.tmp / 'mk8_split.tsv'
        split.write_text(''.join(l + '\n' for l in (prof / 'shader_map.tsv').read_text().splitlines() if '\t/v1507328/' not in l and '@v1507328' not in l))
        out = self.java('versions', prof, split, 1441792).split(' | ')
        self.assertEqual(len(out[0].split(',')), 135)
        self.assertEqual(out[1], 'v1507328')
        self.assertEqual(out[0], out[2], 'the dump lacks exactly the other version\'s rows')
        self.assertEqual(out[3], '135 of 29,785 shaders in this app\'s table belong to other versions of the game (v1507328): not needed for v1441792')

    def test_missing_sources(self):   # PEANUTS: the keys a split lacks, each with the RomFS file its row names (the DLC-not-imported message's evidence)
        head = '# kind: evidence\npackage\tindex\tstage\tdm_ctl_sha16\tsource\n'
        prof, split = self.tmp / 'miss_profile.tsv', self.tmp / 'miss_split.tsv'
        rows = [('00000000000000aa', '/Common/a.ptcl#BNSH@0x1000#var0'), ('00000000000000dd', '/Course/Dlc/course.ptcl#BNSH@0xab000#var0'),
                ('00000000000000bb', '/Common/Gfx/agl.sarc/agl_common.sharcb#BAHS@0x10080'), ('00000000000000cc', 'main#BNSH@0x128f000#var0'),
                ('00000000000000dd', '/Course/Other/course.ptcl#BNSH@0x1#var0'), ('00000000000000ee', '/Course/Dlc/plain.bfsha')]
        prof.write_text(head + ''.join(f'cs_0.bin\t{i}\tcompute\t{k}\t{s}\n' for i, (k, s) in enumerate(rows)))
        split.write_text(head + 'cs_0.bin\t0\tcompute\t00000000000000aa\t/Common/a.ptcl#BNSH@0x1000#var0\n')
        self.assertEqual(self.java('missing', prof, split), '00000000000000bb=/Common/Gfx/agl.sarc/agl_common.sharcb,00000000000000cc=,'
                         '00000000000000dd=/Course/Dlc/course.ptcl,00000000000000ee=/Course/Dlc/plain.bfsha', 'by key, a key\'s first row, no path for main')
        self.assertEqual(self.java('missing', prof, prof), '', 'nothing missing')

    def test_selection_of_profiles(self):
        """Every profile with a selected set: the Java selection is what the Mac's selected build passes (shader_seen.tsv keys in shader_map.tsv)"""
        for seen in sorted((REPO / 'dm/games').glob('*/shader_seen.tsv')):
            mp = seen.parent / 'shader_map.tsv'
            keys = {c[3] for c in (l.rstrip('\n').split('\t') for l in mp.read_text().splitlines()) if len(c) > 3 and not c[0].startswith('#') and c[0] != 'package'}
            want = sorted({l[:16] for l in seen.read_text().splitlines() if re.match(r'[0-9a-f]{16}', l)} & keys)
            self.assertEqual(self.java('selection', seen.parent), ','.join(want), seen.parent.name)
            self.assertEqual(delta.selection(seen.read_text(), keys), want, 'vk_android_delta.py selection, which --publish-delta checks a manifest against')

    def test_translate_and_minutes(self):
        self.assertEqual(self.java('translate', '66d1dd2cd5ff=2322,b430e271aa8a=5000', 'b430e271aa8a,66d1dd2cd5ff'), '2322')
        self.assertEqual(self.java('translate', '66d1dd2cd5ff=2322', 'b430e271aa8a'), '-1')
        self.assertEqual(self.java('translate', '', '66d1dd2cd5ff'), '-1')
        self.assertEqual(self.java('translate', '66d1dd2cd5ff=0', '66d1dd2cd5ff'), '0')
        lo, hi, text = self.java('minutes', 22852).split(' ', 2)
        self.assertTrue(18 <= int(lo) <= 25 and 32 <= int(hi) <= 42, (lo, hi))   # the full step's 20-35 minutes (android/ONDEVICE.md)
        lo2, hi2, _ = self.java('minutes', 2322).split(' ', 2)
        self.assertTrue(int(lo2) < int(lo) and int(hi2) < int(hi) and int(lo2) >= 5)
        self.assertRegex(text, r'^about \d+-\d+ minutes$')
        # A whole Prepare: the rewrite and the shaders step, by the game's shader count (DKB 22,852 within the 30-45 minutes measured and estimated, MKW 11,604 less)
        dkb_match = re.fullmatch(r'about (\d+)-(\d+) minutes', self.java('job', 22852))
        assert dkb_match is not None   # PEANUTS(upstream-candidate): require the displayed duration range.
        dkb = [int(x) for x in dkb_match.groups()]
        mkw_match = re.fullmatch(r'about (\d+)-(\d+) minutes', self.java('job', 11604))
        assert mkw_match is not None   # PEANUTS(upstream-candidate): require the displayed duration range.
        mkw = [int(x) for x in mkw_match.groups()]
        self.assertTrue(dkb[0] >= int(lo) and 40 <= dkb[1] <= 50 and mkw[0] < dkb[0] and mkw[1] < dkb[1], (dkb, mkw))


class RequireAll(unittest.TestCase):
    """DMSH_VK_REQUIRE_ALL (the phone's shaders step) needs every shader the Mac's full build of the same version holds: a shader the profile's manifest has as "-"
    did not build there either and does not fail the step (Mario Kart World 1.8.0: 11,603 of 11,604 by design); without a manifest of this version every shader must build"""
    M = {'hashes': {'00000000000000aa': '0123456789abcdef', '00000000000000bb': '-'}}

    def test_not_built_there(self):
        self.assertEqual(delta.not_built_there(self.M, ['00000000000000bb']), {'00000000000000bb'})
        self.assertEqual(delta.not_built_there(self.M, ['00000000000000aa', '00000000000000bb', '00000000000000cc']), {'00000000000000bb'},
                         'a shader the Mac built, or one the manifest lacks, still fails the step')
        self.assertEqual(delta.not_built_there(None, ['00000000000000bb']), set(), 'no manifest of this version: every shader must build')

    def test_manifest_of_a_game_with_unbuilt_shaders_is_of_the_current_chain(self):
        """Mario Kart World's compute 078997bf631992c5 does not build (Ampere 0x481). A manifest of an older version excuses nothing (load_manifest: not of this version), so
        the phone's step stopped at 96 % with "1 of 11603 shaders did not build" once the chain moved (0.3.25, Forgejo #339). A game whose manifest has a "-" row needs one
        of the current chain; it may hold nothing but those rows (the entries a phone can reuse need a full Mac build)"""
        # PEANUTS(upstream-candidate): fail explicitly when the chain header has no version.
        chain_match = re.search(r'DMSH_VK_CHAIN "([0-9a-f]{12})"', (REPO / 'dm/gfx/nvn/dmsh_chain_vk.h').read_text())
        assert chain_match is not None
        chain = chain_match.group(1)
        for f in sorted((REPO / 'dm/games').glob('*/vk_delta.tsv')):
            m = delta.parse_manifest(f.read_text())
            if '-' in m['hashes'].values():
                self.assertEqual(m['version'], chain, f'{f.parent.name}: has shaders that do not build, so its manifest must be of DMSH_VK_CHAIN {chain} (a build of '
                                 'this tree excuses them only then): publish it (vk_android_build.py --publish-delta), or write the "-" rows alone')

    def test_entry_as_manifest(self):
        self.assertTrue(delta.entry_as_manifest('-', None), 'not built here, not built on the Mac: as the manifest has it')
        self.assertTrue(delta.entry_as_manifest(None, None))
        self.assertTrue(delta.entry_as_manifest('0123456789abcdef', '0123456789abcdef'))
        self.assertFalse(delta.entry_as_manifest('-', '0123456789abcdef'), 'built here, not on the Mac: a difference')
        self.assertFalse(delta.entry_as_manifest('0123456789abcdef', None), 'built on the Mac, not here')
        self.assertFalse(delta.entry_as_manifest('0123456789abcdef', 'fedcba9876543210'))

    def test_build_uses_them(self):
        src = (REPO / 'dm/gfx/tools/vk_android_build.py').read_text()
        self.assertIn('delta.not_built_there(_excuse,', src, 'REQUIRE_ALL takes the manifest\'s "-" shaders out of the failures')
        self.assertIn("_excuse = MANIFEST or load_manifest()[0]", src, 'a key list\'s build takes them from the manifest too')
        self.assertIn("MANIFEST, _why = (None, 'DMSH_VK_RAW') if RAW else load_manifest()", src, 'a key list uses the manifest (no "a key list" exception)')
        self.assertIn('delta.check(MANIFEST, keys, _hashes)', src)
        self.assertIn('delta.reuse_candidates(MANIFEST, keys, heads)', src)
        req = next(l for l in src.splitlines() if "os.environ.get('DMSH_VK_REQUIRE_ALL') == '1'" in l and l.startswith('if '))
        self.assertNotIn('want', req, 'REQUIRE_ALL holds for a key list (a selected set) too: Pokopia\'s card said Ready with 3,384 failed shaders')
        self.assertIn('if not entry_as_manifest(', (REPO / 'dm/gfx/tools/vk_android_delta.py').read_text(), 'the delta check takes a "-" shader not built as the manifest has it')

    def test_mkw_manifest(self):
        """Mario Kart World's manifest: its one shader that builds nowhere is "-", so a phone build of that version is complete without it"""
        # PEANUTS: the profile is a Switch 2 one Peanuts Native does not carry; its manifest (six lines) as it was
        m = delta.parse_manifest("# The Android shader library delta manifest (dm/gfx/tools/vk_android_delta.py, android/SHADERS.md#delta-updates): the hash of every shader's library entry in\n"
                                 '# the version below, from a full Mac build; "-" for a shader that did not build. Hashes only. "from" rows: shaders a phone with that older library translates\n'
                                 'version\tc1eff1d2d8c1\n'
                                 'game\t0400C3F00006E000\n'
                                 'inputs\ta2e9850bf2ce\n'
                                 '078997bf631992c5\t-\n')
        self.assertEqual(sorted(k for k, h in m['hashes'].items() if h == '-'), ['078997bf631992c5'])


if __name__ == '__main__':
    unittest.main()
