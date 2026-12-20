"""patch_nso.py's rule for Unreal Engine 3's GMalloc setup (ue3_gmalloc_sites, ue3_gmalloc_red): a made-up module in the shape of Batman: Arkham Knight 1.0.5's setup (its
patches.tsv cut row until 2026-12-09: main+0x192ec14 adrp x8 → b main+0x192fea4), the rule's proofs refusing what they must refuse, the rewrite and its fixups, and, when the
game's main is given (NX_TEST_BATMAN_AK_MAIN), the rule's one site against that row and the profile's ue_malloc row (game.tsv), which the host checks the cut word with."""
import ast
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile
from typing import Any
import unittest

TOOLS = Path(__file__).resolve().parents[1]
REPO = TOOLS.parents[1]
sys.path.insert(0, str(TOOLS))
tree = ast.parse((TOOLS / 'patch_nso.py').read_text(encoding='utf-8'))   # the program loads and rewrites an image: compile only the rule
NAMES = {'ue3_gmalloc_sites', 'ue3_gmalloc_red'}
CONSTS = {'UE3_POOLS', 'UE3_NSLOT', 'UE3_HOST_SLOTS'}
ns: dict[str, Any] = {'struct': struct, 're': re}
exec(compile(ast.Module([n for n in tree.body if isinstance(n, ast.FunctionDef) and n.name in NAMES
                         or isinstance(n, ast.Assign) and any(getattr(t, 'id', None) in CONSTS for t in n.targets)], []), 'patch_nso.py', 'exec'), ns)
sites, red = ns.get('ue3_gmalloc_sites'), ns.get('ue3_gmalloc_red')

try:
    import capstone
    HAVE_CAPSTONE = capstone.cs_version()[0] == 5
except ImportError: HAVE_CAPSTONE = False

# Batman: Arkham Knight 1.0.5's main: the words its patches.tsv cut row named (the setup's first word and the cut), and its build
BATMAN_MAIN, BATMAN_CUT, BATMAN_OLD, BATMAN_NEW = 'feae83dc9e9fb34c77d0a62f1fa9ae9f', 0x192EC14, 0x9000CB68, 0x140004A4

NOP, RET, MOVI_V0 = 0xD503201F, 0xD65F03C0, 0x6F00E400
def adrp(d, target, at):
    imm = (target >> 12) - (at >> 12)
    return 0x90000000 | (imm & 3) << 29 | (imm >> 2 & 0x7FFFF) << 5 | d
def add(d, n, imm): return 0x91000000 | (imm & 0xFFF) << 10 | n << 5 | d
def ldarb(t, n): return 0x08DFFC00 | n << 5 | t
def tbz0(t, at, target): return 0x36000000 | ((target - at) >> 2 & 0x3FFF) << 5 | t
def cbz_w(t, at, target): return 0x34000000 | ((target - at) >> 2 & 0x7FFFF) << 5 | t
def bl(at, target): return 0x94000000 | ((target - at) >> 2 & 0x3FFFFFF)
def b(at, target): return 0x14000000 | ((target - at) >> 2 & 0x3FFFFFF)
def ldr_x(t, n, off=0): return 0xF9400000 | off // 8 << 10 | n << 5 | t
def str_x(t, n, off=0): return 0xF9000000 | off // 8 << 10 | n << 5 | t
def mov_x0(n): return 0xAA0003E0 | n << 16
def mov_x1(n): return 0xAA0003E1 | n << 16
def blr(n): return 0xD63F0000 | n << 5
POOLS = (0xD2A80001, 0xF2C00121)   # movz x1, #0x4000, lsl #16; movk x1, #9, lsl #32

BASE, ACQ, REL, RES, ATEXIT, DTOR, SAFE, PLAIN, OTHER = 0x100, 0x600, 0x610, 0x620, 0x630, 0x680, 0x6A0, 0x6C0, 0x700
HOST = {3: 0x900, 4: 0x920, 5: 0x940, 6: 0x960, 20: 0x980}   # the functions of the slots the host replaces (QuantizeSize, Malloc, Realloc, Free, GetAllocationSize)
PROLOGUE = 0xF81F0FFE   # str x30, [sp, #-0x10]!: a function of its own
V, G, O, GM = 0x2010, 0x3800, 0x3900, 0x3A00   # the vtable (ro), the guard, the object and GMalloc (data)


def setup(base=BASE, xo=19, slot_off=0x70, rel=REL, rel_guard=G, pools=POOLS, between=(MOVI_V0,), object_first=False):
    """The GMalloc function at base as Batman: Arkham Knight's has it: the guard's fast check, F (GMalloc and slot 14), the acquire, the construction (the vtable stored
    first, the 37 GB, __cxa_atexit), the release; and {label: offset}"""
    w, at = [], {}
    put = lambda *xs: w.extend(xs)
    here = lambda: base + 4 * len(w)
    f = base + 24; p = f + 28
    if object_first: put(adrp(xo, O, here()), add(xo, xo, O & 0xFFF), adrp(8, G, here() + 8), add(8, 8, G & 0xFFF), ldarb(8, 8))
    else: put(adrp(8, G, here()), add(8, 8, G & 0xFFF), ldarb(8, 8), adrp(xo, O, here() + 12), add(xo, xo, O & 0xFFF))
    put(tbz0(8, here(), p))
    at['F'] = here(); assert here() == f
    put(ldr_x(8, xo), adrp(20, GM, here() + 4), str_x(xo, 20, GM & 0xFFF), ldr_x(8, 8, slot_off), mov_x0(xo), blr(8), RET)
    at['P'] = here(); assert here() == p
    put(adrp(0, G, here()), add(0, 0, G & 0xFFF), bl(here() + 8, ACQ), adrp(xo, O, here() + 12), add(xo, xo, O & 0xFFF), cbz_w(0, here() + 20, f))
    at['S'] = here()
    put(adrp(8, V, here()), add(8, 8, V & 0xFFF), *between, str_x(8, xo), NOP)
    at['pools'] = here()
    put(*pools, NOP, bl(here() + 12, RES), mov_x1(xo), bl(here() + 20, ATEXIT))
    at['R'] = here()
    put(adrp(0, rel_guard, here()), add(0, 0, rel_guard & 0xFFF), bl(here() + 8, rel), b(here() + 12, f))
    return w, at


def vtable(nslot=25, slot14=(0x52800020, RET), top=0, dtor_stores=True, host=None, host_words=None):
    """{offset: words} of the slot functions, and the vtable's 64-bit words from V - 16. host: {slot: address} over HOST; host_words: {slot: words} of those functions"""
    at = {**HOST, **(host or {})}
    fns = {ACQ: [RET], REL: [RET], RES: [RET], ATEXIT: [RET], SAFE: [*slot14], PLAIN: [RET],
           DTOR: [adrp(8, V, DTOR), add(8, 8, V & 0xFFF), str_x(8, 0) if dtor_stores else NOP, RET]}
    for n, fn in at.items():
        if fn < 0x1000: fns.setdefault(fn, list((host_words or {}).get(n, (PROLOGUE, 0xF84107FE, RET))))   # ldr x30, [sp], #0x10; ret
    slots = [DTOR] + [PLAIN] * 13 + [SAFE] + [PLAIN] * (nslot - 15)
    for n, fn in at.items():
        if n < nslot: slots[n] = fn
    return fns, [top, 0] + slots + [0]


def module(fns=None, vt=None, extra=None, **kw):
    """The raw image (test_nso_match.image: text to 0x1000, ro to 0x3000, data from 0x3000) and the setup's labels"""
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    from test_nso_match import image
    w, at = setup(**kw)
    vf, vq = vtable() if vt is None else vt
    raw = image({BASE: w, **vf, **(fns or {}), **(extra or {})})
    struct.pack_into(f'<{len(vq)}Q', raw, V - 16, *vq)
    return raw, at


def run(raw):
    return sites(bytes(raw), 0x1000, 0x1000, 0x3000)


def gmalloc_module():
    """The raw image of the made-up module with the setup above. Also in test_rewriter_equiv.py's corpus, so a kept copy of a patch_nso.py from before the rule fails its Proof"""
    return module()[0]


@unittest.skipUnless(HAVE_CAPSTONE, 'the rule decodes with Capstone 5')
class Sites(unittest.TestCase):
    def test_the_rule_exists(self):
        self.assertIsNotNone(sites, 'patch_nso.py has no ue3_gmalloc_sites')

    def test_found(self):   # the cut is b from the construction's first word to the guard's release; the object and vtable go to the fixups
        raw, at = module()
        self.assertEqual(run(raw), [(at['S'], b(at['S'], at['R']), O, V, at['R'])])

    def test_batman_word(self):   # the profile's row: main+0x192ec14 → b main+0x192fea4 is a4040014
        self.assertEqual(b(BATMAN_CUT, 0x192FEA4), BATMAN_NEW)
        self.assertEqual(struct.pack('<I', BATMAN_NEW).hex(), 'a4040014')

    def test_object_pair_first(self):   # the fast check with the object's adrp and add before the guard's
        raw, at = module(object_first=True)
        self.assertEqual([s[0] for s in run(raw)], [at['S']])

    def test_other_callee_saved_register(self):
        raw, at = module(xo=21)
        self.assertEqual([s[0] for s in run(raw)], [at['S']])

    def test_not_proven(self):   # each link of the chain broken: nothing found
        cases = {
            'no 37 GB': dict(pools=(0xD2A80001, 0xF2C00101)),                   # movk x1, #8, lsl #32
            'the 37 GB without a call': dict(pools=(*POOLS, NOP, NOP, NOP, NOP, NOP, NOP, NOP, NOP)),
            'a caller-saved object register': dict(xo=9),
            'acquire and release one function': dict(rel=ACQ),
            'the release of another guard': dict(rel_guard=G + 8),
            'F asks slot 17, not 14': dict(slot_off=0x88),
            'a store before the vtable store': dict(between=(str_x(31, 31),)),   # str xzr, [sp]
            'xV written before its store': dict(between=(0xD2800008,)),          # mov x8, #0
            'more than four words before the store': dict(between=(MOVI_V0,) * 5),
        }
        for why, kw in cases.items():
            with self.subTest(why):
                self.assertEqual(run(module(**kw)[0]), [])

    def test_vtable_not_ue3(self):
        cases = {
            'slot 14 returns 0': vtable(slot14=(0x52800000, RET)),
            '26 slots': vtable(nslot=26),
            '24 slots': vtable(nslot=24),
            'an offset to top': vtable(top=8),
            'slot 0 does not store the vtable': vtable(dtor_stores=False),
            'Malloc and Free one function': vtable(host={6: HOST[4]}),
            'QuantizeSize and GetAllocationSize one function': vtable(host={20: HOST[3]}),
            'Malloc a bare ret': vtable(host_words={4: (RET,)}),
            'GetAllocationSize returns 1': vtable(host_words={20: (0x52800020, RET)}),
            'Free returns 0': vtable(host_words={6: (0x2A1F03E0, RET)}),          # mov w0, wzr; ret
            'Realloc a jump elsewhere': vtable(host_words={5: (0x14000010, RET)}),
            'QuantizeSize a trap (udf)': vtable(host_words={3: (0, RET)}),
            'Malloc past the code': vtable(host={4: 0x1008}),
        }
        for why, vt in cases.items():
            with self.subTest(why):
                self.assertEqual(run(module(vt=vt)[0]), [])

    def test_a_jump_to_the_construction(self):   # another path reaches the first word: cutting it would send that path to the release too
        raw, at = module()
        self.assertEqual(run(module(extra={OTHER: [b(OTHER, at['S']), RET]})[0]), [])
        self.assertEqual(run(module(extra={OTHER: [bl(OTHER, at['S']), RET]})[0]), [])

    def test_two_setups(self):   # each is proven; the caller cuts neither (ue3_gmalloc_red)
        raw, at = module()
        w2, at2 = setup(base=0x800)
        struct.pack_into(f'<{len(w2)}I', raw, 0x800, *w2)
        got = run(raw)
        self.assertEqual([s[0] for s in got], [at['S'], at2['S']])
        self.assertEqual(red(0, len(got), False), '2 GMalloc setups have the shape: none cut')

    def test_code_ranges(self):   # the 37 GB past the text end is not searched
        raw, at = module()
        self.assertEqual(sites(bytes(raw), at['pools'], 0x1000, 0x3000), [])


class Red(unittest.TestCase):
    def test_red_check(self):   # (setups cut, setups proven, the profile names the rule, its row's count)
        self.assertIsNotNone(red, 'patch_nso.py has no ue3_gmalloc_red')
        self.assertIsNone(red(0, 0, False))   # no row: nothing to check
        self.assertIsNone(red(1, 1, False))
        self.assertIsNone(red(1, 1, True))
        self.assertIsNone(red(1, 1, True, 1))   # Batman: Arkham Knight: rule ue3_gmalloc 1
        self.assertEqual(red(0, 0, True), 'no GMalloc setup has the shape it knows: none cut')
        self.assertEqual(red(0, 1, True, 1), 'the profile asks for 1 GMalloc setup cut, 0 cut')   # found beside an FMallocBinned3
        self.assertEqual(red(0, 2, True, 1), '2 GMalloc setups have the shape: none cut')


@unittest.skipUnless(HAVE_CAPSTONE, 'the rewriter needs Capstone 5')
class Rewrite(unittest.TestCase):
    def test_rewrite(self):   # patch_nso.py on the made-up module: the cut with no profile, the fixups for the host; a named rule where nothing has the shape is a [RED] line
        try: import lz4  # noqa: F401
        except ImportError: self.skipTest('the rewriter needs lz4')
        sys.path.insert(0, str(Path(__file__).resolve().parent))
        from test_nso import make_nso
        t = Path(tempfile.mkdtemp(prefix='ue3_gmalloc_'))
        try:
            def go(raw, game='', rule=None):
                src = t / 'main.nso'; src.write_bytes(make_nso((raw[:0x1000], raw[0x1000:0x3000], raw[0x3000:])))
                if rule:
                    d = t / 'games' / game; d.mkdir(parents=True, exist_ok=True)
                    (d / 'game.tsv').write_text('name\tMade up\nmodules\tmain\n', encoding='utf-8')
                    (d / 'patches.tsv').write_text(f'format\t1\n{rule}\n', encoding='utf-8')
                out = t / f'out_{game or "none"}'; shutil.rmtree(out, ignore_errors=True); out.mkdir()
                r = subprocess.run([sys.executable, str(TOOLS / 'patch_nso.py'), str(src), str(out), 'main', '--target', 'android'],
                                   env=dict(os.environ, DM_GAME=game, DM_GAMES_DIR=str(t / 'games'), DM_REWRITE_J='1'), capture_output=True, text=True, timeout=300)
                self.assertEqual(r.returncode, 0, (r.stdout + r.stderr)[-600:])
                return r.stdout, out
            raw, at = module()
            got, out = go(raw)
            self.assertIn(f'main: UE3 GMalloc setup (rule ue3_gmalloc): {at["S"]:#x} → b {at["R"]:#x}', got)
            self.assertNotIn('[RED]', got)
            self.assertEqual(struct.unpack_from('<I', (out / 'main.patched.bin').read_bytes(), at['S'])[0], b(at['S'], at['R']))
            fix = (out / 'main.fixups.tsv').read_text(encoding='utf-8')
            for k, v in (('OBJ', O), ('VT', V), ('CUT', at['S'])): self.assertIn(f'# UE3_GMALLOC_{k}\t{v:#x}\n', fix)
            self.assertIn(f'{at["S"]:#x}\t{struct.pack("<I", setup()[0][(at["S"] - BASE) // 4]).hex()}\t{struct.pack("<I", b(at["S"], at["R"])).hex()}\tUE3 GMalloc setup',
                          (out / 'main.cuts.tsv').read_text(encoding='utf-8'))
            got, _ = go(raw, '0100000000000c01', 'rule\tue3_gmalloc\t1\tmade up: one setup')
            self.assertNotIn('[RED]', got)
            got, out = go(module(pools=(0xD2A80001, 0xF2C00101))[0], '0100000000000c02', 'rule\tue3_gmalloc\t1\tmade up: no setup')
            self.assertIn('[RED] main: rule ue3_gmalloc: no GMalloc setup has the shape it knows: none cut', got)
            self.assertNotIn('UE3_GMALLOC', (out / 'main.fixups.tsv').read_text(encoding='utf-8'))
        finally: shutil.rmtree(t, ignore_errors=True)


class ListedSites(unittest.TestCase):
    """The rule against the cut the profile recorded as a row until 2026-12-09 and the profile's ue_malloc row (game.tsv), whose object, vtable, cut and cut word the host
    checks: it must find exactly that one setup in the whole main (a contributor with the game closes this). NX_TEST_BATMAN_AK_MAIN: Batman: Arkham Knight 1.0.5's main"""
    def test_batman_arkham_knight(self):
        rows = [l.split('\t') for l in (REPO / 'dm/games/0100ACD0163D0000/game.tsv').read_text(encoding='utf-8').splitlines() if l.startswith('ue_malloc\t')]
        self.assertEqual(len(rows), 1)
        _, build, layout, obj, vt, cut, insn = rows[0]
        self.assertEqual((build, layout, int(cut, 16), int(insn, 16)), (BATMAN_MAIN, 'UE3', BATMAN_CUT, BATMAN_NEW))
        p = os.environ.get('NX_TEST_BATMAN_AK_MAIN')
        if not p or not Path(p).is_file(): self.skipTest('NX_TEST_BATMAN_AK_MAIN: no main NSO of 0100ACD0163D0000')
        if not HAVE_CAPSTONE: self.skipTest('the rule decodes with Capstone 5')
        import nso
        m = nso.cli_read(p); image = bytes(m.image)
        self.assertEqual(m.build_id[:0x10].hex(), BATMAN_MAIN, 'not the listed build')
        self.assertEqual(struct.unpack_from('<I', image, BATMAN_CUT)[0], BATMAN_OLD)
        got = sites(image, m.text_end, m.segments[1][0], m.segments[2][0])
        self.assertEqual(got, [(BATMAN_CUT, BATMAN_NEW, int(obj, 16), int(vt, 16), 0x192FEA4)])


if __name__ == '__main__':
    unittest.main()
