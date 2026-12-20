"""A version 8 pak whose files are Zstd blocks (Unreal Engine 4.23, BRAVELY DEFAULT II: 155,207 of the 158,818 files of Sunrise-E-Switch.pak): uepak.Pak.read decodes them with
compression.zstd (uepak.zstd_block), each block no further than its raw size, and refuses a block that does not decode or decodes to another size. Synthetic paks, no game files or keys."""
import struct
import sys
import tempfile
import unittest
import zlib
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(REPO / 'dm/gfx/tools'))
import uepak

zstd = uepak.zstd_mod()
METHODS = ('Zlib', 'Zstd')   # the footer's compression method names, as in BRAVELY DEFAULT II's pak
BLOCK = 0x10000


def fstr(s):
    b = s.encode() + b'\0'
    return struct.pack('<i', len(b)) + b


def pak(path, files, mount='../../../Sunrise-E/Content/'):
    """A version 8 pak, index not encrypted: {name: (method or '', [stored blocks], raw size)}, each file's FPakEntry (53 bytes, + 4 + 16 per block) in front of its blocks,
    block offsets from the entry, the version 4 index and version 11's footer"""
    data, index = b'', b''
    for name, (method, blocks, raw) in files.items():
        off = len(data)
        head = 53 + (4 + 16 * len(blocks) if method else 0)
        meth = METHODS.index(method) + 1 if method else 0
        spans, at = [], head
        for b in blocks: spans.append((at, at + len(b))); at += len(b)
        stored = sum(map(len, blocks))
        data += bytes(head) + b''.join(blocks)
        index += fstr(name) + struct.pack('<qqqi', off, stored, raw, meth) + bytes(20)
        if meth: index += struct.pack('<i', len(spans)) + b''.join(struct.pack('<qq', s, t) for s, t in spans)
        index += struct.pack('<BI', 0, BLOCK if meth else 0)
    index = fstr(mount) + struct.pack('<i', len(files)) + index
    ioff = len(data); data += index
    names = b''.join(m.encode().ljust(32, b'\0') for m in METHODS).ljust(32 * 5, b'\0')
    foot = bytes(16) + b'\x00' + struct.pack('<IIQQ', uepak.PAK_MAGIC, 8, ioff, len(index)) + bytes(20) + names
    path.write_bytes(data + foot)


def zstd_blocks(raw):
    return [zstd.compress(raw[i:i + BLOCK]) for i in range(0, len(raw), BLOCK)]


class ZstdBlocks(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(); self.addCleanup(self.tmp.cleanup)   # after the pak's file is closed (cleanups run last first)
        self.path = Path(self.tmp.name) / 'Sunrise-E-Switch.pak'
        self.big = bytes(range(256)) * 600 + b'tail'   # 153,604 bytes: three blocks, the last one short
        self.small = b'LSLG' + b'\x01' * 100
        self.zl = b'zlib beside zstd ' * 9

    def write(self, **over):
        files = {'Engine/GlobalShaderCache-GLSL_SWITCH.bin': ('Zstd', zstd_blocks(self.big), len(self.big)),
                 'Maps/A.uexp': ('Zstd', zstd_blocks(self.small), len(self.small)),
                 'Maps/B.uexp': ('Zlib', [zlib.compress(self.zl)], len(self.zl)),
                 'Maps/C.uasset': ('', [b'stored'], 6)}
        files.update(over)
        pak(self.path, files)
        p = uepak.Pak(str(self.path)); self.addCleanup(p.f.close)
        return p

    def test_reads_zstd_zlib_and_stored_files(self):
        p = self.write()
        self.assertEqual(p.version, 8)
        self.assertEqual(p.methods[:2], ['Zlib', 'Zstd'])
        self.assertEqual(p.files['Engine/GlobalShaderCache-GLSL_SWITCH.bin']['method'], 'Zstd')
        self.assertEqual(len(p.files['Engine/GlobalShaderCache-GLSL_SWITCH.bin']['blocks']), 3)
        self.assertEqual(p.read('Engine/GlobalShaderCache-GLSL_SWITCH.bin'), self.big)
        self.assertEqual(p.read('Maps/A.uexp'), self.small)
        self.assertEqual(p.read('Maps/B.uexp'), self.zl)
        self.assertEqual(p.read('Maps/C.uasset'), b'stored')

    def test_a_damaged_block_is_refused(self):
        bad = zstd_blocks(self.small)[0]
        bad = bad[:6] + bytes(b ^ 0xff for b in bad[6:])
        p = self.write(**{'Maps/A.uexp': ('Zstd', [bad], len(self.small))})
        with self.assertRaisesRegex(ValueError, r'Maps/A\.uexp block 0 does not decode'): p.read('Maps/A.uexp')

    def test_a_block_longer_than_its_raw_size_is_refused(self):
        p = self.write(**{'Maps/A.uexp': ('Zstd', zstd_blocks(self.small), len(self.small) - 1)})   # the index says one byte less than the frame holds
        with self.assertRaisesRegex(ValueError, r'Maps/A\.uexp block 0 does not decode \(the stream does not end within'): p.read('Maps/A.uexp')

    def test_a_block_shorter_than_its_raw_size_is_refused(self):
        p = self.write(**{'Maps/A.uexp': ('Zstd', zstd_blocks(self.small), len(self.small) + 1)})
        with self.assertRaisesRegex(ValueError, r'Maps/A\.uexp block 0 decodes to 0x68 bytes, not 0x69'): p.read('Maps/A.uexp')

    def test_the_block_function_alone(self):
        f = zstd.compress(b'x' * 5000)
        self.assertEqual(uepak.zstd_block(f, 5000), b'x' * 5000)
        with self.assertRaises(zstd.ZstdError): uepak.zstd_block(f, 4999)


if __name__ == '__main__':
    unittest.main()
