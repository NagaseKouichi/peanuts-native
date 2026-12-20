"""Import save… from a Switch emulator's save folder (issue #375): the picked folder may be the emulator's tree of every game and user
([nand/]user/save/0000000000000000/<user>/<title ID>/), or one user's folder, not one save. On the JVM (EmulatorSaveJvmTest with SaveStore): this game's folder is
found from each level of the tree, one for each user that has one, the newest first; the device save and an empty folder are not offered; a folder of other games
alone, or with this game's device save alone, is refused; the save itself is taken as before; the picked folder is listed before it is copied (scan), and of an emulator's tree only this game's folders
are copied, the copy saying what the whole tree says. From the sources: SaveUi's import goes through it, and a copied file keeps its time.
The JVM half is skipped without a JDK."""
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
SRC = REPO / 'android/app/src/main/java/dev/nxnative/android'
TEST = REPO / 'android/app/src/jvmtest/java/dev/nxnative/android/EmulatorSaveJvmTest.java'


@unittest.skipUnless(shutil.which('javac') and shutil.which('java'), 'no JDK')
class EmulatorSaveJvm(unittest.TestCase):
    def test_jvm(self):
        with tempfile.TemporaryDirectory() as d, tempfile.TemporaryDirectory() as work:
            srcs = [SRC / 'EmulatorSave.java', SRC / 'SaveStore.java', TEST]
            r = subprocess.run(['javac', '-Xlint:all,-try', '-Werror', '-encoding', 'UTF-8', '-d', d, *map(str, srcs)], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            r = subprocess.run(['java', '-cp', d, 'dev.nxnative.android.EmulatorSaveJvmTest', work], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout[-3000:] + r.stderr[-3000:])
            self.assertIn('PASS', r.stdout)


class ImportGoesThroughIt(unittest.TestCase):
    def setUp(self):
        self.src = (SRC / 'SaveUi.java').read_text(encoding='utf-8')

    def test_the_staged_import_looks_for_the_games_folder(self):
        stage = self.src[self.src.index('private static void stage('):self.src.index('private static String name(')]
        self.assertIn('emulator(a, g, (File) r, tree ? "the picked folder" : "the picked zip", () -> SaveStore.deleteTree(st));', stage)
        self.assertNotIn('confirm(a, g, (File) r', stage)

    def test_a_picked_folder_is_listed_before_it_is_copied(self):
        stage = self.src[self.src.index('private static void stage('):self.src.index('private static String name(')]
        self.assertIn('if (tree) emulatorCopy(cr, doc, ', stage)
        self.assertNotIn('if (tree) copyTree(', stage)
        copy = self.src[self.src.index('private static void emulatorCopy('):self.src.index('private static File under(')]
        self.assertIn('if (!s.narrow()) { copyTree(cr, tree, to); return; }', copy)   # the save itself: copied whole, as before
        self.assertIn('for (List<EmulatorSave.Node> p : s.found) copyTree(cr, tree, ', copy)

    def test_every_way_out_removes_the_staging_folder_once(self):
        body = self.src[self.src.index('private static void emulator('):self.src.index('// PEANUTS end', self.src.index('private static void emulator('))]
        self.assertEqual(body.count('confirm(a, g, '), 3)   # the save itself, the one found, the one picked: confirm runs `after`
        self.assertEqual(body.count('after.run()'), 2)      # the refusal, and the list dismissed without a pick

    def test_a_copied_file_keeps_its_time(self):
        self.assertIn('DocumentsContract.Document.COLUMN_LAST_MODIFIED', self.src)
        self.assertIn('f.setLastModified(c.getLong(3))', self.src)


if __name__ == '__main__':
    unittest.main()
