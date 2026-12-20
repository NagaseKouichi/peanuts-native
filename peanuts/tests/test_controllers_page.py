"""The Controllers page (dev.peanuts.controllers.ControllersActivity) and its set-up: Settings › Controls has one way in and keeps only touch and the
in-game buttons; the page draws the shown controller on the second screen (users.Bottom) and keeps its stick from walking the page; the set-up's buttons
are touch only; the host lays each controller's own map over DM_PAD_MAP; the plain parts (PadSetup, SetupSteps) on the JVM. The JVM part is skipped
without a JDK."""
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
APP = REPO / 'android/app/src'
CTL = APP / 'main/java/dev/peanuts/controllers'
NX = APP / 'main/java/dev/nxnative/android'
PAGE = CTL / 'ControllersActivity.java'


class Source(unittest.TestCase):
    def test_settings_has_one_way_in(self):
        main = (NX / 'MainActivity.java').read_text(encoding='utf-8')
        self.assertIn('"Controllers", v -> dev.peanuts.controllers.ControllersActivity.open(this)', main)
        self.assertIn('ControllersActivity.summary(this)', main, 'the row says who is connected')
        self.assertNotIn('"Button mapping"', main, 'each controller has its own buttons on the page')
        self.assertNotIn('"Rumble", null).toggle', main, 'rumble lives on the page')
        sections = (APP / 'main/java/dev/peanuts/ui/SettingsSections.java').read_text(encoding='utf-8')
        controls = re.search(r'new Section\("controls".*?\)\)\),', sections, re.S).group(0)
        self.assertNotIn('Button mapping', controls)
        self.assertNotIn('"Rumble"', controls)
        self.assertIn('new Group("Controllers", r("Controllers", "controller"))', controls)
        self.assertIn('ControllersActivity.open(a, a instanceof GameActivity ? ((GameActivity) a).playerDevices() : null, game(a) == null ? null : game(a).titleId)', (NX / 'InGamePanel.java').read_text(encoding='utf-8'),
                      "over a game the tabs are the game's players")
        panel = (NX / 'InGamePanel.java').read_text(encoding='utf-8')
        self.assertIn('if (dev.peanuts.local.LocalStart.active()) { controllersRow.value("Not in a local room", false); return; }', panel,
                      'in a local room the page would stop this device while the others play on')
        self.assertIn('((GameActivity) a).controllersOpened();', panel, 'the menu closes first, and the return from the page does not pause the game')
        game = (NX / 'GameActivity.java').read_text(encoding='utf-8')
        self.assertIn('if (stopped && !paused && !fromControllers && Prefs.pauseOnReturn(', game)
        self.assertIn('android.os.SystemClock.elapsedRealtime() - ctlAt < CONTROLLERS_NO_PAUSE_MS && dev.peanuts.controllers.PadPrefs.pageLeftAt(this) < ctlAt', game,
                      'not after the page went to the background, nor long after it opened')
        self.assertIn('if (!isFinishing() && !isChangingConfigurations()) PadPrefs.pageLeft(this);', PAGE.read_text(encoding='utf-8'),
                      'the page says when it went to the background (the game runs in another process)')
        prefs = (CTL / 'PadPrefs.java').read_text(encoding='utf-8')
        self.assertIn('&& (by == null || by.equals(own))) s = p.getString(what + sent, null);', prefs,
                      "a re-sent copy's change goes to the model that came direct last, not to every model of its name")

    def test_menus_take_each_controllers_own_a_and_b(self):
        panel = (NX / 'InGamePanel.java').read_text(encoding='utf-8')
        self.assertIn('static int[] keys(Activity a, int device) {', panel)
        self.assertIn('dev.peanuts.controllers.PadPrefs.get(a, d).map', panel, "the controller's own map over the game's")
        self.assertIn('int[] cb = keys(a, e.getDeviceId());', panel, 'the game menu')
        self.assertIn('p.padKeysOf = device -> keys(a, device);', panel, 'the quick menu')
        self.assertIn('@Override public int[] keys(int device) { return InGamePanel.keys(a, device); }', panel, 'the amiibo card')
        self.assertIn('panel.padKeysOf = device -> InGamePanel.keys(this, device);', (NX / 'GameActivity.java').read_text(encoding='utf-8'), 'the side panel')
        side = (NX / 'SidePanel.java').read_text(encoding='utf-8')
        self.assertEqual(side.count('int[] cb = padButtons(e);'), 2, 'the panel and its dialogs')
        self.assertIn('int[] ab = host.keys(e.getDeviceId());', (APP / 'main/java/dev/peanuts/amiibo/AmiiboWatch.java').read_text(encoding='utf-8'))

    def test_dialogs_take_each_controllers_own_a_and_b(self):
        """The game's name box and the Players tab's room code box look the pressing controller up per key event, not once for the game"""
        text = (NX / 'TextInput.java').read_text(encoding='utf-8')
        self.assertIn('PadPanel.role(InGamePanel.keys(a, e.getDeviceId()), k)', text)
        self.assertNotIn('PadPanel.confirmBack(Prefs.padMap', text)
        mods = (NX / 'ModsPanel.java').read_text(encoding='utf-8')
        self.assertIn('device -> InGamePanel.keys(a, device), dev.peanuts.ingame.OnlineCard.CARD', mods)
        tab = (APP / 'main/java/dev/peanuts/ingame/PlayersTab.java').read_text(encoding='utf-8')
        self.assertIn('IntFunction<int[]> keys', tab)
        self.assertIn('int[] cb = keys.apply(e.getDeviceId());', tab)

    def test_page(self):
        src = PAGE.read_text(encoding='utf-8')
        self.assertIn('bottom = new Bottom(this, inline);', src, "the Thor's bottom screen shows the controller live")
        self.assertIn('return true;   // this controller\'s stick is being tried', src, 'its stick does not walk the page')
        self.assertIn('hatNav(e);', src, 'its D-pad sent as a hat still moves the focus')
        self.assertIn('if (first) step(code == KeyEvent.KEYCODE_BUTTON_L1 ? -1 : 1);', src, 'L and R change the player')
        self.assertIn('b.setFocusable(false); row.addView(b, spaced(row));', src, "the set-up's buttons are for touch: every controller press is an answer, 8 dp apart")
        self.assertIn('bananas.setRunning(true);', src, "the theme's background moves, as on the other pages")
        self.assertIn('((View) content.getParent()).setFocusable(false);', src, 'a controller press never frames the whole screen (the scroll view) when nothing is focusable')
        self.assertIn('at >= settleUntil && now - at < HELD_MS', src, 'a press held, repeated or begun before the step is no answer')
        self.assertIn('SETTLE_MS = 700', src)
        self.assertIn('"Button mapping for every game"', src, "the mapping every game starts from stays visible and can be reset")
        self.assertIn('static void forDefault(Activity a, Runnable done)', (NX / 'PadMapUi.java').read_text(encoding='utf-8'))
        self.assertIn('static void padMapReset(Context c)', (NX / 'Prefs.java').read_text(encoding='utf-8'))
        self.assertIn('.tilt(shoulders ? SHOULDER_STEPS_TILT : PadView.PAGE_TILT)', src, 'the shoulder steps tip the drawing until the shoulders show')
        self.assertIn('wizardKey = d.getDescriptor();', src, 'the set-up follows its controller, and waits while it is away')
        self.assertIn('s.map = PadSetup.afterSetup(base(), ControllersBridge.appPadMap(), s.map, before, wizard.map(s.aByLabel, s.layout));', src,
                      "the set-up keeps only what differs from Settings' mapping, and the Buttons list's moves")
        self.assertIn('private String base() { return ControllersBridge.padMap(this, null); }', src,
                      "a controller's own map is kept for every game: against Settings' mapping, also over a game")
        man = (APP / 'main/AndroidManifest.xml').read_text(encoding='utf-8')
        self.assertRegex(man, r'ControllersActivity"[^>]*configChanges="[^"]*keyboard\|keyboardHidden\|navigation', 'a controller that connects keeps the set-up')

    def test_test_every_button(self):
        src = PAGE.read_text(encoding='utf-8')
        self.assertIn('case TEST: renderTest(); break;', src)
        self.assertIn('"Test every button", "Every press only lights up, also B, L and R"', src, 'a row on the page leads to it')
        self.assertIn('if (mode == TEST) {   // every press of the shown controller only lights up', src)
        self.assertIn('pageDown.contains(KeyEvent.KEYCODE_BUTTON_START) && pageDown.contains(KeyEvent.KEYCODE_BUTTON_SELECT)', src, '+ and \u2212 held together leave it')
        self.assertIn('back.setFocusable(false);   // touch: every press of the controller is being tried', src, 'its arrow is touch only')
        self.assertIn('else if (mode != DONE && mode != TEST) { sticksMoved(e); hatNav(e); }', src, 'a D-pad sent as a hat moves nothing there')
        self.assertIn('"Rumble to find"', src, 'the button says what it does')
        self.assertIn('d.getVendorId() == PadKind.AYN && PadPrefs.kind(d) != PadKind.HANDHELD', src, "a controller AYN's service sends on says why it cannot rumble")

    def test_host_lays_the_controllers_map_over(self):
        host = (REPO / 'dm/host/android/input_android.c').read_text(encoding='utf-8')
        self.assertIn('nxin_map_over(&g_setup[i].map, pad_map(), &own);', host)

    def test_texts(self):
        for f in (PAGE, CTL / 'PadSetup.java', CTL / 'SetupSteps.java', CTL / 'PadPrefs.java'):
            for s in re.findall(r'"((?:[^"\\]|\\.)*)"', f.read_text(encoding='utf-8')):
                for bad in ('\u2014', '\u2013', '\u00b7', ' \u2022 ', '...', '\u2026', '!', 'Oops', "Let's"):
                    self.assertNotIn(bad, s, f'{f.name}: "{s}" (UI-RULES.md)')


@unittest.skipUnless(shutil.which('javac') and shutil.which('java'), 'no JDK')
class Jvm(unittest.TestCase):
    def test_plain_parts(self):
        with tempfile.TemporaryDirectory() as d:
            files = [CTL / 'PadKind.java', CTL / 'PadSetup.java', CTL / 'SetupSteps.java', APP / 'jvmtest/java/dev/peanuts/controllers/ControllerPageJvmTest.java']
            c = subprocess.run(['javac', '-Xlint:all', '-Werror', '-encoding', 'UTF-8', '-d', d] + [str(f) for f in files], capture_output=True, text=True)
            self.assertEqual(c.returncode, 0, c.stderr)
            r = subprocess.run(['java', '-cp', d, 'dev.peanuts.controllers.ControllerPageJvmTest'], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr)
            self.assertEqual(r.stdout.strip(), 'ok')


if __name__ == '__main__':
    unittest.main()
