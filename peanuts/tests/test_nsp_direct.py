"""Tests NSP Direct Stage 2 Python integration: dm/peanuts/nsp_romfs.py, dm/tools/romfs.py, and scripts/pack_dump.py.

Pure-Python manifest / pack_dump tests run unconditionally. End-to-end encrypted NSP / XCI / LZ4 / DLC
RomFS parity and mmap tests run whenever libnximport and direct_test are available (via DM_NXIMPORT_LIB
and DM_DIRECT_TEST, or in standard build directories).
"""
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / 'dm/tools'))
sys.path.insert(0, str(REPO / 'dm/peanuts'))
sys.path.insert(0, str(REPO / 'scripts'))

import nsp_romfs  # noqa: E402
import romfs  # noqa: E402
import pack_dump  # noqa: E402


def _find_native():
    lib_env = os.environ.get('DM_NXIMPORT_LIB', '').strip()
    dt_env = os.environ.get('DM_DIRECT_TEST', '').strip()
    lib_names = ['libnximport.dll', 'nximport.dll'] if sys.platform == 'win32' else ['libnximport.so', 'libnximport.dylib']
    dt_names = ['direct_test.exe', 'direct_test'] if sys.platform == 'win32' else ['direct_test']

    search_dirs = [
        REPO / 'dm/peanuts/import/build',
        Path(r'D:\Development\emulators\builds\peanuts-native\nximport-direct'),
    ]
    lib_path = Path(lib_env) if lib_env and Path(lib_env).is_file() else None
    dt_path = Path(dt_env) if dt_env and Path(dt_env).is_file() else None
    for d in search_dirs:
        if lib_path is None:
            for nm in lib_names:
                p = d / nm
                if p.is_file():
                    lib_path = p
                    break
        if dt_path is None:
            for nm in dt_names:
                p = d / nm
                if p.is_file():
                    dt_path = p
                    break
    return lib_path, dt_path


def _make_npdm(tid_int):
    buf = bytearray(0x98)
    buf[0:4] = b'META'
    # ACI0 offset at 0x70, size at 0x74
    buf[0x70:0x74] = (0x80).to_bytes(4, 'little')
    buf[0x74:0x78] = (0x18).to_bytes(4, 'little')
    buf[0x80:0x84] = b'ACI0'
    buf[0x90:0x98] = tid_int.to_bytes(8, 'little')
    return bytes(buf)


class ManifestAndPackDumpTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(prefix='nsp_direct_py_')
        self.root = Path(self.tmp.name)

    def tearDown(self):
        self.tmp.cleanup()

    def _make_direct(self, version=131072, with_dlc=True):
        d = self.root / 'direct'
        exefs = d / ('base/exefs' if version == 0 else f'updates/{version}/exefs')
        exefs.mkdir(parents=True)
        (exefs / 'main').write_bytes(b'NSO0' + b'\x00' * 16)
        (exefs / 'main.npdm').write_bytes(_make_npdm(0x0100AAAA0000B000))
        base_nsp = self.root / 'game_base.nsp'
        upd_nsp = self.root / 'game_upd.nsp'
        dlc_nsp = self.root / 'game_dlc1.nsp'
        base_nsp.write_bytes(b'PFS0')
        upd_nsp.write_bytes(b'PFS0')
        dlc_nsp.write_bytes(b'PFS0')
        lines = [
            'format\t1',
            'title_id\t0100AAAA0000B000',
            f'version\t{version}',
            f'base\t{base_nsp}',
        ]
        if version > 0:
            lines.append(f'update\t{upd_nsp}')
        if with_dlc:
            lines.append(f'aoc\t1\t0100AAAA0000C001\t{dlc_nsp}')
        (d / 'nsp-direct.tsv').write_text('\n'.join(lines) + '\n', encoding='utf-8')
        return d, base_nsp, upd_nsp, dlc_nsp

    def test_split_and_parse(self):
        d, base_nsp, upd_nsp, dlc_nsp = self._make_direct()
        man = d / 'nsp-direct.tsv'
        self.assertEqual(nsp_romfs.split(f'{man}:romfs'), (str(man), 'romfs', ''))
        self.assertEqual(nsp_romfs.split(f'{man}:romfs/a/b.bin'), (str(man), 'romfs', 'a/b.bin'))
        self.assertEqual(nsp_romfs.split(f'{man}:aoc/1/sub/file.dat'), (str(man), 'aoc/1', 'sub/file.dat'))
        self.assertIsNone(nsp_romfs.split(str(d / 'other.txt')))
        with self.assertRaises(nsp_romfs.Error):
            nsp_romfs.split(f'{man}:bogus')

        m = nsp_romfs.parse_manifest(man)
        self.assertEqual(m.title_id, '0100AAAA0000B000')
        self.assertEqual(m.version, 131072)
        self.assertEqual(m.romfs_spec(), f'nsp:{base_nsp}|{upd_nsp}')
        self.assertEqual(m.aoc_spec(1), f'nsp:{dlc_nsp}|aoc/1')
        with self.assertRaises(FileNotFoundError):
            m.aoc_spec(99)

    def test_pack_dump_direct_recognition(self):
        d, _, _, _ = self._make_direct(version=131072, with_dlc=True)
        self.assertTrue(pack_dump.is_direct(d))
        self.assertTrue(pack_dump.is_dump(d))

        app, vers, dlc = pack_dump.scan(d)
        self.assertEqual(app, 0x0100AAAA0000B000)
        self.assertEqual(sorted(vers.keys()), [131072])
        self.assertEqual(list(dlc.keys()), [0x0100AAAA0000C001])

        exefs = pack_dump.version_part(d, vers, 131072, 'exefs')
        self.assertEqual(exefs, d / 'updates/131072/exefs')

        rfs = pack_dump.version_part(d, vers, 131072, 'romfs')
        self.assertIsInstance(rfs, romfs.Path)
        self.assertEqual(rfs.relative_to(d).as_posix(), 'nsp-direct.tsv:romfs')

        dlc_path = dlc[0x0100AAAA0000C001]
        self.assertEqual(dlc_path.relative_to(d).as_posix(), 'nsp-direct.tsv:aoc/1')
        self.assertEqual(pack_dump.dlc_required_version(dlc_path), 0)

    def test_pack_dump_base_only(self):
        d, _, _, _ = self._make_direct(version=0, with_dlc=False)
        app, vers, dlc = pack_dump.scan(d)
        self.assertEqual(app, 0x0100AAAA0000B000)
        self.assertEqual(vers, {})
        self.assertEqual(dlc, {})
        rfs = pack_dump.version_part(d, vers, 0, 'romfs')
        self.assertEqual(rfs.relative_to(d).as_posix(), 'nsp-direct.tsv:romfs')


LIB_PATH, DT_PATH = _find_native()


@unittest.skipUnless(LIB_PATH and DT_PATH, 'libnximport / direct_test not built')
class NativeDirectRomfsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory(prefix='nsp_direct_native_')
        cls.root = Path(cls.tmp.name)
        r = subprocess.run([str(DT_PATH), '--export-fixture', str(cls.root)], capture_output=True, text=True)
        if r.returncode != 0:
            raise RuntimeError(f'direct_test --export-fixture failed ({r.returncode}): {r.stdout}\n{r.stderr}')
        cls._old_lib = os.environ.get('DM_NXIMPORT_LIB')
        cls._old_keys = os.environ.get('DM_NX_KEYS')
        os.environ['DM_NXIMPORT_LIB'] = str(LIB_PATH)
        os.environ['DM_NX_KEYS'] = str(cls.root / 'prod.keys')
        nsp_romfs.clear_cache()

        cls.expected = {'plain': {}, 'lz4': {}, 'card': {}, 'dlc1': {}}
        for line in (cls.root / 'expected.tsv').read_text(encoding='utf-8').splitlines():
            tag, rel, sz, bin_path = line.split('\t')
            data = Path(bin_path).read_bytes()
            assert len(data) == int(sz)
            cls.expected[tag][rel] = data

    @classmethod
    def tearDownClass(cls):
        nsp_romfs.clear_cache()
        if cls._old_lib is None:
            os.environ.pop('DM_NXIMPORT_LIB', None)
        else:
            os.environ['DM_NXIMPORT_LIB'] = cls._old_lib
        if cls._old_keys is None:
            os.environ.pop('DM_NX_KEYS', None)
        else:
            os.environ['DM_NX_KEYS'] = cls._old_keys
        cls.tmp.cleanup()

    def _verify_tree(self, root_path, expected_map):
        rp = romfs.Path(root_path)
        self.assertTrue(rp.exists())
        self.assertTrue(rp.is_dir())
        seen = {}
        for dirpath, dirnames, filenames in romfs.os.walk(rp):
            for fn in filenames:
                fp = romfs.Path(dirpath) / fn
                rel = fp.relative_to(rp).as_posix()
                data = fp.read_bytes()
                seen[rel] = data
                self.assertEqual(romfs.os.path.getsize(fp), len(data))
        self.assertEqual(set(seen.keys()), set(expected_map.keys()))
        for rel, want in expected_map.items():
            self.assertEqual(seen[rel], want, f'mismatch on {rel}')

    def test_plain_lz4_xci_and_dlc_parity(self):
        self._verify_tree(f'{self.root / "direct_plain" / "nsp-direct.tsv"}:romfs', self.expected['plain'])
        self._verify_tree(f'{self.root / "direct_lz4" / "nsp-direct.tsv"}:romfs', self.expected['lz4'])
        self._verify_tree(f'{self.root / "direct_card" / "nsp-direct.tsv"}:romfs', self.expected['card'])
        self._verify_tree(f'{self.root / "direct_plain" / "nsp-direct.tsv"}:aoc/1', self.expected['dlc1'])

    def test_seek_chunked_read_and_mmap_spill(self):
        # Pick the largest file in lz4 fixture (exercises multi-chunk LZ4 + seek + mmap spill)
        rel, want = max(self.expected['lz4'].items(), key=lambda kv: len(kv[1]))
        self.assertGreater(len(want), 1024)
        fp = romfs.Path(f'{self.root / "direct_lz4" / "nsp-direct.tsv"}:romfs') / rel

        with romfs.open(fp, 'rb') as f:
            self.assertEqual(f.read(37), want[:37])
            f.seek(-128, 2)
            self.assertEqual(f.read(), want[-128:])
            f.seek(512, 0)
            self.assertEqual(f.read(256), want[512:768])

        # Lazy mmap spill (via fileno) + sub-slice + find + cleanup on close
        with romfs.open(fp, 'rb') as f:
            with romfs.mmap.mmap(f.fileno(), 0, access=romfs.mmap.ACCESS_READ) as mm:
                self.assertEqual(len(mm), len(want))
                self.assertEqual(mm[:64], want[:64])
                self.assertEqual(mm[-64:], want[-64:])
                needle = want[100:132]
                self.assertEqual(mm.find(needle), want.find(needle))
        self.assertNotIn(f, romfs._fd_ranges)

    def test_whole_reads_slices_without_a_copy(self):
        # PEANUTS (#1821): a range scan of the shader split takes all of an archive with romfs.mmap.whole; from a direct NSP that reads the slices it is asked
        # for, never a copy of the whole file (each of Super Smash Bros. Ultimate's 128 data.arc jobs copied 17.6 GB)
        rel, want = max(self.expected['lz4'].items(), key=lambda kv: len(kv[1]))
        fp = romfs.Path(f'{self.root / "direct_lz4" / "nsp-direct.tsv"}:romfs') / rel
        with romfs.open(fp, 'rb') as f, romfs.mmap.whole(f) as d:
            self.assertNotIsInstance(d, romfs._mmap.mmap)
            self.assertEqual(len(d), len(want))
            for a, b in ((0, 64), (len(want) - 64, len(want)), (100, 4196), (777, 778), (5, 5), (len(want) - 10, len(want) + 50)):
                self.assertEqual(d[a:b], want[a:b], (a, b))
            self.assertEqual(d[-1], want[-1]); self.assertEqual(d[3], want[3]); self.assertEqual(d[-64:], want[-64:])
            with self.assertRaises(IndexError): d[len(want)]
            self.assertIsNone(f.raw._tmp, 'no copy of the file was made')
        with tempfile.NamedTemporaryFile(dir=self.root, delete=False) as t:   # a plain file: its map, as before
            t.write(want)
        with romfs.open(t.name, 'rb') as f, romfs.mmap.whole(f) as d:
            self.assertIsInstance(d, romfs._mmap.mmap)
            self.assertEqual(d[100:4196], want[100:4196])
        os.unlink(t.name)

    def test_errors_and_readonly(self):
        rp = romfs.Path(f'{self.root / "direct_plain" / "nsp-direct.tsv"}:romfs')
        # Pick an existing file to test NotADirectoryError
        some_file = next(iter(self.expected['plain'].keys()))
        with self.assertRaises(FileNotFoundError):
            romfs.stat(rp / 'does/not/exist.bin')
        with self.assertRaises(NotADirectoryError):
            romfs.stat(rp / some_file / 'child')
        with self.assertRaises(IsADirectoryError):
            romfs.open(rp, 'rb')
        with self.assertRaises(OSError):
            romfs.open(rp / some_file, 'wb')

    def test_pack_dump_scan_end_to_end(self):
        d = self.root / 'direct_plain'
        # nsp_fixture.h fills synthetic main.npdm with random bytes; write a minimal META+ACI0 header for pack_dump.scan
        (d / 'updates/131072/exefs/main.npdm').write_bytes(_make_npdm(0x0100AAAA0000B000))
        app, vers, dlc = pack_dump.scan(d)
        self.assertEqual(app, 0x0100AAAA0000B000)
        self.assertEqual(sorted(vers.keys()), [131072])
        rfs = pack_dump.version_part(d, vers, 131072, 'romfs')
        self.assertTrue(rfs.is_dir())
        self.assertEqual(list(dlc.keys()), [0x0100AAAA0000C001])
        dlc_path = dlc[0x0100AAAA0000C001]
        self.assertTrue(dlc_path.is_dir())
        # Verify reading a DLC file through the Path returned by pack_dump.scan
        rel, want = next(iter(self.expected['dlc1'].items()))
        self.assertEqual((dlc_path / rel).read_bytes(), want)


if __name__ == '__main__':
    unittest.main()
