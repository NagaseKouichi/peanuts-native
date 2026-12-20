"""Play together (peanuts-docs/multiplayer/PLAY-TOGETHER.md, contract 3): PN_ONLINE* and PN_NEXTENDO_* come only from the launcher. GameActivity.guard refuses them in every
line a user or a game brings (env.txt, env-<id>.txt, Advanced, Link Play, the game's own lines); OnlineEnv holds the rule. The JVM part is skipped without a JDK."""
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / 'android/app/src/main/java/dev/peanuts/online/OnlineEnv.java'
TEST = ROOT / 'android/app/src/jvmtest/java/dev/peanuts/online/OnlineEnvJvmTest.java'
ACTIVITY = ROOT / 'android/app/src/main/java/dev/nxnative/android/GameActivity.java'


class Wiring(unittest.TestCase):
    def test_guard_refuses_them(self):
        t = ACTIVITY.read_text(encoding='utf-8')
        i = t.index('private List<String> guard(')
        body = t[i:t.index('\n    }', i)]
        self.assertIn('dev.peanuts.online.OnlineEnv.launcherOnly(k)', body)

    def test_every_user_source_goes_through_guard(self):
        t = ACTIVITY.read_text(encoding='utf-8')
        i = t.index('    private void start() {')
        body = t[i:t.index('List<String> env = new ArrayList<>(List.of(', i)]
        for src in ('AdvancedSettings.lines(', 'userEnv(new File(files, "env.txt"))', 'dev.peanuts.play.PlayMode.lines(this, id, LinkPlay.env(', 'envLines(Prefs.gameEnv(', 'userEnv(new File(files, "env-" + id'):   # Link Play's lines pass through PlayMode (a Local start's in their place)
            self.assertRegex(body, r'guard\(' + re.escape(src), src)


@unittest.skipUnless(shutil.which('javac') and shutil.which('java'), 'no JDK')
class OnlineEnvJvm(unittest.TestCase):
    def test_jvm(self):
        with tempfile.TemporaryDirectory() as d:
            c = subprocess.run(['javac', '-Xlint:all', '-Werror', '-encoding', 'UTF-8', '-d', d, str(SRC), str(TEST)], capture_output=True, text=True)
            self.assertEqual(c.returncode, 0, c.stderr)
            r = subprocess.run(['java', '-cp', d, 'dev.peanuts.online.OnlineEnvJvmTest'], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr)
            self.assertEqual(r.stdout.strip(), 'ok')


if __name__ == '__main__':
    unittest.main()
