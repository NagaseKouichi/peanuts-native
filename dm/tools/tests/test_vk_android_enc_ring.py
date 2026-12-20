"""The command encoder's ring (dm/gfx/vk_android/vka_enc.c) has room past its end that no record uses: Qualcomm's driver reads past the end of a call's arrays,
and a record that ended at the ring's last bytes had it read the allocator's guard page (SIGSEGV in vulkan.adreno.so on the vk-enc thread;
peanuts-docs/reference/rendering.md, "Qualcomm's driver reads past the command encoder's ring (Android)")."""
import re
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
ENC = REPO / 'dm/gfx/vk_android/vka_enc.c'


class EncoderRing(unittest.TestCase):
    def setUp(self):
        self.src = ENC.read_text(encoding='utf-8')

    def body(self, head):
        i = self.src.index(head)
        return self.src[i:self.src.index('\n}\n', i)]

    def test_room_size(self):
        m = re.search(r'enum \{ RING_ROOM = (\d+) \};', self.src)
        self.assertIsNotNone(m, 'RING_ROOM is defined')
        self.assertGreaterEqual(int(m.group(1)), 64, 'room for a driver read of several 16-byte pieces past the last array')

    def test_allocation_has_the_room_zeroed(self):
        up = self.body('static int up(void) {')
        self.assertIn('malloc(RING + RING_ROOM)', up)
        self.assertNotIn('malloc(RING)', up)
        self.assertIn('memset(g_ring + RING, 0, RING_ROOM)', up)

    def test_records_stay_inside_the_ring(self):
        # rec_alloc wraps at RING, not at RING + RING_ROOM: the room is never handed to a record
        alloc = self.body('static void *rec_alloc(uint32_t id, size_t n) {')
        self.assertIn('if (pos + n > RING) {', alloc)
        self.assertNotIn('RING_ROOM', alloc)
        self.assertIn('g_ring + t % RING', self.src, 'the encoder thread reads records modulo RING')


if __name__ == '__main__':
    unittest.main()
