"""Settings › Users and online play on Nextendo Network (SPEC 3.6): each user connects their own account.

- NextendoTextJvmTest: every string against the UI text rules, the sign-in's failure lines for each of Nextendo.signIn's answers.
- The failure lines know exactly Nextendo.signIn's answers (the backend's constants), so a new answer cannot fall through unnoticed.
- Settings › Users: the chosen user's box ends with the Online account row, Add a user asks once (only in a build that can sign in), removing a user
  signs their account out, Nextendo's notice comes once on a device before the first sign-in, a sign-in the player leaves (back in Peanuts while it still
  waits for the browser) ends with nothing shown, and no screen has a password field.
- PlayMode starts online as the user the game starts as. The JVM part is skipped without a JDK."""
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
APP = ROOT / 'android/app/src'
ONLINE = APP / 'main/java/dev/peanuts/online'
USERS = APP / 'main/java/dev/peanuts/users/UsersPage.java'
MAIN = APP / 'main/java/dev/nxnative/android/MainActivity.java'
PLAY = APP / 'main/java/dev/peanuts/play/PlayMode.java'


def src(p):
    return p.read_text(encoding='utf-8')


class Wiring(unittest.TestCase):
    def test_fail_lines_know_every_answer(self):
        n = src(ONLINE / 'Nextendo.java')
        answers = dict(re.findall(r'\b([A-Z_]+) = "([a-z_]+)"', n[n.index('public static final String CANCELLED'):n.index('// ---- What the frontend asks')]))
        self.assertEqual(set(answers), {'CANCELLED', 'NO_APPLICATION', 'BUSY', 'TIMEOUT', 'DENIED', 'MISMATCH', 'NO_TOKENS', 'NO_GAME_TOKEN', 'NETWORK', 'WAIT'})
        t = src(ONLINE / 'NextendoText.java')
        fail = t[t.index('    public static String failLine(String why) {'):]
        for name, word in answers.items():
            if name in ('CANCELLED', 'NETWORK'):
                continue   # cancelled shows nothing (OnlineAccount); network is the last line
            self.assertIn('"' + word + '"', fail, name)
        self.assertIn('if (Nextendo.CANCELLED.equals(why)) { changed.run(); return; }', src(ONLINE / 'OnlineAccount.java'))

    def test_a_sign_in_survives_peanuts_coming_back(self):
        self.assertNotIn('OnlineAccount.resumed', src(APP / 'main/java/dev/nxnative/android/MainActivity.java'), 'coming back to Peanuts ends no sign-in')
        a = src(ONLINE / 'OnlineAccount.java')
        self.assertIn('Feel.button(v -> Nextendo.cancelSignIn())', a, "the row's Cancel while the browser has the sign-in: the player's own way out")
        self.assertEqual(sum(src(f).count('cancelSignIn()') for f in (APP / 'main/java').rglob('*.java')), 4, "Nextendo.cancelSignIn: its definition and the Cancel buttons (a wide screen's card, a phone's button, the Friends and Play history pages' Sign in again), nothing else")

    def test_the_account_page(self):
        acc = src(ONLINE / 'OnlineAccount.java')
        self.assertIn('card.setOnClickListener(Feel.row(v -> AccountPage.open(a, u, index, sink, changed)));', acc, "connected, the row opens the account's page")
        row = acc[acc.index('    public static View row('):acc.index('    /** What the row says and offers')]
        self.assertNotIn('signOut', row, 'no Disconnect on the row: it lives on the page')
        page = src(ONLINE / 'AccountPage.java')
        self.assertIn('PUi.action(a, 0, NextendoText.DISCONNECT, PUi.Kind.DANGER,', page, 'Disconnect in the danger style')
        self.assertIn('Icons.get(a, "unlink", Icons.Ink.NORMAL)', page, "with its icon: a Peanuts icon needs Icons' theme, PUi.action's tint alone draws nothing")
        self.assertIn('.onBack(changed).secondScreen().themed();', page, "the second screen's buttons stay lit and work while the page is up; the theme's backdrop behind it, as the app's other pages")
        self.assertIn('if (wide) p.width(1100);', page, 'a wide screen: the passport and the list use its width, as the canvas')
        for row in ('NextendoText.NEXTENDO_NAME', 'NextendoText.FRIEND_CODE', 'NextendoText.FLAG_PICK', 'NextendoText.GAMES', 'NextendoText.FRIENDS_AND_ACTIVITY'):
            self.assertIn(row, page, 'the canvas row ' + row)
        self.assertIn('p.press("Y", phone);', page, "the second screen's Y is pressed from the top screen's page too")
        self.assertIn('SignInPage.picture(c, u, index, 100, true, false)', page, 'the second screen: the ring, no badge (as the canvas)')
        confirm = page[page.index('PUi.confirmDanger('):]
        self.assertLess(confirm.index('NextendoText.disconnectTitle('), confirm.index('Nextendo.signOut(a, uid, '), 'asked first, then signed out')
        self.assertIn('Nextendo.sharedAccount(a, uid)', page, 'the question says when Nextendo keeps the sign-in for another user here')
        self.assertIn('SignInPage.pickFlag(a, uid, picked[0])', page, 'the flag row')
        self.assertIn('Nextendo.country(a, u.uid, null); picked.run();', page, "the second screen's Use the phone's own")
        wide = page[page.index('        if (wide) {\n            passport.addView(PUi.spacer(a)'):]
        self.assertLess(wide.index('PUi.spacer(a)'), wide.index('PUi.add(passport, disconnect, 12);'), "wide: Disconnect pinned at the passport's foot")
        self.assertIn('PUi.add(p.main, disconnect, 24);', page, 'a phone: Disconnect at the very bottom')
        for line in page.splitlines():
            if 'Log.' in line:
                self.assertNotRegex(re.sub(r'"(?:[^"\\]|\\.)*"', '""', line), r'\b(cc|country|code|account)\b', 'nothing of the account in the log: ' + line.strip())
        self.assertIn('"unlink":', src(ROOT / 'peanuts/scripts/icons.py'), "Disconnect's icon is a Peanuts icon")

    def test_a_phone_has_peanuts_online_as_one_more_button(self):
        acc = src(ONLINE / 'OnlineAccount.java')
        self.assertIn('if (!wide) return phoneRow(a, u, index, sink, changed);', acc)
        phone = acc[acc.index('    private static View phoneRow('):acc.index('    /** What the row says and offers')]
        self.assertIn('Icons.get(a, "peanuts_online",', phone, "Peanuts Online's own icon")
        self.assertIn('NextendoText.PEANUTS_ONLINE', phone)
        self.assertIn('Feel.button(v -> connect(a, u, index, sink, changed))', phone, 'not connected: Connect on its right')
        self.assertIn('r.setOnClickListener(Feel.button(v -> AccountPage.open(a, u, index, sink, changed)));', phone, "connected: the button opens the account's page")
        self.assertIn('Feel.button(v -> Nextendo.cancelSignIn())', phone, 'a running sign-in: Cancel there too')
        self.assertNotIn('signOut', phone, 'Disconnect lives on the page')

    def test_a_page_with_its_own_second_screen_keeps_it_lit(self):
        lp = src(APP / 'main/java/dev/peanuts/local/LocalPage.java')
        themed = lp[lp.index('    public LocalPage themed() {'):]
        self.assertIn('new dev.nxnative.android.BananaBackgroundView(a)', themed[:600], "the theme's backdrop, the view Update and Who's playing use")
        show = lp[lp.index('    public void show(View first) {'):]
        self.assertLess(show.index('BottomScreen.pageFocus(a, true);'), show.index('d.show();'), 'lit before the owner loses the focus to the page')
        self.assertIn('d.setOnDismissListener(x -> BottomScreen.pageClosed(a));', show)
        bs = src(APP / 'main/java/dev/peanuts/ui/BottomScreen.java')
        self.assertIn('panel.dim(!f && !pageFocused && resumed);', bs, "the owner losing the focus to such a page: not dimmed")
        self.assertIn('panel.dim(!ownerFocused && !f && resumed);', bs, 'a dialog over the page: dimmed again')
        self.assertEqual(bs.count('!pageFocused'), 3, 'every place that dims the panel knows the page')

    def test_users_page(self):
        u = src(USERS)
        box = u[u.index('    private View box(UsersPort.User u) {'):]
        box = box[:box.index('\n    }\n')]
        self.assertTrue(box.rstrip().endswith('if (dev.peanuts.online.Nextendo.on()) PUi.add(b, dev.peanuts.online.OnlineAccount.row(a, u, index, wide, sink, this::refresh), wide ? 12 : 8);   // Nextendo parked: no row\n        return b;'.rstrip()))
        add = u[u.index('    private void addUser() {'):]
        self.assertLess(add.index('refresh();'), add.index('OnlineAccount.askAfterAdd('))
        rm = u[u.index('    private void remove(UsersPort.User u) {'):]
        self.assertLess(rm.index('UsersPort.remove(a, u.uid);'), rm.index('OnlineAccount.removed(a, u.uid);'))
        acc = src(ONLINE / 'OnlineAccount.java')
        self.assertIn('if (!Nextendo.configured()) return;', acc[acc.index('public static void askAfterAdd('):])
        self.assertIn('NOTICE_SEEN', acc[acc.index('static void connect('):])
        for f in ONLINE.glob('*.java'):
            self.assertNotIn('TYPE_TEXT_VARIATION_PASSWORD', src(f), f.name)

    def test_page_after_the_sign_in(self):
        s = src(ONLINE / 'SignInPage.java')
        ready = s[s.index('    static List<String[]> ready(Context c) {'):]
        self.assertIn('RoomBrowser.library(c)', ready[:500])
        self.assertIn('Nextendo.offered(', ready[:500])
        self.assertNotIn('static void done(', s, 'no page of its own after a sign-in: the account page is that page')
        acc = src(ONLINE / 'AccountPage.java')
        self.assertLess(acc.index('new Thread(() -> {   // the library is read off the UI thread'), acc.index('SignInPage.ready(a)'))
        o = src(ONLINE / 'OnlineAccount.java')
        cb = o[o.index('    private static void signIn(Activity a'):]
        cb = cb[:cb.index('\n    }\n')]
        self.assertIn('if (why == null || Nextendo.signedIn(a, u.uid)) {', cb, 'held back by Nextendo (a Discord to link) is still connected')
        self.assertLess(cb.index('NextendoText.connectedNote('), cb.index('AccountPage.open(a, u, index, sink, changed);'), 'a short note, then the account page')
        self.assertIn('if (NextendoText.fixedOnNextendo(refused)) {', acc, "the account page's way out of a refusal fixed on nextendo.network")

    def test_second_screen_flag_on_focus(self):
        acc = src(ONLINE / 'AccountPage.java')
        self.assertIn('flagRow.setOnFocusChangeListener((v, has) -> second.flag(has));', acc, "the flag's card on the second screen only while the flag row has focus")
        self.assertIn('card.setVisibility(second.flag ? View.VISIBLE : View.GONE);', acc)
        self.assertIn('if (second.flag) SignInPage.pickFlag(a, u.uid, ', acc, 'X presses it only while it shows')
        self.assertIn('root.setLayoutTransition(t);', acc, 'the block moves, it does not jump')

    def test_starts_as_its_user(self):
        p = src(PLAY)
        self.assertIn('uid = WhoPlaysActivity.startUser(a, a.getIntent(), UsersPort.defaultUid(a));', p)
        self.assertIn('Nextendo.envLines(a, uid, title)', p)
        self.assertIn('if (Nextendo.signedIn(c, u.uid)) uids.add(u.uid);', p)


@unittest.skipUnless(shutil.which('javac') and shutil.which('java'), 'no JDK')
class Jvm(unittest.TestCase):
    def test_text(self):
        with tempfile.TemporaryDirectory() as d:
            srcs = [ONLINE / 'OnlineStatus.java', ONLINE / 'NextendoText.java', APP / 'jvmtest/java/dev/peanuts/online/NextendoTextJvmTest.java']
            c = subprocess.run(['javac', '-Xlint:all', '-Werror', '-encoding', 'UTF-8', '-d', d] + [str(s) for s in srcs], capture_output=True, text=True)
            self.assertEqual(c.returncode, 0, c.stderr)
            r = subprocess.run(['java', '-cp', d, 'dev.peanuts.online.NextendoTextJvmTest'], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr + r.stdout)
            self.assertEqual(r.stdout.strip(), 'ok')


if __name__ == '__main__':
    unittest.main()
