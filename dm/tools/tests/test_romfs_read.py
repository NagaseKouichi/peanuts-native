"""Direct image extraction, bounded archive reads and the build tools' image inputs."""
import hashlib
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile

REPO = Path(__file__).resolve().parents[3]
sys.path[:0] = [str(REPO / 'dm/tools'), str(REPO / 'dm/gfx/tools')]
import romfs
import romfs_image


class ReadImage(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(); self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        self.src = self.root / 'files'; self.src.mkdir()
        (self.src / 'data/empty').mkdir(parents=True)
        (self.src / 'a').write_bytes(b'prefix!')
        self.data = b'\x03\x02\x23\x07' + b'ABC\0' * 20000
        (self.src / 'data/archive').write_bytes(self.data)
        (self.src / 'data/zero').touch()
        (self.src / 'data/test.vert').write_text('#version 320 es\nvoid main() {}')
        with zipfile.ZipFile(self.src / 'data/game.zip', 'w') as z: z.writestr('member', b'archive member')
        self.image = self.root / 'RomFS.img'; romfs_image.pack(self.src, self.image)
        self.virtual = romfs.Path(self.image)

    def test_metadata_paths_and_normal_output_paths(self):
        self.assertTrue(self.virtual.is_dir()); self.assertFalse(self.virtual.is_file())
        self.assertEqual((self.virtual / 'data/archive').read_bytes(), self.data)
        self.assertEqual((self.virtual / 'data/test.vert').read_text(), '#version 320 es\nvoid main() {}')
        actual = sorted((p.relative_to(self.src).as_posix(), p.is_dir(), p.stat().st_size if p.is_file() else 0) for p in self.src.rglob('*'))
        virtual = sorted((p.relative_to(self.virtual).as_posix(), p.is_dir(), p.stat().st_size if p.is_file() else 0) for p in self.virtual.rglob('*'))
        self.assertEqual(virtual, actual)
        self.assertFalse((self.virtual / 'missing').exists())
        with self.assertRaises(FileNotFoundError): (self.virtual / 'missing').read_bytes()
        with self.assertRaises(OSError): (self.virtual / 'data/archive').open('wb')
        with romfs.open(self.root / 'output', 'wb') as f: f.write(b'normal output')
        self.assertEqual((self.root / 'output').read_bytes(), b'normal output')

    def test_seek_read_and_mmap_cannot_cross_an_entry_boundary(self):
        with romfs.open(self.virtual / 'data/archive', 'rb') as f:
            f.seek(-5, 2); self.assertEqual(f.read(100), self.data[-5:])
            f.seek(len(self.data) + 10); self.assertEqual(f.read(), b'')
            with romfs.mmap.mmap(f.fileno(), 0, access=romfs.mmap.ACCESS_READ) as m:
                self.assertEqual(len(m), len(self.data)); self.assertEqual(m[:], self.data)
                self.assertEqual(struct.unpack_from('<I', m)[0], 0x07230203)
                found = re.search(b'ABC', m); assert found is not None; self.assertEqual(found.start(), 4)
                self.assertEqual(hashlib.sha256(m).digest(), hashlib.sha256(self.data).digest())
                self.assertEqual(m.find(b'ABC'), 4); self.assertEqual(m.rfind(b'ABC'), len(self.data) - 4)
                self.assertEqual(m.find(b'archive member'), -1)
        with romfs.open(self.virtual / 'data/zero', 'rb') as f: self.assertEqual(f.read(), b'')
        with romfs.open(self.virtual / 'data/game.zip', 'rb') as f, zipfile.ZipFile(f) as z:
            self.assertEqual(z.read('member'), b'archive member')

    def test_build_scanners_discover_the_same_inputs_from_image_and_folder(self):
        import gl_shaders
        import vk_shaders
        with patch.dict(os.environ, DM_GAME='010020D01AD24000'):
            import shader_split
        self.assertEqual(list(gl_shaders.sources([str(self.virtual)])), list(gl_shaders.sources([str(self.src)])))
        self.assertEqual([Path(p).relative_to(self.virtual) for p in vk_shaders.spirv_files(str(self.virtual))],
                         [Path(p).relative_to(self.src) for p in vk_shaders.spirv_files(str(self.src))])
        jobs, paths = shader_split.zip_jobs([(str(self.virtual / 'data/game.zip'), 'data/game.zip')])
        self.assertEqual(paths, {str(self.virtual / 'data/game.zip')})
        self.assertEqual(jobs[0][2][1], ('member',))
        self.assertEqual(shader_split.scan_file(jobs[0])[1], {})
        # Image replacement must invalidate the process's cached index.
        (self.src / 'new').write_text('new entry'); romfs_image.pack(self.src, self.image)
        self.assertEqual((self.virtual / 'new').read_text(), 'new entry')

    @unittest.skipUnless(shutil.which('zstd'), 'zstd command required')
    def test_zstd_file_inside_an_image(self):
        # Mario Wonder's .zs files: the zstd command cannot open a path inside the image, so unzs feeds it the bytes.
        with patch.dict(os.environ, DM_GAME='010020D01AD24000'):
            import shader_split
        (self.src / 'data/table.byml.zs').write_bytes(subprocess.run(['zstd', '-c', '-q'], input=self.data, capture_output=True, check=True).stdout)
        romfs_image.pack(self.src, self.image)
        self.assertEqual(shader_split.unzs(str(self.virtual / 'data/table.byml.zs')), self.data)

    def test_damaged_flag_is_read_on_files_only(self):
        with open(self.image, 'rb') as f: _, ioff, _, _ = romfs_image.HEAD.unpack(f.read(romfs_image.HEAD.size))
        loaded = romfs.Image(self.image); file_k, dir_k = loaded.find('a'), loaded.find('data')
        def flagged(k, flags):
            raw = bytearray(self.image.read_bytes()); raw[ioff + k * romfs.ENT.size + romfs.ENT.size - 1] = flags
            out = self.root / 'flagged.img'; out.write_bytes(raw); return out
        self.assertEqual(romfs.Image(flagged(file_k, 1)).entry(file_k)[5], 1)
        with self.assertRaises(ValueError): romfs.Image(flagged(file_k, 2))
        with self.assertRaises(ValueError): romfs.Image(flagged(dir_k, 1))
        self.assertEqual(romfs_image.read_index(flagged(file_k, 1)), romfs_image.read_index(self.image))



class ReadsBySlices(unittest.TestCase):
    """PEANUTS (#1821): romfs._Reads, what romfs.mmap.whole gives for a direct NSP or XCI's file: the slices a map would give, read from the file as they are asked for"""
    def test_slices_and_indexes_equal_the_bytes(self):
        import io
        data = bytes(range(256)) * 300
        d = romfs._Reads(io.BytesIO(data))
        self.assertEqual((len(d), d.size()), (len(data), len(data)))
        for a, b in ((0, 4), (0, len(data)), (100, 9000), (len(data) - 3, len(data) + 99), (500, 500), (900, 10), (-64, None), (None, 16), (-len(data) - 5, 3)):
            self.assertEqual(d[a:b], data[a:b], (a, b))
        for i in (0, 1, 255, len(data) - 1, -1, -len(data)):
            self.assertEqual(d[i], data[i], i)
        for i in (len(data), -len(data) - 1):
            with self.assertRaises(IndexError): d[i]
        with self.assertRaises(ValueError): d[0:10:2]
        with d as same: self.assertIs(same, d)

    def test_a_short_read_is_an_error(self):   # a file that ends before its length: no short slice taken for data
        import io
        class Short(io.BytesIO):
            def read(self, n=-1): return super().read(n)[:-1]
        with self.assertRaises(OSError): romfs._Reads(Short(b'x' * 100))[10:20]

    def test_an_indexed_archive_entry_reads_from_slices(self):   # smash_arc.read, as smash_arc_shaders and nro_collect.py use it, stored and zstd
        import io, smash_arc
        body = b'HBSS' + bytes(range(200)) * 50
        frame = smash_arc.zstd_mod().compress(body)
        data = b'\0' * 64 + body + b'\0' * 7 + frame + b'\0' * 3
        d = romfs._Reads(io.BytesIO(data))
        self.assertEqual(smash_arc.read(d, (1, 64, len(body), len(body))), body)
        self.assertEqual(smash_arc.read(d, (2, 64 + len(body) + 7, len(frame), len(body))), body)

if __name__ == '__main__': unittest.main()
