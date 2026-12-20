"""Read the BL shader archive with synthetic tables and GLSLC payloads."""
from pathlib import Path
import io
import os
import random
import struct
import sys
import unittest
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
_had = os.environ.get('DM_GAME')
os.environ['DM_GAME'] = '010015100B514000'
import shader_split as split
import ssr_bl
if _had is None:
    del os.environ['DM_GAME']
else:
    os.environ['DM_GAME'] = _had


def stage_pair(stage, salt=0):
    ctl, code = bytearray(0x880), bytearray(0x100)
    ctl[:4] = split.CTL_MAGIC
    struct.pack_into('<I', ctl, 0x20, len(ctl))
    struct.pack_into('<I', ctl, 0x704, len(code))
    code[:4] = split.GFX_MAGIC
    struct.pack_into('<I', code, 0x30, (split.STAGES.index(stage) + 1) << 10 | 1)
    if stage == 'ps':
        struct.pack_into('<I', code, 0x48, 1)
    struct.pack_into('<Q', code, len(code) - 16, 0x0f00 + salt)
    return bytes(ctl), bytes(code)


def glslc_stage(stage, salt=0):
    ctl, code = stage_pair(stage, salt)
    d = bytearray(0x90 * 2)
    d[:4] = b'\x91\x68\x86\x19'
    struct.pack_into('<I', d, 0x4c, 1)
    at = len(d)
    d += ctl + code
    struct.pack_into('<III', d, 0x90, len(ctl) + len(code), at, 0)
    struct.pack_into('<4I', d, 0x90 + 0x30, 0, len(ctl), len(code), len(ctl))
    struct.pack_into('<I', d, 0x44, len(d))
    return bytes(d)


def archive_data(masks, corrupt=False):
    archive = io.BytesIO()
    with zipfile.ZipFile(archive, 'w', zipfile.ZIP_STORED if corrupt else zipfile.ZIP_DEFLATED) as z:
        z.writestr('shaders.pac', b'ARC\0\0\1' + bytes(26) + glslc_stage('vs', 5))
        z.comment = bytes((3 - archive.tell()) % 4)
    decoded = bytearray(archive.getvalue())
    if corrupt:
        decoded[30 + len('shaders.pac') + 7] ^= 1
    seed = decoded[15] & 0x7f
    for offset in range(16, len(decoded) - 3, 4):
        mask = masks[15 + (seed + (offset - 16) // 4) % 17]
        struct.pack_into('<I', decoded, offset, struct.unpack_from('<I', decoded, offset)[0] ^ mask)
    for offset in range(0, len(decoded) - 3, 4):
        mask = masks[(8 + offset // 4) % 15]
        struct.pack_into('<I', decoded, offset, struct.unpack_from('<I', decoded, offset)[0] ^ mask)
    return bytes((byte >> 3) | ((decoded[i - 1] & 7) << 5) for i, byte in enumerate(decoded))


class BLShaderArchiveTests(unittest.TestCase):
    def setUp(self):
        rng = random.Random(28)
        self.masks = [rng.getrandbits(32) for _ in range(32)]
        self.main = bytes(92) + struct.pack('<32I', *self.masks) + bytes(8)

    def test_reads_glslc_with_relocated_tables(self):
        data = archive_data(self.masks)
        label = '/Data/Shaders/Shader.dat'
        ctl, code = stage_pair('vs', 5)
        expected = [(f'{label}#shaders.pac#GLSLC@0x20', 'vs', ctl, code)]
        self.assertEqual(ssr_bl.bl_shader_archive(split._SS, data, self.main, label), expected)
        self.assertEqual(ssr_bl.bl_shader_archive(split._SS, data, bytes(44) + self.main, label), expected)
        self.assertEqual(ssr_bl.bl_shader_archive(split._SS, data, bytes(len(self.main)), label), [])

    def test_bad_member_crc_is_reported(self):
        with self.assertRaisesRegex(SystemExit, 'Bad CRC'):
            ssr_bl.bl_shader_archive(split._SS, archive_data(self.masks, corrupt=True), self.main, 'Shader.dat')

    def test_unrelated_shader_dat_returns_empty(self):
        self.assertEqual(ssr_bl.bl_shader_archive(split._SS, b'not a bl archive' * 8, self.main, 'Shader.dat'), [])

    def test_jobs_matches_bl_shader_dat_only(self):
        files = [('/r/Data/Shaders/Shader.dat', 'Data/Shaders/Shader.dat'), ('/r/Other/Shader.dat', 'Other/Shader.dat')]
        jobs, paths = ssr_bl.jobs(files, ['/e/main'])
        self.assertEqual(jobs, [('/r/Data/Shaders/Shader.dat', 'Data/Shaders/Shader.dat', ('BL', ('/e/main',)))])
        self.assertEqual(paths, {'/r/Data/Shaders/Shader.dat'})
        self.assertEqual(ssr_bl.jobs(files, []), ([], set()))
