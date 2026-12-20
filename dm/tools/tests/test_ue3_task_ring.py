"""patch_nso.py's rule for the task ring of Batman: Arkham Knight's Unreal Engine 3 (ue3_ring_sites, ue3_ring_red): hand-assembled words around the original words
of the profile's cut rows until 2026-12-09 (ue3_task_ring_listed.tsv beside this file), the rule's proofs refusing what they must refuse, and, when the game's main is
given (NX_TEST_BATMAN_AK_MAIN), the rule's sites against the listed rows."""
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
tree = ast.parse((TOOLS / 'patch_nso.py').read_text(encoding='utf-8'))   # the program loads and rewrites an image: compile only the rule
NAMES = {'ue3_ring_sites', 'ue3_ring_red', 'ring_and', 'ring_ldr_w', 'ring_str_w', 'ring_add1', 'ring_str_x', 'ring_ldr_x', 'ring_ldr_q'}
CONSTS = {'RING_TAIL', 'RING_HEAD', 'DMB_ISHST', 'DMB_ISHLD', 'BRANCH_B3'}
ns: dict[str, Any] = {'struct': struct, 're': re}
exec(compile(ast.Module([n for n in tree.body if isinstance(n, ast.FunctionDef) and n.name in NAMES
                         or isinstance(n, ast.Assign) and any(getattr(t, 'id', None) in CONSTS for t in n.targets)], []), 'patch_nso.py', 'exec'), ns)
sites, red = ns['ue3_ring_sites'], ns['ue3_ring_red']

try:
    import capstone
    HAVE_CAPSTONE = capstone.cs_version()[0] == 5
except ImportError: HAVE_CAPSTONE = False

NOP, RET = 0xD503201F, 0xD65F03C0
def w(hexword): return struct.unpack('<I', bytes.fromhex(hexword))[0]
LISTED = [l.split('\t') for l in (Path(__file__).resolve().parent / 'ue3_task_ring_listed.tsv').read_text(encoding='utf-8').splitlines() if l and not l.startswith('#')]
ORIG = {int(c[2], 16): w(c[3]) for c in LISTED}
NEW = {int(c[2], 16): w(c[4]) for c in LISTED}
POP_AT, PUSH_AT = 0xC5AB8C, 0xC5AE24   # the first word of each half in the game's main

# The words the rows describe but do not list: str w8, [x19, #0x18] after the push's add (the new tail); ldr x8, [x8, x9, lsl #3] after the pop's and (the item)
STR_TAIL, LDR_ITEM = 0xB9001A68, 0xF8697908
def ldr_w(t, n, off): return 0xB9400000 | off // 4 << 10 | n << 5 | t
def ldp_w(t, t2, n, off): return 0x29400000 | (off // 4 & 0x7F) << 15 | t2 << 10 | n << 5 | t
def b(words): return 0x14000000 | (words & 0x3FFFFFF)
def beq(words): return 0x54000000 | (words & 0x7FFFF) << 5
def bl(words): return 0x94000000 | (words & 0x3FFFFFF)
MOV_X8_X1, MOV_W10_0, CMP_W8_W9 = 0xAA0103E8, 0x5280000A, 0x6B09011F
LDR_X9_RING = 0xF9400269   # ldr x9, [x19]

def push(tail_load=ldr_w(10, 19, 0x18), after=(RET,), before=()):
    """The push as the rows describe it: the ring in x9, the tail in w10, the item in x8; the listed words, then the new tail's store; its listed words start at index 4 + len(before)"""
    return [LDR_X9_RING, tail_load, *before, MOV_X8_X1, NOP, ORIG[PUSH_AT], ORIG[PUSH_AT + 4], ORIG[PUSH_AT + 8], ORIG[PUSH_AT + 12], STR_TAIL, *after]

def pop(head_load=(ldr_w(8, 19, 0x1c), ldr_w(9, 19, 0x18)), x=MOV_W10_0, after=(RET,)):
    """The pop as the rows describe it: the head in w8 and the tail in w9, compared, then the listed words (x in the unlisted second place) and the item's load"""
    return [*head_load, CMP_W8_W9, beq(7), ORIG[POP_AT], x, ORIG[POP_AT + 8], ORIG[POP_AT + 12], LDR_ITEM, *after, 0xD2800000, RET]   # empty: mov x0, #0; ret

def code(push_words, pop_words, pad=64):
    """One image: the push at 0, the pop at 4 * pad"""
    words = list(push_words) + [NOP] * (pad - len(push_words)) + list(pop_words) + [NOP] * 8
    return bytearray(struct.pack(f'<{len(words)}I', *words)), 4 * pad

def run(img):
    return sites(img, [(0, len(img))])

def first(words, word0): return 4 * words.index(word0)


@unittest.skipUnless(HAVE_CAPSTONE, 'the rule decodes with Capstone 5')
class Sites(unittest.TestCase):
    def test_listed_words(self):   # the rule's words for the rows' registers are the rows' new words
        img, pop_base = code(push(), pop())
        push_base = first(push(), ORIG[PUSH_AT])
        pop_p = pop_base + first(pop(), ORIG[POP_AT])
        got = run(img)
        self.assertEqual([(k, a) for k, a, _ in got], [('push', push_base), ('pop', pop_p)])
        made = {o: nw for _, _, words in got for o, nw in words}
        want = {(push_base if o >= PUSH_AT else pop_p) + o - (PUSH_AT if o >= PUSH_AT else POP_AT): nw for o, nw in NEW.items()}
        self.assertEqual(made, want)
        self.assertEqual(len(made), 7)

    def test_ldp_loads(self):   # the tail or the head loaded with the other field in one ldp
        img, _ = code(push(tail_load=ldp_w(10, 12, 19, 0x18)), pop(head_load=(ldp_w(9, 8, 19, 0x18),)))
        self.assertEqual([k for k, _, _ in run(img)], ['push', 'pop'])

    def test_registers_dead_through_branches(self):   # after the push: a conditional branch, both paths end in a write of x10 / x11 or a call
        after = (beq(3), 0xAA1F03EA, RET, 0xAA1F03EB, bl(0x100), RET)   # b.eq; mov x10, xzr; ret; mov x11, xzr; bl; ret
        img, _ = code(push(after=after), pop())
        self.assertEqual([k for k, _, _ in run(img)], ['push', 'pop'])

    def test_both_halves_or_nothing(self):   # the ring itself is the fingerprint: one half alone changes nothing
        self.assertEqual(run(code(push(), [NOP] * 12)[0]), [])
        self.assertEqual(run(code([NOP] * 12, pop())[0]), [])

    def test_not_proven(self):
        x10_read = (0xAA0A03E0, RET)                                    # mov x0, x10 after the push: x10 is read with its masked value
        x11_read = (0xAA0B03E0, RET)                                    # mov x0, x11: the scratch is read
        cases = {
            'the tail from another field': code(push(tail_load=ldr_w(10, 19, 0x1c)), pop())[0],
            'the tail from another base': code(push(tail_load=ldr_w(10, 20, 0x18)), pop())[0],
            'a store between the tail load and the push': code(push(before=(0xB9000260,)), pop())[0],      # str w0, [x19]
            'the base written between': code(push(before=(0xAA1403F3,)), pop())[0],                        # mov x19, x20
            'a call between': code(push(before=(bl(0x100),)), pop())[0],
            'x10 read after': code(push(after=x10_read), pop())[0],
            'x11 read after': code(push(after=x11_read), pop())[0],
            'an indirect jump after': code(push(after=(0xD61F0200,)), pop())[0],                            # br x16
            'the head from another field': code(push(), pop(head_load=(ldr_w(8, 19, 0x18), ldr_w(9, 19, 0x18))))[0],
            'the second word reads x8': code(push(), pop(x=0xAA0803EA))[0],                                 # mov x10, x8
            'the second word writes x9': code(push(), pop(x=0x52800009))[0],                                # mov w9, #0
            'the second word stores': code(push(), pop(x=0xB900026A))[0],                                   # str w10, [x19]
            'the second word branches': code(push(), pop(x=b(2)))[0],
            'no item load after the pop': code(push(), pop()[:8] + [NOP] + pop()[9:])[0],
        }
        for name, img in cases.items():
            self.assertEqual(run(img), [], name)

    def test_a_jump_into_a_window(self):   # another path joins between the load that gave the register and the rewritten words: that half is not proven, so nothing changes
        words = push(after=(RET, NOP))
        at = first(words, ORIG[PUSH_AT + 8]) // 4   # the tail's reload
        words[-1] = b(at - (len(words) - 1))
        self.assertEqual(run(code(words, pop())[0]), [])
        words[-1] = b(1 - (len(words) - 1))   # a jump to the tail load itself: that path loads it
        self.assertEqual([k for k, _, _ in run(code(words, pop())[0])], ['push', 'pop'])

    def test_pop_reached_by_one_branch(self):   # the head's compare branches over the empty path, which ends in a b: the walk goes back through the one b.ne that reaches the pop
        def hop(extra=()):
            # ldr w8 head; ldr w9 tail; cmp; b.ne P; mov w21, wzr; b E; P: ...; E: mov x0, #0; ret, then extra words
            return [ldr_w(8, 19, 0x1c), ldr_w(9, 19, 0x18), CMP_W8_W9, beq(3) | 1, 0x2A1F03F5, b(7), ORIG[POP_AT], MOV_W10_0, ORIG[POP_AT + 8], ORIG[POP_AT + 12], LDR_ITEM, RET,
                    0xD2800000, RET, *extra]
        img, base = code(push(), hop())
        self.assertEqual([(k, a) for k, a, _ in run(img)], [('push', first(push(), ORIG[PUSH_AT])), ('pop', base + 24)])
        # a second direct reference to the pop's first word (another path that did not load the head): refused
        n = len(hop()); self.assertEqual(run(code(push(), hop((b(6 - n),)))[0]), [])
        # a call to it: refused
        self.assertEqual(run(code(push(), hop((bl(6 - n),)))[0]), [])
        # an indirect jump (a jump table could reach the word) in the function: refused
        self.assertEqual(run(code(push(), hop((0xD61F0020,)))[0]), [])   # br x1
        # the word before the pop falls through (no b): the straight walk meets the mov w21, the b.ne is not followed, and the head load is reached through it
        straight = [ldr_w(8, 19, 0x1c), ldr_w(9, 19, 0x18), CMP_W8_W9, beq(3) | 1, 0x2A1F03F5, NOP, ORIG[POP_AT], MOV_W10_0, ORIG[POP_AT + 8], ORIG[POP_AT + 12], LDR_ITEM, RET]
        self.assertEqual(run(code(push(), straight)[0]), [])   # the b.ne jumps into the window from a path the walk did not take

    def test_tail_call_after_the_push(self):   # b to a function some bl calls: x9-x15 die there, as at a call
        def module(target_called):
            words = push(after=(b(20),)) + [NOP] * 20   # the b lands 20 words on: F
            at = len(push(after=(b(20),))) - 1 + 20
            words[at:at + 2] = [0xAA0A03E0, RET]   # F: mov x0, x10; ret: reads x10 if reached as a jump
            if target_called: words += [bl(at - len(words))]   # a bl elsewhere calls F: F is a function start
            return code(words, pop(), pad=64)[0]
        self.assertEqual([k for k, _, _ in run(module(True))], ['push', 'pop'])
        self.assertEqual(run(module(False)), [])   # into the middle of code nothing calls: followed, and x10 is read there

    def test_range(self):
        img, pop_base = code(push(), pop())
        self.assertEqual(sites(img, [(0, pop_base)]), [])   # the pop outside the code ranges


class Red(unittest.TestCase):
    def test_red_check(self):   # (sites changed, the profile names the rule, its row's count)
        self.assertIsNone(red(0, False, None))
        self.assertIsNone(red(0, False, 2))   # no row: nothing to check
        self.assertIn('none changed', red(0, True, None))
        self.assertIsNone(red(2, True, None))
        self.assertIsNone(red(2, True, 2))   # Batman: Arkham Knight: rule ue3_task_ring 2
        self.assertIsNone(red(3, True, 2))
        self.assertEqual(red(0, True, 2), 'the profile asks for 2 sites changed, 0 changed: 2 short')


def ring_module():
    """The raw image of a made-up module with the push and the pop above, as functions. Also in test_rewriter_equiv.py's corpus, so a kept copy of a patch_nso.py
    from before the rule fails its Proof"""
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    from test_nso_match import image
    return image({0x100: push(), 0x200: pop()})


@unittest.skipUnless(HAVE_CAPSTONE, 'the rewriter needs Capstone 5')
class Rewrite(unittest.TestCase):
    def test_rewrite(self):   # patch_nso.py on the made-up module: the seven words change with no profile; a counted row asking for more names the shortfall
        try: import lz4  # noqa: F401
        except ImportError: self.skipTest('the rewriter needs lz4')
        sys.path.insert(0, str(Path(__file__).resolve().parent))
        from test_nso import make_nso
        raw = ring_module()
        t = Path(tempfile.mkdtemp(prefix='ue3_ring_'))
        try:
            src = t / 'main.nso'; src.write_bytes(make_nso((raw[:0x1000], raw[0x1000:0x3000], raw[0x3000:])))
            def go(game='', rule=None):
                if rule:
                    d = t / 'games' / game; d.mkdir(parents=True, exist_ok=True)
                    (d / 'game.tsv').write_text('name\tMade up\nmodules\tmain\n', encoding='utf-8')
                    (d / 'patches.tsv').write_text(f'format\t1\n{rule}\n', encoding='utf-8')
                out = t / f'out_{game or "none"}'; shutil.rmtree(out, ignore_errors=True); out.mkdir()
                r = subprocess.run([sys.executable, str(TOOLS / 'patch_nso.py'), str(src), str(out), 'main', '--target', 'android'],
                                   env=dict(os.environ, DM_GAME=game, DM_GAMES_DIR=str(t / 'games'), DM_REWRITE_J='1'), capture_output=True, text=True, timeout=300)
                self.assertEqual(r.returncode, 0, (r.stdout + r.stderr)[-600:])
                return r.stdout, out
            got, out = go()
            self.assertIn('task ring (rule ue3_task_ring): push at 0x110, pop at 0x210', got)
            self.assertNotIn('[RED]', got)
            text = (out / 'main.patched.bin').read_bytes()
            self.assertEqual([struct.unpack_from('<I', text, 0x110 + 4 * k)[0] for k in range(4)], [NEW[PUSH_AT + 4 * k] for k in range(4)])
            self.assertEqual([struct.unpack_from('<I', text, 0x210 + 4 * k)[0] for k in (0, 2, 3)], [NEW[POP_AT + 4 * k] for k in (0, 2, 3)])
            got, _ = go('0100000000000b02', 'rule\tue3_task_ring\t2\tmade up: one push and one pop')
            self.assertNotIn('[RED]', got)
            got, _ = go('0100000000000b03', 'rule\tue3_task_ring\t3\tmade up: three sites')
            self.assertIn('[RED] main: rule ue3_task_ring: the profile asks for 3 sites changed, 2 changed: 1 short', got)
        finally: shutil.rmtree(t, ignore_errors=True)


class ListedSites(unittest.TestCase):
    """The rule against the words the profile recorded as cut rows: it must make exactly them (a contributor with the game closes this).
    NX_TEST_BATMAN_AK_MAIN: Batman: Arkham Knight 1.0.5's main"""
    def test_batman_arkham_knight(self):
        self.assertEqual(len(LISTED), 7)
        p = os.environ.get('NX_TEST_BATMAN_AK_MAIN')
        if not p or not Path(p).is_file(): self.skipTest('NX_TEST_BATMAN_AK_MAIN: no main NSO of 0100ACD0163D0000')
        sys.path.insert(0, str(Path(__file__).resolve().parent))
        from test_unity_tsb import game_main
        image, ranges, bid = game_main('NX_TEST_BATMAN_AK_MAIN')
        self.assertEqual(bid, LISTED[0][1], 'not the listed build')
        for o, old in ORIG.items(): self.assertEqual(struct.unpack_from('<I', image, o)[0], old, f'{o:#x}')
        got = sites(image, ranges)
        made = {(k, a): dict(words) for k, a, words in got}
        self.assertEqual({o: nw for site in (('pop', POP_AT), ('push', PUSH_AT)) for o, nw in made.pop(site).items()}, NEW)
        # the rule may also reach other copies of the ring (another class with its layout): each such push or pop has the listed original words
        for (k, a), words in made.items():
            at = PUSH_AT if k == 'push' else POP_AT
            for o in words: self.assertEqual(struct.unpack_from('<I', image, o)[0], ORIG[at + o - a], f'{k} at {a:#x}')


if __name__ == '__main__':
    unittest.main()
