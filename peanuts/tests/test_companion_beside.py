"""The companion beside the game on one screen (#1013): the layout on the JVM (BesideLayoutJvmTest), and the hooks and rules that keep the game's window still,
its touches on the game in place, and the second screen's behaviour unchanged."""
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
JAVA = ROOT / 'android/app/src/main/java'
PEANUTS = JAVA / 'dev/peanuts'
JVMTEST = ROOT / 'android/app/src/jvmtest/java/dev/peanuts'


def read(rel):
    return (JAVA / rel).read_text(encoding='utf-8')


def body(src, head):
    b = src[src.index(head):]
    return b[:b.index('\n    }')]


class Layout(unittest.TestCase):
    @unittest.skipUnless(shutil.which('javac') and shutil.which('java'), 'no JDK')
    def test_jvm(self):
        with tempfile.TemporaryDirectory() as t:
            subprocess.run(['javac', '-encoding', 'UTF-8', '-Xlint:all', '-Werror', '-d', t, str(PEANUTS / 'BesideLayout.java'), str(JVMTEST / 'BesideLayoutJvmTest.java')], check=True)
            r = subprocess.run(['java', '-cp', t, 'dev.peanuts.BesideLayoutJvmTest'], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr)
            self.assertEqual(r.stdout.strip(), 'ok')

    def test_plain_java(self):
        src = read('dev/peanuts/BesideLayout.java')
        self.assertNotRegex(src, r'import android\.', 'the layout stays testable on the JVM')


class Hooks(unittest.TestCase):
    def test_game_activity_hooks_are_one_liners(self):
        game = read('dev/nxnative/android/GameActivity.java')
        hooks = re.findall(r'^.*dev\.peanuts\.CompanionBeside\..*$', game, re.M)
        self.assertEqual(len(hooks), 3, hooks)
        for h in hooks:
            self.assertIn('// PEANUTS', h)
        self.assertRegex(game, r'root\.addView\(controls, [^\n]+\n\s+dev\.peanuts\.CompanionBeside\.attach\(this, root, surface, controls\);')
        # a controller connected (the on-screen controls hide at its first input, not here)
        self.assertRegex(game, r'if \(!pads\.add\(id\)\) return;[^\n]*\n\s+dev\.peanuts\.CompanionBeside\.gamepad\(this, true\);')
        self.assertRegex(game, r'if \(pads\.remove\(id\)\) \{[^\n]*\n\s+if \(pads\.isEmpty\(\)\) controls\.setGamepad\(false\);[^\n]*\n[^\n]*rumble\.reroute\(pads\);\n\s+\}\n\s+if \(pads\.isEmpty\(\)\) dev\.peanuts\.CompanionBeside\.gamepad\(this, false\);')   # PEANUTS: #1246 reroutes rumble in the same block

    def test_companion_tells_beside(self):
        src = read('dev/peanuts/Companion.java')
        for head in ('public static void away() {', 'private static void place(Activity game) {'):
            self.assertIn('CompanionBeside.update();', body(src, head), head)
        self.assertIn('CompanionBeside.stop();', body(src, 'public static void stop() {'))
        free = body(src, 'static boolean besideFree(Activity game) {')
        for cond in ('allowed', '!away', 'shown == null', '!(screenUp && screenPage)', '!Screens.onTv(game)', '!hasSecondDisplay(game)'):
            self.assertIn(cond, free, cond)


class Window(unittest.TestCase):
    def test_page_beside_is_a_surface_and_leaves_the_games_window_alone(self):
        page = read('dev/peanuts/CompanionPage.java')
        self.assertIn('this.window = beside ? null : window;', page, "the game's window keeps its focus and brightness")
        self.assertIn('if (window != null) {', page)
        self.assertIn('getHolder().lockHardwareCanvas()', page)
        self.assertIn('setZOrderMediaOverlay(true)', page)
        self.assertIn('if (beside) { surface = new PageSurface(getContext()); page = surface; }', page)

    def test_a_resized_page_is_drawn_again(self):
        # a page that does not change (a start page) kept its old buffer after a resize and was drawn squeezed into the new area (seen on the Thor)
        self.assertIn('@Override public void surfaceRedrawNeeded(android.view.SurfaceHolder h) { paint(); }', read('dev/peanuts/CompanionPage.java'))

    def test_the_runtime_is_told_hidden_only_when_the_last_page_goes(self):
        page = read('dev/peanuts/CompanionPage.java')
        self.assertIn('if (showing++ == 0)', page)
        self.assertIn('if (--showing == 0)', page)

    def test_touches_on_the_game_follow_its_area(self):
        # TouchControls gives the host the picture's place for touches (nxhost_touch_layout) from its own size: it takes the game's area, as the surface
        beside = read('dev/peanuts/CompanionBeside.java')
        apply = body(beside, 'private static void apply() {')
        self.assertIn('place(surface, l, 0);', apply)
        self.assertIn('place(controls, l, 0);', apply)
        self.assertIn('place(box, l, 4);', apply)
        full = body(beside, 'private static void full() {')
        self.assertEqual(full.count('MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT'), 2, 'both full screen again')

    def test_only_with_a_controller_and_the_setting(self):
        beside = read('dev/peanuts/CompanionBeside.java')
        self.assertIn('return game != null && pad && PeanutsPrefs.beside(game) && Companion.besideFree(game);', beside)
        self.assertIn('getBoolean("companion_beside", true)', read('dev/peanuts/PeanutsPrefs.java'))


class Menus(unittest.TestCase):
    def test_arrange_screens(self):
        panel = read('dev/nxnative/android/InGamePanel.java')
        self.assertIn('new GameMenu.Item("panel", "Arrange screens", false,', panel)
        self.assertIn('dev.peanuts.ArrangeScreens.open(a)', panel)
        arrange = read('dev/peanuts/ArrangeScreens.java')
        self.assertIn('PeanutsPrefs.besideLayout(game, CompanionBeside.titleId(), shape, auto ? null : BesideLayout.save(l, w, h));', arrange, 'the automatic layout saves nothing')
        self.assertIn('KeyEvent.KEYCODE_BUTTON_B', arrange)
        # the window has no decor view before setContentView: asking for its bars first threw (seen on the Thor)
        self.assertLess(arrange.index('setContentView(root);'), arrange.index('getWindow().getInsetsController()'))
        # written by the game's process: in a file of its own, read again when it changed and written with commit (in "peanuts" the launcher put its old copy back)
        prefs = read('dev/peanuts/PeanutsPrefs.java')
        self.assertIn('c.getSharedPreferences("peanuts_beside", Context.MODE_MULTI_PROCESS)', prefs)
        self.assertIn('e.commit();', prefs[prefs.index('public static void besideLayout('):])

    def test_setting_only_without_a_second_screen(self):
        src = read('dev/peanuts/ui/LibrarySettings.java')
        self.assertRegex(src, r'if \(!dev\.peanuts\.Companion\.hasSecondDisplay\(a\)\) \{\n\s+besideRow = new PUi\.Setting\(a, "", "Companion beside the game", null\)')
        self.assertIn('r("Companion beside the game", "beside")', read('dev/peanuts/ui/SettingsSections.java'))
        self.assertIn('put(m, "Companion beside the game",', read('dev/peanuts/ui/SettingsHelp.java'))


if __name__ == '__main__':
    unittest.main()
