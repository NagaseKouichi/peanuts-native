"""MT Framework shader packages in synthetic ARC v7 and v9 archives."""
# PEANUTS(upstream-candidate): nxnative c931e5843ee7's regressions, taken as they are; a later sync brings this file
from pathlib import Path
import struct
import sys
import unittest
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
import shader_split as split


def shader(stage, length):
    control, code = bytearray(0x880), bytearray(length)
    control[:4] = split.CTL_MAGIC
    struct.pack_into('<I', control, 0x20, len(control))
    struct.pack_into('<I', control, 0x704, len(code))
    code[:4] = split.GFX_MAGIC
    struct.pack_into('<I', code, 0x30, (split.STAGES.index(stage) + 1) << 10 | 1)
    return bytes(control), bytes(code)


def archive(path_size, package):
    # A stored ordinary file, then a compressed shader package. Padding is outside both members.
    rows = [(b'misc', b'hello', b'hello'), (b'sc\\NX_64\\root', zlib.compress(package), package)]
    table = bytearray(struct.pack('<4sHH', b'ARC\0', 7, len(rows)))
    data = bytearray()
    for path, stored, plain in rows:
        off = 8 + len(rows) * (path_size + 16) + len(data)
        table.extend(struct.pack(f'<{path_size}s4I', path, 1, len(stored), len(plain) | (1 << 29), off))
        data.extend(stored)
    return table + data + bytes(16)


def headed_package(shaders, h=b'\xf2R\xa3c'):
    # Resident Evil HD Remaster: binding data of its own length, a 0x20-byte header, the control section, then the code area.
    package = bytearray(b'SPK\0' + h + bytes(24))
    for i, (_, ctl, code) in enumerate(shaders):
        package += bytes(8 + 4 * i) + struct.pack('<4s7I', h, len(ctl) + len(code), 0x10003, 4, 0, len(ctl), len(code), len(ctl)) + ctl + code
    return bytes(package + bytes(20))


def archive_v9(package):
    # Every member is a zlib stream, the short one too; entries are 0x54 bytes with a u32 before the offset, the first member at 0x8000.
    rows = [(b'misc', b'hello'), (b'sc\\NX_64\\root', package)]
    table, data = bytearray(struct.pack('<4sHH', b'ARC\0', 9, len(rows))), bytearray()
    for path, plain in rows:
        stored = zlib.compress(plain)
        table.extend(struct.pack('<64s5I', path, 0x02358e1a, len(stored), len(plain), 2, 0x8000 + len(data)))
        data.extend(stored)
    return bytes(table.ljust(0x8000, b'\0') + data)


class LegacyTests(unittest.TestCase):
    def test_arc_v7_and_code_first_package(self):
        shaders = [('vs', *shader('vs', 0x100)), ('ps', *shader('ps', 0x180))]
        for path_size in (128, 64):
            with self.subTest(path_size=path_size):
                package = b'SPK\0' + bytes(28)
                for _, ctl, code in shaders:
                    package += code + ctl
                found = []
                split.mtarc_shaders(archive(path_size, package), '/fixture.arc', found)
                self.assertEqual([(stage, ctl, code) for _, stage, ctl, code in found], shaders)
                self.assertTrue(all('#sc/NX_64/root#MTSPK@' in tag for tag, *_ in found))

    def test_code_first_package_must_end_at_eof(self):
        ctl, code = shader('vs', 0x100)
        with self.assertRaisesRegex(SystemExit, r'^\[RED\] fixture SPK'):
            list(split.mtspk_shaders(b'SPK\0' + code + ctl + b'trailing', 'fixture'))

    def test_directory_cannot_read_member_from_table(self):
        data = archive(64, b'SPK\0')
        struct.pack_into('<I', data, 8 + 64 + 12, 8)
        with self.assertRaisesRegex(SystemExit, r'^\[RED\] fixture'):
            list(split.mtarc_members(data, 'fixture'))


class V9Tests(unittest.TestCase):
    def test_v9_archive_and_headed_package(self):
        shaders = [('vs', *shader('vs', 0x100)), ('ps', *shader('ps', 0x180)), ('vs', *shader('vs', 0x80))]
        self.assertEqual([(p, len(m)) for p, m in split.mtarc_members(archive_v9(b'x'), 'fixture')][:1], [('misc', 5)])
        found = []
        split.mtarc_shaders(archive_v9(headed_package(shaders)), '/fixture.arc', found)
        self.assertEqual([(stage, ctl, code) for _, stage, ctl, code in found], shaders)

    def test_v9_equal_length_zlib_stored_and_empty_members(self):
        equal_plain = bytes(11)
        equal_stored = zlib.compress(equal_plain)
        self.assertEqual(len(equal_stored), len(equal_plain))
        stored_x = b'x\x9cnot-zlib!'
        rows = [
            (b'empty', b'', 0, 0),
            (b'equal_z', equal_stored, len(equal_plain), None),
            (b'stored_x', stored_x, len(stored_x), None),
        ]
        table, data = bytearray(struct.pack('<4sHH', b'ARC\0', 9, len(rows))), bytearray()
        for path, stored, plain_len, off in rows:
            entry_off = 0 if off == 0 else 0x8000 + len(data)
            table.extend(struct.pack('<64s5I', path, 1, len(stored), plain_len, 2, entry_off))
            data.extend(stored)
        arc = bytes(table.ljust(0x8000, b'\0') + data)
        self.assertEqual(
            list(split.mtarc_members(arc, 'fixture')),
            [('empty', b''), ('equal_z', equal_plain), ('stored_x', stored_x)],
        )

    def test_v9_directory_bounds_and_table_overlap(self):
        # Member offset inside the directory table.
        data = bytearray(archive_v9(b'SPK\0'))
        struct.pack_into('<I', data, 8 + 64 + 16, 8)
        with self.assertRaisesRegex(SystemExit, r'^\[RED\] fixture: ARC v9'):
            list(split.mtarc_members(bytes(data), 'fixture'))
        # Member running past EOF.
        data = bytearray(archive_v9(b'SPK\0'))
        struct.pack_into('<I', data, 8 + 64 + 4, len(data))
        with self.assertRaisesRegex(SystemExit, r'^\[RED\] fixture: ARC v9'):
            list(split.mtarc_members(bytes(data), 'fixture'))
        # Directory table running past EOF.
        truncated = struct.pack('<4sHH', b'ARC\0', 9, 4) + bytes(0x54)
        with self.assertRaisesRegex(SystemExit, r'^\[RED\] fixture: ARC v9'):
            list(split.mtarc_members(truncated, 'fixture'))

    def test_v9_inflation_is_bounded_and_rejects_truncated(self):
        bomb = zlib.compress(bytes(8 << 20))
        truncated = zlib.compress(b'hello world' * 8)[:-4]
        cases = [('bomb', bomb, 0x20), ('truncated', truncated, len(b'hello world' * 8))]
        for name, stored, usz in cases:
            with self.subTest(name=name):
                off = 8 + 64 + 20
                arc = struct.pack('<4sHH64s5I', b'ARC\0', 9, 1, b'item', 1, len(stored), usz, 2, off) + stored
                with self.assertRaisesRegex(SystemExit, r'^\[RED\] fixture#item'):
                    list(split.mtarc_members(arc, 'fixture'))

    def test_headed_package_rejects_a_control_without_its_header(self):
        shaders = [('vs', *shader('vs', 0x100)), ('ps', *shader('ps', 0x100))]
        package = bytearray(headed_package(shaders))
        second = package.rfind(split.CTL_MAGIC)
        package[second - 0x20:second - 0x1c] = b'nope'
        with self.assertRaisesRegex(SystemExit, r'^\[RED\] fixture SPK: control section at .* without a shader header'):
            list(split.mtspk_shaders(bytes(package), 'fixture'))

    def test_headed_package_requires_headers_in_order(self):
        h = b'\xf2R\xa3c'
        ctl0, code0 = shader('vs', 0x100)
        ctl1, code1 = shader('ps', 0x100)
        # The header cannot overlap SPK +4..+8: trailing bytes must not be accepted as a headed package.
        self_match = b'SPK\0' + struct.pack('<4s7I', h, len(ctl0) + len(code0), 0, 0, 0, len(ctl0), len(code0), len(ctl0)) + ctl0 + code0 + bytes(20)
        self.assertFalse(split.mtspk_headed(self_match, 0x24))
        with self.assertRaisesRegex(SystemExit, r'^\[RED\] fixture SPK'):
            list(split.mtspk_shaders(self_match, 'fixture'))
        # A second header overlapping the first shader's code area.
        hdr1 = struct.pack('<4s7I', h, len(ctl1) + len(code1), 0x10003, 4, 0, len(ctl1), len(code1), len(ctl1))
        code0_overlap = bytearray(code0)
        code0_overlap[-0x10:] = hdr1[:0x10]
        pkg_overlap = b'SPK\0' + h + bytes(24) + bytes(8) + struct.pack('<4s7I', h, len(ctl0) + len(code0), 0x10003, 4, 0, len(ctl0), len(code0), len(ctl0)) + ctl0 + bytes(code0_overlap) + hdr1[0x10:] + ctl1 + code1
        with self.assertRaisesRegex(SystemExit, r'^\[RED\] fixture SPK: control section at .* without a shader header'):
            list(split.mtspk_shaders(pkg_overlap, 'fixture'))
        # A control section shorter than 0x708 is not a headed record.
        short_ctl = bytearray(0x708)
        short_ctl[:4] = split.CTL_MAGIC
        struct.pack_into('<I', short_ctl, 0x20, 0x40)
        struct.pack_into('<I', short_ctl, 0x704, 0x100)
        short_pkg = b'SPK\0' + h + bytes(24) + struct.pack('<4s7I', h, 0x40 + 0x100, 0, 0, 0, 0x40, 0x100, 0x40) + bytes(short_ctl)
        self.assertFalse(split.mtspk_headed(short_pkg, 0x40))
        # A stray CTL_MAGIC inside a shader's code area fails the total control-magic count.
        code_stray = bytearray(code0)
        code_stray[0x80:0x84] = split.CTL_MAGIC
        with self.assertRaisesRegex(SystemExit, r'^\[RED\] fixture SPK: 2 control magics, 1 shaders read'):
            list(split.mtspk_shaders(headed_package([('vs', ctl0, bytes(code_stray))], h=h), 'fixture'))
