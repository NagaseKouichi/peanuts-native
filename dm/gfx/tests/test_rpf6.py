"""RAGE RPF6 archives and Double Eleven packs (Red Dead Redemption), ssr_rpf6.py and ssr_pkd.py: rgxd effect programs found by their zstd members, GLSLC outputs
in a pack's zlib members, without game data."""
from pathlib import Path
import os
import struct
import sys
import tempfile
import unittest
import zlib
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
import shader_split as split
import ssr_rpf6 as rpf6
import ssr_pkd as pkd
from test_sumo import shader


def record(stage):
    ctl, code = shader(stage)
    return rpf6.RGXD_REC + struct.pack('<II', len(code), len(ctl)) + code + ctl


class Rpf6(unittest.TestCase):
    def test_programs_from_rgxd_members_only(self):
        z = split.zstd_mod()
        effect = rpf6.RGXD + b'\0' * 64 + record('vs') + b'gWorld\0' + record('ps')
        other = b'not an effect' + record('vs')   # a member that is not rgxd: left alone
        d = rpf6.RPF6 + b'\0' * 60 + z.compress(other) + b'\x28\xb5\x2f\xfd broken' + z.compress(effect)
        with tempfile.TemporaryDirectory() as t:
            p = os.path.join(t, 'shaders.rpf')
            Path(p).write_bytes(d)
            found = []
            rpf6.rpf6_shaders(split._SS, p, 'shaders.rpf', found)
        self.assertEqual(sorted(s for _, s, _, _ in found), ['ps', 'vs'])
        self.assertTrue(all(label.startswith('/shaders.rpf#ZSTD@') and '#RGXD@' in label for label, *_ in found))


class Pkd(unittest.TestCase):
    """Double Eleven packs (d11extra/langselect.pkdswitch): zlib members back to back after a 12-byte header; GLSLC outputs among them"""
    def pack(self, members, count=None):
        return pkd.PKD + struct.pack('<I', len(members) if count is None else count) + b''.join(members)

    def test_members_with_glslc_outputs_only(self):
        font, vs, ps = zlib.compress(b'BMF font'), zlib.compress(pkd.GLSLC + b'vs output'), zlib.compress(pkd.GLSLC + b'ps output')
        seen = []
        with mock.patch.object(split, 'glslc_shaders', side_effect=lambda m, label, need: seen.append((label, bytes(m), need)) or [label]):
            found = pkd.pkd_shaders(split._SS, self.pack([font, vs, ps]), 'd11extra/langselect.pkdswitch')
        self.assertEqual(seen, [(f'/d11extra/langselect.pkdswitch#ZLIB@{12 + len(font):#x}', pkd.GLSLC + b'vs output', False),
                                (f'/d11extra/langselect.pkdswitch#ZLIB@{12 + len(font) + len(vs):#x}', pkd.GLSLC + b'ps output', False)])
        self.assertEqual(len(found), 2)

    def test_broken_member_stops_the_pack(self):
        vs = zlib.compress(pkd.GLSLC + b'vs output')
        with mock.patch.object(split, 'glslc_shaders', side_effect=lambda m, label, need: [label]), mock.patch.object(split, 'red') as red:
            found = pkd.pkd_shaders(split._SS, self.pack([b'not zlib', vs]), 'x.pkdswitch')
            self.assertEqual(found, []); red.assert_called_once()
            found = pkd.pkd_shaders(split._SS, self.pack([vs[:-4]], count=1), 'x.pkdswitch')   # cut short
            self.assertEqual(found, [])


if __name__ == '__main__':
    unittest.main()
