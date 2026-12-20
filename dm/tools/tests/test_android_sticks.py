"""The on-screen sticks' modes (TouchControls.java, StickFloat.java with android/app/src/jvmtest's StickFloatJvmTest), each stick its own from the layout: Fixed,
Floating (a touch near a stick takes it where it lands, the host's own hit test first), Hidden (each stick takes its half of the view) or, for the right stick,
Swipe (the finger's movement tilts it). The JVM part is skipped without a JDK."""
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
JAVA = REPO / 'android/app/src/main/java/dev/nxnative/android'
TESTS = REPO / 'android/app/src/jvmtest/java/dev/nxnative/android'


class Wiring(unittest.TestCase):
    def test_each_stick_its_mode_from_the_layout(self):
        t = (JAVA / 'TouchControls.java').read_text(encoding='utf-8')
        # the mode is the layout's (a screen without one: Settings' Left stick / Right stick); only a stick that is not Fixed is parked for the host
        self.assertIn('smode[right ? 1 : 0] = StickFloat.mode(gm != null ? gm : c.mode);', t)   # a game's own Left / Right stick (its page) over its layout's
        self.assertIn('if (!placed) c.mode = stickMode(getContext(), right);', t)
        self.assertIn('(kind[i] == STICK && smode[stick[i]] != StickFloat.FIXED ? PARK : 0)', t)
        # Swipe: the movement since the last event, back to the centre once the finger rests
        self.assertIn('StickFloat.swipe(x - swX[s], y - swY[s], floatR[s], swipeSens)', t)
        self.assertIn('postDelayed(rest[s], StickFloat.SWIPE_REST_MS)', t)

    def test_floated_stick_drawn_under_the_thumb_at_touch_down(self):
        t = (JAVA / 'TouchControls.java').read_text(encoding='utf-8')
        # drawn where the thumb came down while its input still waits for the first move, not only once it moved (the stick stayed home until then)
        self.assertIn('boolean fl = floatId[s] >= 0;', t)
        self.assertNotIn('floatId[s] >= 0 && waitT[s] < 0;   // Floating', t)
        # the touch-down redraws in its own frame; a touch that turns out a tap draws the stick back home
        self.assertRegex(t, r'waitT\[s\] = e\.getEventTime\(\);[^\n]*\n\s*invalidate\(\);')
        self.assertIn('floatId[s] = -1; invalidate();   // drawn back home\n                    if (st == StickFloat.TAP', t)


@unittest.skipUnless(shutil.which('javac') and shutil.which('java'), 'no JDK')
class SticksJvm(unittest.TestCase):
    def test_pick(self):
        with tempfile.TemporaryDirectory() as d:
            c = subprocess.run(['javac', '-Xlint:all', '-Werror', '-encoding', 'UTF-8', '-d', d, str(JAVA / 'StickFloat.java'), str(TESTS / 'StickFloatJvmTest.java')],
                               capture_output=True, text=True)
            self.assertEqual(c.returncode, 0, c.stderr)
            r = subprocess.run(['java', '-cp', d, 'dev.nxnative.android.StickFloatJvmTest'], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr)
            self.assertEqual(r.stdout.strip(), 'ok')


if __name__ == '__main__':
    unittest.main()
