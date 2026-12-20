"""The pack contract (peanuts-docs/reference/packing.md, The pack contract): pack.tsv stays format 1 in the packer (scripts/pack_android.py FORMAT) and the launcher (Pack.FORMAT),
and new facts are optional rows: rewrite_key <module> <key> for each module with a key file and chain <DMSH_VK_CHAIN> when the pack has a library (contract_rows), beside
the packer row (the tools' commit). The launcher reads them tolerantly (Pack.read and Pack.Contract, compiled with Pack's sources and a stub BuildConfig, driven by
android/app/src/jvmtest's PackContractJvmTest): a pack without them reads as before with empty facts, the rows of a new pack are parsed, a row nobody knows yet is
skipped, another format is still refused. The JVM part is skipped without a JDK."""
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(REPO / 'scripts'))
import pack_android  # noqa: E402

APP = REPO / 'android/app/src'
SRC = APP / 'main/java/dev/nxnative/android'
STUB = ('package dev.nxnative.android;\npublic final class BuildConfig {\n    public static final String NX_PROFILES = "";\n'
        '    public static final String NX_DMSH_VK_CHAIN = "c0ffee000001", NX_DMSH_VK_ABI = "abc123abc123", NX_DMSH_VK_ABI_COMPAT = "";\n}\n')
TEST = APP / 'jvmtest/java/dev/nxnative/android/PackContractJvmTest.java'
OLD = ('format\t1\ntitle_id\t0100000000010000\nname\tTest\nversion\t0\ntarget\tandroid\nmodules\tmain sdk\nbuild\tmain=aa\nbuild\tsdk=bb\nromfs\tbase/romfs\n'
       'shaders\tshaders/v-0123456789abcdef\npacker\t0123456789ab\n')   # a pack made before the contract rows
KEY = '9f' * 32 + ' target=android'


class Rows(unittest.TestCase):
    def setUp(self):
        self.out = Path(tempfile.mkdtemp(prefix='contract_')); self.addCleanup(shutil.rmtree, self.out, True)
        (self.out / 'main.android.key').write_text(KEY + '\n'); (self.out / 'sdk.android.key').write_text('ab' * 32 + ' target=android\n')

    def test_format_stays_1(self):
        self.assertEqual(pack_android.FORMAT, 1)
        self.assertIn('static final int FORMAT = 1;', (APP / 'main/java/dev/nxnative/android/Pack.java').read_text(encoding='utf-8'))

    def test_contract_rows(self):
        rows = pack_android.contract_rows(self.out, ['main', 'sdk', 'subsdk0'], None)   # subsdk0: no key file, no row
        self.assertEqual(rows, [('rewrite_key', f'main\t{KEY}'), ('rewrite_key', f'sdk\t{"ab" * 32} target=android')])
        rows = pack_android.contract_rows(self.out, ['main'], self.out / 'shaders' / f'v-{pack_android.vk_chain()}')
        self.assertEqual(rows[-1], ('chain', pack_android.vk_chain()))
        self.assertRegex(pack_android.vk_chain(), r'^[0-9a-f]+$')

    def test_written_after_the_packer_row(self):   # the rows pack.tsv gets (main): the contract after the packer row, never a format change
        src = (REPO / 'scripts/pack_android.py').read_text(encoding='utf-8')
        self.assertRegex(src, r"\('packer', commit\(\)\), .*\*contract_rows\(out, mods, shaders\)\]")
        self.assertIn("rows = [('format', str(FORMAT)),", src)


@unittest.skipUnless(shutil.which('javac') and shutil.which('java'), 'no JDK')
class Launcher(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = Path(tempfile.mkdtemp(prefix='contract_jvm_'))
        (cls.tmp / 'BuildConfig.java').write_text(STUB)
        srcs = [SRC / f'{n}.java' for n in ('Pack', 'DumpLayout', 'BuildCheck', 'RomfsCheck', 'Nup', 'Nsp', 'Zstd', 'Profile', 'ShaderLibs')]   # as test_android_packfind.py
        r = subprocess.run(['javac', '-Xlint:all,-try', '-Werror', '-d', str(cls.tmp / 'classes'), *map(str, srcs), str(TEST), str(cls.tmp / 'BuildConfig.java')], capture_output=True, text=True)
        assert r.returncode == 0, r.stdout + r.stderr

    @classmethod
    def tearDownClass(cls): shutil.rmtree(cls.tmp, ignore_errors=True)

    def read(self, text):   # a pack folder with this pack.tsv and its modules' code, as Pack.read reads it; the title line is checked here and dropped
        d = self.tmp / 'pack'; d.mkdir(exist_ok=True)
        for m in ('main', 'sdk'): (d / f'{m}.patched.bin').write_bytes(b'code')
        (d / 'pack.tsv').write_text(text, encoding='utf-8')
        r = subprocess.run(['java', '-cp', str(self.tmp / 'classes'), 'dev.nxnative.android.PackContractJvmTest', str(d)], capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stderr)
        out = r.stdout.splitlines()
        if out and out[0].startswith('refused '): return out
        self.assertEqual(out[0], 'title 0100000000010000')
        return out[1:]

    def test_other_format_refused(self):   # the format check itself is unchanged
        self.assertTrue(self.read(OLD.replace('format\t1', 'format\t2'))[0].startswith('refused pack format 2'))

    def test_old_pack(self):   # no contract rows: empty facts, no error
        self.assertEqual(self.read(OLD), ['chain ', 'packer 0123456789ab'])
        self.assertEqual(self.read(OLD.replace('packer\t0123456789ab\n', '')), ['chain ', 'packer '])

    def test_new_rows(self):
        new = OLD + f'rewrite_key\tmain\t{KEY}\nrewrite_key\tsdk\t{"ab" * 32} target=android\nchain\t0123456789abcdef\nsome_future_row\tx\ty\n'
        self.assertEqual(self.read(new), ['chain 0123456789abcdef', 'packer 0123456789ab', f'rewrite_key main {KEY}', f'rewrite_key sdk {"ab" * 32} target=android'])
        self.assertEqual(self.read(OLD + 'rewrite_key\tmain\n' + f'rewrite_key\tmain\t{KEY}\nrewrite_key\tmain\tother\n'), ['chain ', 'packer 0123456789ab', f'rewrite_key main {KEY}'],
                         'a malformed row is skipped, the first of a module counts')

    def test_written_rows_read_back(self):   # what contract_rows writes is what the launcher reads
        out = self.tmp / 'keys'; out.mkdir(exist_ok=True); (out / 'main.android.key').write_text(KEY + '\n')
        rows = pack_android.contract_rows(out, ['main'], out / 'shaders')
        self.assertEqual(self.read(OLD + ''.join(f'{k}\t{v}\n' for k, v in rows)), [f'chain {pack_android.vk_chain()}', 'packer 0123456789ab', f'rewrite_key main {KEY}'])


class Readers(unittest.TestCase):
    def test_python_readers_skip_unknown_rows(self):   # the repository's own pack.tsv readers take rows by name
        sys.path.insert(0, str(REPO / 'peanuts/scripts'))
        import importlib.util
        spec = importlib.util.spec_from_file_location('pack_origfill', REPO / 'peanuts/scripts/pack_origfill.py'); m = importlib.util.module_from_spec(spec); spec.loader.exec_module(m)
        d = Path(tempfile.mkdtemp()); self.addCleanup(shutil.rmtree, d, True)
        (d / 'pack.tsv').write_text(OLD + f'rewrite_key\tmain\t{KEY}\nchain\tabc\n')
        self.assertIn(('chain', 'abc'), m.pack_rows(d)); self.assertIn(('title_id', '0100000000010000'), m.pack_rows(d))
        host = (REPO / 'dm/host/pack_modules.h').read_text(encoding='utf-8')
        self.assertIn('if (!strncmp(line, "modules\\t", 8))', host, 'the host takes the modules row by name')


if __name__ == '__main__':
    unittest.main()
