"""shader_split: Visual Concepts 2K's archives (ssr_vc2k, NBA 2K26): the 0A index names the archives and the entries over them; a full run scans each ZIP entry's
.shader members, a targeted run reads the recorded #VC2K@ offsets, and the archives 0A names go to no other reader. A synthetic 0A and 0C, no game files."""
import io
import os
import struct
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(REPO / 'dm/gfx/tools'))
_had = os.environ.get('DM_GAME'); os.environ['DM_GAME'] = '010029B0118E8000'   # shader_split loads a profile at import; other tests expect no default game
import shader_split as ss
import ssr_vc2k
import ssr_vc2k_main
if _had is None: del os.environ['DM_GAME']
else: os.environ['DM_GAME'] = _had


def shader(stage_bits=1, code_size=0x100, ctl_size=0x880):
    code = bytearray(code_size); code[:4] = ss.GFX_MAGIC; struct.pack_into('<I', code, 0x30, stage_bits << 10)
    ctl = bytearray(ctl_size); ctl[:4] = ss.CTL_MAGIC; struct.pack_into('<I', ctl, 0x20, ctl_size); struct.pack_into('<I', ctl, 0x704, code_size)
    return bytes(ctl), bytes(code)


def record(ctl, code): return struct.pack('<IIII', ssr_vc2k_main.SH_MAGIC, 0, len(ctl), len(code)) + bytes(8) + ctl + code


def stored_zip(members):
    b = io.BytesIO()
    with zipfile.ZipFile(b, 'w', zipfile.ZIP_STORED) as z:
        for name, data in members: z.writestr(name, data)
    d = b.getvalue()
    return d + bytes(-len(d) % 4)


def index(archives, entries):
    """0A: header (magic, version 4, archive count, -, entry count, -), 48-byte archive rows (size / 4, -, name), 16-byte entries (hash, offset / 4 << 29 | size)"""
    n_size = 0x30 + 48 * len(archives) + 16 * len(entries)
    rows = b''.join(struct.pack('<QQ32s', (n_size if nm == '0A' else size) // 4, 0, nm.encode()) for nm, size in archives)
    ents = b''.join(struct.pack('<QQ', i, (voff // 4) << 29 | sz) for i, (voff, sz) in enumerate(entries))
    hdr = ssr_vc2k.IDX_MAGIC + struct.pack('<5Q', 4, len(archives), 0, len(entries), 0)
    return hdr + rows + ents


class Vc2kArchives(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory(); d = Path(self.dir.name)
        self.ctl, self.code = shader()
        z = stored_zip([('ui/readme.txt', b'not a shader'), ('ui/blit.shader', record(self.ctl, self.code))])
        a_size = 0x30 + 48 * 2 + 16
        (d / '0A').write_bytes(index([('0A', 0), ('0C', len(z))], [(a_size, len(z))]))
        (d / '0C').write_bytes(z)
        self.files = [(str(d / '0A'), '0A'), (str(d / '0C'), '0C')]
        self.zip_len = len(z)

    def tearDown(self): self.dir.cleanup()

    def test_jobs_claim_the_archives(self):
        jobs, taken = ssr_vc2k.jobs(ss._SS, self.files)
        self.assertEqual(taken, {p for p, _ in self.files}, '0A and every archive it names')
        self.assertEqual(jobs, [(self.files[1][0], '0C', ('VC2K', 'scan', ((0, self.zip_len),)))])
        big, rest = ss.scan_jobs(self.files)
        self.assertIn(jobs[0], big)
        self.assertEqual(rest, [], 'no file 0A names is left to the other readers')

    def test_scan_then_direct(self):
        (job,) = ssr_vc2k.jobs(ss._SS, self.files)[0]
        r = next(r for r in ss.shader_readers.READERS if r.name == 'vc2k')
        self.assertTrue(r.takes(ss._SS, job[0], job[1], b'PK\x03\x04', job))
        found = []
        ssr_vc2k.scan(ss._SS, job[0], job[1], b'', job, found, None)
        self.assertEqual(len(found), 1)
        label, st, c, k = found[0]
        self.assertEqual((st, c, k), ('vs', self.ctl, self.code))
        m = ssr_vc2k._MAP_RE.search(label)
        ents = ((int(m.group(1), 16), int(m.group(2), 16), int(m.group(3), 16), int(m.group(4))),)
        again = []
        ssr_vc2k.scan(ss._SS, job[0], job[1], b'', (job[0], job[1], ('VC2K', 'direct', ents)), again, None)
        self.assertEqual(again, found, 'a targeted run reads the same record from its offsets')

    def test_targeted_later_version_scans_instead_of_direct(self):
        """PEANUTS: a targeted split of a non-first version in a multi-version union map uses scan jobs rather than seeking to the first version's offsets."""
        d = Path(self.dir.name)
        m1 = d / 'main_v1'; m2 = d / 'main_v2'
        b1, b2 = bytes(range(0x10, 0x20)), bytes(range(0x20, 0x30))
        m1.write_bytes(b'NSO0' + bytes(0x3c) + b1 + bytes(0x10))
        m2.write_bytes(b'NSO0' + bytes(0x3c) + b2 + bytes(0x10))
        prof = d / 'prof'; prof.mkdir()
        (prof / 'game.tsv').write_text(
            f'title_id\t0100F00DF00E0001\nbuild\tv1\t1.0\tmain={b1.hex()}\nbuild\tv2\t2.0\tmain={b2.hex()}\nshader_versions\tv1 v2\n',
            encoding='utf-8',
        )
        (prof / 'shader_map.tsv').write_text(
            'package\tindex\tstage\tdm_ctl_sha16\tsource\nvs_other.bin\t0\tvertex\t0000000000000001\t/0C#VC2K@30+10+10+0\n',
            encoding='utf-8',
        )
        old_game, old_mains = ss.GAME, os.environ.get('DM_SPLIT_MAINS')
        try:
            ss.GAME = ss._game.Game(prof)
            os.environ['DM_SPLIT_MAINS'] = str(m1)
            j1, _ = ssr_vc2k.jobs(ss._SS, self.files, want={'0C'})
            self.assertEqual(j1[0][2][1], 'direct', 'first version uses recorded offsets')
            os.environ['DM_SPLIT_MAINS'] = str(m2)
            j2, _ = ssr_vc2k.jobs(ss._SS, self.files, want={'0C'})
            self.assertEqual(j2[0][2][1], 'scan', 'later version scans ZIP entries instead of seeking to first version offsets')
        finally:
            ss.GAME = old_game
            if old_mains is None: os.environ.pop('DM_SPLIT_MAINS', None)
            else: os.environ['DM_SPLIT_MAINS'] = old_mains


if __name__ == '__main__':
    unittest.main()
