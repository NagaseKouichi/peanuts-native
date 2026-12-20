"""The big controller drawing (dev.peanuts.controllers.PadView over PadArt and the asset controller-art.txt): the asset's form, that drawing allocates
nothing per frame, the UI text rules, and on the JVM the planes' order, where they sit for a tilt and the live parts (PadArtJvmTest; skipped without a JDK)."""
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
APP = REPO / 'android/app/src'
CTL = APP / 'main/java/dev/peanuts/controllers'
ART, VIEW, KIND, SETUP = CTL / 'PadArt.java', CTL / 'PadView.java', CTL / 'PadKind.java', CTL / 'PadSetup.java'
ASSET = APP / 'main/assets/controller-art.txt'
TEST = APP / 'jvmtest/java/dev/peanuts/controllers/PadArtJvmTest.java'


def method(src, name):
    """the body of one Java method, by brace count"""
    i = src.index(name)
    i = src.index('{', i)
    depth, j = 0, i
    while True:
        depth += {'{': 1, '}': -1}.get(src[j], 0)
        j += 1
        if depth == 0:
            return src[i:j]


class Asset(unittest.TestCase):
    def test_form(self):
        raw = ASSET.read_bytes()
        self.assertNotIn(b'\r', raw, 'LF only')
        lines = raw.decode('utf-8').splitlines()
        self.assertTrue(lines[0].startswith('# '), 'says where it comes from')
        self.assertEqual(lines[1], 'version 1')
        kinds = [l.split()[1] for l in lines if l.startswith('kind ')]
        self.assertEqual(kinds, ['xbox', 'ps', 'pro', 'joycon', 'thor', 'generic'])
        self.assertEqual(sorted(l.split()[1] for l in lines if l.startswith('theme ')), ['day', 'night'])
        for l in lines:
            self.assertRegex(l.split(' ')[0], r'^(#|version|theme|grad|labels|kind|plane|p|t)$', l[:60])
            if l.startswith('p '):
                self.assertRegex(l, r' d=M[-0-9.,MLCZ]+$', l[:60])
        self.assertLess(len(raw), 600_000, 'stays small in the APK')

    def test_each_model_names_its_author(self):
        lines = ASSET.read_text(encoding='utf-8').splitlines()
        for i, l in enumerate(lines):
            if l.startswith('kind '):
                self.assertEqual(lines[i - 1], f'# {l.split()[1]}: drawn by davdxpx', 'the generator writes the credit above each model')
        self.assertIn('drawn by davdxpx', ART.read_text(encoding='utf-8'))


class Source(unittest.TestCase):
    def test_nothing_allocated_while_drawing(self):
        src = VIEW.read_text(encoding='utf-8')
        for m in ('protected void onDraw(', 'private void item(', 'private void colour(', 'private float v(', 'private static void restore('):
            body = method(src, m)
            self.assertNotIn('new ', body, m)
            self.assertNotRegex(body, r'"\s*\+|\+\s*"', m + ': no string building')
        self.assertIn('postInvalidateOnAnimation()', method(src, 'protected void onDraw('), 'animates only while a pulse or a tilt moves')
        self.assertIn('if (changed) invalidate();', src, 'a stick that did not move draws nothing')

    def test_page_and_wizard_use_it(self):
        page = (CTL / 'ControllersActivity.java').read_text(encoding='utf-8')
        self.assertIn('PadView.kind(PadPrefs.kind(d))', page)
        self.assertIn('.shoulderTilt(true)', page)

    def test_texts(self):
        for f in (ART, VIEW):
            for s in re.findall(r'"((?:[^"\\]|\\.)*)"', f.read_text(encoding='utf-8')):
                for bad in ('\u2014', '\u2013', '\u00b7', ' \u2022 ', '\u2026', '!'):
                    self.assertNotIn(bad, s, f'{f.name}: "{s}" (UI-RULES.md)')


@unittest.skipUnless(shutil.which('javac') and shutil.which('java'), 'no JDK')
class Jvm(unittest.TestCase):
    def test_planes(self):
        with tempfile.TemporaryDirectory() as d:
            c = subprocess.run(['javac', '-Xlint:all', '-Werror', '-encoding', 'UTF-8', '-d', d, str(ART), str(KIND), str(SETUP), str(TEST)], capture_output=True, text=True)
            self.assertEqual(c.returncode, 0, c.stderr)
            r = subprocess.run(['java', '-cp', d, 'dev.peanuts.controllers.PadArtJvmTest', str(ASSET)], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr)
            self.assertEqual(r.stdout.strip(), 'ok')


if __name__ == '__main__':
    unittest.main()
