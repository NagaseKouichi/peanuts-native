"""Peanuts Local: the start lines (dev.peanuts.local.LocalStart and ArmedStart, CONTRACT C1).

- ArmedStartJvmTest: the armed start's file (taken for the same title within its life; not for another title, too old, a stamp in the future or a damaged
  file), the exact lines for a host and a join, the mods line replaced by identity, a typed DM_COOP_MODS winning, nothing changed for a start that is
  not Local.
- GuardHarness: GameActivity.guard's own body (cut out of GameActivity.java and compiled) keeps the line objects, so the placeholder LocalStart.lines
  writes reaches LocalStart.complete; and a start that is not Local gives exactly the lines it gave before the hook.
- Every key of a Local start's lines is in peanuts-docs/reference/env_switches.tsv, so GameActivity's unknown-switch check (Readiness.unknownSwitches over the same names,
  BuildConfig.NX_ENV_SWITCHES) flags none of them.
- The two hooks in GameActivity.start, each once and marked, and the hook list and inventory rows.
The JVM parts are skipped without a JDK."""
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
APP = REPO / 'android/app/src'
LOCAL = APP / 'main/java/dev/peanuts/local'
TEST = APP / 'jvmtest/java/dev/peanuts/local/ArmedStartJvmTest.java'
GAME = APP / 'main/java/dev/nxnative/android/GameActivity.java'
SWITCHES = REPO / 'peanuts-docs/reference/env_switches.tsv'

HOOK_A = ('user.addAll(guard(dev.peanuts.play.PlayMode.lines(this, id, LinkPlay.env(this, id)), "Link Play", false));   '
          '// Game settings › Link Play (before the typed lines, which win)   // PEANUTS: ')
HOOK_0 = 'if (dev.peanuts.play.PlayMode.hold(this, id, overlay, this::start)) return;   // PEANUTS: '
HOOK_B = 'dev.peanuts.play.PlayMode.complete(this, env, user);   // PEANUTS: '
PLAY = APP / 'main/java/dev/peanuts/play/PlayMode.java'

HARNESS = '''package dev.peanuts.local;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;

public final class GuardHarness {
    %(protected)s
    private final List<String> refused = new ArrayList<>();
    String testSave;

    %(guard)s

    private static void check(boolean ok, String what) { if (!ok) throw new AssertionError(what); }

    public static void main(String[] args) {
        GuardHarness g = new GuardHarness();
        String uid = "0123456789abcdef0123456789abcdef";
        List<String> linkPlay = Arrays.asList("DM_COOP=join:" + new RoomCode.Endpoint(192 << 24 | 168 << 16 | 1 << 8 | 9, 47600), "DM_COOP_INTERNET=0", "DM_COOP_ROOM=");

        // Local: the placeholder passes guard as the same object, complete's settle finds it, the typed line still wins
        for (ArmedStart s : new ArmedStart[] {ArmedStart.host("0100152000022000", 10), ArmedStart.join("0100152000022000", new RoomCode.Endpoint(10 << 24 | 2, 47600), 10)}) {
            String placeholder = new String("DM_COOP_MODS=0000000000000000");
            List<String> user = new ArrayList<>(g.guard(Arrays.asList("DM_SVC=1"), "env.txt", false));
            List<String> lines = s.lines(uid, placeholder);
            user.addAll(g.guard(lines, "Link Play", false));
            user.addAll(g.guard(Arrays.asList("DM_COOP_MODS=ffffffffffffffff"), "the game's settings", false));
            check(ArmedStart.settle(user, placeholder, "1234567890abcdef"), "placeholder found after guard");
            check(user.contains("DM_COOP_MODS=1234567890abcdef"), "value in place");
            check("ffffffffffffffff".equals(ArmedStart.last("DM_COOP_MODS", user)), "typed line wins");
            check(user.size() == 1 + 6 + 1, "nothing refused");
            for (String l : lines) System.out.println(l.substring(0, l.indexOf('=')));
        }

        // Not Local: LocalStart.lines gives linkPlay itself, complete settles nothing: the same lines as without the hooks
        List<String> before = new ArrayList<>(g.guard(linkPlay, "Link Play", false));
        List<String> after = new ArrayList<>(g.guard(linkPlay, "Link Play", false));
        check(!ArmedStart.settle(after, null, "1234567890abcdef"), "nothing to settle");
        check(before.equals(after), "unchanged");
        System.out.println("ok");
    }
}
'''


def method(src, head):
    """The text of the method that starts with head, to its closing brace at the same indent"""
    i = src.index(head)
    j = src.index('\n    }\n', i)
    return src[i:j + 6]


def jdk():
    return shutil.which('javac') and shutil.which('java')


class Wiring(unittest.TestCase):
    def test_hooks(self):
        g = GAME.read_text(encoding='utf-8')
        self.assertEqual(g.count(HOOK_A), 1)
        self.assertEqual(g.count(HOOK_B), 1)
        self.assertEqual(g.count(HOOK_0), 1)
        self.assertLess(g.index('if (readinessHold(id, pack)) return;'), g.index(HOOK_0))
        self.assertLess(g.index(HOOK_0), g.index('PlayMode.lines('), 'the armed start is taken before its lines')
        self.assertNotIn('user.addAll(guard(LinkPlay.env(this, id), "Link Play", false));', g)
        self.assertLess(g.index('PlayMode.lines('), g.index('List<String> extra = guard(envLines(Prefs.gameEnv(this, id))'), 'before the typed lines')
        self.assertIn(HOOK_B + "a Local start's mods value from what it runs, its Wi-Fi lock and room beacon; online play's lines when the start goes online (PlayMode)\n            env.addAll(user);", g)
        p = PLAY.read_text(encoding='utf-8')   # PlayMode hands each hook to LocalStart first, so a Local start's lines are what they were
        self.assertIn('        if (LocalStart.hold(a, titleId, note, again)) return true;', p)
        self.assertIn('        return LocalStart.lines(a, titleId, linkPlay);', p)
        self.assertIn('        LocalStart.complete(a, env, user);\n', p)
        self.assertLess(g.index('cheatsEnv(id, pack, packDir, env);', g.index('private void start()')), g.index(HOOK_B), 'after the cheats are installed')

    def test_not_local_returns_link_play(self):
        s = (LOCAL / 'LocalStart.java').read_text(encoding='utf-8')
        lines = method(s, '    public static List<String> lines(Activity a, String titleId, List<String> linkPlay) {')
        self.assertEqual(re.findall(r'return [^;]+;', lines), ['return linkPlay;', 'return run.lines(uid, modsLine);'])
        complete = method(s, '    public static void complete(Activity a, List<String> env, List<String> user) {')
        self.assertIn('{\n        if (run == null || modsLine == null || held != a) return;\n', complete)

    def test_a_local_room_goes_on_after_another_app(self):
        g = GAME.read_text(encoding='utf-8')
        self.assertEqual(g.count('&& Prefs.pauseOnReturn(this, titleId())'), 2)
        for line in g.split('\n'):
            if '&& Prefs.pauseOnReturn(this, titleId())' in line:
                self.assertIn('&& !dev.peanuts.local.LocalStart.active()', line)

    def test_mod_files_are_read_off_the_ui_thread(self):
        s = (LOCAL / 'LocalStart.java').read_text(encoding='utf-8')
        hold = method(s, '    public static boolean hold(Activity a, String titleId, TextView note, Runnable again) {')
        self.assertLess(hold.index('new Thread(() -> {'), hold.index('modLines(a, titleId, game, pack)'))
        self.assertLess(hold.index('modLines(a, titleId, game, pack)'), hold.index('ui.post(() -> {'))
        self.assertIn('ModsFingerprint.lines(contributing(', method(s, '    public static List<String> modLines(Context c, String titleId, File game, File pack) {'))
        complete = method(s, '    public static void complete(Activity a, List<String> env, List<String> user) {')
        self.assertIn('modsValue(modLines, all)', complete)
        value = method(s, '    public static String modsValue(List<String> modLines, List<String> all) {')
        self.assertIn('ModsFingerprint.lines(Collections.emptyList(), ', value)   # only the cheats and the variant: no mod file is read here
        self.assertNotIn('Hashes', complete + value)
        p = method(PLAY.read_text(encoding='utf-8'), '    public static boolean hold(Activity a, String titleId, TextView note, Runnable again) {')
        self.assertLess(p.index('new Thread(() -> {'), p.index('LocalStart.modLines('), 'an online start without Local reads its mods off the UI thread too')

    def test_hook_list(self):
        self.assertIn('LocalStart.hold', (REPO / 'PEANUTS.md').read_text(encoding='utf-8'))
        self.assertIn('LocalStart.lines', (REPO / 'PEANUTS.md').read_text(encoding='utf-8'))
        self.assertIn('LocalStart.complete', (REPO / 'PEANUTS.md').read_text(encoding='utf-8'))

    def test_wifi_lock_mode(self):
        s = (LOCAL / 'LocalStart.java').read_text(encoding='utf-8')
        self.assertIn('WifiManager.WIFI_MODE_FULL_LOW_LATENCY', s)
        self.assertIn('<uses-permission android:name="android.permission.WAKE_LOCK" />', (APP / 'ondevice/AndroidManifest.xml').read_text(encoding='utf-8'))


@unittest.skipUnless(jdk(), 'no JDK')
class Jvm(unittest.TestCase):
    def run_java(self, srcs, main):
        with tempfile.TemporaryDirectory() as t:
            d = Path(t)
            c = subprocess.run(['javac', '-Xlint:all', '-Werror', '-encoding', 'UTF-8', '-d', str(d)] + [str(s) for s in srcs], capture_output=True, text=True)
            self.assertEqual(c.returncode, 0, c.stderr)
            r = subprocess.run(['java', '-cp', str(d), main], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr)
            return r.stdout.split()

    def test_armed_start(self):
        out = self.run_java([LOCAL / 'ArmedStart.java', LOCAL / 'RoomCode.java', TEST], 'dev.peanuts.local.ArmedStartJvmTest')
        self.assertEqual(out, ['ok'])

    def test_guard_keeps_the_placeholder_and_switches_are_known(self):
        g = GAME.read_text(encoding='utf-8')
        prot = re.search(r'static final java\.util\.Set<String> PROTECTED = [^\n]+;', g).group(0)
        guard = method(g, '    private List<String> guard(List<String> lines, String from, boolean allowSave) {')
        with tempfile.TemporaryDirectory() as t:
            h = Path(t) / 'GuardHarness.java'
            h.write_text(HARNESS % {'protected': prot, 'guard': guard.strip()}, encoding='utf-8')
            out = self.run_java([LOCAL / 'ArmedStart.java', LOCAL / 'RoomCode.java', APP / 'main/java/dev/peanuts/online/OnlineEnv.java', h], 'dev.peanuts.local.GuardHarness')   # guard refuses online play's keys (OnlineEnv)
        self.assertEqual(out[-1], 'ok')
        keys = set(out[:-1])
        self.assertEqual(keys, {'DM_COOP', 'DM_COOP_DISCOVERY', 'DM_UID', 'DM_COOP_MODS', 'DM_COOP_INTERNET', 'DM_COOP_ROOM'})
        # build.gradle's NX_ENV_SWITCHES: the table's first column, DM_ names only; Readiness.unknownSwitches flags a DM_ key not in it
        known = {l.split('\t')[0].strip() for l in SWITCHES.read_text(encoding='utf-8').splitlines()[1:] if re.fullmatch(r'DM_[A-Z0-9_]+', l.split('\t')[0].strip())}
        self.assertEqual(sorted(keys - known), [])


if __name__ == '__main__':
    unittest.main()
