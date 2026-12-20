"""An update from an app that carried every game's tables to one that downloads build kits (peanuts-docs/development/BUILD-KITS.md, From a bundled app): the one question
(dev.peanuts.ui.SmallerApp) and what a build in a bundled app removes. Which files a built game plays with is test_generic_profile_install.py."""
import unittest
from pathlib import Path

APP = Path(__file__).resolve().parents[2] / 'android/app/src'


def read(p): return p.read_text(encoding='utf-8')


class SmallerApp(unittest.TestCase):
    UI = APP / 'main/java/dev/peanuts/ui'

    def test_a_bundled_build_forgets_a_remote_ones_files(self):
        for f in ('BuildService.java', 'ModBuildService.java'):
            s = read(APP / 'main/java/dev/peanuts/build' / f)
            self.assertRegex(s, r'if \(!Kits\.remote\(\)\) GenericProfile\.forget\(pack\);\n\s*try \{ Kits\.keep\(', f)

    def test_the_smaller_app_asks_first(self):
        """The one question after an update from a bundled app: downloads start in its yes only"""
        s = read(self.UI / 'SmallerApp.java')
        self.assertEqual(s.count('Kits.allow(a, true)'), 1)
        self.assertLess(s.index('setPositiveButton('), s.index('Kits.allow(a, true)'))
        self.assertLess(s.index('Kits.allow(a, true)'), s.index('setNegativeButton('))

    def test_one_question_a_start(self):
        s = read(self.UI / 'SmallerApp.java')
        self.assertIn('LayoutChoice.asking()', s)
        self.assertIn('if (!remote || allowed || answered || times >= TIMES) return false;', s)
        self.assertIn('SmallerApp.offer(a, ids, packs);', read(self.UI / 'Library.java'))

    def test_a_kit_file_is_named(self):
        self.assertIn('Kits.fileName(a, titleId)', read(self.UI / 'Library.java'))


if __name__ == '__main__':
    unittest.main()
