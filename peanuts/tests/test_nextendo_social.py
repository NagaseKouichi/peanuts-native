"""Nextendo's friends, profil and history scopes, the data side (dev.peanuts.online.NextendoFriends, NextendoProfile, NextendoHistory, NextendoImages).

- NextendoSocialJvmTest: against the account test's fake Nextendo, a 300-friend list and one more (cut at 300), names as plain text, blocked and recent
  players, the live counts, histories, every write only with a confirm of that very change, Nextendo's 404, 400 and 409 on a request, appear offline, the
  flag, the name, a scope the sign-in lacks (no call), pictures only from nextendo.network over https within their limits. No log line holds a token.
- The sources: a confirm is made by nothing but a confirm's own button (no other source makes one), the game's process never reaches these scopes, and
  nothing renders Nextendo's text as HTML. The JVM part is skipped without a JDK."""
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
APP = ROOT / 'android/app/src'
MAIN = APP / 'main/java'
ONLINE = MAIN / 'dev/peanuts/online'
JVM = APP / 'jvmtest/java/dev/peanuts/online'


def src(p):
    return Path(p).read_text(encoding='utf-8')


class Sources(unittest.TestCase):
    def test_confirms_only_from_a_confirm(self):
        makers = [f for f in MAIN.rglob('*.java') if 'new Confirmed(' in src(f)]
        for f in makers:   # the UI's confirm buttons only: a click listener of a dialog's positive button
            for line in src(f).splitlines():
                if 'new Confirmed(' in line:
                    self.assertRegex(line, r'setPositiveButton|onConfirm|confirmed\(', f'{f.name}: a Confirmed outside a confirm: {line.strip()}')

    def test_the_friends_page(self):
        f = src(ONLINE / 'FriendsPage.java')
        for action in ('ACCEPT', 'DECLINE', 'UNBLOCK', 'REMOVE', 'BLOCK'):
            self.assertIn(f'NextendoFriends.act(acct, uid, NextendoFriends.{action}, x.pid, new Confirmed(NextendoFriends.{action}, x.pid, null))', f)
        self.assertIn('NextendoFriends.favorite(acct, uid, x.pid, fav, new Confirmed(NextendoFriends.FAVORITE, x.pid, fav))', f)
        self.assertIn('NextendoFriends.send(acct, uid, code, new Confirmed(NextendoFriends.SEND, 0, code))', f)
        self.assertIn('if (danger) { PUi.confirmDanger(a, title, text == null ? "" : text, yes, go); return; }', f, 'remove, block and decline ask in the danger colour')
        self.assertIn('new Thread(() -> {\n            NextendoAccount.Answer res;\n            try { res = change.apply(Nextendo.core(app)); }', f, 'writes off the UI thread')
        self.assertIn('NextendoAccount.Answer l = NextendoFriends.lists(acct, uid);', f)
        self.assertIn('boolean scope = r.outcome == NextendoAccount.Outcome.NOT_GRANTED, signIn = scope || r.outcome == NextendoAccount.Outcome.SIGN_IN_AGAIN;', f,
                      'a sign-in from before Friends: Sign in again')
        self.assertIn('line(social, a, NextendoText.FRIENDS, null, Feel.row(v -> FriendsPage.open(a, uid, u.name)));', src(ONLINE / 'AccountPage.java'))
        self.assertIn('+ " " + NextendoFriends.SCOPE', src(ONLINE / 'Nextendo.java'), 'the friends scope comes in with its page')

    def test_the_friend_menu_and_favorites(self):
        f = src(ONLINE / 'FriendsPage.java')
        menu = f[f.index('    private static void friend(Activity a'):]
        menu = menu[:menu.index('show(d);')]
        self.assertLess(menu.index('dd.dismiss();'), menu.index('onConfirm('), 'the menu closes before its question: one dialog at a time would drop it (Make a favorite did nothing)')
        self.assertIn('String[] icons = {fav ? "star" : "star_off", "trash", "block"};', menu, 'each choice with its icon')
        for icon in ('star', 'star_off', 'block', 'trash'):
            self.assertTrue((ROOT / f'android/app/src/peanuts/res/drawable/pi_{icon}.xml').is_file(), icon)
        self.assertIn('star.setImageDrawable(dev.peanuts.ui.Icons.get(c, "star", dev.peanuts.ui.Icons.Ink.NORMAL));', f, "a favorite's star left of the name")
        self.assertIn('NextendoFriends.ordered(l.friends, seen)', f, 'favorites first on the Friends page')
        self.assertIn('NextendoFriends.ordered(f.all, java.util.Collections.emptyMap())', src(ONLINE / 'OnlineArea.java'), 'and on the game page')
        self.assertIn('Log.i(TAG, "a change on Nextendo: " + r.outcome + " (HTTP " + r.code() + ")");', f, "each write's outcome with Nextendo's status in the log")

    def test_the_history_page(self):
        h = src(ONLINE / 'HistoryPage.java')
        self.assertIn('NextendoAccount.Answer r = NextendoHistory.mine(Nextendo.core(app), uid);', h)
        self.assertIn('sorted.sort((x, y) -> Long.compare(y.lastPlayed, x.lastPlayed));   // newest first', h)
        self.assertIn('long ms = g.lastPlayed * 1000L;   // Nextendo sends seconds', h)
        self.assertIn('if (!r.ok()) return () -> FriendsPage.trouble(a, body, uid, r, again);', h)
        self.assertIn('FriendsPage.read(a, body, uid, again, "pn-online-history", () -> {', h, "the friends page's read: the ring, Try again when it broke")
        self.assertIn('line(social, a, NextendoText.PLAY_HISTORY, null, Feel.row(v -> HistoryPage.open(a, uid, u.name)));', src(ONLINE / 'AccountPage.java'))
        self.assertIn('+ " " + NextendoHistory.SCOPE', src(ONLINE / 'Nextendo.java'), 'the history scope comes in with its page')

    def test_a_new_flag_on_the_profile(self):
        p = src(ONLINE / 'AccountPage.java')
        self.assertIn('if (cc == null || !Nextendo.granted(a, uid, NextendoProfile.SCOPE)) return;', p, 'only when the sign-in allows the profile')
        self.assertIn('acct -> NextendoProfile.country(acct, uid, cc, new Confirmed(NextendoProfile.COUNTRY, 0, cc))', p)
        self.assertIn('.setNegativeButton(NextendoText.NOT_NOW, null)', p, "Not now keeps the profile's own flag")
        self.assertIn('SignInPage.pickFlag(a, uid, picked[0])', p)
        self.assertIn('+ " " + NextendoProfile.SCOPE', src(ONLINE / 'Nextendo.java'), 'the profil scope comes in with its question')

    def test_review_fixes(self):
        f = src(ONLINE / 'FriendsPage.java')
        self.assertIn('Runnable go = () -> {\n            keepFocus(body);\n            ring(a, body);\n            change(a, kind, change, ok -> again.run());', f,
                      'one change at a time: the ring takes the lists place until they are read again')
        self.assertIn('if (back == null || !back.requestFocus()) add.requestFocus();', f, 'the focus comes back to the same player')
        self.assertIn('.setPositiveButton(NextendoText.CONTINUE, null)', f, 'a wrong friend code keeps the dialog and the text')
        p = src(ONLINE / 'AccountPage.java')
        self.assertIn('if (!kept.test(to)) {', p, 'a switch that was not kept goes back')
        n = src(ONLINE / 'Nextendo.java')
        self.assertIn('if (!user(uid) || !choices(c).edit().putBoolean(SHOW_PLAYING + uid, on).commit()) return false;', n, 'whether it was kept')
        self.assertIn('new Thread(() -> NextendoSession.end(a, uid), "nextendo-offline").start();', n, 'turned off: offline at once, not after 90 seconds')
        f = src(ONLINE / 'FriendsPage.java')
        for page in (f, src(ONLINE / 'HistoryPage.java')):
            self.assertNotIn('Nextendo.signIn(', page, "Sign in again goes the Users page's way: the notice, the ring, Cancel")
        self.assertIn('OnlineAccount.connect(a, all.get(i), i, null, again);', f)
        self.assertIn('if (running) { Nextendo.cancelSignIn(); return; }', f)
        self.assertEqual(f.count('Feel.dialog(d);'), 1, 'every dialog of the page goes through show(): one at a time')
        self.assertIn('if (o != null && o.isShowing()) return;', f)
        a = src(ONLINE / 'OnlineArea.java')
        self.assertIn('String key = uid + " " + Nextendo.pid(a, uid);', a, 'the game page keeps friends per Nextendo account (its PID: a name may be unknown or reused)')
        self.assertIn('if (again != null && !a.isFinishing() && !a.isDestroyed()) again.run();', a)

    def test_worker_threads_never_crash(self):
        # an unexpected exception on a page's worker thread neither crashes the app nor leaves the ring: Try again, or the section stays away
        for name in ('FriendsPage.java', 'HistoryPage.java', 'OnlineArea.java'):
            s = src(ONLINE / name)
            for m in re.finditer(r'new Thread\(', s):
                body = s[m.start():s.index('.start();', m.start())]
                self.assertIn('catch (RuntimeException e)', body, f'{name}: a worker thread without a catch: {body[:120]}')
                self.assertNotIn('e.getMessage()', body, f"{name}: an exception's message may hold Nextendo's text")
        f = src(ONLINE / 'FriendsPage.java')
        read = f[f.index('    static void read(Activity a'):]
        read = read[:read.index('\n    }\n')]
        self.assertIn('lay = () -> trouble(a, body, uid, BROKE, again);', read, 'Try again in the ring\'s place')
        self.assertIn('read(a, body, uid, again, "pn-online-friends", () -> {', f)
        self.assertIn('catch (RuntimeException e) { Log.w(TAG, "a change on Nextendo: " + e.getClass().getSimpleName()); res = BROKE; }', f, 'a change that broke: as not taken')
        a = src(ONLINE / 'OnlineArea.java')
        self.assertIn('if (kept) friends.put(key, new Friends(System.currentTimeMillis(), got));', a)
        self.assertIn('readingFriends.remove(key);', a, 'a read that broke still lets the next one run')

    def test_no_nextendo_word_in_the_log(self):
        # Nextendo's word (reason(), or a whole Answer, whose text has it) may repeat what the player typed, a friend code
        for name in ('FriendsPage.java', 'HistoryPage.java', 'OnlineArea.java', 'AccountPage.java'):
            for line in src(ONLINE / name).splitlines():
                if 'Log.' in line:
                    self.assertNotIn('reason()', line, f'{name}: {line.strip()}')
                    self.assertNotRegex(line, r'\+ (r|l|res)\)', f'{name}: a whole Answer in the log: {line.strip()}')

    def test_a_sign_out_forgets_everything(self):
        n = src(ONLINE / 'Nextendo.java')
        out = n[n.index('    public static void signOut(Context c, String uid, Runnable done) {'):]
        out = out[:out.index('\n    }\n')]
        work = out[out.index('new Thread(() -> {'):]
        for step in ('a.signOut(uid)', 'forgetShowPlaying(app, uid);', 'NextendoStore.dropLock(app, uid)', 'a.revoke(refresh);', 'core(app)'):
            self.assertIn(step, work, 'off the UI thread: ' + step)
        self.assertLess(work.index('UI.post(done);'), work.index('NextendoStore.dropLock('), 'the page goes on before the lock waits for a refresh or Nextendo answers the revoke')
        # a refresh in this process holds the file lock: the drop waits for it under the same per-user lock token() takes, and a throw never ends the thread
        self.assertIn('try { a.notRefreshing(uid, () -> NextendoStore.dropLock(app, uid)); }', work)
        self.assertIn('catch (IOException | RuntimeException e) { Log.w(TAG, "a refresh lock: " + e.getClass().getSimpleName()); }', work)
        acct = src(ONLINE / 'NextendoAccount.java')
        held = acct[acct.index('    void notRefreshing(String uid, Locked work) throws IOException {'):]
        self.assertIn('synchronized (refreshing.computeIfAbsent(uid, k -> new Object())) { work.run(); }', held[:held.index('\n    }\n')], "token()'s lock, then the file: the same order")
        self.assertIn('OnlineArea.forget(uid);', out[:out.index('new Thread(')], "the game page's friends, on the UI thread whose map it is")
        self.assertIn('static void forget(String uid) { friends.keySet().removeIf(k -> k.startsWith(uid + " ")); }', src(ONLINE / 'OnlineArea.java'))
        s = src(ONLINE / 'NextendoStore.java')
        drop = s[s.index('    static void dropLock(Context c, String uid) throws IOException {'):]
        drop = drop[:drop.index('\n    }\n')]
        self.assertLess(drop.index('lock(c, uid);'), drop.index('.delete()'), 'taken first: a refresh under way in another process ends before')
        self.assertIn('finally { held.release(); }', drop)
        self.assertIn('Nextendo.signOut(c, uid, null);', src(ONLINE / 'OnlineAccount.java'), 'Remove user')
        self.assertIn('Nextendo.signOut(a, uid, () -> {', src(ONLINE / 'AccountPage.java'), 'Disconnect')

    def test_a_friend_code_as_typed(self):
        f = src(ONLINE / 'FriendsPage.java')
        self.assertIn(r'String s = typed == null ? "" : typed.replaceAll("[\\s-]", "").toUpperCase(Locale.ROOT);', f)
        self.assertIn('if (!s.matches("[A-Z]{2}[0-9]{12}")) return null;', f)

    def test_never_from_the_game(self):
        for name in ('NextendoProvider.java', 'OnlineBeat.java', 'NextendoSession.java'):
            s = src(ONLINE / name)
            for scope in ('NextendoFriends', 'NextendoProfile', 'NextendoHistory'):
                self.assertNotIn(scope, s, f"{name}: the game's beat never reaches {scope}")

    def test_text_not_html(self):
        for f in ONLINE.glob('*.java'):
            self.assertNotRegex(src(f), r'Html\.fromHtml|loadData|WebView', f.name + ": Nextendo's text is shown as plain text")


@unittest.skipUnless(shutil.which('javac') and shutil.which('java'), 'no JDK')
class Jvm(unittest.TestCase):
    def test_social_against_a_fake_nextendo(self):
        srcs = [ONLINE / f for f in ('NextendoJson.java', 'NextendoApi.java', 'NextendoAccount.java', 'NextendoSignIn.java', 'NextendoCatalog.java', 'NextendoFriends.java',
                                     'NextendoProfile.java', 'NextendoHistory.java', 'NextendoImages.java', 'Confirmed.java', 'OnlineStatus.java', 'Ed25519.java')]
        srcs += [JVM / 'NextendoAccountJvmTest.java', JVM / 'NextendoSocialJvmTest.java']
        with tempfile.TemporaryDirectory() as d:
            c = subprocess.run(['javac', '-Xlint:all', '-Werror', '-encoding', 'UTF-8', '-d', d] + [str(s) for s in srcs], capture_output=True, text=True)
            self.assertEqual(c.returncode, 0, c.stderr)
            r = subprocess.run(['java', '-cp', d, 'dev.peanuts.online.NextendoSocialJvmTest'], capture_output=True, text=True, timeout=120)
            self.assertEqual(r.returncode, 0, r.stderr + r.stdout)
            self.assertEqual(r.stdout.strip(), 'ok')


if __name__ == '__main__':
    unittest.main()
