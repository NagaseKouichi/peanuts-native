"""ModImporter's layout normalizer (Atmosphere / Yuzu-Eden "load" / bare) and its mod ports (ModPort), plain-Java javac/java, same pattern as
test_runtime_shader_map.py. PortFormats runs android/app/src/jvmtest's ModPortJvmTest: MSBT labels, BNTX textures, BFLAN texture pattern keys and BFLYT text panes added
(each written back byte for byte when nothing is added), the cup and track rows, the install's edits."""
import shutil
import struct
import subprocess
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
SRCS = [
    REPO / 'android/app/src/main/java/dev/peanuts/mods/ModStore.java',
    REPO / 'android/app/src/main/java/dev/peanuts/mods/ModImporter.java',
    REPO / 'android/app/src/main/java/dev/peanuts/mods/ModPort.java',
    REPO / 'android/app/src/main/java/dev/peanuts/mods/PortInstall.java',
    REPO / 'android/app/src/main/java/dev/peanuts/mods/Sarc.java',
    REPO / 'android/app/src/main/java/dev/peanuts/mods/Msbt.java',
    REPO / 'android/app/src/main/java/dev/peanuts/mods/Bntx.java',
    REPO / 'android/app/src/main/java/dev/peanuts/mods/Bflan.java',
    REPO / 'android/app/src/main/java/dev/peanuts/mods/Bflyt.java',
]


def msbt(texts):
    """A small MSBT file (UTF-16LE): one label group, labels in order, a TXT2 section"""
    def section(magic, body):
        out = magic + struct.pack('<I', len(body)) + bytes(8) + body
        return out + b'\xab' * (-len(out) % 16)
    labels = b''
    for i, k in enumerate(texts):
        labels += bytes([len(k)]) + k.encode() + struct.pack('<I', i)
    lbl = struct.pack('<III', 1, len(texts), 12) + labels
    strs = [t.encode('utf-16-le') + b'\0\0' for t in texts.values()]
    offs, at = [], 4 + 4 * len(strs)
    for x in strs:
        offs.append(at)
        at += len(x)
    txt = struct.pack('<I', len(strs)) + b''.join(struct.pack('<I', o) for o in offs) + b''.join(strs)
    body = section(b'LBL1', lbl) + section(b'TXT2', txt)
    head = b'MsgStdBn' + b'\xff\xfe' + bytes(2) + bytes([1, 3]) + struct.pack('<H', 2) + bytes(2) + struct.pack('<I', 0x20 + len(body)) + bytes(10)
    return head + body


def msbt_texts(b):
    """label -> text of an MSBT file (no tags in these tests)"""
    n, p, labels, texts = struct.unpack_from('<H', b, 0xE)[0], 0x20, {}, []
    for _ in range(n):
        magic, size = b[p:p + 4], struct.unpack_from('<I', b, p + 4)[0]
        body = b[p + 16:p + 16 + size]
        if magic == b'LBL1':
            groups = struct.unpack_from('<I', body)[0]
            for g in range(groups):
                count, o = struct.unpack_from('<II', body, 4 + g * 8)
                for _ in range(count):
                    ln = body[o]
                    labels[body[o + 1:o + 1 + ln].decode()] = struct.unpack_from('<I', body, o + 1 + ln)[0]
                    o += 5 + ln
        elif magic == b'TXT2':
            count = struct.unpack_from('<I', body)[0]
            offs = list(struct.unpack_from('<%dI' % count, body, 4)) + [size]
            texts = [body[offs[i]:offs[i + 1]].decode('utf-16-le').rstrip('\0') for i in range(count)]
        p = (p + 16 + size + 15) & ~15
    return {k: texts[i] for k, i in labels.items()}


def sarc(files):
    """A small SARC archive (little endian) of named files, each at a 4-aligned offset"""
    names, offs = b'', []
    for k in files:
        offs.append(len(names) // 4)
        names += k.encode() + b'\0'
        names += bytes(-len(names) % 4)
    data, starts = b'', []
    for v in files.values():
        data += bytes(-len(data) % 4)
        starts.append((len(data), len(data) + len(v)))
        data += v
    nodes = b''.join(struct.pack('<IIII', i, 0x01000000 | offs[i], a, e) for i, (a, e) in enumerate(starts))
    head_len = 0x14 + 12 + len(nodes) + 8 + len(names)
    data_off = head_len + (-head_len % 4)
    out = b'SARC' + struct.pack('<HHIIHH', 0x14, 0xFEFF, data_off + len(data), data_off, 0x100, 0)
    out += b'SFAT' + struct.pack('<HHI', 0xC, len(files), 0x65) + nodes + b'SFNT' + struct.pack('<HH', 8, 0) + names
    return out + bytes(data_off - len(out)) + data


def bntx(textures):
    """A small BNTX file: name -> (format, width, height, block height, image bytes, image space); each image at a 0x200-aligned offset"""
    n = len(textures)
    infos, brti0 = 0x40, 0x40 + 8 * n
    names_at = brti0 + 0x90 * n
    names = b''
    name_off = []
    for k in textures:
        name_off.append(names_at + len(names))
        names += struct.pack('<H', len(k)) + k.encode() + b'\0'
        names += bytes(-len(names) % 8)
    ptrs_at = names_at + len(names)
    data_at = ptrs_at + 8 * n
    data_at += -data_at % 0x200
    out = bytearray(data_at)
    out[0:4] = b'BNTX'
    struct.pack_into('<4sIQ', out, 0x20, b'NX  ', n, infos)
    data = b''
    for i, (k, (fmt, w, h, bh, img, space)) in enumerate(textures.items()):
        p = brti0 + 0x90 * i
        struct.pack_into('<Q', out, infos + 8 * i, p)
        out[p:p + 4] = b'BRTI'
        struct.pack_into('<BBHHH', out, p + 0x10, 0, 1, 0, 0, 1)   # flags, dim, tile mode, swizzle, mips
        struct.pack_into('<I', out, p + 0x1C, fmt)
        struct.pack_into('<iiiii', out, p + 0x24, w, h, 1, 1, bh)
        struct.pack_into('<III', out, p + 0x50, len(img), 0x200, 0x05040302)
        struct.pack_into('<Q', out, p + 0x60, name_off[i])
        struct.pack_into('<Q', out, p + 0x70, ptrs_at + 8 * i)
        struct.pack_into('<Q', out, ptrs_at + 8 * i, data_at + len(data))
        data += img + bytes(space - len(img))
        data += bytes(-len(data) % 0x200)
    out[names_at:names_at + len(names)] = names
    return bytes(out) + data


def bntx_texture(b, name):
    """(format, block height, size, image) of a texture of a BNTX file"""
    n, infos = struct.unpack_from('<IQ', b, 0x24)
    for i in range(n):
        p = struct.unpack_from('<Q', b, infos + 8 * i)[0]
        at = struct.unpack_from('<Q', b, p + 0x60)[0]
        if b[at + 2:at + 2 + struct.unpack_from('<H', b, at)[0]].decode() == name:
            size = struct.unpack_from('<I', b, p + 0x50)[0]
            data = struct.unpack_from('<Q', b, struct.unpack_from('<Q', b, p + 0x70)[0])[0]
            return struct.unpack_from('<I', b, p + 0x1C)[0], struct.unpack_from('<i', b, p + 0x34)[0], size, b[data:data + size]


def sarc_files(b):
    data_off, n = struct.unpack_from('<I', b, 0xC)[0], struct.unpack_from('<H', b, 0x14 + 6)[0]
    names_base, out = 0x14 + 12 + n * 16 + 8, {}
    for i in range(n):
        _, attr, a, e = struct.unpack_from('<IIII', b, 0x14 + 12 + i * 16)
        o = names_base + (attr & 0xFFFF) * 4
        out[b[o:b.index(b'\0', o)].decode()] = b[data_off + a:data_off + e]
    return out


@unittest.skipUnless(shutil.which('javac') and shutil.which('java'), 'no JDK')
class ModImporterTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory(prefix='mod_importer_')
        cls.root = Path(cls.tmp.name)
        cls.classes = cls.root / 'classes'
        cls.classes.mkdir()
        runner = cls.root / 'ModImporterTest.java'
        runner.write_text('''package dev.peanuts.mods;
import java.io.File;
import java.nio.file.Files;
import java.util.List;
public final class ModImporterTest {
    public static void main(String[] args) throws Exception {
        if (args[0].equals("--parse")) {   // every recipe file named after it must parse
            for (int i = 1; i < args.length; i++) ModPort.parse(new File(args[i]).getName(), new String(Files.readAllBytes(new File(args[i]).toPath()), "UTF-8"));
            System.out.println("parsed " + (args.length - 1));
            return;
        }
        if (args[0].equals("--misplaced")) {   // each mod of a title: its folder and whether it went in where the game cannot read it
            for (ModStore.Mod m : ModStore.list(new File(args[1]), args[2])) System.out.println(m.dir.getName() + " " + m.misplaced());
            return;
        }
        if (args[0].equals("--contributing")) {   // the mods a start of the game's own pack takes anything from
            for (ModStore.Mod m : ModStore.contributing(ModStore.list(new File(args[1]), args[2]), false)) System.out.println(m.dir.getName());
            return;
        }
        File staging = new File(args[0]);
        File modsRoot = new File(args[1]);
        String titleId = args[2];
        String displayName = args[3];
        List<ModPort> ports = args.length > 4 ? List.of(ModPort.parse("test.tsv", new String(Files.readAllBytes(new File(args[4]).toPath()), "UTF-8"))) : null;
        File gameRomfs = args.length > 5 ? new File(args[5]) : null;
        ModPort.GameFiles game = gameRomfs == null ? null : path -> { File f = new File(gameRomfs, path); return f.isFile() ? Files.readAllBytes(f.toPath()) : null; };
        ModImporter.Result r = ModImporter.importFrom(staging, modsRoot, titleId, displayName, null, ports, game, null);
        if (!r.ok) { System.out.println("error: " + r.error); return; }
        System.out.println("ok: " + r.modName + " " + r.kind);
    }
}
''');
        subprocess.run(['javac', '-d', str(cls.classes)] + [str(s) for s in SRCS] + [str(runner)], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def setUp(self):
        self.staging = Path(tempfile.mkdtemp(dir=self.root, prefix='staging_'))
        self.mods_root = Path(tempfile.mkdtemp(dir=self.root, prefix='mods_'))
        self.title = '0100000000000000'

    def run_import(self, name='My Mod', recipe=None, game_romfs=None):
        extra = []
        if recipe is not None:
            f = self.root / ('recipe_%s.tsv' % self.staging.name)
            f.write_text(recipe, encoding='utf-8')
            extra = [str(f)] + ([str(game_romfs)] if game_romfs else [])
        r = subprocess.run(['java', '-cp', str(self.classes), 'dev.peanuts.mods.ModImporterTest',
                             str(self.staging), str(self.mods_root), self.title, name] + extra,
                            check=True, capture_output=True, text=True)
        return r.stdout.strip()

    def write(self, rel, content=b'x'):
        p = self.staging / rel
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_bytes(content)

    def mod_dir(self, name):
        return self.mods_root / name   # the mods root is per game now (<game home>/mods, no title-ID level)

    # ---- bare layout ----
    def test_bare_romfs_only_is_a_files_mod(self):
        self.write('romfs/Model/retexture.bntx')
        out = self.run_import()
        self.assertEqual(out, 'ok: My Mod files')
        self.assertTrue((self.mod_dir('My Mod') / 'romfs' / 'Model' / 'retexture.bntx').is_file())

    def test_bare_exefs_makes_it_a_code_mod(self):
        self.write('romfs/text.txt')
        self.write('exefs/subsdk1')
        out = self.run_import()
        self.assertEqual(out, 'ok: My Mod code')
        self.assertTrue((self.mod_dir('My Mod') / 'exefs' / 'subsdk1').is_file())
        self.assertTrue((self.mod_dir('My Mod') / 'romfs' / 'text.txt').is_file())

    def test_bare_cheats_only(self):
        self.write('cheats/01020304AABBCCDD.txt', b'[Cheat]\n04000000 00000000 00000000\n')
        out = self.run_import()
        self.assertEqual(out, 'ok: My Mod files')
        self.assertTrue((self.mod_dir('My Mod') / 'cheats' / '01020304AABBCCDD.txt').is_file())

    # ---- Yuzu/Eden "load" layout: a single wrapper folder holding romfs/exefs ----
    def test_load_layout_single_wrapper_uses_its_name(self):
        self.write('CTGP-DX/romfs/Course/new_course.szs')
        out = self.run_import('ignored')
        self.assertEqual(out, 'ok: CTGP-DX files')
        self.assertTrue((self.mod_dir('CTGP-DX') / 'romfs' / 'Course' / 'new_course.szs').is_file())

    def test_load_layout_with_exefs_is_code(self):
        self.write('RaceMod/romfs/x.bin')
        self.write('RaceMod/exefs/subsdk0')
        out = self.run_import()
        self.assertEqual(out, 'ok: RaceMod code')

    # ---- Atmosphere layout ----
    def test_atmosphere_matching_title_id(self):
        tid = self.title
        self.write(f'atmosphere/contents/{tid}/romfs/Pack01/data.arc')
        self.write(f'atmosphere/exefs_patches/anti_desync/1.ips')
        out = self.run_import('CTGP-DX')
        self.assertEqual(out, 'ok: CTGP-DX code')
        self.assertTrue((self.mod_dir('CTGP-DX') / 'romfs' / 'Pack01' / 'data.arc').is_file())
        self.assertTrue((self.mod_dir('CTGP-DX') / 'exefs_patches' / 'anti_desync' / '1.ips').is_file())

    def test_atmosphere_mismatched_title_id_is_rejected(self):
        self.write('atmosphere/contents/0100000000000099/romfs/x.bin')
        out = self.run_import()
        self.assertTrue(out.startswith('error: '))
        self.assertIn('0100000000000099', out)
        self.assertFalse(self.mod_dir('My Mod').exists())

    def test_the_atmosphere_folder_itself_is_atmosphere_not_sd_card_files(self):
        # picked atmosphere/ (or a download unpacked without it): contents/<title ID>/ at the top; it went in as SD card files with its code unchecked
        self.write(f'contents/{self.title}/romfs/Course/CT_00/course_model.szs')
        self.write(f'contents/{self.title}/exefs/subsdk1')
        self.assertEqual(self.run_import(), 'ok: My Mod code')
        self.assertTrue((self.mod_dir('My Mod') / 'romfs' / 'Course' / 'CT_00' / 'course_model.szs').is_file())
        self.assertFalse((self.mod_dir('My Mod') / 'sdcard').exists())

    def test_a_download_in_a_folder_of_its_own_once_more(self):
        # <name>/<name>/atmosphere/...: the one folder inside is the mod, not SD card files
        self.write(f'CTGPDX v1.1.1/atmosphere/contents/{self.title}/romfs/Course/CT_00/course_model.szs')
        self.assertEqual(self.run_import('CTGPDX v1.1.1'), 'ok: CTGPDX v1.1.1 files')
        self.assertTrue((self.mod_dir('CTGPDX v1.1.1') / 'romfs' / 'Course' / 'CT_00' / 'course_model.szs').is_file())
        self.assertFalse((self.mod_dir('CTGPDX v1.1.1') / 'sdcard').exists())

    def test_a_download_in_a_folder_beside_readme_and_macosx(self):
        # a single real mod folder beside a README file or __MACOSX still unwraps instead of becoming SD card files
        self.write('README.txt', b'install instructions')
        self.write('__MACOSX/._Mod')
        self.write(f'BetterRaid/atmosphere/contents/{self.title}/romfs/bin/a.bin')
        self.assertEqual(self.run_import('BetterRaid'), 'ok: BetterRaid files')
        self.assertTrue((self.mod_dir('BetterRaid') / 'romfs' / 'bin' / 'a.bin').is_file())
        self.assertFalse((self.mod_dir('BetterRaid') / 'sdcard').exists())

    def test_a_wrapped_title_id_folder_beside_readme_is_files_not_sd_card(self):
        # <name>/<title ID>/romfs/... beside a top-level README.txt unwraps as files, not SD card files
        self.write('README.txt', b'notes')
        self.write(f'BetterRaid/{self.title}/romfs/bin/a.bin')
        self.assertEqual(self.run_import('BetterRaid'), f'ok: {self.title} files')
        self.assertTrue((self.mod_dir(self.title) / 'romfs' / 'bin' / 'a.bin').is_file())
        self.assertFalse((self.mod_dir(self.title) / 'sdcard').exists())

    def test_a_mod_an_earlier_app_put_under_sd_card_files_says_so(self):
        # both ways CTGP Deluxe went in as SD card files before the fix above: its row names the way out; a real SD card mod (Cobalt's engage/) does not
        home = self.mods_root
        for name, rel in (('Picked', f'contents/{self.title}/romfs/a.bin'), ('Wrapped', f'CTGPDX v1.1.1/atmosphere/contents/{self.title}/romfs/a.bin'),
                          ('Cobalt', 'engage/mods/x/plugin.nro')):
            p = home / name / 'sdcard' / rel
            p.parent.mkdir(parents=True)
            p.write_bytes(b'x')
            (home / name / 'mod.json').write_text('{"name": "%s"}' % name)
        r = subprocess.run(['java', '-cp', str(self.classes), 'dev.peanuts.mods.ModImporterTest', '--misplaced', str(self.mods_root), self.title],
                           check=True, capture_output=True, text=True)
        self.assertEqual(sorted(r.stdout.split('\n')[:-1]), ['Cobalt false', 'Picked true', 'Wrapped true'])

    def test_atmosphere_case_insensitive_title_id_match(self):
        self.write(f'atmosphere/contents/{self.title.lower()}/romfs/x.bin')
        out = self.run_import()
        self.assertEqual(out, 'ok: My Mod files')

    # ---- an add-on's files (#633): the add-on's title ID is the game's + 0x1000, its index in the last three digits ----
    def test_a_folder_named_after_an_add_on_is_that_add_ons_files(self):
        self.title = '010055D009F78000'
        self.write('010055D009F79002/romfs/Data/outfit.bin')   # the "load" layout, wrapped in the add-on's title ID
        out = self.run_import('Outfits')
        self.assertEqual(out, 'ok: Outfits files')
        self.assertTrue((self.mod_dir('Outfits') / 'aoc' / '2' / 'romfs' / 'Data' / 'outfit.bin').is_file())
        self.assertFalse((self.mod_dir('Outfits') / 'romfs').exists())   # never over the game's own files

    def test_an_add_on_named_folder_without_romfs_is_still_a_mod_folder(self):
        self.title = '010055D009F78000'
        self.write('010055D009F79002/exefs/main.pchtxt', b'@nsobid-00\n')   # named like an add-on, but holds code, not add-on files
        self.assertEqual(self.run_import(), 'ok: 010055D009F79002 code')

    def test_atmosphere_game_and_add_on_folders_both_go_in(self):
        self.title = '010055D009F78000'
        self.write('atmosphere/contents/010055D009F78000/romfs/a.bin')
        self.write('atmosphere/contents/010055d009f79001/romfs/b.bin')
        self.write('atmosphere/contents/0100AAAA00001001/romfs/c.bin')   # another game's add-on: left out
        self.assertEqual(self.run_import(), 'ok: My Mod files')
        self.assertTrue((self.mod_dir('My Mod') / 'romfs' / 'a.bin').is_file())
        self.assertTrue((self.mod_dir('My Mod') / 'aoc' / '1' / 'romfs' / 'b.bin').is_file())
        self.assertEqual(sorted(p.name for p in (self.mod_dir('My Mod') / 'aoc').iterdir()), ['1'])

    # ---- Ryujinx layout: mods/contents/<title ID>/<mod name>/ (how emulator builds of .pchtxt mods are zipped) ----
    def test_ryujinx_layout_takes_the_mod_folder_and_its_name(self):
        self.write(f'mods/contents/{self.title}/60 FPS/exefs/speedfix_main.pchtxt', b'@nsobid-00\n')
        self.write(f'mods/contents/{self.title}/60 FPS/romfs/Pack/a.pack')
        self.assertEqual(self.run_import('zip name'), 'ok: 60 FPS code')
        self.assertTrue((self.mod_dir('60 FPS') / 'exefs' / 'speedfix_main.pchtxt').is_file())
        self.assertTrue((self.mod_dir('60 FPS') / 'romfs' / 'Pack' / 'a.pack').is_file())

    def test_ryujinx_layout_for_another_game_is_refused(self):
        self.write('mods/contents/0100000000000099/Other/romfs/x.bin')
        out = self.run_import()
        self.assertTrue(out.startswith('error: ') and '0100000000000099' in out, out)

    def test_ryujinx_layout_add_on_folder_is_that_add_ons_files(self):
        self.title = '010055D009F78000'
        self.write('mods/contents/010055D009F78000/Outfits/romfs/a.bin')
        self.write('mods/contents/010055d009f79002/Outfits/romfs/Data/outfit.bin')   # an add-on's title ID: game's + 0x1000, index 2
        self.write('mods/contents/0100AAAA00001001/Other/romfs/c.bin')                 # another game's add-on: left out
        self.assertEqual(self.run_import(), 'ok: Outfits files')
        self.assertTrue((self.mod_dir('Outfits') / 'romfs' / 'a.bin').is_file())
        self.assertTrue((self.mod_dir('Outfits') / 'aoc' / '2' / 'romfs' / 'Data' / 'outfit.bin').is_file())
        self.assertEqual(sorted(p.name for p in (self.mod_dir('Outfits') / 'aoc').iterdir()), ['2'])

    def test_ryujinx_layout_add_on_alone_is_not_another_games_mod(self):
        self.title = '010055D009F78000'
        self.write('mods/contents/010055D009F79001/Costumes/romfs/x.bin')
        self.assertEqual(self.run_import('zip name'), 'ok: Costumes files')
        self.assertTrue((self.mod_dir('Costumes') / 'aoc' / '1' / 'romfs' / 'x.bin').is_file())
        self.assertFalse((self.mod_dir('Costumes') / 'romfs').exists())

    # ---- an SD card's files (PEANUTS): what a mod's code reads from the card, beside atmosphere/ ----
    def test_cobalt_release_keeps_its_sd_card_files(self):
        self.title = '0100A6301214E000'
        self.write('atmosphere/contents/0100A6301214E000/exefs/subsdk9', b'exlaunch')
        self.write('engage/cobalt/cache.lut')
        self.assertEqual(self.run_import('Cobalt'), 'ok: Cobalt code')
        self.assertTrue((self.mod_dir('Cobalt') / 'exefs' / 'subsdk9').is_file())
        self.assertTrue((self.mod_dir('Cobalt') / 'sdcard' / 'engage' / 'cobalt' / 'cache.lut').is_file())

    def test_sd_card_files_alone_with_a_plugin_are_code(self):
        self.write('engage/mods/Plug/plug.nro', bytes(16) + b'NRO0')
        self.write('engage/mods/Plug/patches/xml/item.xml')
        self.assertEqual(self.run_import('Plug'), 'ok: Plug code')   # its plugin needs the build with mods
        self.assertTrue((self.mod_dir('Plug') / 'sdcard' / 'engage' / 'mods' / 'Plug' / 'plug.nro').is_file())

    def test_sd_card_files_alone_without_code_are_files(self):
        self.installed('Cobalt', 'exefs/subsdk9', kind='code')   # the mod whose code reads them
        self.write('engage/mods/Outfits/patches/xml/item.xml')
        self.assertEqual(self.run_import('Outfits'), 'ok: Outfits files')
        self.assertTrue((self.mod_dir('Outfits') / 'sdcard' / 'engage' / 'mods' / 'Outfits' / 'patches' / 'xml' / 'item.xml').is_file())

    def test_sd_card_files_alone_without_a_reader_are_refused(self):
        # #2602: a game mod in a layout the importer does not know went in as SD card files, which Pokémon Sword never reads, and stayed at "Next start"
        self.write('bin/field/param/run.bin')
        out = self.run_import('better_raid_partners_7d89e')
        self.assertTrue(out.startswith('error: ') and '(bin)' in out and 'romfs' in out, out)
        self.assertFalse(self.mod_dir('better_raid_partners_7d89e').exists())

    def test_an_installed_sd_card_mod_without_a_reader_is_not_read(self):
        self.installed('Raid', 'sdcard/bin/a.bin')
        self.installed('Run', 'romfs/bin/b.bin')
        self.assertEqual(self.listed('--misplaced'), ['Raid true', 'Run false'])
        self.installed('Cobalt', 'exefs/subsdk9', kind='code')   # a mod whose code reads the SD card: its files are read
        self.assertEqual(self.listed('--misplaced'), ['Cobalt false', 'Raid false', 'Run false'])

    # ---- #2569: an add-on's folder picked on its own (atmosphere/contents/<add-on ID>/) ----
    def test_a_picked_folder_named_after_an_add_on_is_that_add_ons_files(self):
        self.title = '010055D009F78000'
        self.staging = self.staging / '010055D009F79002'   # the folder picked, as it lies (a folder pick names the mod after it)
        self.write('romfs/DATA1.bin')
        self.assertEqual(self.run_import(''), 'ok: 010055D009F79002 files')
        self.assertTrue((self.mod_dir('010055D009F79002') / 'aoc' / '2' / 'romfs' / 'DATA1.bin').is_file())
        self.assertFalse((self.mod_dir('010055D009F79002') / 'romfs').exists())   # never over the game's own RomFS

    def test_a_zip_named_after_an_add_on_is_that_add_ons_files(self):
        self.title = '010055D009F78000'
        self.write('romfs/DATA1.bin')
        self.assertEqual(self.run_import('010055d009f79002'), 'ok: 010055d009f79002 files')
        self.assertTrue((self.mod_dir('010055d009f79002') / 'aoc' / '2' / 'romfs' / 'DATA1.bin').is_file())

    def test_the_games_own_id_as_a_name_stays_the_games_files(self):
        self.title = '010055D009F78000'
        self.write('romfs/DATA1.bin')
        self.assertEqual(self.run_import('010055d009f78000'), 'ok: 010055d009f78000 files')
        self.assertTrue((self.mod_dir('010055d009f78000') / 'romfs' / 'DATA1.bin').is_file())

    def test_an_add_on_folder_an_earlier_app_put_over_the_game_is_not_read(self):
        # the two mods of #2569's log: DM_ROMFS_OVERLAY=<mods>/010055D009F79002/romfs:<mods>/010055d009f78000/romfs
        self.title = '010055D009F78000'
        self.installed('010055D009F79002', 'romfs/DATA1.bin')
        self.installed('010055d009f78000', 'romfs/patch4/a.bin')
        self.assertEqual(self.listed('--misplaced'), ['010055D009F79002 true', '010055d009f78000 false'])
        self.assertEqual(self.listed('--contributing'), ['010055d009f78000'])   # the start gets the game's mod only

    def installed(self, name, rel, kind='files'):
        """A mod as an earlier install left it: its file and its manifest"""
        p = self.mods_root / name / rel
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_bytes(b'x')
        (self.mods_root / name / 'mod.json').write_text('{"name": "%s", "enabled": true, "kind": "%s"}' % (name, kind))

    def listed(self, mode):
        r = subprocess.run(['java', '-cp', str(self.classes), 'dev.peanuts.mods.ModImporterTest', mode, str(self.mods_root), self.title],
                           check=True, capture_output=True, text=True)
        return sorted(r.stdout.split('\n')[:-1])

    # ---- nothing recognizable ----
    def test_nothing_recognizable_is_an_error_not_an_empty_mod(self):
        self.write('readme.txt', b'just docs')
        out = self.run_import()
        self.assertTrue(out.startswith('error: '))
        self.assertFalse(self.mod_dir('My Mod').exists())

    # ---- name collision ----
    def test_name_collision_gets_a_suffix(self):
        self.write('romfs/a.bin')
        self.run_import('Dupe')
        # a second, unrelated staging folder importing under the same requested name
        staging2 = Path(tempfile.mkdtemp(dir=self.root, prefix='staging2_'))
        (staging2 / 'romfs').mkdir()
        (staging2 / 'romfs' / 'b.bin').write_bytes(b'y')
        r = subprocess.run(['java', '-cp', str(self.classes), 'dev.peanuts.mods.ModImporterTest',
                             str(staging2), str(self.mods_root), self.title, 'Dupe'],
                            check=True, capture_output=True, text=True)
        self.assertEqual(r.stdout.strip(), 'ok: Dupe (2) files')


    # ---- a mod made for a 32-bit version, and mod ports ----
    @staticmethod
    def npdm(bits64):
        b = bytearray(0x80)
        b[0:4] = b'META'
        b[0xC] = 0x01 if bits64 else 0x04   # flags: bit 0 = 64-bit instructions
        return bytes(b)

    def test_a_32bit_code_mod_is_refused_with_its_reason(self):
        tid = self.title
        self.write(f'atmosphere/contents/{tid}/exefs/main.npdm', self.npdm(False))
        self.write(f'atmosphere/contents/{tid}/exefs/subsdk1')
        self.write(f'atmosphere/contents/{tid}/romfs/Course/CT_00/course_model.szs')
        out = self.run_import()
        self.assertTrue(out.startswith('error: '), out)
        self.assertIn('32-bit', out)
        self.assertFalse(self.mod_dir('My Mod').exists())

    def test_a_64bit_code_mod_still_installs(self):
        self.write('exefs/main.npdm', self.npdm(True))
        self.write('exefs/subsdk9')
        self.assertEqual(self.run_import(), 'ok: My Mod code')

    PORT = """# a test port
name	Track Pack
match	romfs/skyline/plugins/Pack.nro
match	romfs/Course/CT_00
drop	exefs/**
drop	romfs/skyline/**
drop	romfs/UI/cmn/*.sarc
drop	romfs/Course/CT_**
move	romfs/Course/CT_00/	romfs/Course/Slot_A/
move	romfs/Course/CT_01/	romfs/Course/Slot_B_Summer/
move	romfs/Course/CT_01/	romfs/Course/Slot_B_Winter/
move	romfs/Audio/pBGM_CT_00_N.bfstm	romfs/Audio/pBGM_SlotA_N.bfstm
move	romfs/Audio/pBGM_CT_09_N.bfstm	romfs/Audio/pBGM_SlotZ_N.bfstm
"""

    def test_a_port_lays_out_the_mod_and_leaves_its_code_out(self):
        base = f'atmosphere/contents/{self.title}/'
        self.write(base + 'exefs/main.npdm', self.npdm(False))
        self.write(base + 'exefs/subsdk1')
        self.write(base + 'romfs/skyline/plugins/Pack.nro')
        self.write(base + 'romfs/Course/CT_00/course_model.szs', b'model0')
        self.write(base + 'romfs/Course/CT_00/MapObj/obj.bfres', b'obj0')
        self.write(base + 'romfs/Course/CT_00/Course_CT_00.bars', b'bank')
        self.write(base + 'romfs/Course/CT_01/course_model.szs', b'model1')
        self.write(base + 'romfs/Course/CT_3F/course_model.szs', b'no slot')
        self.write(base + 'romfs/Audio/pBGM_CT_00_N.bfstm', b'music')
        self.write(base + 'romfs/UI/cmn/menu.sarc', b'old menu')
        self.write(base + 'romfs/UI/cmn/menu/ym_Extra.bntx', b'kept')
        out = self.run_import('CTGPDX v1.1.1', recipe=self.PORT)
        self.assertEqual(out, 'ok: Track Pack files')
        m = self.mod_dir('Track Pack')
        files = sorted(str(p.relative_to(m)).replace('\\', '/') for p in m.rglob('*') if p.is_file())
        # beside the mod: what a later version of its kit needs (PortInstall), its record and the mod's files the port leaves out, never its code
        self.assertEqual([f for f in files if f.startswith('.port/')], ['.port/port.tsv', '.port/src/romfs/Course/CT_3F/course_model.szs', '.port/src/romfs/UI/cmn/menu.sarc'])
        files = [f for f in files if not f.startswith('.port/')]
        self.assertEqual(files, ['mod.json', 'romfs/Audio/pBGM_SlotA_N.bfstm', 'romfs/Course/Slot_A/Course_CT_00.bars', 'romfs/Course/Slot_A/MapObj/obj.bfres',
                                 'romfs/Course/Slot_A/course_model.szs',
                                 'romfs/Course/Slot_B_Summer/course_model.szs', 'romfs/Course/Slot_B_Winter/course_model.szs', 'romfs/UI/cmn/menu/ym_Extra.bntx'])
        self.assertEqual((m / 'romfs/Course/Slot_A/course_model.szs').read_bytes(), b'model0')
        self.assertEqual((m / 'romfs/Course/Slot_B_Winter/course_model.szs').read_bytes(), b'model1')

    def test_a_port_writes_names_into_the_games_own_texts(self):
        base = f'atmosphere/contents/{self.title}/'
        self.write(base + 'exefs/main.npdm', self.npdm(False))
        self.write(base + 'romfs/skyline/plugins/Pack.nro')
        self.write(base + 'romfs/Course/CT_00/course_model.szs')
        self.write(base + 'romfs/UI/USen/message.sarc', sarc({'Common.msbt': msbt({'1401': 'Old Stadium', '1461': 'Wii'}),
                                                               'Pack.msbt': msbt({'500002': 'GPDX', '500100': 'Omatsuri Circuit'})}))
        self.write(base + 'romfs/UI/JPja/message.sarc', sarc({'Pack.msbt': msbt({'500100': 'Omatsuri JP'})}))   # the game has no JPja: nothing to change
        game = self.root / ('game_%s' % self.staging.name)
        (game / 'UI/USen').mkdir(parents=True)
        (game / 'Audio').mkdir()
        (game / 'Audio/pBGM_Other_N.bfstm').write_bytes(b'other music')
        (game / 'UI/USen/message.sarc').write_bytes(sarc({'Common.msbt': msbt({'1401': 'Mario Kart Stadium', '1448': 'DK Jungle', '1461': 'Wii',
                                                                              '1302': 'Flower Cup'}),
                                                          'Menu.msbt': msbt({'1': 'Start'})}))
        recipe = self.PORT + '\n'.join([
            'drop	romfs/UI/*/message.sarc',
            'text	romfs/UI/*/message.sarc	Common.msbt	1401	{mod Pack.msbt 500002} {mod Pack.msbt 500100}',
            'text	romfs/UI/*/message.sarc	Common.msbt	1302	{game Common.msbt 1448} Cup',
            'text	romfs/UI/*/message.sarc	Common.msbt	1461	',
            'text	romfs/UI/*/message.sarc	Common.msbt	9999	{mod Pack.msbt 404}',   # names a text the mod lacks: skipped
            'gamefile	Audio/pBGM_Other_N.bfstm	romfs/Audio/pBGM_SlotB_N.bfstm',
            'gamefile	Audio/pBGM_Missing_N.bfstm	romfs/Audio/pBGM_SlotC_N.bfstm',   # the game has none: nothing
        ]) + '\n'
        self.assertEqual(self.run_import(recipe=recipe, game_romfs=game), 'ok: Track Pack files')
        m = self.mod_dir('Track Pack')
        self.assertFalse((m / 'romfs/UI/JPja/message.sarc').exists())
        out = sarc_files((m / 'romfs/UI/USen/message.sarc').read_bytes())
        self.assertEqual(sorted(out), ['Common.msbt', 'Menu.msbt'])   # the game's own archive, not the mod's
        self.assertEqual(msbt_texts(out['Common.msbt']), {'1401': 'GPDX Omatsuri Circuit', '1448': 'DK Jungle', '1461': '', '1302': 'DK Jungle Cup'})
        self.assertEqual(msbt_texts(out['Menu.msbt']), {'1': 'Start'})
        self.assertEqual((m / 'romfs/Audio/pBGM_SlotB_N.bfstm').read_bytes(), b'other music')
        self.assertFalse((m / 'romfs/Audio/pBGM_SlotC_N.bfstm').exists())

    def test_an_extra_track_without_a_sound_bank_gets_its_bank_tracks(self):
        base = f'atmosphere/contents/{self.title}/'
        self.write(base + 'romfs/skyline/plugins/Pack.nro')
        self.write(base + 'romfs/Course/CT_00/course_model.szs')
        self.write(base + 'romfs/Course/CT_30/course_model.szs')                           # no bank of its own
        self.write(base + 'romfs/Course/CT_31/Course_Ex_B.barslist', b'own list')          # its own bank (named as its folder is in the port): stays
        self.write(base + 'romfs/Course/CT_31/Course.bars', b'own course')
        self.write(base + 'romfs/Course/CT_32/Course.bars', b'unlisted course')            # no list names it: the bank track's replaces it
        self.write(base + 'romfs/Course/CT_33/course_model.szs')
        game = self.root / ('game_%s' % self.staging.name)
        for track, files in {'Gu_WaterPark': ['Course_Gu_WaterPark.barslist', 'Course_Gu_WaterPark.bars', 'Course.bars'],
                             'Dsfc_RainbowRoad': ['Course_Dsfc_RainbowRoad.barslist', 'Course.bars']}.items():   # the game's Rainbow Road has no bank file
            (game / 'Course' / track).mkdir(parents=True)
            for f in files: (game / 'Course' / track / f).write_bytes(f'{track}/{f}'.encode())
        recipe = self.PORT + '\n'.join([
            'move	romfs/Course/CT_30/	romfs/Course/Ex_A/', 'move	romfs/Course/CT_31/	romfs/Course/Ex_B/',
            'move	romfs/Course/CT_32/	romfs/Course/Ex_C/', 'move	romfs/Course/CT_33/	romfs/Course/Ex_D/',
            'cup	12301	Icon	Ex_A	Ex_B	Ex_C	Ex_D',
            'track	Ex_A	12401	-	Gu_WaterPark', 'track	Ex_B	12402	-	Gu_WaterPark',
            'track	Ex_C	12403	-	Dsfc_RainbowRoad', 'track	Ex_D	12404	-	Gu_Missing',   # a bank track the game does not have: nothing
        ]) + '\n'
        self.assertEqual(self.run_import(recipe=recipe, game_romfs=game), 'ok: Track Pack files')
        course = self.mod_dir('Track Pack') / 'romfs/Course'
        files = lambda d: {f.name: f.read_bytes() for f in (course / d).iterdir() if 'bars' in f.name}
        self.assertEqual(files('Ex_A'), {'Course_Ex_A.barslist': b'Gu_WaterPark/Course_Gu_WaterPark.barslist',
                                         'Course_Gu_WaterPark.bars': b'Gu_WaterPark/Course_Gu_WaterPark.bars',
                                         'Course_Ex_A.bars': b'Gu_WaterPark/Course_Gu_WaterPark.bars', 'Course.bars': b'Gu_WaterPark/Course.bars'})
        self.assertEqual(files('Ex_B'), {'Course_Ex_B.barslist': b'own list', 'Course.bars': b'own course'})
        self.assertEqual(files('Ex_C'), {'Course_Ex_C.barslist': b'Dsfc_RainbowRoad/Course_Dsfc_RainbowRoad.barslist',
                                         'Course.bars': b'Dsfc_RainbowRoad/Course.bars'})
        self.assertEqual(files('Ex_D'), {})

    def test_a_port_without_the_games_files_still_installs_its_files(self):
        base = f'atmosphere/contents/{self.title}/'
        self.write(base + 'romfs/skyline/plugins/Pack.nro')
        self.write(base + 'romfs/Course/CT_00/course_model.szs')
        self.write(base + 'romfs/UI/USen/message.sarc', sarc({'Pack.msbt': msbt({'500100': 'Omatsuri Circuit'})}))
        recipe = self.PORT + 'drop	romfs/UI/*/message.sarc\ntext	romfs/UI/*/message.sarc	Common.msbt	1401	{mod Pack.msbt 500100}\n'
        self.assertEqual(self.run_import(recipe=recipe), 'ok: Track Pack files')
        m = self.mod_dir('Track Pack')
        self.assertTrue((m / 'romfs/Course/Slot_A/course_model.szs').is_file())
        self.assertFalse((m / 'romfs/UI/USen/message.sarc').exists())

    def test_a_port_puts_the_mods_texture_into_the_games_own_texture(self):
        base = f'atmosphere/contents/{self.title}/'
        self.write(base + 'romfs/skyline/plugins/Pack.nro')
        self.write(base + 'romfs/Course/CT_00/course_model.szs')
        mine = bntx({'ym_CupIconMushroom^h': (0x701, 200, 200, 4, b'\x11' * 0x400, 0x400), 'ym_CupIconStar^h': (0x701, 200, 200, 4, b'\x22' * 0x400, 0x400)})
        theirs = bntx({'ym_CupIconTeresa^h': (0x2006, 200, 200, 3, b'\x77' * 0x300, 0x300), 'ym_Big^h': (0x2006, 200, 200, 3, b'\x66' * 0x800, 0x800),
                       'ym_Small^h': (0x2006, 100, 100, 3, b'\x55' * 0x100, 0x100)})
        self.write(base + 'romfs/UI/cmn/menu.sarc', sarc({'mn_L_CupSlctBtn_00.szs': sarc({'a.bntx': theirs})}))
        game = self.root / ('game_%s' % self.staging.name)
        (game / 'UI/cmn').mkdir(parents=True)
        (game / 'UI/cmn/menu.sarc').write_bytes(sarc({'mn_L_CupSlctBtn_00.szs': sarc({'x.bflyt': b'layout', 'b.bntx': mine}), 'other.szs': b'kept'}))
        recipe = self.PORT + '\n'.join([
            'texture	romfs/UI/cmn/menu.sarc	mn_L_CupSlctBtn_00.szs	ym_CupIconMushroom^h	ym_CupIconTeresa^h',
            'texture	romfs/UI/cmn/menu.sarc	mn_L_CupSlctBtn_00.szs	ym_CupIconStar^h	ym_Big^h',     # does not fit: the game's stays
            'texture	romfs/UI/cmn/menu.sarc	mn_L_CupSlctBtn_00.szs	ym_CupIconStar^h	ym_Small^h',   # another size: the game's stays
        ]) + '\n'
        self.assertEqual(self.run_import(recipe=recipe, game_romfs=game), 'ok: Track Pack files')
        out = sarc_files((self.mod_dir('Track Pack') / 'romfs/UI/cmn/menu.sarc').read_bytes())
        self.assertEqual(out['other.szs'], b'kept')
        inner = sarc_files(out['mn_L_CupSlctBtn_00.szs'])
        self.assertEqual(inner['x.bflyt'], b'layout')
        self.assertEqual(bntx_texture(inner['b.bntx'], 'ym_CupIconMushroom^h'), (0x2006, 3, 0x300, b'\x77' * 0x300))
        self.assertEqual(bntx_texture(inner['b.bntx'], 'ym_CupIconStar^h'), (0x701, 4, 0x400, b'\x22' * 0x400))

    def test_a_port_needs_every_match(self):
        tid = self.title
        self.write(f'atmosphere/contents/{tid}/exefs/main.npdm', self.npdm(False))
        self.write(f'atmosphere/contents/{tid}/romfs/skyline/plugins/Pack.nro')   # no Course/CT_00: not this port's mod
        out = self.run_import(recipe=self.PORT)
        self.assertIn('32-bit', out)

    def test_the_shipped_ports_parse(self):
        recipes = sorted(str(p) for p in (REPO / 'dm/games').glob('*/mod_ports/*.tsv'))
        r = subprocess.run(['java', '-cp', str(self.classes), 'dev.peanuts.mods.ModImporterTest', '--parse'] + recipes,
                           check=True, capture_output=True, text=True)
        self.assertEqual(r.stdout.strip(), 'parsed %d' % len(recipes))



@unittest.skipUnless(shutil.which('javac') and shutil.which('java'), 'no JDK')
class PortFormats(unittest.TestCase):
    def test_port_formats(self):
        with tempfile.TemporaryDirectory() as t:
            d = Path(t)
            srcs = [s for s in SRCS if s.name in ('ModPort.java', 'Sarc.java', 'Msbt.java', 'Bntx.java', 'Bflan.java', 'Bflyt.java')]
            test = REPO / 'android/app/src/jvmtest/java/dev/peanuts/mods/ModPortJvmTest.java'
            subprocess.run(['javac', '-Xlint:all', '-Werror', '-encoding', 'UTF-8', '-d', str(d / 'classes')] + [str(s) for s in srcs] + [str(test)],
                           check=True, capture_output=True, text=True)
            (d / 'work').mkdir()
            r = subprocess.run(['java', '-cp', str(d / 'classes'), 'dev.peanuts.mods.ModPortJvmTest', str(d / 'work')], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr)
            self.assertEqual(r.stdout.strip(), 'ok')


if __name__ == '__main__':
    unittest.main()
