"""dm/tools/check_thread_cuts.py: the generic replay finds each main's profile by its build ID among the profiles with a replay scenario
(dm/games/<title ID>/thread_cuts.py), reads the profile's registered cuts without running its patches.py, and combines the scenarios' results as
before (the default: every negative control fails and every fix passes; --original: the original programs are safe). unicorn and the game's NSOs
are not needed: a scripted stand-in VM and synthetic images (the registered original bytes at each cut) run the real scenarios."""
import contextlib
import importlib.util
import io
import struct
import sys
import types
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(REPO / 'dm/tools'))   # nso_match: the tool reads a profile's patches.tsv with it, as patch_nso.py does
BASE, STATE, STOP = 0x10000000, 0x40000000, 0x60000000
REGS = dict(X0=1, X1=2, X22=3, SP=4, LR=5, PC=6)


class UcError(Exception):
    pass


class FakeUc:
    """Memory, registers and hooks; emu_start plays what each function of the two scenarios does, keyed on whether the cut's bytes are in place"""
    runs = []

    def __init__(self, arch, mode):
        self.mem, self.r, self.hooks, self.image = {}, {}, [], (0, b'')
        FakeUc.runs.append(self)

    def mem_map(self, a, n): pass
    def mem_write(self, a, b):
        if len(b) > 4096: self.image = (a, bytes(b)); return   # the image itself: kept whole
        for i, x in enumerate(b): self.mem[a + i] = x
    def byte(self, a):
        if a in self.mem: return self.mem[a]
        base, img = self.image
        return img[a - base] if 0 <= a - base < len(img) else 0
    def mem_read(self, a, n): return bytes(self.byte(a + i) for i in range(n))
    def reg_write(self, r, v): self.r[r] = v
    def reg_read(self, r): return self.r.get(r, 0)
    def hook_add(self, kind, cb, begin, end): self.hooks.append((begin, cb))
    def q(self, a): return struct.unpack('<Q', self.mem_read(a, 8))[0]

    def signal(self):
        self.r[1] = self.q(STATE); self.r[5] = STOP
        for b, cb in self.hooks:
            if b == BASE + 0x651630: cb(self, b, 4, None)

    def emu_start(self, begin, until, count=0):
        off = begin - BASE
        self.r[6] = STOP
        if off == 0x12554: self.signal()   # FFT: the job's wait signals once
        elif off == 0x12500 and self.cut_in: self.signal()   # the fixed worker relays the wake
        elif off == 0x157dc:   # Link's Awakening: the step rebuilds the task
            task = self.r[3] + 0xc8
            self.mem_write(task, struct.pack('<Q', BASE + 0x1c51308)); self.mem_write(task + 0x10, struct.pack('<Q', self.r[1]))
        elif off == 0x10cd070 and not self.cut_in: self.mem_write(self.r[1] + 0x10, bytes(8))   # the original release destroys the task
        elif off == 0x10ccf20:
            task = self.r[1]
            if not self.q(task + 0x10): self.r[6] = BASE + 0x10ccf28; raise UcError('mTm = 0')
            self.r[2], self.r[1] = task, self.q(task + 0x10)


def load_tool():
    uc = types.ModuleType('unicorn'); ac = types.ModuleType('unicorn.arm64_const')
    uc.Uc, uc.UcError, uc.UC_ARCH_ARM64, uc.UC_MODE_ARM, uc.UC_HOOK_CODE, uc.arm64_const = FakeUc, UcError, 1, 0, 4, ac
    for k, v in REGS.items(): setattr(ac, 'UC_ARM64_REG_' + k, v)
    images = {}
    n2e = types.ModuleType('nso2elf'); n2e.load = lambda p: images[str(p)]
    saved = {k: sys.modules.get(k) for k in ('unicorn', 'unicorn.arm64_const', 'nso2elf')}
    sys.modules.update({'unicorn': uc, 'unicorn.arm64_const': ac, 'nso2elf': n2e})
    try:
        spec = importlib.util.spec_from_file_location('check_thread_cuts_under_test', REPO / 'dm/tools/check_thread_cuts.py')
        tool = importlib.util.module_from_spec(spec); spec.loader.exec_module(tool)
    finally:
        for k, v in saved.items():
            if v is None: sys.modules.pop(k, None)
            else: sys.modules[k] = v
    return tool, images


def image(build, cuts):
    img = bytearray(0x1c60000)
    for off, before, _, _ in cuts: img[off:off + len(bytes.fromhex(before))] = bytes.fromhex(before)
    struct.pack_into('<I', img, 4, 0x100); struct.pack_into('<i', img, 0x104, 0x100)   # MOD0 -> a dynamic section with one relative relocation
    struct.pack_into('<qQqQqQ', img, 0x200, 7, 0x400, 8, 24, 0, 0); struct.pack_into('<QQq', img, 0x400, 0x1000, 1027, 0x2000)
    return bytes(img), None, 0x1000, bytes.fromhex(build) + bytes(16)


class ThreadCuts(unittest.TestCase):
    def setUp(self):
        self.tool, self.images = load_tool()
        orig = FakeUc.emu_start
        cuts = {g: self.tool.registered_cuts(REPO / 'dm/games' / g) for g in ('010038B015560000', '01006BB00C6F0000')}
        def emu(vm, begin, until, count=0):   # whether this replay applied the cut: the cut's new bytes at its offset
            vm.cut_in = any(vm.mem_read(BASE + off, len(bytes.fromhex(after))) == bytes.fromhex(after) for c in cuts.values() for rows in c.values()
                            for off, _, after, _ in rows)
            return orig(vm, begin, until, count)
        FakeUc.emu_start = emu
        self.addCleanup(setattr, FakeUc, 'emu_start', orig)
        for name, game in (('fft', '010038B015560000'), ('la', '01006BB00C6F0000')):
            build, rows = next(iter(cuts[game].items()))   # the first registered build (FFT registers 1.4.0 and 1.5.0)
            self.images[name] = image(build, rows)
        img = bytearray(self.images['fft'][0])   # FFT's scenario finds SignalEvent from the wrapper's own b at main+0x1253c (1.4.0: b 0x651630)
        struct.pack_into('<I', img, 0x1253c, 0x14000000 | (0x651630 - 0x1253c) // 4)
        self.images['fft'] = (bytes(img),) + self.images['fft'][1:]

    def run_tool(self, *args):
        FakeUc.runs = []
        out = io.StringIO()
        with contextlib.redirect_stdout(out): rc = self.tool.main(list(args))
        return rc, out.getvalue()

    def test_the_scenarios_are_the_profiles(self):
        self.assertEqual([t for t, _ in self.tool.scenarios()], ['010038B015560000', '01006BB00C6F0000'])
        for game, d in self.tool.scenarios():
            if (d / 'patches.tsv').is_file():   # the patch table rows, as patch_nso.py reads them
                from nso_match import read_patch_table
                cuts = read_patch_table(str(d / 'patches.tsv')).get('CUTS', {})
            else:
                ns = {}; exec(compile((d / 'patches.py').read_text(encoding='utf-8'), str(d / 'patches.py'), 'exec'), ns); cuts = ns['CUTS']
            self.assertTrue(cuts, game)
            self.assertEqual(self.tool.registered_cuts(d), cuts, game)   # read without running, the same table
            for build in cuts: self.assertEqual(self.tool.profile_for(build)[0], game)
        with self.assertRaises(ValueError): self.tool.profile_for('0' * 32)

    def test_default_negative_controls_fail_and_fixes_pass(self):
        rc, out = self.run_tool('fft', 'la')
        self.assertEqual(rc, 0, out)
        self.assertEqual(len(FakeUc.runs), 6)   # FFT original, fixed; Awakening normal, late, fixed normal, fixed late: as the two-game tool ran them
        self.assertIn('Awakening original: late=True, mTm=0x0, safe=False', out)
        self.assertIn('PASS:', out)

    def test_original_asserts_the_programs_safe(self):
        rc, out = self.run_tool('--original', 'la', 'fft')   # any order: each main finds its profile
        self.assertEqual(rc, 1, out)
        self.assertEqual(len(FakeUc.runs), 3)

    def test_one_game_alone(self):
        self.assertEqual(self.run_tool('la')[0], 0)
        self.assertEqual(len(FakeUc.runs), 4)


if __name__ == '__main__':
    unittest.main()
