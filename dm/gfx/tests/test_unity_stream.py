"""Streaming UnityFS bundle reading (unityfs.iter_bundle_files and shader_split.scan_whole)."""
import io
import os
import lzma
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest import mock

try:
    import lz4.block as lz4_block
except ImportError:
    lz4_block = None

TOOLS = Path(__file__).resolve().parents[1] / 'tools'
sys.path.insert(0, str(TOOLS))
_had = os.environ.get('DM_GAME'); os.environ['DM_GAME'] = '010061D00DB74000'
import shader_split
if _had is None: del os.environ['DM_GAME']
else: os.environ['DM_GAME'] = _had
import unityfs


def serialized_blob(size=0x120, ver=17):
    """Minimal byte payload accepted by unityfs.is_serialized()."""
    if ver >= 22:
        hdr = struct.pack('>IIII', 0, 0, ver, 0) + bytes(4) + struct.pack('>Iqq', 0x40, size, 0x80)
    else:
        hdr = struct.pack('>IIII', 0x40, size, ver, 0x80) + bytes(4)
    return hdr.ljust(size, b'\xaa')


def build_bundle(nodes_data, block_size=128, comp=0, fmt=6, trailing_info=False, pad_start=False):
    """Pack [(name, bytes)] into a valid UnityFS bundle (comp: 0=none, 1=LZMA, 2=LZ4)."""
    stream = bytearray()
    nodes = []
    for name, payload in nodes_data:
        off = len(stream)
        stream += payload
        nodes.append((off, len(payload), name))
    blocks = []
    block_blobs = []
    if comp == 1:
        filters = [{'id': lzma.FILTER_LZMA1, 'dict_size': 1 << 16, 'lc': 3, 'lp': 0, 'pb': 2}]
        props = (2 * 5 + 0) * 9 + 3
        comp_bytes = struct.pack('<BI', props, 1 << 16) + lzma.compress(bytes(stream), format=lzma.FORMAT_RAW, filters=filters)
        blocks.append((len(stream), len(comp_bytes), 1))
        block_blobs.append(comp_bytes)
    else:
        for i in range(0, len(stream), block_size):
            chunk = bytes(stream[i:i + block_size])
            if comp == 0:
                c = chunk
            else:
                c = lz4_block.compress(chunk, store_size=False)
            blocks.append((len(chunk), len(c), comp))
            block_blobs.append(c)
    info = bytearray(16)
    info += struct.pack('>i', len(blocks))
    for u, c, fl in blocks:
        info += struct.pack('>IIH', u, c, fl)
    info += struct.pack('>i', len(nodes))
    for off, sz, name in nodes:
        info += struct.pack('>qqI', off, sz, 4) + name.encode('utf-8') + b'\0'
    info_comp_kind = 2 if comp == 2 else 0
    info_comp = lz4_block.compress(bytes(info), store_size=False) if info_comp_kind == 2 else bytes(info)
    flags = info_comp_kind | (0x80 if trailing_info else 0) | (0x200 if pad_start else 0)
    prefix = b'UnityFS\0' + struct.pack('>I', fmt) + b'5.x.x\0' + b'2018.4.1f1\0'
    hdr_end = len(prefix) + 20
    pad_fmt = (-hdr_end) & 15 if fmt >= 7 else 0
    if trailing_info:
        data_off = hdr_end + pad_fmt
        pad_data = (-data_off) & 15 if pad_start else 0
        total = data_off + pad_data + sum(len(b) for b in block_blobs) + len(info_comp)
        hdr = prefix + struct.pack('>qIII', total, len(info_comp), len(info), flags) + bytes(pad_fmt) + bytes(pad_data)
        return hdr + b''.join(block_blobs) + info_comp
    else:
        data_off = hdr_end + pad_fmt + len(info_comp)
        pad_data = (-data_off) & 15 if pad_start else 0
        total = data_off + pad_data + sum(len(b) for b in block_blobs)
        hdr = prefix + struct.pack('>qIII', total, len(info_comp), len(info), flags) + bytes(pad_fmt) + info_comp + bytes(pad_data)
        return hdr + b''.join(block_blobs)


class UnityStreamTests(unittest.TestCase):
    def _check_skips_non_serialized(self, comp):
        ser1 = serialized_blob(0x120, ver=17)
        ress = b'RES_DATA' * 4096   # 32 KiB non-serialized blob across 256 blocks
        ser2 = serialized_blob(0x140, ver=22)
        bundle = build_bundle([
            ('globalgamemanagers', ser1),
            ('sharedassets0.assets.resS', ress),
            ('resources.assets', ser2),
        ], block_size=128, comp=comp, fmt=6, trailing_info=True)

        self.assertEqual(
            unityfs.bundle_files(bundle),
            [('globalgamemanagers', ser1), ('sharedassets0.assets.resS', ress), ('resources.assets', ser2)],
        )

        calls = 0
        orig_decomp = unityfs._decomp
        def counting_decomp(raw, size, kind):
            nonlocal calls
            calls += 1
            return orig_decomp(raw, size, kind)

        with mock.patch.object(unityfs, '_decomp', side_effect=counting_decomp):
            got = list(unityfs.iter_bundle_files(io.BytesIO(bundle), only_serialized=True))

        self.assertEqual(got, [('globalgamemanagers', ser1), ('resources.assets', ser2)])
        self.assertLess(calls, 15)

    def test_skips_non_serialized_blocks_uncompressed(self):
        self._check_skips_non_serialized(comp=0)

    @unittest.skipUnless(lz4_block is not None, 'no lz4')
    def test_skips_non_serialized_blocks_lz4(self):
        self._check_skips_non_serialized(comp=2)

    def test_header_crossing_block_boundary_and_fmt7_padding(self):
        pad = b'x' * 112   # puts ser1 header at offset 112..160 across the 128-byte block boundary
        ser1 = serialized_blob(0x100, ver=21)
        bundle = build_bundle([('pad.bin', pad), ('level0', ser1)], block_size=128, comp=0, fmt=7, trailing_info=False, pad_start=True)
        got = list(unityfs.iter_bundle_files(io.BytesIO(bundle), only_serialized=True))
        self.assertEqual(got, [('level0', ser1)])
        self.assertEqual(unityfs.bundle_files(bundle), [('pad.bin', pad), ('level0', ser1)])

    def test_lzma_bundle_streaming(self):
        ser1 = serialized_blob(0x120, ver=17)
        ress = b'AUDIO_BLOB' * 2048
        ser2 = serialized_blob(0x140, ver=22)
        bundle = build_bundle([
            ('globalgamemanagers', ser1),
            ('sharedassets0.resource', ress),
            ('resources.assets', ser2),
        ], comp=1, fmt=6, trailing_info=True)
        got = list(unityfs.iter_bundle_files(io.BytesIO(bundle), only_serialized=True))
        self.assertEqual(got, [('globalgamemanagers', ser1), ('resources.assets', ser2)])
        self.assertEqual(
            unityfs.bundle_files(bundle),
            [('globalgamemanagers', ser1), ('sharedassets0.resource', ress), ('resources.assets', ser2)],
        )

    def test_scan_whole_streams_unityfs_without_plain_blob(self):
        ser1 = serialized_blob(0x120, ver=17)
        bundle = build_bundle([('data.resS', b'RAW' * 1024), ('mainData', ser1)], block_size=128, comp=0)
        with tempfile.TemporaryDirectory() as tmp:
            path = str(Path(tmp) / 'data.unity3d')
            Path(path).write_bytes(bundle)
            seen = []
            def fake_iter(sers, label, out, trees):
                for node, x in sers:
                    seen.append((node, len(x)))
                return set()
            with mock.patch.object(shader_split, 'plain_blob', side_effect=AssertionError('plain_blob must not run on UnityFS')), \
                 mock.patch.object(shader_split, '_unity_shaders_iter', side_effect=fake_iter):
                rel, uniq, pairs, trees = shader_split.scan_whole(path, 'Data/data.unity3d', bundle[:16], shader_split.Shaders(), {})
            self.assertEqual(rel, 'Data/data.unity3d')
            self.assertEqual(seen, [('mainData', len(ser1))])

            with mock.patch.object(shader_split, 'plain_blob', side_effect=AssertionError('plain_blob must not run on UnityFS')), \
                 mock.patch.object(shader_split, '_unity_shaders_iter', side_effect=unityfs.NoTree('missing')):
                rel, uniq, pairs, extra = shader_split.scan_whole(path, 'Data/data.unity3d', bundle[:16], shader_split.Shaders(), {})
            self.assertEqual(extra, 'defer')


if __name__ == '__main__':
    unittest.main()
