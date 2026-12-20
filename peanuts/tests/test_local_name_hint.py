"""Peanuts Local: what the name field of Rename and Add a user says (dev.peanuts.users.NameHint, DESIGN 5, the canvas' P9): the counter "5 of 10" and
the two sentences, that games show the name and others see it when playing together, and that Switch games show up to 10 characters. NameHintJvmTest
checks the count (characters, not bytes or UTF-16 units) and the trimming; the wiring checks that both dialogs are the one nameDialog with the counter,
and that the first host or join asks through it. The JVM part is skipped without a JDK."""
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
APP = REPO / 'android/app/src'
HINT = APP / 'main/java/dev/peanuts/users/NameHint.java'
PAGE = APP / 'main/java/dev/peanuts/users/UsersPage.java'
TEST = APP / 'jvmtest/java/dev/peanuts/users/NameHintJvmTest.java'


class Wiring(unittest.TestCase):
    def test_both_dialogs_have_the_hint(self):
        p = PAGE.read_text(encoding='utf-8')
        self.assertIn('name("Add a user", "",', p)
        self.assertIn('name("Rename", u.name,', p)
        self.assertIn('AlertDialog d = nameDialog(a, title, initial, done);', p)   # Add and Rename both open this dialog
        self.assertIn('b.performClick();', p)   # the keyboard's Done or Enter is OK
        self.assertIn('count.setText(NameHint.count(s.toString()));', p)   # P9: the counter follows the field
        self.assertIn('box.note(NameHint.SEEN);', p)
        self.assertIn('box.note(NameHint.LONG);', p)

    def test_no_name_question(self):
        # the profile games start with plays under its own name (the root user's "Player" too); the host page's Change renames it
        t = (APP / 'main/java/dev/peanuts/local/PlayTogether.java').read_text(encoding='utf-8')
        self.assertIn('v -> { d[0].dismiss(); host(a, g); }', t)
        self.assertIn('v -> { d[0].dismiss(); join(a, g); }', t)
        self.assertNotIn('NAME_ASKED', t)
        self.assertIn('UsersPage.nameDialog(a, LocalText.RENAME, me.name, ', t)


@unittest.skipUnless(shutil.which('javac') and shutil.which('java'), 'no JDK')
class Jvm(unittest.TestCase):
    def test_name_hint(self):
        with tempfile.TemporaryDirectory() as t:
            d = Path(t)
            subprocess.run(['javac', '-Xlint:all', '-Werror', '-encoding', 'UTF-8', '-d', str(d), str(HINT), str(TEST)], check=True, capture_output=True, text=True)
            r = subprocess.run(['java', '-cp', str(d), 'dev.peanuts.users.NameHintJvmTest'], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr)
            self.assertEqual(r.stdout.strip(), 'ok')


if __name__ == '__main__':
    unittest.main()
