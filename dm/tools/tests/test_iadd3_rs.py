"""IADD3.RS shifts the 33-bit sum of A and B, so the carry out of A + B becomes bit 16 (peanuts-docs/reference/shaders.md, IADD3.RS lost the carry of its first sum), using synthetic shaders only.

Each shader adds the IADD3 result to image slot 0 with SUATOM.ADD; its operands are MOV32I constants, so the translator folds the result and the atomic's value is a SPIR-V constant.
Needs the translator:
  DMSH_TEST_XLATE=$PWD/dm/gfx/tools/dmsh_xlate_bin/dmsh_xlate python3 -m unittest discover -s dm/tools/tests -p test_iadd3_rs.py -v
No game inputs are used.
"""
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_txq_type import base, keep, mov, shader   # noqa: E402

RZ = 255
OP_CONSTANT, OP_ATOMIC_IADD = 43, 234


def iadd3_rs(rd, ra, rb, rc, neg_a=False, neg_b=False):   # IADD3.RS Rd, Ra, Rb, Rc: ((Ra + Rb) >> 16) + Rc
    return base('Iadd3') | (neg_a << 51) | (neg_b << 50) | (rc << 39) | (1 << 37) | (rb << 20) | (7 << 16) | (ra << 8) | rd


def atomic_value(spv):
    """The constant the shader's only OpAtomicIAdd adds"""
    words = struct.unpack('<%dI' % (len(spv) // 4), spv)
    constants, value, i = {}, None, 5
    while i < len(words):
        count, op = words[i] >> 16, words[i] & 0xffff
        if op == OP_CONSTANT and count == 4: constants[words[i + 2]] = words[i + 3]
        if op == OP_ATOMIC_IADD: value = words[i + count - 1]
        i += count
    assert value in constants, 'the atomic value is not a constant'
    return constants[value]


@unittest.skipUnless(os.environ.get('DMSH_TEST_XLATE'), 'set DMSH_TEST_XLATE to the offline translator')
class Iadd3RightShift(unittest.TestCase):
    def result(self, a, b, c, **neg):
        code = shader([mov(3, a), mov(4, b), mov(5, c), iadd3_rs(8, 3, 4, 5, **neg)], keep(8))
        with tempfile.TemporaryDirectory(prefix='iadd3_rs_') as d:
            work = Path(d); (work / 'k.bin').write_bytes(code)
            job = dict(key='k', stage='cs', code=str(work / 'k.bin'), tex={}, img={'0': dict(type='2d', fmt='R32Uint')}, local=[1, 1, 1], debug=True)
            (work / 'jobs.json').write_text(json.dumps([job]))
            r = subprocess.run([os.environ['DMSH_TEST_XLATE'], str(work / 'jobs.json'), d], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            return atomic_value((work / 'k.spv').read_bytes())

    def test_the_carry_of_a_plus_b_lands_in_bit_16(self):
        self.assertEqual(self.result(0xFFFF0000, 0x00010000, 5), 0x10005)

    def test_the_middle_sum_of_a_high_multiply_by_0xcccccccd(self):
        # XMAD middle products of x = 0xFFFFFFFF by 0xCCCCCCCD: (0xFFFF * 0xCCCC) and (0xFFFF * 0xCCCD) plus the low product's high half
        a, b = 0xFFFF * 0xCCCC, 0xFFFF * 0xCCCD + ((0xFFFF * 0xCCCD) >> 16)
        self.assertEqual(self.result(a, b, 0), ((a + b) >> 16) & 0xFFFFFFFF)

    def test_a_sum_without_carry_is_unchanged(self):
        self.assertEqual(self.result(0x12340000, 0x00010000, 1), 0x1236)

    def test_a_negated_operand_keeps_the_32_bit_sum(self):
        self.assertEqual(self.result(0x00010000, 0x00010000, 7, neg_a=True), 7)


if __name__ == '__main__':
    unittest.main()
