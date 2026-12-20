"""Online play on Nextendo Network, the account side (dev.peanuts.online.Nextendo, PLAY-TOGETHER.md contract 2), written from Nextendo's public guide.

- OnlineStatusJvmTest: the decision in the order a player fixes things (application, the game's profile row, the account, the catalog, the installed
  version against the catalog's exact versions, Nextendo's refusals, the game token's hours), Nextendo's refusal words, the flag's order; the keys' names are OnlineEnv's.
- Ed25519JvmTest: the catalog's signature check against the JDK's own Ed25519 and RFC 8032.
- NextendoAccountJvmTest: the account's rules (NextendoAccount, NextendoApi, NextendoSignIn, NextendoCatalog, NextendoJson) against a fake Nextendo on
  127.0.0.1: every kind of 401 (one refresh, one more try, then sign in again, no loop), refresh rotation with two callers at once, 429 with Retry-After
  (no call meanwhile), 503 and no network (nothing kept changes), each online-status reason, the signed catalog (another key, a changed payload, out of
  date, a wrong version), the loopback (cancelled, timed out, another state, refused on Nextendo's page, a late answer on a closed port), two users with
  two accounts or one, a sign-out during a refresh, untrusted answers (depth, size, types). No log line holds a token.
- The sources: one account per user, encrypted under a Keystore key; every call to nextendo.network over https with the client ID; the sign-in on a
  loopback port with PKCE and state; the catalog taken only after its signature checks; no version and no title in the code (the profile's online_play row
  and the signed catalog say them); the launcher-only keys refused from every file and setting; the account never in the run log; the client ID from
  its own file, which CODEOWNERS protects. The JVM parts are skipped without a JDK."""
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
    def test_account_per_user_encrypted(self):
        s = src(ONLINE / 'NextendoStore.java')
        self.assertIn('Cipher.getInstance("AES/GCM/NoPadding")', s)
        self.assertIn('KeyStore.getInstance("AndroidKeyStore")', s)
        self.assertIn('return Nextendo.user(uid) ? new File(new File(c.getApplicationContext().getFilesDir(), DIR), uid + ".acct") : null;', s)
        n = src(ONLINE / 'Nextendo.java')
        self.assertIn('public static boolean user(String uid) { return uid != null && uid.matches("[0-9a-f]{32}"); }', n)
        for sig in ['public static OnlineStatus status(Context c, String uid, String titleId)', 'public static List<String> envLines(Context c, String uid, String titleId)',
                    'public static void signIn(Activity a, String uid, Consumer<String> done)', 'public static void signOut(Context c, String uid, Runnable done)',
                    'public static void prepare(Context c, String uid, String titleId, Consumer<OnlineStatus> done)', 'public static final String CONSENT']:
            self.assertIn(sig, n)

    def test_calls(self):
        n = src(ONLINE / 'Nextendo.java')
        api = src(ONLINE / 'NextendoApi.java')
        sign = src(ONLINE / 'NextendoSignIn.java')
        self.assertIn('static final String BASE = "https://nextendo.network"', n)
        self.assertEqual([f.name for f in ONLINE.glob('*.java') if 'new URL(' in src(f)], ['NextendoApi.java'], 'one class makes every call')
        self.assertIn('new URL(base + path)', api)
        self.assertIn(r'if (!base.startsWith("https://") && !base.matches("http://127\\.0\\.0\\.1:[0-9]+"))', api, "https only (the JVM test's fake on 127.0.0.1 aside)")
        self.assertIn('h.setRequestProperty("X-Nextendo-Client-Id", clientId);', api)
        self.assertIn('h.setInstanceFollowRedirects(false);', api)
        self.assertIn('wait.until(now() + s * 1000);', api, "a 429's Retry-After holds every call")
        self.assertIn('if (waiting()) throw new Waiting();', api)
        self.assertRegex(n, r'SCOPES = NextendoAccount\.MATCHMAKING \+ " " \+ NextendoAccount\.IDENTITY(?: \+ " " \+ \w+\.[A-Z_]+)*;', 'each scope comes in with the feature that uses it')
        scopes = re.search(r'SCOPES = ([^;]+);', n).group(1)
        if not any('showPlaying' in src(f) for f in ONLINE.glob('*.java')):
            self.assertNotIn('PRESENCE', scopes, "no presence scope (friends would see the game played) until the player's Show friends what I play switch exists")
        self.assertIn('"code_challenge", challenge, "code_challenge_method", "S256"', sign)
        self.assertIn('new ServerSocket(0, 8, InetAddress.getByName("127.0.0.1"))', sign)
        self.assertIn('MessageDigest.isEqual(state.getBytes(StandardCharsets.US_ASCII)', sign, 'the state compared in constant time')
        for word in ('CANCELLED', 'TIMEOUT', 'DENIED', 'MISMATCH'):   # signIn's answers carry the loopback's own words
            self.assertEqual(re.search(word + r' = "([a-z_]+)"', n).group(1), re.search(word + r' = "([a-z_]+)"', sign).group(1), word)
        secret = r'(?<![\w.])(refresh|rt|nrt|nx2|access|at|token|bearer|verifier|code|answer|form|body)\b|\.(token|verifier|state)\b|answer\.code'   # a variable, or a token field (an HTTP status t.code is no secret)
        for f in ONLINE.glob('*.java'):   # nothing secret in a log line: no token, code or body variable outside the line's text
            for line in src(f).splitlines():
                if 'Log.' in line or 'log.line(' in line:
                    code = re.sub(r'"(?:[^"\\]|\\.)*"', '""', line)
                    code = code[code.index('Log.') if 'Log.' in code else code.index('log.line('):]
                    self.assertNotRegex(code, secret, f.name + ': ' + line.strip())

    def test_catalog(self):
        c = src(ONLINE / 'NextendoCatalog.java')
        self.assertIn('xI+atR6VesrCH89ZDZD4t3WQLcYOFEhk5F0HLMzgWk4=', c)
        check = c[c.index('    static Catalog check('):]
        self.assertLess(check.index('Ed25519.verify(key, payload, sig)'), check.index('NextendoJson.object(new String(payload'), 'checked before it is read')
        self.assertIn('"game_catalog".equals(NextendoJson.str(doc, "document_type", 64))', check)
        self.assertIn('expires <= now', check)
        self.assertIn('NextendoCatalog.check(r.reply.json, NextendoCatalog.PUBLIC_KEY,', src(ONLINE / 'Nextendo.java'), "the phone checks with Nextendo's own key")

    def test_no_game_in_the_code(self):
        for f in ONLINE.glob('*.java'):
            self.assertNotRegex(src(f), r'0100[0-9A-Fa-f]{12}', f.name + ' names a title: the profile and the catalog say them')
            self.assertNotRegex(src(f), r'"\d+\.\d+\.\d+"', f.name + ' names a version')
        g = src(ROOT / 'android/app/build.gradle')
        self.assertIn("def onlinePlayOf = { String game -> tsvRows(game, 'online_play')", g)
        self.assertIn('fpsLockOf(g), drsFloorOf(g), onlinePlayOf(g)]', g)
        self.assertIn('p.onlinePlay = c.length > 56 ? c[56] : "";', src(APP / 'main/java/dev/nxnative/android/Profile.java'))
        self.assertIn('| `online_play` |', src(ROOT / 'dm/games/README.md'))

    def test_keys_and_log(self):
        self.assertIn('if (PROTECTED.contains(k) || dev.peanuts.online.OnlineEnv.launcherOnly(k))', src(APP / 'main/java/dev/nxnative/android/GameActivity.java'))
        n = src(ONLINE / 'Nextendo.java')
        for key in ('ONLINE', 'PID', 'TOKEN', 'COUNTRY'):
            self.assertIn('out.add(OnlineEnv.' + key + ' + "=', n, "the lines use OnlineEnv's names")
        x = src(APP / 'main/cpp/nxlaunch.c')
        self.assertIn('if (!strncmp(k, "PN_NEXTENDO_", 12)) v = "(hidden)";', x, 'nothing of the account reaches the run log (log_env): its ID, token and country')
        g = src(ROOT / 'android/app/build.gradle')
        self.assertIn("providers.gradleProperty('nxNextendoClientId')", g)
        self.assertIn("buildConfigField 'String', 'NEXTENDO_CLIENT_ID'", g)

    def test_client_id_not_in_source(self):
        g = src(ROOT / 'android/app/build.gradle')
        self.assertIn("def nxNextendoClientId = nxNextendo ? providers.gradleProperty('nxNextendoClientId').getOrElse(nxRelease ? (System.getenv('NX_NEXTENDO_CLIENT_ID') ?: '') : '').trim() : ''", g,
                      'only the release takes the verified ID, from its environment; a test build gives its own')
        self.assertIn("if (nxNextendo && nxRelease && !nxNextendoClientId && !providers.gradleProperty('nxNextendoClientId').isPresent()) throw new GradleException(", g, 'a release with Nextendo on never ships without deciding its ID')
        self.assertFalse((ROOT / 'android/app/nextendo-client-id').exists(), 'the verified ID is not in the source')
        tracked = subprocess.run(['git', 'grep', '-lE', 'nxc_[A-Za-z0-9_-]{12,}', '--', '.', ':!peanuts/tests/test_nextendo_account.py'],
                                 cwd=ROOT, capture_output=True, text=True).stdout.split()
        self.assertEqual(tracked, [], 'no Nextendo client ID in a tracked file')

    def test_sign_in_back_in_front(self):
        n = src(ONLINE / 'Nextendo.java')
        run = n[n.index('    private static String runSignIn('):]
        run = run[:run.index('\n    }\n')]
        self.assertLess(run.index('si.await('), run.index('toFront(a);'))
        self.assertLess(run.index('toFront(a);'), run.index('exchangeInFront('), 'Android 15+ cuts the network behind the browser: Peanuts comes back before the code is spent')
        self.assertNotIn('acct.exchange(', run, 'only through exchangeInFront')
        ex = n[n.index('    private static NextendoAccount.Answer exchangeInFront('):]
        ex = ex[:ex.index('\n    }\n')]
        self.assertLess(ex.index('while (!inFront() && System.currentTimeMillis() < front) pause(250);'), ex.index('acct.exchange('), 'waits for the front first')
        self.assertIn('if (t.outcome != NextendoAccount.Outcome.NETWORK || System.currentTimeMillis() > retry) return t;', ex, 'asked again only while no network, for a while')
        self.assertIn('i.importance <= ActivityManager.RunningAppProcessInfo.IMPORTANCE_FOREGROUND', n)
        # Back to Peanuts: a browser opens only a BROWSABLE activity; MainActivity takes commands in its extras, so a stand-in brings it up with nothing passed on
        self.assertIn('String back = "intent://back#Intent;scheme=" + pkg + ";package=" + pkg + ";end";', n)
        m = src(APP / 'main/AndroidManifest.xml')
        a = m[m.index('<activity android:name="dev.peanuts.online.SignInBack"'):]
        a = a[:a.index('</activity>')]
        for line in ('<category android:name="android.intent.category.BROWSABLE" />', '<data android:scheme="${applicationId}" android:host="back" />',
                     'android:exported="true"', 'android:theme="@android:style/Theme.NoDisplay"'):
            self.assertIn(line, a)
        back = src(ONLINE / 'SignInBack.java')
        self.assertIn('new Intent(this, dev.nxnative.android.MainActivity.class)', back)
        self.assertNotIn('getIntent()', back, 'nothing of the link reaches MainActivity')
        self.assertNotIn('putExtra', back)


@unittest.skipUnless(shutil.which('javac') and shutil.which('java'), 'no JDK')
class Jvm(unittest.TestCase):
    def run_test(self, cls, srcs):
        with tempfile.TemporaryDirectory() as d:
            c = subprocess.run(['javac', '-Xlint:all', '-Werror', '-encoding', 'UTF-8', '-d', d] + [str(s) for s in srcs], capture_output=True, text=True)
            self.assertEqual(c.returncode, 0, c.stderr)
            r = subprocess.run(['java', '-cp', d, cls], capture_output=True, text=True, timeout=300)
            self.assertEqual(r.returncode, 0, r.stderr + r.stdout)
            self.assertEqual(r.stdout.strip(), 'ok')

    def test_status(self):
        self.run_test('dev.peanuts.online.OnlineStatusJvmTest', [ONLINE / 'OnlineStatus.java', JVM / 'OnlineStatusJvmTest.java'])

    def test_ed25519(self):
        self.run_test('dev.peanuts.online.Ed25519JvmTest', [ONLINE / 'Ed25519.java', JVM / 'Ed25519JvmTest.java'])

    def test_account_against_a_fake_nextendo(self):
        self.run_test('dev.peanuts.online.NextendoAccountJvmTest', [ONLINE / f for f in ('NextendoJson.java', 'NextendoApi.java', 'NextendoAccount.java',
                      'NextendoSignIn.java', 'NextendoCatalog.java', 'OnlineStatus.java', 'Ed25519.java')] + [JVM / 'NextendoAccountJvmTest.java'])


if __name__ == '__main__':
    unittest.main()
