"""The catalogue (peanuts-docs/development/BUILD-KITS.md, "The catalogue"): peanuts/catalog/<title ID>/<entry>.tsv into the mod kit list's entry rows (kits.py), every row in the
shape an app of 0.1.10 or later passes over, a published list's entries replaced by the tree's; ModCatalog and ModSource on the JVM; Get opens the makers'
page and the app downloads no mod itself; and, where the release tags are at hand, the list read by the released apps' own code.
Skipped parts need a JDK, or the tags."""
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
APP = REPO / 'android/app'
JAVA = APP / 'src/main/java/dev/peanuts'
TEST = APP / 'src/jvmtest/java/dev/peanuts'
sys.path.insert(0, str(REPO / 'peanuts/scripts'))
import kits  # noqa: E402

MK = '0100152000022000'
ENTRY = '\n'.join([kits.CATALOG_HEAD, 'name\tExample kart', 'by\tExample author', 'site\thttps://example.org/kart', 'license\tdownload-install',
                   'source\tpage\thttps://example.org/files/kart',
                   'status\t1.0.0\t4.0.1\tworks\t2026-12-04\tAYN Thor (Android 13)\tKart and its parts, 3 races']) + '\n'


def read(p):
    return Path(p).read_text(encoding='utf-8')


class Tree(unittest.TestCase):
    def test_the_trees_catalogue(self):
        rows = kits.catalog_rows(REPO)
        self.assertTrue(any(r.startswith(f'entry\t{MK}\tctgp-deluxe\tkit\tctgpdx') for r in rows), 'CTGP Deluxe with its mod kit')
        self.assertIn(f'entry\t{MK}\tctgp-deluxe\tsource\tpage\thttps://www.ctgpdx.com/download', rows, 'its makers\' page: no direct download')
        for r in rows:
            self.assertRegex(r, kits.OLD_ROW, 'every row in the shape the released apps pass over')
            self.assertNotRegex(r, r'^(mod|match|kit|note)\t', 'never a kind the released apps read')
        _, text = kits.mod_make(REPO)
        self.assertEqual([x for x in text.split('\n') if x.startswith('entry\t')], rows, 'the list carries them')

    def entry(self, text, name='example-kart', title=MK):
        d = Path(self.tmp.name)
        p = d / kits.CATALOG / title / f'{name}.tsv'
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_bytes(text.encode())
        return p

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        ports = Path(self.tmp.name) / f'dm/games/{MK}/mod_ports'
        ports.mkdir(parents=True)
        (ports / 'ctgpdx.tsv').write_text('name\tCTGP Deluxe\n')

    def tearDown(self):
        self.tmp.cleanup()

    def refused(self, text, part):
        with self.assertRaises(kits.Problem) as e:
            kits.catalog_entry(self.tmp.name, self.entry(text))
        self.assertIn(part, str(e.exception))

    def test_an_entry(self):
        rows = kits.catalog_entry(self.tmp.name, self.entry(ENTRY))
        self.assertEqual(rows[0], ('entry', MK, 'example-kart', 'name', 'Example kart'))
        self.assertEqual(len(rows), 6)
        tried = kits.catalog_entry(self.tmp.name, self.entry(ENTRY.rstrip('\n') + '\tdavdxpx\n'))
        self.assertEqual(tried[-1][-1], 'davdxpx', 'a status row may name who tried it')
        self.refused(ENTRY.rstrip('\n') + '\tdavdxpx\tmore\n', 'not in its form: status')

    def test_what_is_refused(self):
        self.refused(ENTRY.replace('https://example.org/files', 'http://example.org/files'), 'not in its form: source')
        self.refused(ENTRY.replace('source\tpage\thttps://example.org/files/kart', 'source\turl\thttps://example.org/files/kart.zip\t' + 'ab' * 32 + '\t1427879\tkart.zip'),
                     'not in its form: source')   # no file the app would download itself
        self.refused(ENTRY.replace('license\tdownload-install', 'license\tany'), 'not in its form: license')
        self.refused(ENTRY.replace('\tworks\t', '\tgreat\t'), 'not in its form: status')
        self.refused(ENTRY.replace('by\tExample author\n', ''), 'no by row')
        self.refused(ENTRY.replace('Example kart', 'Example \u2014 kart'), 'no dashes')
        self.refused(ENTRY.replace('\tworks\t', '\tport\t'), 'needs the kit row')
        self.refused(ENTRY + 'kit\tnone\n', 'no mod port none')
        self.refused(ENTRY + 'name\tAgain\n', 'name twice')
        self.refused(ENTRY.replace(kits.CATALOG_HEAD, '# catalog'), 'first line')
        self.refused(ENTRY + 'picture\thttps://example.org/x.png\n', 'not a field this format has')
        with self.assertRaises(kits.Problem):
            kits.catalog_entry(self.tmp.name, self.entry(ENTRY, name='Not_An_Entry'))

    def test_merge_takes_the_trees_entries(self):
        d = Path(self.tmp.name)
        published, new = d / 'published.tsv', d / 'new.tsv'
        kit = 'kit\t' + MK + '\tctgpdx\t1.0.0\t2026-12-01\t2\tmodkit-' + MK + '-ctgpdx-' + 'c' * 12 + '.zip\t47783\t' + 'c' * 64
        head = [kits.MOD_HEAD, kit, f'mod\t{MK}\tctgpdx\tCTGP Deluxe', f'match\t{MK}\tctgpdx\tromfs/a', f'note\t{MK}\tctgpdx\t1.0.0\tnew\tAll cups']
        published.write_text('\n'.join(head + [f'entry\t{MK}\tgone\tname\tGone', f'later\t{MK}\tx\tkept']) + '\n', encoding='utf-8', newline='\n')
        new.write_text('\n'.join(head + [f'entry\t{MK}\tctgp-deluxe\tname\tCTGP Deluxe']) + '\n', encoding='utf-8', newline='\n')
        out = kits.mod_merge(published, new)
        self.assertIn(f'entry\t{MK}\tctgp-deluxe\tname\tCTGP Deluxe\n', out)
        self.assertNotIn('\tgone\t', out, 'an entry the tree took out goes')
        self.assertIn(f'later\t{MK}\tx\tkept\n', out, 'another later kind stays as it was')
        self.assertEqual(out.count('ctgp-deluxe\tname'), 1)


class Wiring(unittest.TestCase):
    def test_rows(self):
        self.assertIn('dev.peanuts.ui.ModCatalogUi.row(', read(JAVA / 'settings/ModsSection.java'), 'Get mods in the game\'s Mods section')
        self.assertIn('dev.peanuts.ui.ModCatalogUi.recordShared(this, g[0], dir)', read(JAVA / 'mods/ModShareActivity.java'), 'Add mod writes where a listed mod came from')
        ui = read(JAVA / 'ui/ModCatalogUi.java')
        get = ui[ui.index('private static void get('):ui.index('public static void recordShared(')]
        self.assertIn('open(a, src.link())', get, 'Get opens the makers\' download page')
        self.assertNotIn('installShared(', ui, 'the app downloads no mod itself: the file comes back through Add mod')
        said = ' '.join(re.findall(r'"((?:[^"\\]|\\.)*)"', ui))
        for glyph in ('\u00b7', '\u2014', '\u2013', '\u2022'):
            self.assertNotIn(glyph, said)
        self.assertIsNone(re.search(r'[\U0001F300-\U0001FAFF☀-➿]', said), 'no emoji')

    def test_store_page(self):
        """Get mods is a page of its own in Mods & Cheats, a store with cards and a page for each mod, not a sheet"""
        ui = read(JAVA / 'ui/ModCatalogUi.java')
        self.assertIn('dev.peanuts.mods.CheatsPage.getMods()', ui, 'the row opens the page')
        self.assertNotIn('PUi.sheet(a, "Get mods"', ui, 'no sheet for the list')
        self.assertIn('private static View card(', ui)
        self.assertIn('private static void entry(', ui, 'a mod\'s own page')
        self.assertIn('if (installed(g.modsDir, e)) return null;', ui, 'an installed mod shows its Installed chip and no second, greyed Installed button')
        self.assertEqual(ui.count('Button get = action(a, g, e);\n        if (get != null) '), 2, 'the card and the mod\'s page both leave the button out')
        cp = read(JAVA / 'mods/CheatsPage.java')
        self.assertIn('if (GET.equals(tab)) { store(a, content, g, own); return; }', cp)
        back = cp[cp.index('public static boolean onBack(Activity a) {'):]
        self.assertLess(back.index('GET.equals(tab)'), back.index('if (inArea) return false;'), 'Back leaves Get mods in the area too')
        for leave in ('public static void left()', 'public static void leaveArea()', 'private static void close()'):
            body = cp[cp.index(leave):]
            self.assertIn('leaveGet();', body[:body.index('\n    }\n')], leave + ': the page opens on its tabs again')


def javac(test, d, srcs):
    c = subprocess.run(['javac', '-nowarn', '-encoding', 'UTF-8', '-d', str(d)] + [str(s) for s in srcs], capture_output=True, text=True)
    test.assertEqual(c.returncode, 0, c.stderr)


def java(test, d, main, *args):
    r = subprocess.run(['java', '-cp', str(d), main, *[str(a) for a in args]], capture_output=True, text=True, timeout=300)
    test.assertEqual(r.returncode, 0, r.stderr + r.stdout)
    return r.stdout.strip()


@unittest.skipUnless(shutil.which('javac') and shutil.which('java'), 'no JDK')
class Jvm(unittest.TestCase):
    MAIN = [JAVA / 'mods/ModCatalog.java', JAVA / 'mods/ModSource.java', JAVA / 'build/KitNotes.java']

    def test_catalog(self):
        with tempfile.TemporaryDirectory() as t:
            javac(self, Path(t) / 'c', self.MAIN + [TEST / 'mods/ModCatalogJvmTest.java'])
            (Path(t) / 'work').mkdir()
            self.assertEqual(java(self, Path(t) / 'c', 'dev.peanuts.mods.ModCatalogJvmTest', Path(t) / 'work'), 'ok')


def tag(name):
    return subprocess.run(['git', 'rev-parse', '-q', '--verify', f'refs/tags/{name}'], cwd=REPO, capture_output=True).returncode == 0


OLD = '''package dev.peanuts.build;
public class Old { public static void main(String[] a) throws Exception {
    ModKits.Book b = ModKits.parse(new String(java.nio.file.Files.readAllBytes(java.nio.file.Paths.get(a[0])), "UTF-8"));
    System.out.println(b == null ? "dropped" : b.kits.size() + " " + b.mods.size() + " " + b.notes.size() + " " + b.mods.get(0).match.size()); } }'''
STUB_CONTEXT = '''package android.content;
import java.io.*;
public class Context { public File getFilesDir() { return new File("."); } public Context getAssets() { return this; } public Context getApplicationContext() { return this; }
    public InputStream open(String p) throws IOException { throw new FileNotFoundException(p); } }'''
STUB_CONFIG = '''package dev.nxnative.android;
public final class BuildConfig { public static final String NX_KITS = "bundled", VERSION_NAME = "0.1.11", NX_KITS_KEY = "k"; public static final boolean NX_MOD_KITS = true; }'''


@unittest.skipUnless(shutil.which('javac') and shutil.which('java') and shutil.which('git'), 'no JDK or git')
class ReleasedApps(unittest.TestCase):
    """The tree's list as the released apps' own ModKits.parse reads it: the same kits, mods, notes and match rows as without the entry rows. Needs the tags"""

    def run_tag(self, name):
        with tempfile.TemporaryDirectory() as t:
            d = Path(t)
            src = d / 'src'
            for f in ('build/Kits', 'build/ModKits', 'build/KitNotes', 'build/BuildListener', 'build/BuildLogBundle', 'build/BuildLog', 'build/ProfilePairs',
                      'mods/ModPort', 'mods/PortInstall', 'mods/ModStore', 'mods/Bflan', 'mods/Bflyt', 'mods/Bntx', 'mods/Msbt', 'mods/Sarc'):
                r = subprocess.run(['git', 'show', f'{name}:android/app/src/main/java/dev/peanuts/{f}.java'], cwd=REPO, capture_output=True)
                if r.returncode == 0:
                    (src / f'{f}.java').parent.mkdir(parents=True, exist_ok=True)
                    (src / f'{f}.java').write_bytes(r.stdout)
            for path, code in (('android/content/Context.java', STUB_CONTEXT), ('dev/nxnative/android/BuildConfig.java', STUB_CONFIG), ('build/Old.java', OLD)):
                p = src / path
                p.parent.mkdir(parents=True, exist_ok=True)
                p.write_text(code)
            javac(self, d / 'c', sorted(src.rglob('*.java')))
            _, text = kits.mod_make(REPO)
            (d / 'with.tsv').write_text(text, encoding='utf-8', newline='\n')
            (d / 'without.tsv').write_text(''.join(x + '\n' for x in text.split('\n')[:-1] if not x.startswith('entry\t')), encoding='utf-8', newline='\n')
            self.assertIn('\nentry\t', text)
            got = java(self, d / 'c', 'dev.peanuts.build.Old', d / 'with.tsv')
            self.assertNotEqual(got, 'dropped', f'{name} keeps the list')
            self.assertEqual(got, java(self, d / 'c', 'dev.peanuts.build.Old', d / 'without.tsv'), f'{name} reads it as without the entries')

    @unittest.skipUnless(tag('v0.1.10-1'), 'no tag v0.1.10-1')
    def test_0_1_10(self):
        self.run_tag('v0.1.10-1')

    @unittest.skipUnless(tag('v0.1.11-1'), 'no tag v0.1.11-1')
    def test_0_1_11(self):
        self.run_tag('v0.1.11-1')


if __name__ == '__main__':
    unittest.main()
