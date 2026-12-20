"""scan_blob offers a blob no reader took to Big Ant's blob reader (bigant_shaders). An Unreal pak must not go there: on Biomutant's update pak it took a stretch of bytes
for a shader whose code area held the control magic, and the split stopped on it. Synthetic blobs, no game files."""
import os
import struct
import sys
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(REPO / 'dm/gfx/tools'))
_had = os.environ.get('DM_GAME'); os.environ['DM_GAME'] = '0100620012D6E000'   # shader_split loads a profile at import; other tests expect no default game
import shader_split as ss
if _had is None: del os.environ['DM_GAME']
else: os.environ['DM_GAME'] = _had


class UnrealPakAndTheBigAntFallback(unittest.TestCase):
    def calls(self, blob):
        seen = []
        real = ss.bigant_shaders
        ss.bigant_shaders = lambda d, label: seen.append(label) or []
        try: ss.scan_blob(blob, 'x', [])
        finally: ss.bigant_shaders = real
        return seen

    def test_a_blob_with_the_control_magic_goes_to_the_big_ant_reader(self):
        self.assertEqual(self.calls(bytes(64) + ss.CTL_MAGIC + bytes(400)), ['x'])

    def test_an_unreal_pak_does_not(self):
        for back in (0x2c, 0xc8, 0xcc, 0xcd):
            with self.subTest(back=back):
                blob = bytearray(bytes(64) + ss.CTL_MAGIC + bytes(400))
                struct.pack_into('<I', blob, len(blob) - back, ss.uepak.PAK_MAGIC)
                self.assertEqual(self.calls(bytes(blob)), [])


if __name__ == '__main__':
    unittest.main()
