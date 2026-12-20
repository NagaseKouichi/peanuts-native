"""Online play on Nextendo Network while a game plays online (dev.peanuts.online.NextendoSession, OnlineBeat, NextendoProvider).

- NextendoSessionJvmTest: against the account test's fake Nextendo, the device session's beat goes with the game token and never the access token, not for
  a signed-out user or anything but a title ID; a 401 drops the kept game token; a 429 holds the next beats. Presence only with its scope and the access
  token: the title while it plays, offline at the end; a presence that stays 401 drops only presence. No log line holds a token.
- The sources: GameActivity's tick drives the beat only while the game runs in front (the same condition as the play time), the game's end sends one end;
  the beats run in the launcher's process through a provider that is not exported and answers this app's own processes only; only a start that went
  online beats, once a minute. The JVM part is skipped without a JDK."""
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
APP = ROOT / 'android/app/src'
ONLINE = APP / 'main/java/dev/peanuts/online'
JVM = APP / 'jvmtest/java/dev/peanuts/online'


def src(p):
    return Path(p).read_text(encoding='utf-8')


class Sources(unittest.TestCase):
    def test_the_game_drives_it(self):
        g = src(APP / 'main/java/dev/nxnative/android/GameActivity.java')
        running = 'started && resumedNow && !stopped && !paused && prewarmCover == null'
        self.assertIn('dev.peanuts.launch.PlayTime.tick(this, titleId(), ' + running + ');', g)
        self.assertIn('dev.peanuts.online.OnlineBeat.tick(this, titleId(), ' + running + ');', g, 'beats only while the game runs in front: paused or stopped, none')
        self.assertIn('if (isFinishing()) dev.peanuts.online.OnlineBeat.end(this);', g)
        # Stop's kill skips onDestroy: the end goes right before it, beside the play time (test_play_time)
        for name, act in (('InGamePanel.java', 'a'), ('SidePanel.java', 'act'), ('ModsPanel.java', 'a')):
            s = src(APP / 'main/java/dev/nxnative/android' / name)
            at = s.index(f'dev.peanuts.online.OnlineBeat.end({act});')
            self.assertNotIn('killProcess', s[at - 300:at], name + ': not after the kill')
            self.assertIn('killProcess(android.os.Process.myPid())', s[at:at + 700], name + ': but right before it')

    def test_the_end_before_the_process_ends(self):
        b = src(ONLINE / 'OnlineBeat.java')
        end = b[b.index('    public static void end(Context c) {'):]
        end = end[:end.index('\n    }\n')]
        self.assertIn('call(c.getApplicationContext(), NextendoProvider.END, t, u);', end, "on the caller's thread, before the kill")
        self.assertNotIn('ONE.', end, "not the beats' daemon thread: a beat may hold it while the process ends")
        p = src(ONLINE / 'NextendoProvider.java')
        e = p[p.index('} else if (END.equals(method)) {'):p.index('} else if (TOKEN.equals(method))')]
        self.assertIn('new Thread(() -> {', e, "the launcher sends offline from its own thread")
        self.assertIn('b.putString(OUTCOME, NextendoAccount.Outcome.OK.name());', e, 'and answers at once')
        s = src(ONLINE / 'NextendoSession.java')
        self.assertIn('static synchronized Beat beat(NextendoAccount a, String uid, String titleId, String given, boolean showPlaying) {', s)
        self.assertIn('static synchronized NextendoAccount.Outcome end(NextendoAccount a, String uid) {', s, 'a beat under way first, then offline')

    def test_once_a_minute_for_an_online_start(self):
        b = src(ONLINE / 'OnlineBeat.java')
        self.assertIn('if (!running || busy || titleId == null || !dev.peanuts.play.PlayMode.online().on()) return;', b)
        self.assertIn('(last != 0 && now - last < NextendoSession.EVERY_MS)', b)
        self.assertIn('static final long EVERY_MS = 60_000;', src(ONLINE / 'NextendoSession.java'))

    def test_the_players_switch(self):
        s = src(ONLINE / 'NextendoSession.java')
        self.assertIn('if (showPlaying && a.granted(uid, PRESENCE)) {', s, "presence only while the player's switch is on")
        self.assertIn('NextendoSession.beat(a, uid, arg, extras.getString(GIVEN), Nextendo.showPlaying(getContext(), uid));', src(ONLINE / 'NextendoProvider.java'), 'the launcher passes the switch and the token the run has')
        n = src(ONLINE / 'Nextendo.java')
        self.assertIn('choices(c).getBoolean(SHOW_PLAYING + uid, false)', n, 'off until the player turns it on')
        # kept apart from the account's record, which a Sign in again fills anew; Disconnect and Remove user forget it (below)
        self.assertIn('c.getSharedPreferences("peanuts_online_choices", Context.MODE_PRIVATE)', n)
        out = n[n.index('    public static void signOut(Context c, String uid, Runnable done) {'):]
        out = out[:out.index('\n    }\n')]
        self.assertIn('try { refresh = a.signOut(uid); cleared = true; }', out)
        self.assertIn('if (cleared) forgetShowPlaying(app, uid);', out, 'Disconnect and Remove user forget the choice: a new connection starts with it off (kept while the record stays)')
        reset = n[n.index('    private static void forgetShowPlaying(Context app, String uid) {'):]
        self.assertIn('for (int i = 0; i < 2; i++) if (choices(app).edit().remove(SHOW_PLAYING + uid).commit()) return;', reset[:reset.index('\n    }\n')], 'the commit is checked, and tried once more')
        self.assertNotIn('SHOW_PLAYING', src(ONLINE / 'NextendoAccount.java') + src(ONLINE / 'NextendoStore.java'), 'not in the account record')
        p = src(ONLINE / 'AccountPage.java')
        self.assertIn('switchLine(social, a, NextendoText.SHOW_PLAYING, Nextendo.showPlaying(a, uid), on -> Nextendo.showPlaying(a, uid, on));', p)

    def test_a_renewed_token_reaches_the_host(self):
        b = src(ONLINE / 'OnlineBeat.java')
        self.assertIn('if (renewed != null) { dev.nxnative.android.OnlineBridge.nextendoToken(renewed); given = renewed; }', b)
        self.assertIn('if (NextendoProvider.BEAT.equals(method)) extras.putString(NextendoProvider.GIVEN, given);', b, 'each beat says which token the host has')
        self.assertIn('OnlineBeat.given = nx2;', src(ONLINE / 'Nextendo.java'), "the start's token is the first one the host has")
        p = src(ONLINE / 'NextendoProvider.java')
        self.assertIn('catch (RuntimeException e) {', p[p.index('public Bundle call('):], 'an exception never leaves the provider: Android would log its message')
        bridge = src(APP / 'main/java/dev/nxnative/android/OnlineBridge.java')
        self.assertIn('try { Native.nextendoToken(token); } catch (UnsatisfiedLinkError e)', bridge)
        self.assertIn('static native void nextendoToken(String token);', src(APP / 'main/java/dev/nxnative/android/Native.java'))
        s = src(ONLINE / 'NextendoSession.java')
        self.assertIn('static final long RENEW_IN_RUN_MS = 3 * 3600_000L, RETRY_MS = 10 * 60_000L;', s)
        for f in (b, bridge, s, src(ONLINE / 'NextendoProvider.java')):
            for line in f.splitlines():
                if 'Log.' in line or 'log.line(' in line:
                    code = re.sub(r'"(?:[^"\\]|\\.)*"', '""', line)   # the line's own words are no token
                    self.assertNotRegex(code[code.index('Log.') if 'Log.' in code else code.index('log.line('):], r'\b(renewed|token|nx2|bearer)\b', 'no token in a log line: ' + line.strip())

    def test_an_access_token_for_other_parts(self):
        n = src(ONLINE / 'Nextendo.java')
        token = n[n.index('    public static String accessToken('):n.index('    // ---- A start ----')]
        self.assertIn('if (Looper.myLooper() == Looper.getMainLooper())', token, 'never on the UI thread')
        self.assertIn('if (launcherProcess(c)) return accessTokenHere(c, uid, scope, rejected);', token, "the launcher's process refreshes; others ask it")
        self.assertIn('NextendoProvider.TOKEN, scope, e)', token)
        self.assertIn('if (scope == null || !a.granted(uid, scope)) return null;', token, 'only a scope the sign-in allows')
        self.assertIn('else if (TOKEN.equals(method)) b.putString(TOKEN, Nextendo.accessTokenHere(', src(ONLINE / 'NextendoProvider.java'))

    def test_in_the_launchers_process(self):
        m = src(APP / 'main/AndroidManifest.xml')
        line = next(l for l in m.splitlines() if 'dev.peanuts.online.NextendoProvider' in l)
        self.assertIn('android:exported="false"', line)
        self.assertNotIn('android:process', line, "the launcher's own process, where the account's refreshes run")
        p = src(ONLINE / 'NextendoProvider.java')
        self.assertIn('if (Binder.getCallingUid() != Process.myUid()) return null;', p)
        self.assertIn('if (!Nextendo.user(uid) || getContext() == null) return null;', p)


@unittest.skipUnless(shutil.which('javac') and shutil.which('java'), 'no JDK')
class Jvm(unittest.TestCase):
    def test_session_against_a_fake_nextendo(self):
        srcs = [ONLINE / f for f in ('NextendoJson.java', 'NextendoApi.java', 'NextendoAccount.java', 'NextendoSignIn.java', 'NextendoCatalog.java',
                                     'NextendoSession.java', 'OnlineStatus.java', 'Ed25519.java')] + [JVM / 'NextendoAccountJvmTest.java', JVM / 'NextendoSessionJvmTest.java']
        with tempfile.TemporaryDirectory() as d:
            c = subprocess.run(['javac', '-Xlint:all', '-Werror', '-encoding', 'UTF-8', '-d', d] + [str(s) for s in srcs], capture_output=True, text=True)
            self.assertEqual(c.returncode, 0, c.stderr)
            r = subprocess.run(['java', '-cp', d, 'dev.peanuts.online.NextendoSessionJvmTest'], capture_output=True, text=True, timeout=120)
            self.assertEqual(r.returncode, 0, r.stderr + r.stdout)
            self.assertEqual(r.stdout.strip(), 'ok')


if __name__ == '__main__':
    unittest.main()
