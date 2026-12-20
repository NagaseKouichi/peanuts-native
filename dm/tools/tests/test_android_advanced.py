"""The launcher's Advanced pages (AdvancedTable.java with android/app/src/jvmtest's AdvancedTableJvmTest): peanuts-docs/reference/advanced_settings.tsv parsed by the app's own parser has one row
for each switch of peanuts-docs/reference/env_switches.tsv, rows accept what their type says, the search and the developer toggle show the right rows, and the APK takes both tables from docs/ at
build time. The app's own env lines (dev.peanuts.build.OwnEnv, OwnEnvJvmTest) come with the start, not from the game's Extra environment, so the run log's [adv] lines
name only what the player set. The JVM part is skipped without a JDK."""
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
JAVA = REPO / 'android/app/src/main/java/dev/nxnative/android'
TEST = REPO / 'android/app/src/jvmtest/java/dev/nxnative/android/AdvancedTableJvmTest.java'
BUILD = REPO / 'android/app/src/main/java/dev/peanuts/build'


class Wiring(unittest.TestCase):
    def test_apk_copies_the_tables(self):
        g = (REPO / 'android/app/build.gradle').read_text(encoding='utf-8')
        self.assertIn("include 'advanced_settings.tsv', 'env_switches.tsv'", g)
        self.assertIn('generated/nxadvanced/assets', g)

    def test_game_activity_puts_advanced_before_env_txt(self):
        s = (JAVA / 'GameActivity.java').read_text(encoding='utf-8')
        self.assertLess(s.index('AdvancedSettings.lines(this, id, PROTECTED), "Advanced"'), s.index('guard(userEnv(new File(files, "env.txt")), "env.txt", false)'))
        self.assertIn('Native.note(n)', s[s.index('advNotes) Native') - 40:])

    def test_own_lines_come_with_the_start(self):
        # the app's own lines go into the start's env before the player's lines (which win), and out of what the [adv] lines call Extra environment
        s = (JAVA / 'GameActivity.java').read_text(encoding='utf-8')
        self.assertLess(s.index('List<String> extra = guard(envLines(Prefs.gameEnv(this, id))'), s.index('extra.removeAll(dev.peanuts.build.GameEnv.own(this, false));'))
        self.assertLess(s.index('extra.removeAll(dev.peanuts.build.GameEnv.own(this, false));'), s.index('for (String l : extra) fromFiles.add('))
        self.assertLess(s.index('env.addAll(dev.peanuts.build.GameEnv.own(this, true))'), s.index('env.addAll(user);'))
        self.assertIn('AdvancedTable.note(f[0], f[1])', (JAVA / 'AdvancedSettings.java').read_text(encoding='utf-8'))
        g = (BUILD / 'GameEnv.java').read_text(encoding='utf-8')
        for key in ('DM_MII_DB', 'DM_USER_IMAGES', 'DM_SHARED_FONT', 'DM_MII_MODEL'):
            self.assertNotIn(f'"{key}"', g, 'GameEnv no longer writes the app\'s lines into the player\'s Extra environment')
        self.assertIn('OwnEnv.without(env, own(c, false))', g)


@unittest.skipUnless(shutil.which('javac') and shutil.which('java'), 'no JDK')
class Table(unittest.TestCase):
    def test_table_on_the_jvm(self):
        with tempfile.TemporaryDirectory(prefix='advanced_') as t:
            subprocess.run(['javac', '-Xlint:all', '-Werror', '-encoding', 'UTF-8', '-d', t, str(JAVA / 'AdvancedTable.java'), str(TEST)], check=True, capture_output=True, text=True)
            r = subprocess.run(['java', '-cp', t, 'dev.nxnative.android.AdvancedTableJvmTest', str(REPO / 'peanuts-docs/reference/advanced_settings.tsv'), str(REPO / 'peanuts-docs/reference/env_switches.tsv')],
                               capture_output=True, text=True)
            self.assertEqual(r.stdout.strip(), 'ok', r.stdout + r.stderr)

    def test_own_lines_on_the_jvm(self):
        with tempfile.TemporaryDirectory(prefix='ownenv_') as t:
            subprocess.run(['javac', '-Xlint:all', '-Werror', '-encoding', 'UTF-8', '-d', t, str(JAVA / 'AdvancedTable.java'), str(BUILD / 'OwnEnv.java'),
                            str(TEST.with_name('OwnEnvJvmTest.java'))], check=True, capture_output=True, text=True)
            r = subprocess.run(['java', '-cp', t, 'dev.nxnative.android.OwnEnvJvmTest'], capture_output=True, text=True)
            self.assertEqual(r.stdout.strip(), 'ok', r.stdout + r.stderr)


if __name__ == '__main__':
    unittest.main()
