"""shader_split: Visual Concepts 2K's ZIP archives in main (ssr_vc2k_main, a main reader of shader_readers.py): a *.shader member holding a VC2K record is read as one single-stage shader; a .shader member
of another form, a member with another name and a main with no '.shader' give nothing. No game files needed."""
import io
import os
import struct
import sys
import unittest
import zipfile
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(REPO / 'dm/gfx/tools'))
_had = os.environ.get('DM_GAME'); os.environ['DM_GAME'] = '010029B0118E8000'   # shader_split loads a profile at import; other tests expect no default game
import shader_split as ss
import ssr_vc2k_main
if _had is None: del os.environ['DM_GAME']
else: os.environ['DM_GAME'] = _had


def shader(stage_bits=1, code_size=0x100, ctl_size=0x880):
    code = bytearray(code_size); code[:4] = ss.GFX_MAGIC; struct.pack_into('<I', code, 0x30, stage_bits << 10)
    ctl = bytearray(ctl_size); ctl[:4] = ss.CTL_MAGIC; struct.pack_into('<I', ctl, 0x20, ctl_size); struct.pack_into('<I', ctl, 0x704, code_size)
    return bytes(ctl), bytes(code)


def main_shaders(img, label): return ss.shader_readers.scan_main(ss._SS, img, label)   # as split_once asks


def record(ctl, code): return struct.pack('<IIII', ssr_vc2k_main.SH_MAGIC, 0, len(ctl), len(code)) + bytes(8) + ctl + code


def zip_of(members):
    b = io.BytesIO()
    with zipfile.ZipFile(b, 'w', zipfile.ZIP_DEFLATED) as z:
        for name, data in members: z.writestr(name, data)
    return b.getvalue()


class Vc2kMain(unittest.TestCase):
    def test_shader_members_are_read(self):
        ctl, code = shader()
        img = b'\0' * 0x40 + zip_of([('ui/readme.txt', b'not a shader'), ('ui/blit.shader', record(ctl, code))]) + b'\0' * 0x40
        got = main_shaders(img, 'main')
        self.assertEqual(len(got), 1)
        label, st, c, k = got[0]
        self.assertRegex(label, r'^main#VC2K@[0-9a-f]+\+[0-9a-f]+\+[0-9a-f]+\+8$')
        self.assertEqual((st, c, k), ('vs', ctl, code))
        self.assertIn('#VC2K@', ss.SINGLE_STAGE, 'VC2K shaders are single-stage programs')

    def test_other_mains_give_nothing(self):
        self.assertEqual(main_shaders(b'\0' * 64 + zip_of([('a.bin', b'x' * 100)]), 'main'), [], 'no .shader in main')
        self.assertEqual(main_shaders(zip_of([('glsl/sky.shader', b'#version 450\nvoid main() {}\n')]), 'main'), [], 'a .shader member of another form')
        ctl, code = shader()
        self.assertEqual(main_shaders(zip_of([('ui/blit.bin', record(ctl, code))]) + b'.shader', 'main'), [], 'only *.shader members are decoded')
        self.assertEqual(main_shaders(b'.shader PK\x05\x06' + bytes(30), 'main'), [], 'an end record with no central directory before it')


if __name__ == '__main__':
    unittest.main()
