"""What one start plays (dev.peanuts.play.PlayMode, peanuts-docs/multiplayer/PLAY-TOGETHER.md contract 1): Peanuts Local and online play on Nextendo Network in the same
start, with nothing to choose before Play.

- OnlineRunJvmTest: Nextendo's status first, then the start's mods (contract 4), and which games the quick menu speaks of at all.
- GameActivity's three start hooks are PlayMode's, each once, and PlayMode hands each to LocalStart first, so a Local start's lines are what they were.
- PlayMode is the only place that adds online play's lines (Nextendo.envLines) and adds them to the launcher's own list, after the mods value is known and
  only when it is NONE; GameActivity.guard refuses the online keys from every file and setting (OnlineEnv).
- The launcher renews the game token at each Play and whenever it comes to the front; the game's process never does.
The JVM part is skipped without a JDK."""
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
APP = ROOT / 'android/app/src'
PLAY = APP / 'main/java/dev/peanuts/play/PlayMode.java'
RUN = APP / 'main/java/dev/peanuts/play/OnlineRun.java'
STATUS = APP / 'main/java/dev/peanuts/online/OnlineStatus.java'
TEST = APP / 'jvmtest/java/dev/peanuts/play/OnlineRunJvmTest.java'
GAME = APP / 'main/java/dev/nxnative/android/GameActivity.java'
MAIN = APP / 'main/java/dev/nxnative/android/MainActivity.java'


def src(p):
    return p.read_text(encoding='utf-8')


def method(s, head):
    i = s.index(head)
    return s[i:s.index('\n    }\n', i) + 6]


class Wiring(unittest.TestCase):
    def test_game_activity_asks_play_mode(self):
        g = src(GAME)
        for hook in ['dev.peanuts.play.PlayMode.hold(this, id, overlay, this::start)', 'dev.peanuts.play.PlayMode.lines(this, id, LinkPlay.env(this, id))',
                     'dev.peanuts.play.PlayMode.complete(this, env, user);']:
            self.assertEqual(g.count(hook), 1, hook)
        for old in ['LocalStart.hold(', 'LocalStart.lines(', 'LocalStart.complete(']:
            self.assertNotIn(old, g, 'GameActivity reaches Local only through PlayMode')
        self.assertLess(g.index('PlayMode.complete(this, env, user);'), g.index('env.addAll(user);', g.index('PlayMode.complete(this, env, user);')))

    def test_only_play_mode_adds_online_lines(self):
        java = APP / 'main/java'
        users = [p.relative_to(java).as_posix() for p in java.rglob('*.java') if 'Nextendo.envLines(' in src(p)]
        self.assertEqual(users, ['dev/peanuts/play/PlayMode.java'])
        for p in java.rglob('*.java'):
            if p.name in ('Nextendo.java', 'OnlineEnv.java'):
                continue
            self.assertNotRegex(src(p), r'"PN_(ONLINE|NEXTENDO_[A-Z_]+)=', p.name)
        complete = method(src(PLAY), '    public static void complete(Activity a, List<String> env, List<String> user) {')
        self.assertLess(complete.index('LocalStart.complete(a, env, user);'), complete.index('LocalStart.mods()'), "Local's mods value is settled first")
        self.assertIn('!ModsFingerprint.NONE.equals(mods)', complete)
        self.assertLess(complete.index('OnlineRun.decide(online.status, '), complete.index('Nextendo.envLines(a, uid, title)'))
        self.assertIn('env.addAll(l);', complete)
        self.assertNotIn('user.add', complete, "online's lines go to the launcher's list, never the player's")
        self.assertIn('if (PROTECTED.contains(k) || dev.peanuts.online.OnlineEnv.launcherOnly(k))', src(GAME))

    def test_local_first(self):
        p = src(PLAY)
        self.assertIn('        if (LocalStart.hold(a, titleId, note, again)) return true;', p)
        self.assertIn('        return LocalStart.lines(a, titleId, linkPlay);', p)
        hold = method(p, '    public static boolean hold(Activity a, String titleId, TextView note, Runnable again) {')
        self.assertIn('dev.peanuts.build.ShaderCapture.active(a)', hold, 'a shader preparation run never goes online')
        self.assertIn('boolean mods = !LocalStart.on();', hold, 'mods read once: by Local when it runs')
        self.assertLess(hold.index('new Thread(() -> {'), hold.index('RoomBrowser.local(a, titleId, false).display'), 'the installed version is read off the UI thread')
        self.assertLess(hold.index('Nextendo.installed('), hold.index('online = OnlineRun.decide(Nextendo.status(a, uid, titleId), false);   // with the version just read'))

    def test_the_launcher_renews_the_token(self):
        m = src(MAIN)
        launch = m[m.index('    void launch(Game card) {'):]
        self.assertLess(launch.index('dev.peanuts.play.PlayMode.launching(this, card.titleId);'), launch.index('if (needAccess('))
        resume = m[m.index('    @Override protected void onResume() {'):]
        self.assertIn('dev.peanuts.play.PlayMode.renew(this);', resume[:resume.index('\n    }\n')])
        p = src(PLAY)
        self.assertIn('Nextendo.prepare(', method(p, '    public static void renew(Context c) {') + p[p.index('    private static void renew(Context c, List<String> uids, int i)'):])
        self.assertIn('renew(a);', method(p, '    public static void launching(Activity a, String titleId) {'))
        self.assertNotIn('Nextendo.prepare(', method(p, '    public static boolean hold(Activity a, String titleId, TextView note, Runnable again) {'), "the game's process only reads")


@unittest.skipUnless(shutil.which('javac') and shutil.which('java'), 'no JDK')
class Jvm(unittest.TestCase):
    def test_online_run(self):
        with tempfile.TemporaryDirectory() as d:
            c = subprocess.run(['javac', '-Xlint:all', '-Werror', '-encoding', 'UTF-8', '-d', d, str(STATUS), str(RUN), str(TEST)], capture_output=True, text=True)
            self.assertEqual(c.returncode, 0, c.stderr)
            r = subprocess.run(['java', '-cp', d, 'dev.peanuts.play.OnlineRunJvmTest'], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr + r.stdout)
            self.assertEqual(r.stdout.strip(), 'ok')


if __name__ == '__main__':
    unittest.main()
