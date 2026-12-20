"""Unreal Engine 5.8.1's allocator facts (dm/tools/ue_malloc.py) on synthetic code, no game files: the thread-local allocator pair nninitStartup hands
nn::os::SetMemoryAllocatorForThreadLocal is named only when both functions make the cut constructor call's object (a pair over another object passes through:
nothing named), and the constructor's GMalloc is named only when it also publishes GMalloc's address through a GOT slot (a static of its own is not)."""
import struct
import sys
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from nso_asm import ADRP, ADDI, B, LDRX, STRX
import ue_malloc
import ue_region

RET = 0xD65F03C0
END, TEXT = 0xC000, 0x8000
OBJ, OTHER, GM, GOT = 0x9000, 0x9100, 0x9208, 0x9310
CALL, ALLOC, FREE, STUB, CTOR = 0x1008, 0x2000, 0x2100, 0x7000, 0x6000


def bl(frm, to): return B(frm, to) | 0x80000000
def mov(d, s): return 0xAA0003E0 | s << 16 | d   # mov xD, xS
def adr(d, pc, to):
    imm = to - pc
    return 0x10000000 | (imm & 3) << 29 | ((imm >> 2) & 0x7FFFF) << 5 | d


def put(img, at, words): struct.pack_into('<' + 'I' * len(words), img, at, *words)


def image(cb_obj=OBJ, publish=True):
    """The cut call (x0 = OBJ, bl CTOR), then x0 / x1 = the two callbacks and b to the setter's stub; each callback makes cb_obj in x0 and branches on. CTOR keeps
    this in x19, stores it in GM and (publish) GM's address in the variable the GOT slot names"""
    img = bytearray(END)
    put(img, CALL - 8, [ADRP(0, CALL - 8, OBJ), ADDI(0, 0, OBJ & 0xfff), bl(CALL, CTOR), adr(0, CALL + 4, ALLOC), adr(1, CALL + 8, FREE), B(CALL + 12, STUB)])
    for cb in (ALLOC, FREE): put(img, cb, [ADRP(0, cb, cb_obj), ADDI(0, 0, cb_obj & 0xfff), B(cb + 8, 0x3000)])
    w = [mov(19, 0), ADRP(8, CTOR + 4, GM), STRX(19, 8, (GM & 0xfff) // 8)]
    if publish:
        a = CTOR + 4 * len(w)
        w += [ADRP(8, a, GM), ADDI(8, 8, GM & 0xfff), ADRP(9, a + 8, GOT), LDRX(9, 9, (GOT & 0xfff) // 8), STRX(8, 9, 0)]
    put(img, CTOR, w + [RET])
    return bytes(img)


class TlsPair(unittest.TestCase):
    def pair(self, img):
        with patch.object(ue_region, 'plt_stubs', return_value={STUB}):
            return ue_malloc.tls_pair(img, TEXT, [CALL])

    def test_pair_over_the_cut_object_is_named(self):
        self.assertEqual(self.pair(image()), (ALLOC, FREE))

    def test_pair_over_another_object_passes_through(self):
        self.assertIsNone(self.pair(image(cb_obj=OTHER)))

    def test_no_setter_import(self):
        with patch.object(ue_region, 'plt_stubs', return_value=set()):
            self.assertIsNone(ue_malloc.tls_pair(image(), TEXT, [CALL]))


class SelfStores(unittest.TestCase):
    def test_gmalloc_and_its_slot(self):
        self.assertEqual(ue_malloc.self_stores(image(), TEXT, [CALL]), (GM, GOT))

    def test_a_static_of_its_own_is_not_named(self):
        self.assertEqual(ue_malloc.self_stores(image(publish=False), TEXT, [CALL]), (0, 0))

    def test_no_cut(self):
        self.assertEqual(ue_malloc.self_stores(image(), TEXT, []), (0, 0))


if __name__ == '__main__':
    unittest.main()
