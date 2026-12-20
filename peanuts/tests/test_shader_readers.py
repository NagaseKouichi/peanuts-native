#!/usr/bin/env python3
"""dm/gfx/tools/shader_readers.py, the shader split's reader registry: every ssr_<name>.py beside it is in its ORDER, each reader claims magics (or an archive job's
tag) of its own, no magic or tag is claimed twice, each reader takes a sample of its own claim before any other reader does, its magics are the ones the rest of
shader_split.py goes by, and every name a reader asks shader_split for is there. No game data: the samples are a magic at its offset and zeros."""
import ast, atexit, os, shutil, sys, tempfile, unittest
from pathlib import Path

TOOLS = Path(__file__).resolve().parents[2] / 'dm' / 'gfx' / 'tools'
sys.path.insert(0, str(TOOLS))
import shader_readers as sr

# shader_split takes DM_GAME at its import: a profile of the test's own (two empty rows), the environment put back after
_PROFILE = Path(tempfile.mkdtemp(prefix='shader-readers-profile-'))
atexit.register(shutil.rmtree, _PROFILE, ignore_errors=True)
(_PROFILE / 'testreaders').mkdir()
(_PROFILE / 'testreaders' / 'game.tsv').write_text('shader_groups\t\nshader_note\t\n')
_SAVED = {k: os.environ.pop(k, None) for k in ('DM_GAME', 'DM_GAMES_DIR')}
os.environ['DM_GAMES_DIR'], os.environ['DM_GAME'] = str(_PROFILE), 'testreaders'
import shader_split as ss
for k, v in _SAVED.items():
    if v is None: os.environ.pop(k, None)
    else: os.environ[k] = v

# the constant of shader_split.py each claim is (its job planning and direct_file go by these): a reader's magic and the split's must not drift apart
SAME = {'vfs3': ['VFS3'], 'arh': [], 'nlg': ['NLG_DICT'], 'idrk': ['IDRK', 'PDRK'], 'trinity': ['ONEPACK'], 'pdat': ['PDAT'], 'zip': ['ZIP', 'VZIP'],
        'pkz': ['PKZL'], 'cra': ['CRA'], 'cpk': ['CPK'], 'mvgl': ['MVGL'], 'kpka': ['KPKA'], 'smash_arc': ['SMASH_ARC'], 'drp': ['DRP'], 'bnd2': ['BND2'],
        'iga': ['IGA'], 'kt': ['SPKG'], 'ue3': ['UE3_TAG'], 'rfrm': ['RFRM'], 'mtarc': ['MTARC'], 'bea': ['SCNE'], 'gfpak': ['GFPAK'], 'fzlc': ['FZLC'], 'rdhs': ['RDHS']}
TAGS = {'zip': 'ZIP', 'ue_legacy': 'UE_LEGACY', 'ue_io': 'UE_IO', 'frostbite': 'FB_CAS', 'd3cpk': 'D3CPK', 'ttdat': 'TTDAT', 'mvgl': 'MVGL'}


def overlap(a, b):
    """True when one head could carry both claims (offset, bytes): their bytes agree wherever they overlap, or they do not overlap at all"""
    (oa, ba), (ob, bb) = a, b
    lo, hi = max(oa, ob), min(oa + len(ba), ob + len(bb))
    return hi > lo and ba[lo - oa:hi - oa] == bb[lo - ob:hi - ob]


def samples(r):
    """(what, path, head, args) of each claim of r: a magic at its offset with zeros around it (a tail magic in a head whose flag byte its takes reads), an
    archive job of its tag"""
    path, rel = ('/sample/file.pkdswitch', 'file.pkdswitch') if r.name == 'pkd' else ('/sample/file.bin', 'file.bin')   # pkd: a .pkdswitch only (its takes)
    if r.name == 'telltale': path, rel = '/sample/English_shaders_mem.ttarch2', 'English_shaders_mem.ttarch2'
    job = None if r.job is None else (path, rel, (('sample',) if r.job == sr.ANY_JOB else (r.job, 0, 0)))
    out = []
    for o, b in r.magics:
        h = bytearray(sr.HEAD)
        if o >= 0: h[o:o + len(b)] = b
        else: h[8] = 1
        if r.name == 'ue3' and b == bytes.fromhex('c1832a9e'): h[4] = 1   # a package: the tag, then a positive file version (UE3)
        if r.name == 'bnd2_v2': h[0:4] = b'bnd2'   # a version 2 bundle: the tag, then the version
        out.append((f'magic {b!r} at {o}', path, bytes(h), job or (path, rel)))
    if not r.magics: out.append(('its job', path, bytes(sr.HEAD), job))
    if r.name == 'kt': out.append(('a chunked zlib .gz', '/sample/file.gz', b'\0\0\1\0' + bytes(12), (path, rel)))
    return out


class Registry(unittest.TestCase):
    def test_rfx_pairs_unaligned_code_and_rejects_out_of_bounds(self):
        import struct
        from types import SimpleNamespace
        from ssr_rfx import records
        fake = SimpleNamespace(CTL_MAGIC=b"CTRL", GFX_MAGIC=b"CODE", CS_MAGIC=b"COMP",
                               ctl_len=lambda c: 0x880,
                               glslc_stage=lambda c, d: "ps" if d[:4] == b"CODE" else None,
                               check=lambda label, stage, ctl, code: None)
        header = b"RFX " + struct.pack("<III", 9, 0, 5) + b"a.rfx" + b"xx"
        code = b"CODE" + bytes(11)
        ctl = bytearray(0x880)
        ctl[:4] = fake.CTL_MAGIC
        struct.pack_into("<I", ctl, 0x704, len(code))
        valid = header + code + ctl
        self.assertEqual(list(records(fake, valid, "/shader")),
                         [("/shader#RFX@0x17", "ps", bytes(ctl), code)])
        self.assertEqual(list(records(fake, valid[:-1], "/shader")), [])
        self.assertEqual(list(records(fake, b"RFX " + bytes(32), "/shader")), [])
        struct.pack_into("<I", ctl, 0x704, 0xffffffff)
        self.assertEqual(list(records(fake, header + code + ctl, "/shader")), [])

    def test_every_reader_file_is_registered(self):
        files = sorted(p.stem for p in TOOLS.glob('ssr_*.py'))
        self.assertEqual(sorted(m.__name__ for m in sr.ORDER + sr.MAIN), files,
                         'an ssr_<name>.py beside shader_readers.py that is not in its ORDER or MAIN (or the other way)')
        self.assertEqual(len(set(sr.ORDER + sr.MAIN)), len(sr.ORDER) + len(sr.MAIN))

    def test_main_contract(self):
        tags = [m.TAG for m in sr.MAIN]
        self.assertEqual(len(set(tags)), len(tags), 'two main readers with one tag')
        for m in sr.MAIN:
            with self.subTest(m.__name__):
                self.assertTrue(callable(m.scan_main)); self.assertFalse(hasattr(m, 'scan'), 'a main reader is not a file reader')
                self.assertRegex(m.TAG, r'^#[A-Z0-9_]+@$')
                self.assertTrue(set(getattr(m, 'SINGLE_STAGE', ())) <= {m.TAG})
                self.assertEqual(m.scan_main(None, bytes(4096), 'main'), [], 'a main that is not one gives nothing, and asks nothing of the split')

    def test_contract(self):
        for r in sr.READERS:
            with self.subTest(r.name):
                self.assertTrue(callable(r.scan))
                for o, b in r.magics:
                    self.assertIsInstance(b, bytes); self.assertTrue(b)
                    if o >= 0: self.assertLessEqual(o + len(b), sr.HEAD, 'a head magic past the bytes scan_file_in reads')
                    else: self.assertIsNotNone(r.own_takes, 'a tail magic: the reader checks it itself, after a takes that says which files to open')
                self.assertTrue(r.job is None or r.job == sr.ANY_JOB or isinstance(r.job, (bytes, str)))

    def test_one_catch_all_after_every_job_reader(self):
        bare = [i for i, r in enumerate(sr.READERS) if not r.magics and r.job in (None, sr.ANY_JOB)]
        self.assertEqual([sr.READERS[i].name for i in bare], ['linkdata'], 'a reader that claims nothing but linkdata, the catch-all of archive jobs')
        self.assertEqual(sr.READERS[bare[0]].job, sr.ANY_JOB)
        later = [r.name for r in sr.READERS[bare[0] + 1:] if r.job is not None]
        self.assertEqual(later, [], 'a reader of archive jobs after the catch-all never sees a job')

    def test_no_magic_or_tag_claimed_twice(self):
        heads = [(r.name, c) for r in sr.READERS for c in r.head]
        for i, (na, a) in enumerate(heads):
            for nb, b in heads[i + 1:]:
                if na != nb: self.assertFalse(overlap(a, b), f'{na} and {nb} both claim a head with {a} / {b}')
        tails = [(r.name, c) for r in sr.READERS for c in r.magics if c[0] < 0]
        self.assertEqual(len({c for _, c in tails}), len(tails))
        tags = [r.job for r in sr.READERS if r.job not in (None, sr.ANY_JOB)]
        self.assertEqual(len(set(tags)), len(tags), f'a job tag claimed twice: {tags}')

    def test_each_reader_takes_its_own_sample_first(self):
        for r in sr.READERS:
            for what, path, head, args in samples(r):
                with self.subTest(r.name, sample=what):
                    first = next((x for x in sr.READERS if x.takes(ss._SS, path, path.lstrip('/'), head, args)), None)
                    self.assertIs(first, r, f'{r.name}\'s {what} is taken by {first}')

    def test_claims_are_the_splits_constants(self):
        for r in sr.READERS:
            with self.subTest(r.name):
                if r.name in SAME: self.assertLessEqual({getattr(ss, n) for n in SAME[r.name]}, {b for _, b in r.magics})
                if r.name in TAGS: self.assertEqual(r.job, getattr(ss, TAGS[r.name]))
        self.assertEqual(set(SAME) | set(TAGS) | {'arh', 'linkdata', 'bdt', 'bl', 'tiger', 'p3a', 'heaps', 'snowdrop', 'vbf', 'ycd', 'hvp', 'eabig', 'bnd2_v2', 'nmpl', 'rpf6', 'pkd', 'vc2k', 'rfx', 'telltale', 'idcl'}, {r.name for r in sr.READERS},
                         'a new reader: add its claim\'s shader_split constant to SAME / TAGS, or its name to the readers without one')

    def test_names_asked_of_shader_split_exist(self):
        for m in sr.ORDER:
            src = Path(m.__file__).read_text()
            used = {n.attr for n in ast.walk(ast.parse(src)) if isinstance(n, ast.Attribute) and isinstance(n.value, ast.Name) and n.value.id == 'ss'}
            with self.subTest(m.__name__):
                self.assertEqual(sorted(u for u in used if not hasattr(ss, u)), [])

    def test_the_split_dispatches_through_the_registry(self):
        """scan_file_in hands a file to the registry, and a file that only starts like an archive goes on to the whole-file scan (heaps gives it back)"""
        d = Path(tempfile.mkdtemp(prefix='shader-readers-'))
        try:
            p = d / 'notes.pak'; p.write_bytes(b'PAK' + bytes(61))
            self.assertEqual(ss.scan_file((str(p), 'notes.pak')), ('notes.pak', {}, set(), {}))
        finally: shutil.rmtree(d, ignore_errors=True)


if __name__ == '__main__':
    unittest.main()
