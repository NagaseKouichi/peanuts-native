"""Unreal Engine 5 layouts first met on Professor Layton and the New World of Steam, with synthetic data only (no game files or keys): an IoStore shader library
with 8-byte hashes, an LSLG body without its front, and a version 12 pak's file names (UTF-8, no NUL)."""
from pathlib import Path
import struct
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
import test_uepak_iostore as io
uepak = io.uepak


def library(groups, hw):
    """io.library with hw-byte shader map and shader hashes (each hash its index, so the padding can be checked)"""
    n = len(groups)
    b = struct.pack('<II', 1, 1) + (1).to_bytes(hw, 'little') + struct.pack('<I', n) + b''.join((i + 2).to_bytes(hw, 'little') for i in range(n))
    b += struct.pack('<I', n) + b''.join(gid for gid, _, _ in groups)
    b += struct.pack('<III', 1, 0, n) + struct.pack('<I', n)
    b += b''.join(struct.pack('<Q', 3 | i << 4) for i in range(n))
    b += struct.pack('<I', n)
    b += b''.join(struct.pack('<IIII', i, 1, len(raw), len(stored)) for i, (_, raw, stored) in enumerate(groups))
    return b + struct.pack(f'<I{n}I', n, *range(n))


class HashWidth(unittest.TestCase):
    setUp, run_job = io.IoStore.setUp, io.IoStore.run_job   # the IoStore tests' fixture, not their tests

    def test_eight_byte_hashes(self):
        raws = [b'LSLG-eight-a', b'LSLG-eight-bb']
        groups = [(io.GROUP, raws[0], raws[0]), (io.OTHER, raws[1], raws[1])]
        io.container(self.romfs, 'Game.utoc', [(io.LIB, library(groups, 8)), (io.GROUP, raws[0]), (io.OTHER, raws[1])])
        entries, _ = self.run_job()
        self.assertEqual(len(entries), 1)
        b = (self.work / 'archives' / entries[0]['name']).read_bytes()
        a = uepak.archive(b)
        self.assertEqual([b[a['code'] + e[0]:a['code'] + e[0] + e[1]] for e in a['shaders']], raws)
        self.assertEqual(b[8:28], (1).to_bytes(8, 'little') + bytes(12))   # the map hash, zero-padded to the version 2 archive's 20 bytes

    def test_twenty_byte_hashes_unchanged(self):
        raw = b'LSLG-twenty'
        lib = library([(io.GROUP, raw, raw)], 20)
        self.assertEqual(uepak.io_library_tables(lib, 20, 'lib')[1], 1)
        with self.assertRaises(ValueError): uepak.io_library_tables(lib, 8, 'lib')

    def test_neither_width(self):
        with self.assertRaises(ValueError): uepak.io_library_tables(struct.pack('<III', 1, 1, 7), 8, 'lib')


def bare_record(code, tail=24, front=b'\x45\0\0\0' + bytes(60)):
    ctl = bytearray(0x880); ctl[:4] = b'\x34\x12\x76\x98'; struct.pack_into('<I', ctl, 0x704, len(code))
    return front + struct.pack('<I', len(code)) + code + struct.pack('<I', len(ctl)) + bytes(ctl) + bytes(tail)


class BareRecord(unittest.TestCase):
    def test_found(self):
        code = b'\x78\x56\x34\x12' + bytes(0x7c)
        ctl, got = uepak.nvn_record(bare_record(code))
        self.assertEqual((got, len(ctl), ctl[:4]), (code, 0x880, b'\x34\x12\x76\x98'))

    def test_length_mismatch_refused(self):
        s = bytearray(bare_record(bytes(0x80)))
        struct.pack_into('<I', s, 64, 0x7f)   # the length before the code no longer matches the control section's
        self.assertIsNone(uepak.nvn_record(bytes(s)))

    def test_no_control_section(self):
        self.assertIsNone(uepak.nvn_record(bytes(0x1000)))


class Utf8Names(unittest.TestCase):
    def test_u8str_keeps_last_character(self):
        r = uepak.R(struct.pack('<i', 8) + b'Base.ini' + struct.pack('<i', 8) + b'Engine/\0')
        self.assertEqual((r.u8str(), r.fstr()), ('Base.ini', 'Engine/'))


if __name__ == '__main__':
    unittest.main()
