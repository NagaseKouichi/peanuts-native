"""PEANUTS: a version 11 patch pak's deletion records (uepak.DELETED): the directory index lists a path the update removes with the location INT32_MIN, not an offset into the
encoded entries. uepak.Pak keeps them in Pak.deleted, and shader_split.py ue_legacy_jobs drops the deleted path from its view of the paks, as the engine does (SD GUNDAM BATTLE ALLIANCE
1.0.1: read as entries they stopped both of its patch paks). Synthetic paks, no game files or keys."""
import os
import struct
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(REPO / 'dm/gfx/tools'))
import uepak
_had = os.environ.get('DM_GAME'); os.environ['DM_GAME'] = '01007BB017812000'   # shader_split loads a profile at import (any profile; the paks here are synthetic); other tests expect no default game
import shader_split as ss
if _had is None: del os.environ['DM_GAME']
else: os.environ['DM_GAME'] = _had


def fstr(s):
    b = s.encode() + b'\0'
    return struct.pack('<i', len(b)) + b


def pak(path, files, deleted=(), mount='../../../Gus/Content/'):
    """A version 11 pak, index not encrypted, its files stored: {name: bytes} with their data after the 53-byte FPakEntry each, and deleted names in the directory index at INT32_MIN"""
    data, enc, where = b'', b'', {}
    for name, body in files.items():
        off = len(data); data += bytes(53) + body
        where[name] = len(enc)
        enc += struct.pack('<III', 1 << 29 | 1 << 30 | 1 << 31, off, len(body))   # offset, raw and stored size in 32 bits each; no blocks, not encrypted, stored
    dirs = {}
    for name in [*files, *deleted]: dirs.setdefault(name.rsplit('/', 1)[0] + '/', []).append(name)
    dindex = struct.pack('<i', len(dirs))
    for d, names in dirs.items():
        dindex += fstr(d) + struct.pack('<i', len(names))
        for n in names: dindex += fstr(n.rsplit('/', 1)[1]) + struct.pack('<i', where.get(n, uepak.DELETED))
    doff = len(data); data += dindex
    index = fstr(mount) + struct.pack('<iQ', len(files) + len(deleted), 0) + struct.pack('<i', 0)   # no path hash index
    index += struct.pack('<iQQ', 1, doff, len(dindex)) + bytes(20)
    index += struct.pack('<i', len(enc)) + enc + struct.pack('<i', 0)   # no unencoded entries
    ioff = len(data); data += index
    foot = bytes(16) + b'\x00' + struct.pack('<IIQQ', uepak.PAK_MAGIC, 11, ioff, len(index)) + bytes(20) + bytes(32 * 5)   # Unreal Engine 4.27's footer (magic 0xcc from the end)
    path.write_bytes(data + foot)


class DeletionRecords(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(); self.dir = Path(self.tmp.name)
        self.base = self.dir / 'pakchunk0-Switch.pak'
        self.patch = self.dir / 'pakchunk0-Switch_0_P.pak'
        pak(self.base, {'Maps/A.uexp': b'base A', 'Maps/B.uexp': b'base B', 'Maps/C.uexp': b'base C'})
        pak(self.patch, {'Maps/A.uexp': b'patched A'}, deleted=['Maps/B.uexp'])

    def tearDown(self): self.tmp.cleanup()

    def test_pak_keeps_deletions_apart(self):
        p = uepak.Pak(str(self.patch))
        self.assertEqual(set(p.files), {'Maps/A.uexp'})
        self.assertEqual(p.deleted, {'Maps/B.uexp'})
        self.assertEqual(p.read('Maps/A.uexp'), b'patched A')
        b = uepak.Pak(str(self.base))
        self.assertEqual(b.deleted, set())
        self.assertEqual(b.read('Maps/B.uexp'), b'base B')

    def test_shared_shader_pak_does_not_get_a_raw_file_job(self):
        archive = self.dir / 'shader-library.pak'
        raw = self.dir / 'unrelated.pak'
        pak(archive, {'Shaders/ShaderArchive-Game.ushaderbytecode': b'archive'})
        raw.write_bytes(b'not an Unreal pak')
        jobs, loose = ss.scan_jobs([(str(archive), archive.name), (str(raw), raw.name)])
        self.assertEqual(jobs, [])
        self.assertEqual(loose, [(str(raw), raw.name)])

    def test_split_view_drops_deleted_paths(self):
        files = [(str(self.base), 'Gus/Content/Paks/' + self.base.name), (str(self.patch), 'Gus/Content/Paks/' + self.patch.name)]
        jobs, taken = ss.ue_legacy_jobs(files)
        scanned = {(Path(p).name, n) for p, _, (tag, names, *_) in jobs for n in names}
        self.assertEqual(scanned, {(self.patch.name, 'Maps/A.uexp'), (self.base.name, 'Maps/C.uexp')})   # A from the patch, B deleted by it, C from the base
        self.assertEqual(taken, {str(self.base), str(self.patch)})


if __name__ == '__main__':
    unittest.main()
