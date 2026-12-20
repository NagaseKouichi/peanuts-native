"""PEANUTS: version 9 paks (UE 4.25, PakFile_Version_FrozenIndex: One Piece Odyssey), legacy and frozen index, with archive entries the pak compressed with LZ5.

The pak's LZ5 blocks are stood in for by zlib streams, decoded by a stub decoder (a callable, and a worker script speaking DM_OODLE_SERVE's protocol for
ue_ondevice.decode): the reader only hands the blocks to the game's decoder, so the codec itself is not under test here."""
import hashlib
import os
from pathlib import Path
import shutil
import stat
import struct
import sys
import tempfile
import unittest
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'gfx/tools'))
import uepak

MAGIC, BLOCK = 0x5A6F12E1, 0x10000
METHODS = ['Zlib', 'LZ5', '', '', '']
WORKER = '''import struct, sys, zlib
i, o = sys.stdin.buffer, sys.stdout.buffer
while True:
    h = i.read(16)
    if len(h) < 16: break
    c, n = struct.unpack('<QQ', h); d = zlib.decompress(i.read(c))
    o.write(struct.pack('<Q', len(d)) + d); o.flush()
'''


def stub_lz5(b):
    return zlib.compress(b)


def stub_decode(b, k):
    return zlib.decompress(b)


def lslg(tag, n):
    return b'LSLG' + tag + bytes(range(256)) * (n // 256) + b'\0' * (n % 256)


def shader_archive(lz4):
    """A version 2 shader code archive (uepak.archive's layout), 3 shaders, two LZ4-compressed → (bytes, the raw shaders)"""
    raws = [lslg(b'SV', 3000), lslg(b'SP', 5000), lslg(b'SC', 700)]
    codes = [lz4.block.compress(raws[0], store_size=False), lz4.block.compress(raws[1], store_size=False), raws[2]]
    h = struct.pack('<II', 2, 1) + b'\x11' * 20 + struct.pack('<I', 3) + b''.join(hashlib.sha1(r).digest() for r in raws)
    h += struct.pack('<I', 1) + struct.pack('<IIII', 0, 3, 0, 0) + struct.pack('<I', 3)
    off = 0
    for c, r, fr in zip(codes, raws, (0, 3, 5)):
        h += struct.pack('<QIIB', off, len(c), len(r), fr); off += len(c)
    h += struct.pack('<I', 0) + struct.pack('<I3I', 3, 0, 1, 2)
    return h + b''.join(codes), raws


def serialized_entry(off, size, raw, meth, sha, blocks, bsz):   # FPakEntry before version 10 (method u32 since 4.23)
    b = struct.pack('<qqqi', off, size, raw, meth) + sha
    if meth: b += struct.pack('<i', len(blocks)) + b''.join(struct.pack('<qq', s, s + n) for s, n in blocks)
    return b + struct.pack('<BI', 0, bsz if meth else 0)


def build_data(files):
    out, ents = bytearray(), []
    for path, (raw, meth) in files.items():
        comp = [zlib.compress(c) if meth == 1 else stub_lz5(c) for c in (raw[i:i + BLOCK] for i in range(0, len(raw), BLOCK))] if meth else [raw]
        head = 53 + (4 + 16 * len(comp) if meth else 0)
        blocks, cur = [], head
        for c in comp: blocks.append((cur, len(c))); cur += len(c)
        size = sum(map(len, comp)); sha = hashlib.sha1(b''.join(comp)).digest(); off = len(out)
        bl = blocks if meth else []
        out += serialized_entry(0, size, len(raw), meth, sha, bl, BLOCK) + b''.join(comp)
        ents.append((path, off, size, len(raw), meth, sha, bl, BLOCK))
    return bytes(out), ents


def fstr(s):
    b = s.encode() + b'\0'
    return struct.pack('<i', len(b)) + b


def legacy_index(mount, ents):
    b = fstr(mount) + struct.pack('<i', len(ents))
    for path, *e in ents: b += fstr(path) + serialized_entry(*e)
    return b


class Image:   # memory image writer: {packed pointer (offset from the field << 1 | frozen), num, max}
    def __init__(self, root): self.b = bytearray(root)

    def arr(self, field, data, n, m=None):
        if n:
            while len(self.b) % 8: self.b.append(0)
            at = len(self.b); self.b += data
        else: at = field
        struct.pack_into('<Qii', self.b, field, ((at - field) << 1) | 1 if n else 0, n, n if m is None else m)
        return at

    def fstr(self, field, s):
        d = (s + '\0').encode('utf-16-le') if s else b''
        return self.arr(field, d, len(d) // 2)


def frozen_index(mount, ents):
    im = Image(88)
    im.fstr(0, mount)
    eat = im.arr(16, bytes(80 * len(ents)), len(ents))
    for i, (path, off, size, raw, meth, sha, bl, bsz) in enumerate(ents):
        e = eat + 80 * i
        struct.pack_into('<qqq', im.b, e, off, size, raw); im.b[e + 24:e + 44] = sha
        im.arr(e + 48, b''.join(struct.pack('<qq', s, s + n) for s, n in bl), len(bl))
        struct.pack_into('<IiB', im.b, e + 64, bsz, meth, 0)
    dirs = {}
    for i, (path, *_) in enumerate(ents):
        d, f = path.rsplit('/', 1); dirs.setdefault('/' + d + '/', []).append((f, i))
    dirs = [('/__gone__/', None)] + list(dirs.items())   # a free slot (allocation bit clear)

    def tmap(field, items, elem, put):
        at = im.arr(field, bytes(elem * len(items)), len(items))
        bits = bytearray((len(items) + 31) // 32 * 4)
        for k, (key, val) in enumerate(items):
            if val is None: continue
            bits[k // 8] |= 1 << (k % 8); im.fstr(at + elem * k, key); put(at + elem * k + 16, val)
        im.arr(field + 16, bytes(bits), len(items), len(bits) * 8)
    tmap(32, dirs, 80, lambda o, fs: tmap(o, fs, 32, lambda v, idx: struct.pack_into('<i', im.b, v, idx)))
    return bytes(im.b)


def make(path, files, kind):
    data, ents = build_data(files)
    idx = legacy_index('../../../', ents) if kind == 'legacy' else frozen_index('../../../', ents)
    names = b''.join(n.encode().ljust(32, b'\0') for n in METHODS)
    foot = bytes(16) + b'\0' + struct.pack('<IIqq', MAGIC, 9, len(data), len(idx)) + hashlib.sha1(idx).digest() + bytes([kind == 'frozen']) + names
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'wb') as f: f.write(data + idx + foot)


class PakV9(unittest.TestCase):
    def setUp(self):
        try: import lz4.block
        except ImportError: self.skipTest('python lz4 is not installed')
        self.tmp = tempfile.mkdtemp(prefix='uepak-v9-')
        self.addCleanup(shutil.rmtree, self.tmp)
        arch, self.raws = shader_archive(lz4)
        self.files = {
            'Kizok/Content/ShaderArchive-kizok-GLSL_SWITCH.ushaderbytecode': (arch + bytes(range(256)) * 600, 2),   # "LZ5", 3 blocks
            'Kizok/Content/ShaderArchive-Global-GLSL_SWITCH.ushaderbytecode': (arch, 1),
            'Engine/GlobalShaderCache-GLSL_SWITCH.bin': (b'GSC' * 5000, 0),
            'Kizok/Content/Maps/Title.uexp': (b'\x01\x02' * 40000, 1),
            'Kizok/Content/Maps/Title.uasset': (b'\xc1\x83\x2a\x9e' * 4000, 2),
        }

    def pak(self, kind, files=None):
        p = os.path.join(self.tmp, kind, 'romfs/Kizok/Content/Paks/pakchunk0-Switch.pak')
        make(p, files or self.files, kind)
        return p, os.path.join(self.tmp, kind, 'romfs')

    def test_footer_and_index(self):
        for kind in ('legacy', 'frozen'):
            with self.subTest(kind=kind):
                p, romfs = self.pak(kind)
                with open(p, 'rb') as f:
                    self.assertEqual(uepak.magic_back(f), (0xcd, 9))
                    enc, _, _, methods, ver = uepak.footer(f)
                    self.assertEqual((enc, methods, ver), (0, METHODS, 9))
                    self.assertEqual(uepak.frozen(f), kind == 'frozen')
                self.assertIs(uepak.inline_shaders(p), False)
                self.assertEqual(uepak.unreal_paks(romfs, inline=False), [p])
                pk = uepak.Pak(p)
                self.assertEqual(pk.mount, '../../../')
                self.assertEqual(sorted(pk.files), sorted(self.files))
                for path, (raw, meth) in self.files.items():
                    self.assertEqual(pk.entry(path)['method'], ('', 'Zlib', 'LZ5')[meth])
                    self.assertEqual(pk.read(path, decode=stub_decode), raw)
                with self.assertRaisesRegex(ValueError, 'LZ5-compressed'):
                    pk.read('Kizok/Content/Maps/Title.uasset')

    def test_job_and_ondevice_decode(self):
        import ue_ondevice
        worker = os.path.join(self.tmp, 'stub-lz5-worker')
        with open(worker, 'w') as f: f.write(f'#!{sys.executable}\n' + WORKER)
        os.chmod(worker, os.stat(worker).st_mode | stat.S_IXUSR)
        for kind in ('legacy', 'frozen'):
            with self.subTest(kind=kind):
                p, romfs = self.pak(kind)
                work, out = os.path.join(self.tmp, kind, 'work'), os.path.join(self.tmp, kind, 'out')
                listing, n = uepak.job(romfs, os.path.join(self.tmp, 'no-main'), work, pak_decode=stub_decode)
                self.assertEqual(n, 0)
                self.assertEqual(sorted((x['name'], x['shaders'], x['compression']) for x in listing),
                                 [('ShaderArchive-Global-GLSL_SWITCH.ushaderbytecode', 3, 'LZ4'), ('ShaderArchive-kizok-GLSL_SWITCH.ushaderbytecode', 3, 'LZ4')])
                for nm in uepak.finish(work, out):
                    b = open(os.path.join(out, nm), 'rb').read(); a = uepak.archive(b)
                    self.assertEqual([b[a['code'] + o:a['code'] + o + s] for o, s, _, _ in a['shaders']], self.raws)
                env = {k: os.environ.pop(k) for k in ('DM_OODLE_OOZ', 'DM_OODLE_OOZ_LIB', 'DM_UE_HOST', 'DM_UE_HOST_LIB', 'DM_UE_MODULES', 'DM_OODLE_OOZ_USED') if k in os.environ}
                try:
                    with self.assertRaisesRegex(ValueError, 'no host to decode it'):
                        ue_ondevice.decode(romfs, os.path.join(self.tmp, 'no-main'), os.path.join(self.tmp, kind, 'ue_none'))
                    os.environ['DM_OODLE_OOZ'] = worker
                    d = ue_ondevice.decode(romfs, os.path.join(self.tmp, 'no-main'), os.path.join(self.tmp, kind, 'ue_dev'))
                    self.assertEqual(sorted(x for x in os.listdir(d) if x.endswith('.ushaderbytecode')),
                                     ['ShaderArchive-Global-GLSL_SWITCH.ushaderbytecode', 'ShaderArchive-kizok-GLSL_SWITCH.ushaderbytecode'])
                finally:
                    os.environ.pop('DM_OODLE_OOZ', None); os.environ.update(env)

    def test_movie_pak_is_neither(self):
        for kind in ('legacy', 'frozen'):
            with self.subTest(kind=kind):
                p, _ = self.pak(kind, {'Kizok/Content/Movies/op.usm': (b'CRID' * 4000, 2)})
                self.assertIsNone(uepak.inline_shaders(p))

    # PEANUTS(upstream-candidate): UE4 v9 pak carrying GlobalShaderCache alongside IoStore export bundles (Demon Slayer 1.53).
    def test_v9_global_shader_cache_with_iostore_containers(self):
        toc_magic = b'-==--==--==--==-'
        for kind in ('legacy', 'frozen'):
            with self.subTest(kind=kind):
                p, _ = self.pak(kind, {'Engine/GlobalShaderCache-GLSL_SWITCH.bin': (b'GSC' * 100, 0)})
                self.assertIs(uepak.inline_shaders(p), False)
                utoc = os.path.join(os.path.dirname(p), 'pakchunk0-Switch.utoc')
                # Minimal TOC v2 with 1 ExportBundleData chunk (type 1) and no ShaderCodeLibrary.
                head = bytearray(144)
                head[:16] = toc_magic
                head[16] = 2
                struct.pack_into('<9I', head, 20, 144, 1, 1, 12, 0, 32, 4096, 0, 1)
                cid = struct.pack('<QHBB', 1, 0, 0, uepak.IO_EXPORT_BUNDLE_427)
                rng = (0).to_bytes(5, 'big') + (16).to_bytes(5, 'big')
                blk = (0).to_bytes(5, 'little') + (16).to_bytes(3, 'little') + (16).to_bytes(3, 'little') + b'\0'
                with open(utoc, 'wb') as f:
                    f.write(head + cid + rng + blk)
                with open(utoc[:-5] + '.ucas', 'wb') as f:
                    f.write(b'\0' * 16)
                self.assertIs(uepak.inline_shaders(p), True)

    def test_unread_footer_is_red(self):
        import contextlib, io
        p, romfs = self.pak('legacy')
        b = bytearray(open(p, 'rb').read()); struct.pack_into('<I', b, len(b) - 0xcd + 4, 99)   # a pak version this reader does not know
        open(p, 'wb').write(b)
        out = io.StringIO()
        with contextlib.redirect_stdout(out): self.assertEqual(uepak.unreal_paks(romfs), [])
        self.assertIn('[RED]', out.getvalue())
        open(os.path.join(romfs, 'Kizok/Content/Paks/other.pak'), 'wb').write(b'\0' * 300)   # no magic: not an Unreal pak, nothing printed
        os.remove(p); out = io.StringIO()
        with contextlib.redirect_stdout(out): self.assertEqual(uepak.unreal_paks(romfs), [])
        self.assertEqual(out.getvalue(), '')

    def test_damaged_frozen_image(self):
        b = bytearray(frozen_index('../../../', build_data(self.files)[1])); b[0] &= ~1
        with self.assertRaisesRegex(ValueError, 'not a frozen one'):
            uepak.frozen_index(bytes(b), METHODS)
        ents = build_data(self.files)[1]
        with self.assertRaisesRegex(ValueError, 'names entry'):
            uepak.frozen_index(_bad_idx(frozen_index('../../../', ents), len(ents)), METHODS)

    def test_zstd_blocks(self):
        z = uepak.zstd_mod()
        raw = b'LSLG_ZSTD_BLOCK_' * 9000   # 144,000 bytes -> 3 blocks at BLOCK=0x10000
        comp = [z.compress(raw[i:i + BLOCK]) for i in range(0, len(raw), BLOCK)]
        head = 53 + 4 + 16 * len(comp)
        blocks, cur = [], head
        for c in comp: blocks.append((cur, len(c))); cur += len(c)
        size = sum(map(len, comp)); sha = hashlib.sha1(b''.join(comp)).digest()
        body = serialized_entry(0, size, len(raw), 1, sha, blocks, BLOCK) + b''.join(comp)
        idx = legacy_index('../../../', [('Engine/GlobalShaderCache-GLSL_SWITCH.bin', 0, size, len(raw), 1, sha, blocks, BLOCK)])
        foot = bytes(16) + b'\x00' + struct.pack('<IIQQ', MAGIC, 9, len(body), len(idx)) + hashlib.sha1(idx).digest() + b'\x00'
        for m in ('zstd', 'Zlib', '', '', ''): foot += m.encode().ljust(32, b'\x00')
        p = os.path.join(self.tmp, 'zstd.pak')
        with open(p, 'wb') as f: f.write(body + idx + foot)
        pk = uepak.Pak(p)
        self.assertEqual(pk.read('Engine/GlobalShaderCache-GLSL_SWITCH.bin'), raw)
        with self.assertRaises(z.ZstdError):
            uepak.zstd_block(b'not a zstd stream', 16)
        with self.assertRaises(z.ZstdError):
            uepak.zstd_block(comp[0], 10)
        bad_body = serialized_entry(0, size, len(raw), 1, sha, blocks, BLOCK) + (b'\xff' * len(comp[0])) + b''.join(comp[1:])
        p_bad = os.path.join(self.tmp, 'zstd-bad.pak')
        with open(p_bad, 'wb') as f: f.write(bad_body + idx + foot)
        with self.assertRaisesRegex(ValueError, 'does not decode'):
            uepak.Pak(p_bad).read('Engine/GlobalShaderCache-GLSL_SWITCH.bin')


def _bad_idx(img, n):
    """The image with every inner TMap value (entry index) set past the entries: a damaged index names an entry that does not exist"""
    b = bytearray(img)
    mount_entries = 32
    m = struct.unpack_from('<Qii', b, mount_entries)
    outer = mount_entries + (m[0] >> 1)
    for k in range(m[1]):
        e = outer + 80 * k
        q = struct.unpack_from('<Qii', b, e + 16)
        if not q[1]: continue
        inner = e + 16 + (q[0] >> 1)
        for j in range(q[1]): struct.pack_into('<i', b, inner + 32 * j + 16, n + 5)
    return bytes(b)


if __name__ == '__main__':
    unittest.main()
