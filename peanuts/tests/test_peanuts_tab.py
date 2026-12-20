"""The quick menu's Peanuts tab (dev.peanuts.ingame.PeanutsTab): its place first on the rail, the game side's hooks (InGamePeanuts, SaveGuard), the
bottom screen's Off page, the session report's provider and doc, the texts the player reads (UI-RULES.md), and on the JVM (PeanutsTabJvmTest) Battery
target's caps and the goal's steps and the session's 1% low."""

import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
APP = REPO / 'android/app/src'
PEA = APP / 'main/java/dev/peanuts'
INGAME = PEA / 'ingame'
LAUNCHER = APP / 'main/java/dev/nxnative/android'
TAB = INGAME / 'PeanutsTab.java'
PLAN = INGAME / 'PowerPlan.java'
STATS = PEA / 'ui/GameStats.java'
TEST = APP / 'jvmtest/java/dev/peanuts/ingame/PeanutsTabJvmTest.java'


def read(p):
    return p.read_text(encoding='utf-8')


class Wiring(unittest.TestCase):
    def test_first_on_the_rail(self):
        mp = read(LAUNCHER / 'ModsPanel.java')
        self.assertIn('asList(InGamePeanuts.TAB, "Performance", "Display")', mp)
        self.assertIn('SidePanel.TAB_PERF = names.indexOf("Performance");', mp, "Performance's live lines follow its tab")
        self.assertIn('SidePanel.TAB_DISPLAY = names.indexOf("Display");', mp)
        self.assertIn('return InGamePeanuts.build(a, box, name);', mp)
        self.assertIn('case "Peanuts": return "peanut";', read(INGAME / 'Rail.java'))
        self.assertTrue((APP / 'peanuts/res/drawable/pis_peanut.xml').is_file())

    def test_game_side(self):
        p = read(LAUNCHER / 'InGamePanel.java')
        self.assertIn('InGamePeanuts.attach(a);', p)
        self.assertIn('dev.peanuts.ingame.Session.save();', p, 'Stop the game kills the process: the report is written first')
        self.assertIn('static boolean backingUp;', p, 'one backup at a time, the game menu\'s or Save guard\'s')
        g = read(LAUNCHER / 'SaveGuard.java')
        self.assertIn('if (InGamePanel.backingUp) {', g)
        self.assertIn('SaveStore.backupRunning(save, to,', g, 'the running game\'s save without the recovery, as the game menu copies it')
        self.assertNotIn('backupLocked', g)
        self.assertIn('b.name.endsWith(SUFFIX)', g, 'only guard backups are pruned')
        self.assertIn('if (act != a) return;', g, 'an old screen going does not stop a newer screen\'s watch')
        self.assertIn('if (free >= 0 && free < need) {', g, 'never fills the storage the game saves to')
        ga = read(LAUNCHER / 'GameActivity.java')
        lock, guard = ga.index('save = saveDir(files, game, saveId);'), ga.index('SaveGuard.start(this);')
        self.assertLess(lock, guard, 'the save is watched once its start has locked it (at attach it is not locked yet)')

    def test_bottom_screen_off(self):
        s = read(PEA / 'ui/GameScreen.java')
        self.assertIn('PeanutsPrefs.gamePage(getContext(), iconOf)', s)
        self.assertIn('android.graphics.Color.BLACK', s)
        self.assertIn('GAMES_OFF = "off"', read(PEA / 'PeanutsPrefs.java'))

    def test_report(self):
        m = read(APP / 'main/AndroidManifest.xml')
        self.assertRegex(m, r'android:name="dev\.peanuts\.ingame\.ReportProvider"\s+android:authorities="\$\{applicationId\}\.reports"\s+android:exported="false"')
        rp = read(INGAME / 'ReportProvider.java')
        self.assertIn('throw new SecurityException("session reports are read-only")', rp)
        self.assertIn('!n.contains("/")', rp, 'only a file of the reports folder')
        doc = read(REPO / 'peanuts-docs/development/SESSION-REPORT.md')
        for field in re.findall(r'\\"(\w+)\\":', read(INGAME / 'Session.java')):
            self.assertIn(f'`{field}`', doc, f'SESSION-REPORT.md names the JSON field {field}')

    def test_smoother_next_start_has_its_switch(self):
        self.assertIn('ShaderWatch.on(a, tid, on)', read(TAB))
        self.assertNotIn('until that tab is open', read(REPO / 'peanuts-docs/reference/env_switches.tsv'))

    def test_texts(self):
        for f in (TAB, INGAME / 'Power.java', LAUNCHER / 'InGamePeanuts.java'):
            for s in re.findall(r'"((?:[^"\\]|\\.)*)"', read(f)):
                for bad in ('\u2014', '\u2013', '\u00b7', ' \u2022 ', '...', '\u2026', '!'):
                    self.assertNotIn(bad, s, f'{f.name}: "{s}" (UI-RULES.md)')
                if ' ' in s:
                    self.assertIsNone(re.search(r'\b(adb|env|JNI|DM_\w*|PN_\w*)\b', s), f'{f.name}: a developer word in "{s}"')


@unittest.skipUnless(shutil.which('javac') and shutil.which('java'), 'no JDK')
class Jvm(unittest.TestCase):
    def test_maths(self):
        with tempfile.TemporaryDirectory() as d:
            c = subprocess.run(['javac', '-Xlint:all', '-Werror', '-encoding', 'UTF-8', '-d', d, str(PLAN), str(STATS), str(TEST)], capture_output=True, text=True)
            self.assertEqual(c.returncode, 0, c.stderr)
            r = subprocess.run(['java', '-cp', d, 'dev.peanuts.ingame.PeanutsTabJvmTest'], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr)
            self.assertEqual(r.stdout.strip(), 'ok')


if __name__ == '__main__':
    unittest.main()
