"""shader_split: with the Unreal shader code archives decoded, the scan does not read the Unreal paks and IoStore containers that ue_legacy_jobs leaves (ue_archived_files): their shaders
are the archives', and read whole they cost the full scan its largest reads (Crash Bandicoot 4: two version 9 paks, 8.5 GB, ended by Android at 511 of 525 files). Synthetic files, no game files."""
import os
import struct
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(REPO / 'dm/gfx/tools'))
_had = os.environ.get('DM_GAME'); os.environ['DM_GAME'] = '010029B0118E8000'   # shader_split loads a profile at import; other tests expect no default game
import shader_split as ss
import uepak
if _had is None: del os.environ['DM_GAME']
else: os.environ['DM_GAME'] = _had


class UeArchived(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(); root = Path(self.tmp.name)
        (root / 'Game/Content/Paks').mkdir(parents=True); (root / 'Game/Content/Movies').mkdir()
        def put(rel, data): (root / rel).write_bytes(data); return (str(root / rel), rel)
        # an Unreal pak with no index this reader knows: the magic near the end only (uepak.magic_near_end), so ue_legacy_jobs does not take it
        self.pak = put('Game/Content/Paks/pakchunk0-Switch.pak', b'\0' * 0x400 + struct.pack('<I', uepak.PAK_MAGIC) + b'\0' * 0x40)
        self.utoc = put('Game/Content/Paks/global.utoc', b'\0' * 0x40)
        self.ucas = put('Game/Content/Paks/global.ucas', b'\0' * 0x40)
        self.other_pak = put('other.pak', b'PACK' + b'\0' * 0x40)   # a .pak no Unreal tool wrote: no pak magic
        self.plain = put('Game/Content/Movies/intro.bin', b'\0' * 0x40)
        self.files = [self.pak, self.utoc, self.ucas, self.other_pak, self.plain]

    def tearDown(self): self.tmp.cleanup()

    def test_archived_files(self):
        self.assertEqual(ss.ue_archived_files(self.files, set()), {self.pak[0], self.utoc[0], self.ucas[0]})
        self.assertEqual(ss.ue_archived_files(self.files, {self.utoc[0], self.ucas[0]}), {self.pak[0]}, 'the containers ue_legacy_jobs took are its own')

    def test_full_scan_skips_them(self):
        _, rest = ss.scan_jobs(self.files, ue_archived=True)
        self.assertEqual({r for _, r in rest}, {self.other_pak[1], self.plain[1]})

    def test_without_archives_unchanged(self):
        _, rest = ss.scan_jobs(self.files)
        self.assertEqual({r for _, r in rest}, {r for _, r in self.files}, 'no decoded archives: every file is read, as before')


if __name__ == '__main__':
    unittest.main()
