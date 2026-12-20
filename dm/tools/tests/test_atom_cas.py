"""ATOM.CAS and ATOMS.CAS become a compare-and-swap with Rb as the comparator and Rb+1 as the new value, using synthetic shaders only.

Also checked: the shared word index (Ra >> 2) + Imm22, the global address Ra + the signed Imm20, Device scope with Relaxed semantics, the old value stored to Rd, RZ as both operands.

Left out, Minecraft Dungeons II's spin lock around its brightest-pixel write never got the lock and the GPU hung (#1001).
Needs the translator and spirv-dis:
  DMSH_TEST_XLATE=$PWD/dm/gfx/tools/dmsh_xlate_bin/dmsh_xlate python3 -m unittest discover -s dm/tools/tests -p test_atom_cas.py -v
(on Linux the apphost there is the Mac's: point DMSH_TEST_XLATE at a script that runs `dotnet <repo>/dm/gfx/tools/dmsh_xlate_bin/dmsh_xlate.dll "$@"`)
No game inputs are used.
"""
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
TABLE = (ROOT / 'dm/third_party/ryujinx/src/Ryujinx.Graphics.Shader/Decoders/InstTable.cs').read_text()
EXPECTED, NEW = 0x11, 0x22
RZ = 255


def base(name):                                                 # by emitter, since MOV's register, immediate and constant forms share one InstName
    match = re.search(r'Add\("([01x]{64})", InstName\.\w+,\s*InstEmit\.' + name + r',', TABLE)
    assert match, f'{name} is not in InstTable.cs'
    return int(match[1].replace('x', '0'), 2)


def mov(rd, value):
    return base('Mov32i') | (value << 20) | (7 << 16) | (15 << 12) | rd


def mov_c(rd, offset):                                          # MOV Rd, c[0][offset]
    return base('MovC') | (15 << 39) | ((offset // 4) << 20) | (7 << 16) | rd


def constants(dis):                                             # integer constants by id: spirv-dis names a repeated value %uint_0_0
    return {w[0]: int(w[4]) for w in map(str.split, dis) if w[1:3] == ['=', 'OpConstant'] and w[3] in ('%uint', '%int')}


def shader(*insts):
    insts = [mov(4, EXPECTED), mov(5, NEW), *insts, base('Exit') | (7 << 16) | 15]
    words = []
    for i, inst in enumerate(insts):
        if i % 3 == 0: words.append(0)                          # Maxwell scheduling word
        words.append(inst)
    return struct.pack('<%dQ' % len(words), *words)


@unittest.skipUnless(os.environ.get('DMSH_TEST_XLATE') and shutil.which('spirv-dis'), 'set DMSH_TEST_XLATE to the offline translator (and have spirv-dis)')
class AtomCas(unittest.TestCase):
    def dis(self, code, shared=0):
        """The translated shader, disassembled"""
        with tempfile.TemporaryDirectory(prefix='atom_cas_') as d:
            work = Path(d); (work / 'k.bin').write_bytes(code)
            job = dict(key='k', stage='cs', code=str(work / 'k.bin'), local=[8, 8, 1], shared=shared, ssbo_align=16, debug=False)
            (work / 'jobs.json').write_text(json.dumps([job]))
            r = subprocess.run([os.environ['DMSH_TEST_XLATE'], str(work / 'jobs.json'), d], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            if shutil.which('spirv-val'):
                v = subprocess.run(['spirv-val', '--target-env', 'vulkan1.1', str(work / 'k.spv')], capture_output=True, text=True)
                self.assertEqual(v.returncode, 0, v.stdout + v.stderr)
            return subprocess.run(['spirv-dis', str(work / 'k.spv')], capture_output=True, text=True, check=True).stdout.splitlines()

    def cas(self, code, shared=0):
        """The OpAtomicCompareExchange lines of the translated shader"""
        return [line for line in self.dis(code, shared) if 'OpAtomicCompareExchange' in line]

    def only_cas(self, dis):
        """The one compare-exchange's pointer, word index and operands (constants as values), after checking Device scope, Relaxed semantics and that its old value is stored (to Rd)"""
        lines = [line.split() for line in dis if 'OpAtomicCompareExchange' in line]
        self.assertEqual(len(lines), 1, lines)
        const = constants(dis)
        res, _, _, _, ptr, scope, equal, unequal, value, comparator = lines[0]
        self.assertEqual([const.get(x) for x in (scope, equal, unequal)], [1, 0, 0], lines[0])   # Device, Relaxed: like every other atomic of the translator
        value, comparator = const.get(value, value), const.get(comparator, comparator)
        self.assertTrue(any(line.split()[:3] == ['OpStore', line.split()[1], res] for line in dis if line.strip().startswith('OpStore')), 'the old value is not stored')
        chain = [line for line in dis if line.split()[:1] == [ptr]]
        ptr = chain[0] if chain else ''
        return dict(ptr=ptr, index=const.get(ptr.split()[-1]) if ptr else None, value=value, comparator=comparator)

    def test_global(self):                                      # ATOM.CAS.E R0, [R2], R4 with R2:R3 a storage buffer's address
        lines = self.cas(shader(mov_c(2, 0x310), mov_c(3, 0x314), base('AtomCas') | (1 << 48) | (4 << 20) | (7 << 16) | (2 << 8)))
        self.assertEqual(len(lines), 1, lines)
        self.assertTrue(lines[0].endswith(f'%uint_{NEW} %uint_{EXPECTED}'), lines)   # Value, then Comparator

    def test_shared(self):                                      # ATOMS.CAS R0, [R2 + 3 * 4], R4
        lines = self.cas(shader(mov(2, 0), base('AtomsCas') | (3 << 30) | (4 << 20) | (7 << 16) | (2 << 8)), shared=32)
        self.assertEqual(len(lines), 1, lines)
        self.assertTrue(lines[0].endswith(f'%uint_{NEW} %uint_{EXPECTED}'), lines)

    def test_shared_word_index(self):                           # ATOMS.CAS R0, [R2 + 3 * 4], R4 with R2 = 0x40: word (0x40 >> 2) + 3 = 19 of the shared array
        op = self.only_cas(self.dis(shader(mov(2, 0x40), base('AtomsCas') | (3 << 30) | (4 << 20) | (7 << 16) | (2 << 8)), shared=128))
        self.assertIn('OpAccessChain %_ptr_Workgroup_uint', op['ptr'])
        self.assertEqual(op['index'], 19, op['ptr'])
        self.assertEqual((op['value'], op['comparator']), (NEW, EXPECTED))

    def test_global_negative_offset(self):                      # ATOM.CAS.E R0, [R2 - 8], R4: Imm20 is signed, so the address is R2:R3 + (-8)
        dis = self.dis(shader(mov_c(2, 0x310), mov_c(3, 0x314), base('AtomCas') | (((-8) & 0xFFFFF) << 28) | (1 << 48) | (4 << 20) | (7 << 16) | (2 << 8)))
        op = self.only_cas(dis)
        const = constants(dis)
        adds = [const.get(line.split()[-1]) for line in dis if 'OpIAdd' in line]
        self.assertIn(-8, adds, 'no IAdd of -8 to the address')
        self.assertNotIn(0xFFFF8, adds, 'Imm20 read unsigned')
        self.assertIn('OpAccessChain %_ptr_Uniform_uint', op['ptr'])
        self.assertEqual((op['value'], op['comparator']), (NEW, EXPECTED))

    def test_operand_order(self):                               # ATOMS.CAS R0, [R2], R6 with R6 = 0x33, R7 = 0x44: the comparator is Rb, the value Rb+1
        op = self.only_cas(self.dis(shader(mov(2, 0), mov(6, 0x33), mov(7, 0x44), base('AtomsCas') | (6 << 20) | (7 << 16) | (2 << 8)), shared=32))
        self.assertEqual((op['value'], op['comparator']), (0x44, 0x33))

    def test_rz(self):                                          # ATOMS.CAS R0, [R2], RZ: zero for both, not RZ+1 (R0)
        op = self.only_cas(self.dis(shader(mov(0, 0x55), mov(2, 0), base('AtomsCas') | (RZ << 20) | (7 << 16) | (2 << 8)), shared=32))
        self.assertEqual((op['value'], op['comparator']), (0, 0))

    def test_64_bit_is_left_out(self):
        self.assertEqual(self.cas(shader(mov_c(2, 0x310), mov_c(3, 0x314), base('AtomCas') | (1 << 49) | (1 << 48) | (4 << 20) | (7 << 16) | (2 << 8))), [])


if __name__ == '__main__':
    unittest.main()
