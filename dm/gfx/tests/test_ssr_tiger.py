"""Read a TAFS version 3 .tiger set with synthetic tables: its index, one DRM record with a type 9 section, the CDRM section and one BAAD entry in it."""
from pathlib import Path
import os
import struct
import sys
import tempfile
import types
import unittest
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
import ssr_tiger as t

SS = types.SimpleNamespace(open=open, os=os)   # the split's romfs-aware open and os, for plain files


def pixel_shader():
    code, ctl = bytearray(0x80), bytearray(0x708)
    code[:4] = t.GFX_MAGIC
    struct.pack_into('<I', code, 0x30, 5 << 10)   # SPH stage 5: pixel
    ctl[:4] = t.CTL_MAGIC
    struct.pack_into('<I', ctl, 0x20, len(ctl))
    struct.pack_into('<I', ctl, 0x704, len(code))
    return bytes(code), bytes(ctl)


def tiger_set(d, stem='shaders'):
    """stem.000.tiger: the TAFS index at 0, a DRM record at 0x800 naming one type 9 section, its CDRM section at 0x1000; → (path, the section's stored size)"""
    code, ctl = pixel_shader()
    entry = t.BAAD_MAGIC + struct.pack('<I', 8 + len(code) + len(ctl)) + code + ctl
    payload = struct.pack('<3I', 1, 4, 0) + struct.pack('<I', 12) + entry   # one offset, relative to byte 4: the entry at 16
    z = zlib.compress(payload)
    cdrm = t.CDRM_HDR.pack(t.CDRM_MAGIC, 0, 1, 0) + t.CDRM_BLK.pack(2, len(z)) + bytes(8) + z   # blocks start 16-aligned
    drm = t.DRM_HDR.pack(t.DRM_VERSION, 0, 0, 0, 0, 0, 1, 0) + t.DRM_SEC.pack(0, t.DRM_TYPE_SHADER, 0, 0, 0) + t.DRM_LOC.pack(0, 0x1000, len(cdrm), 0)
    index = t.TAFS_HDR.pack(t.TAFS_MAGIC, t.TAFS_VERSION, 1, 1, 0, b'NX64') + t.TAFS_ENT.pack(0, 0, len(drm), 0x800)   # part 0 in the low 11 bits
    b = bytearray(0x1000 + len(cdrm))
    b[:len(index)], b[0x800:0x800 + len(drm)], b[0x1000:] = index, drm, cdrm
    p = os.path.join(d, stem + '.000.tiger')
    with open(p, 'wb') as f: f.write(b)
    return p, len(cdrm)


class Tiger(unittest.TestCase):
    def test_job_and_shader(self):
        with tempfile.TemporaryDirectory() as d:
            p, n = tiger_set(d)
            jobs, seen = t.jobs(SS, [(p, 'Data/shaders.000.tiger')])
            self.assertEqual(jobs, [(p, 'Data/shaders.000.tiger', (t.JOB, ((0x1000, n),)))])
            self.assertEqual(seen, {p})
            out = []
            t.shaders(SS, p, 'Data/shaders.000.tiger', jobs[0][2][1], out)
            self.assertEqual([(w, s, len(c), len(k)) for w, s, c, k in out], [('/Data/shaders.000.tiger#TIGER@0x1000@0x10', 'ps', 0x708, 0x80)])
            self.assertIn(t.SINGLE_STAGE[0], out[0][0])   # the split takes each as a program of one stage

    def test_not_a_set(self):
        with tempfile.TemporaryDirectory() as d:
            p = os.path.join(d, 'other.000.tiger')
            with open(p, 'wb') as f: f.write(b'NOPE' + bytes(60))
            self.assertEqual(t.jobs(SS, [(p, 'other.000.tiger')]), ([], set()))

    def test_damaged_section_is_red_not_a_crash(self):
        with tempfile.TemporaryDirectory() as d:
            p, n = tiger_set(d)
            out = []
            t.shaders(SS, p, 'shaders.000.tiger', ((0x800, n),), out)   # the DRM record, not a CDRM section
            self.assertEqual(out, [])


if __name__ == '__main__':
    unittest.main()
