"""Telltale .ttarch2 archives (NCTT/4ATT with ZCTT chunked Deflate) give both graphics and headerless compute shaders to the split. Synthetic bytes only."""
import contextlib
import io
import struct
import tempfile
import unittest
import zlib
from pathlib import Path

from dm.tools.tests.test_split_gzip import fz, ss


def headerless_cs():
    """A compute shader whose code area has no CS_MAGIC header, identified by its control section's thread-group size at +0x748."""
    code = bytes.fromhex('0f00000000000000') * 16
    ctl = bytearray(0x880)
    ctl[:4] = ss.CTL_MAGIC
    struct.pack_into('<I', ctl, 0x20, 0x880)
    struct.pack_into('<I', ctl, 0x704, len(code))
    struct.pack_into('<3I', ctl, 0x748, 8, 8, 1)
    return bytes(ctl), code


def archive(payload, chunk_sz=0x1000):
    names = b'test.t3fxpack\x00'
    header = b'NCTT' + struct.pack('<Q', 0) + b'4ATT' + struct.pack('<II', len(names), 1)
    toc = bytes(28)
    chunks = [payload[i:i + chunk_sz] for i in range(0, len(payload), chunk_sz)] or [b'']
    comp = [zlib.compress(c)[2:-4] for c in chunks]
    z_hdr_len = 12 + (len(comp) + 1) * 8
    offs = [z_hdr_len]
    for c in comp:
        offs.append(offs[-1] + len(c))
    zctt = b'ZCTT' + struct.pack('<II', chunk_sz, len(comp)) + struct.pack(f'<{len(offs)}Q', *offs) + b''.join(comp)
    return header + toc + names + zctt


class Ttarch2Split(unittest.TestCase):
    def scan(self, data, name='WDG_nx_Shaders_mem.ttarch2'):
        with tempfile.TemporaryDirectory() as t, contextlib.redirect_stdout(io.StringIO()) as log:
            path = Path(t) / name
            path.write_bytes(data)
            jobs, paths = ss.ttarch2_jobs([(str(path), name)])
            keys = {}
            for job in jobs:
                rel, found, pairs, extra = ss.scan_file(job)
                self.assertEqual(extra, {})
                keys.update(found)
        return paths, keys, log.getvalue()

    def test_graphics_and_headerless_compute(self):
        ps_ctl, ps_code = fz.PS
        cs_ctl, cs_code = headerless_cs()
        payload = ps_code + bytes(4) + ps_ctl + bytes(0x40) + cs_code + bytes(4) + cs_ctl
        paths, keys, log = self.scan(archive(payload))
        self.assertEqual(len(paths), 1)
        self.assertEqual(sorted(v[1] for v in keys.values()), ['cs', 'ps'])
        self.assertEqual(log, '')
        self.assertTrue(all('#TT2@' in v[0] for v in keys.values()))

    def test_non_ttarch2_ignored(self):
        paths, keys, log = self.scan(b'NOT_TTARCH2' * 8)
        self.assertEqual(paths, set())
        self.assertEqual(keys, {})
        self.assertEqual(log, '')


if __name__ == '__main__':
    unittest.main()
