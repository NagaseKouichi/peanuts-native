"""MonoGame MGFX effects, versions 8 and 10, laid out as MonoGame's Effect.cs reads them. Synthetic code and control data only."""
import struct
import unittest

from dm.tools.tests.test_split_gzip import fz, ss


def effect(version):
    wide = version == 10
    count = (lambda n: struct.pack('<I', n)) if wide else (lambda n: bytes([n]))
    out = b'MGFX' + bytes([version, 0x28]) + struct.pack('<I', 0x1234)
    out += count(1) + b'\x02cb' + struct.pack('<h', 16) + count(1) + (struct.pack('<IH', 0, 0) if wide else struct.pack('<BH', 0, 0))   # one constant buffer, one parameter
    out += count(2)
    for vertex, (ctl, code) in ((1, fz.VS), (0, fz.PS)):
        bytecode = struct.pack('<I', len(ctl)) + ctl + struct.pack('<I', len(code)) + code
        out += bytes([vertex]) + struct.pack('<I', len(bytecode)) + bytecode
        out += b'\x00' + b'\x01\x00' + b'\x00'   # no samplers, constant buffer 0, no attributes
    out += count(1) + b'\x00\x03' + b'\x01p' + b'\x00' + count(0) + b'\x01\x01' + count(0) + count(0) + struct.pack('<f', 1.0)   # one single parameter
    out += count(1) + b'\x01t' + count(0) + count(1) + b'\x01p' + count(0) + count(0) + count(1) + b'\x00\x00\x00'   # a technique, a pass: vertex 0, pixel 1, no states
    return out + (b'MGFX' if wide else b'')


class MgfxEffect(unittest.TestCase):
    def test_versions_8_and_10_give_both_shaders(self):
        for version in (8, 10):
            with self.subTest(version=version):
                got = ss.mgfx_effect(effect(version), 0, '/e.xnb')
                self.assertEqual(got, [('/e.xnb#MGFX@0x0#0', 'vs', *fz.VS), ('/e.xnb#MGFX@0x0#1', 'ps', *fz.PS)])

    def test_stray_version_10_tag_is_not_an_effect(self):
        stray = b'MGFX\x0a\x28' + bytes(4) + struct.pack('<I', 1) + b'\x00' + bytes(2) + b'\x01'   # a constant buffer whose parameter count runs past the data
        self.assertIsNone(ss.mgfx_effect(stray, 0, '/notes.bin'))

    def test_trailing_tag_only_after_version_10(self):
        with self.assertRaisesRegex(SystemExit, 'the effect ends at'):
            ss.mgfx_effect(effect(8) + b'MGFX', 0, '/e.xnb')


if __name__ == '__main__':
    unittest.main()
