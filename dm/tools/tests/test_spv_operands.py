"""dm/gfx/vk_android/vka_spv_operands.h (made by dm/tools/spv_operands.py) against each distinct SPIR-V grammar on this computer: every opcode and enumerant both have must have
the same operand layout (an opcode only one of them has is fine: the header may be older or newer; vka_spv_ids reads an unknown opcode as all ids). The grammars are
spirv.core.grammar.json files of SPIRV-Headers, looked for in the Android NDKs (ANDROID_HOME, ANDROID_SDK_ROOT, ~/android-sdk) and /usr/share, /usr/include;
skipped when there is none."""
import hashlib
import os
import re
import sys
from pathlib import Path
import unittest

REPO = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(REPO / 'dm/tools'))
import spv_operands  # noqa: E402

HEADER = REPO / 'dm/gfx/vk_android/vka_spv_operands.h'


def grammars():
    roots = [os.environ.get('ANDROID_HOME'), os.environ.get('ANDROID_SDK_ROOT'), str(Path.home() / 'android-sdk')]
    found = []
    for r in filter(None, roots):
        found += sorted(Path(r).glob('ndk/*/sources/third_party/shaderc/third_party/spirv-tools/external/spirv-headers/include/spirv/unified1/spirv.core.grammar.json'))
    for r in ('/usr/share', '/usr/include'):
        for sub in ('spirv', 'SPIRV-Headers'):
            if Path(r, sub).is_dir(): found += sorted(Path(r, sub).glob('**/unified1/spirv.core.grammar.json'))
    by_content = {}   # the NDKs carry copies of one file: each distinct grammar once
    for f in found: by_content.setdefault(hashlib.sha256(f.read_bytes()).hexdigest(), f)
    return list(by_content.values())


def header():
    text = HEADER.read_text()
    insts = {int(op): k for op, k in re.findall(r'\{(\d+),"([^"]*)"\}', text)}
    pars = {(c, int(v, 16)): k for c, v, k in re.findall(r"\{'(\w)',0x([0-9a-f]+),\"([^\"]*)\"\}", text)}
    return insts, pars


class Operands(unittest.TestCase):
    def test_header_reads(self):
        insts, pars = header()
        self.assertGreater(len(insts), 300)
        self.assertEqual(list(insts), sorted(insts), 'VKA_SPV_LAYOUT must be sorted (binary search)')
        self.assertEqual(insts[61], 'triM?')        # OpLoad
        self.assertEqual(insts[71], 'iD')           # OpDecorate
        self.assertEqual(insts[251], 'iiw*')        # OpSwitch
        self.assertEqual(pars[('M', 0x2)], 'l')     # Aligned
        for k in list(insts.values()) + list(pars.values()):
            self.assertRegex(k, r'^([trilsnwgpDEXMC][?*]?)*$')

    def test_against_grammars(self):
        gs = grammars()
        if not gs: self.skipTest('no spirv.core.grammar.json on this computer')
        insts, pars = header()
        for g in gs:
            _, gi, gp = spv_operands.layouts(g)
            both = set(gi) & set(insts)
            self.assertGreater(len(both), 300, g)
            for op in both: self.assertEqual(insts[op], gi[op], f'opcode {op} in {g}')
            for key in set(gp) & set(pars): self.assertEqual(pars[key], gp[key], f'{key} in {g}')


if __name__ == '__main__':
    unittest.main()
