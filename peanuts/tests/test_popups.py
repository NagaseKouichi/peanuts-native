"""Pop-ups over the game (dev.peanuts.ui.Popups): a card in the in-game menus' grey with a fine line in its kind's color along the edge it comes from, a
symbol in that color and a line or two of text; at the top it comes down from the top edge, at the bottom left and right it slides in from that side, at
the bottom center it comes up; when it goes it slips back toward its edge and fades, every move 330 ms eased out. The queue is plain Java
(PopupQueue): up to four on screen, newest at the edge, 32 waiting, one move at a time, a key that takes the place of the same key, the time plus its two
moves, text on two lines only when it is wider than the room, a quieter second line under the text, a held pop-up that stays until it is ended (a
minute at the latest), only small pop-ups stacking (a big one comes in over the ones on screen, the next one over it, a covered held one comes back).
In the launcher (PopupPills) Peanuts' own look: a pill like the dock's bar that joins later pop-ups into one shape, always at the top center;
Settings' sample is that look, as many at once as Pop-ups at once lets come and one more that waits.

The pure half runs on the JVM (android/app/src/jvmtest/java/dev/peanuts/ui/PopupQueueJvmTest.java); skipped without a JDK. The source checks say that
the four-finger tap shows a pop-up instead of a toast, in one marked upstream line, and that Settings › App › Pop-ups has its six rows, each explained."""
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
APP = REPO / 'android/app/src'
UI = APP / 'main/java/dev/peanuts/ui'
SRC = [UI / 'PopupQueue.java']
TEST = APP / 'jvmtest/java/dev/peanuts/ui/PopupQueueJvmTest.java'
ROWS = ['Pop-ups', 'Place in games', 'Pop-up time', 'Pop-up size', 'Pop-ups at once', 'Pop-up sound']


def read(p):
    return Path(p).read_text(encoding='utf-8')


@unittest.skipUnless(shutil.which('javac') and shutil.which('java'), 'no JDK')
class QueueJvm(unittest.TestCase):
    def test_rules(self):
        with tempfile.TemporaryDirectory() as d:
            c = subprocess.run(['javac', '-Xlint:all,-serial', '-Werror', '-encoding', 'UTF-8', '-d', d] + [str(s) for s in SRC] + [str(TEST)], capture_output=True, text=True)
            self.assertEqual(c.returncode, 0, c.stderr)
            r = subprocess.run(['java', '-cp', d, 'dev.peanuts.ui.PopupQueueJvmTest'], capture_output=True, text=True, timeout=120)
            self.assertEqual(r.returncode, 0, r.stderr)
            self.assertEqual(r.stdout.strip(), 'ok')


class Wiring(unittest.TestCase):
    def test_pure(self):
        for s in SRC:
            self.assertNotIn('import android', read(s), s.name)

    def test_four_finger_tap(self):
        g = read(APP / 'main/java/dev/nxnative/android/GameActivity.java')
        body = g[g.index('private void fourFingerTap()'):]
        body = body[:body.index('\n    }\n')]
        self.assertNotIn('Toast', body, 'a pop-up over the game, not a toast')
        line = [x for x in body.splitlines() if 'Popups.info(' in x]
        self.assertEqual(len(line), 1, body)
        self.assertIn('"second-screen"', line[0], 'a second tap takes the first one\'s place')
        self.assertIn('// PEANUTS', line[0])

    def test_look_and_motion(self):
        p = read(UI / 'Popups.java')
        self.assertIn('new DecelerateInterpolator(1f)', p, 'every move eases out')
        self.assertIn('PopupQueue.MOVE_MS', p)
        # each place has its edge: the top three come down from the top, bottom left and right from their side, bottom center from the bottom
        self.assertIn('EDGE = {Edge.TOP, Edge.TOP, Edge.TOP, Edge.LEFT, Edge.BOTTOM, Edge.RIGHT}', p)
        self.assertIn('fill.setColor(Look.SHEET)', p, 'the in-game menus\' grey')
        self.assertIn('ACCESSIBILITY_LIVE_REGION_POLITE', p, 'TalkBack reads it without cutting in')
        self.assertIn('getRecommendedTimeoutMillis', p, 'and keeps it as long as Android asks')
        self.assertIn('setClickable(false)', p, 'touches go through to the game')
        self.assertIn('Sounds.play(a, UiTones.OPEN)', p, 'the one sound, only while Sounds is on')
        self.assertNotIn('Haptics.buzz', p, 'no vibration of its own')
        self.assertNotIn('Toast', p)

    def test_online_api(self):
        # what Peanuts Online calls (design SPEC 3.2): a second line, a held pop-up and its end, the weak mark; nothing else
        p = read(UI / 'Popups.java')
        for kind in ('info', 'success', 'warning'):
            self.assertIn('public static void %s(Activity a, String text, String line, String key)' % kind, p, kind)
        self.assertIn('public static void hold(Activity a, String text, String line, String key)', p)
        self.assertIn('public static void end(Activity a, String key)', p)
        self.assertIn('public static void weak(Activity a, boolean on)', p)
        self.assertIn('if (kind == PopupQueue.Kind.WARNING) ms = ms * 3 / 2;', p, 'a warning stays half as long again')
        self.assertIn('dev.peanuts.Screens.onTv(a)', p, 'on a TV')
        self.assertIn('p.getHeight() * 0.05f', p, 'inside the picture\'s 5 % safe edge')
        self.assertIn('ValueAnimator.areAnimatorsEnabled()', p, 'the held ring turns only while Android\'s animations are on')
        self.assertIn('q.next(SystemClock.uptimeMillis(), max, this::big)', p, 'a big pop-up shows alone')
        self.assertIn('for (PopupQueue.Item o : covers) cover(o, done);', p, 'the covered ones fade under the new one')
        self.assertIn('c.span = wide(c);', p, 'small ones stack as one column')
        self.assertIn('if (!some) return 0;', p, 'the weak mark has the pop-ups\' place while none shows')
        self.assertIn('mark.animate().translationX(mark.x = x)', p, 'it moves into the corner while pop-ups show, and back')
        self.assertNotIn('mark.h + gap', p, 'the pop-ups do not make room for the mark')
        mark = p[p.index('private static final class Mark'):]
        self.assertNotIn('frame(', mark, 'the mark has no line')
        self.assertIn('setContentDescription("Weak connection")', p, 'TalkBack says the mark once')

    def test_launcher_look(self):
        # in the launcher Peanuts' own look (David 2026-12-05: look A, pills that join into one shape, a top size per device; E2-E4 as recommended)
        p = read(UI / 'Popups.java')
        pills = read(UI / 'PopupPills.java')
        self.assertIn('a instanceof dev.nxnative.android.GameActivity', p, 'the in-game look only over the game')
        self.assertIn('PopupPills.at(a, ', p)
        for x in ('R.color.bn_card), dp(24), PUi.col(a, R.color.bn_card_stroke)', 'setElevation(PUi.dp(a, 6))', 'R.color.bn_text, 500', 'R.color.bn_text_2, 400'):
            self.assertIn(x, pills, "the dock's bar: " + x)
        self.assertIn('"check", PUi.col(a, R.color.bn_on_leaf)', pills, "done is the covers' Ready mark")
        self.assertIn('R.color.bn_accent : R.color.bn_danger', pills, 'information in the accent, a warning in danger')
        self.assertIn('q.next(SystemClock.uptimeMillis(), max, i -> false)', pills, 'every pop-up joins the shape, none shows alone')
        self.assertIn('pill.addView(r, 0)', pills, 'the newest on top, the shape grows')
        self.assertIn('tall * 0.28f / dp(48)', pills, 'at most as many rows as fit in 28 % of the window')
        self.assertIn('Gravity.TOP | Gravity.CENTER_HORIZONTAL', pills, 'always at the top center')
        self.assertIn('WindowInsets.Type.statusBars()', pills, 'under the status bar')
        for x in ('Motion.ENTER', 'Motion.EXIT', 'Motion.OUT', 'Motion.on()'):
            self.assertIn(x, pills, "the app's motion: " + x)
        self.assertNotIn('Haptics', pills, 'no vibration')
        self.assertIn('PopupPills.clearAll();', p, "the Settings sample starts afresh with the settings as they are now")
        self.assertIn('int n = PopupQueue.samples(p == null ? 1 : p.max, SAMPLE_TEXT.length);', p,
                      "the sample: one at a time plays one, more at once plays as many as come at once here and one that waits")
        self.assertIn('"sample" + i, false, false);', p, "the samples are the launcher's pills, each its own")
        self.assertIn('"This one waited its turn"', p)
        self.assertIn('margin = side;', p, 'over the game as near the top or bottom edge as the sides')
        self.assertIn('wi.getInsets(WindowInsets.Type.systemBars())', p, 'clear of the system bars where they show')
        self.assertIn('In the app they always show at the top center', read(UI / 'SettingsHelp.java'))

    def test_settings(self):
        p = read(UI / 'Popups.java')
        sec = read(UI / 'SettingsSections.java')
        helps = read(UI / 'SettingsHelp.java')
        self.assertIn('new Group("Pop-ups", ', sec, 'a group of its own in App')
        for r in ROWS:
            self.assertIn('"%s"' % r, p, r)
            self.assertIn('r("%s", ' % r, sec, r)
            self.assertIn('put(m, "%s", ' % r, helps, r)
        self.assertIn('Popups.rows(a, card);', read(UI / 'LibrarySettings.java'))
        self.assertIn('MODE_MULTI_PROCESS', p, 'the game\'s process reads the settings again from the file')


if __name__ == '__main__':
    unittest.main()
