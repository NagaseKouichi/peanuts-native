"""Big Ant Studios' shader blob (shader_split.py bigant_shaders): a compute code area with no code header, after the last headered one, is paired by the record that names it
(AO Tennis 2's 153 compute shaders), and the blob's shaders are programs of one stage ('#BIGANT@' in SINGLE_STAGE). Synthetic bytes only."""
import contextlib
import io
import struct
import unittest

from dm.tools.tests.test_split_gzip import ss

CTL_A, CTL_B, POOL, CODE_LEN = 0x100, 0x980, 0x1200, 0x80


def ctl(code_len, headerless_cs=False):
    """A 0x880-byte control section: the magic, the code area's length at +0x704, and for a headerless compute shader a filled thread group at +0x748"""
    c = bytearray(0x880); c[:4] = ss.CTL_MAGIC; struct.pack_into('<I', c, 0x704, code_len)
    if headerless_cs: struct.pack_into('<3I', c, 0x748, 64, 1, 1)
    return c


def blob():
    """Records, two control sections, then the pool: a compute code area with its header, then one without (it starts with a scheduling word)"""
    d = bytearray(POOL + 2 * CODE_LEN)
    struct.pack_into('<II', d, 0x10, 0, CTL_A - 0x14)              # record: code area at pool + 0, control section at its second word + value
    struct.pack_into('<II', d, 0x20, CODE_LEN, CTL_B - 0x24)       # the headerless one's record
    d[CTL_A:CTL_A + 0x880] = ctl(CODE_LEN); d[CTL_B:CTL_B + 0x880] = ctl(CODE_LEN, headerless_cs=True)
    d[POOL:POOL + 4] = ss.CS_MAGIC
    struct.pack_into('<Q', d, POOL + CODE_LEN, 0x001c4400e00007f0)
    return bytes(d)


class BigAntHeaderless(unittest.TestCase):
    def test_headerless_compute_paired(self):
        with contextlib.redirect_stdout(io.StringIO()) as out:
            got = ss.bigant_shaders(blob(), 'blob')
        self.assertEqual([(k, st) for k, st, _, _ in got], [(f'blob#BIGANT@{CTL_A:#x}', 'cs'), (f'blob#BIGANT@{CTL_B:#x}', 'cs')])
        self.assertEqual(got[1][3][:8], struct.pack('<Q', 0x001c4400e00007f0))
        self.assertNotIn('[RED]', out.getvalue())

    def test_single_stage(self):
        self.assertIn('#BIGANT@', ss.SINGLE_STAGE)


if __name__ == '__main__':
    unittest.main()
