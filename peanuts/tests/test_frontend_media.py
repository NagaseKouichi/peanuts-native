"""A frontend's pictures (Settings › Library › Frontend pictures): each game takes its cover and banner from what ES-DE or Cocoon scraped, and
Game options › Pictures stays the choice on top of it.

The pure half runs on the JVM (android/app/src/jvmtest/java/dev/peanuts/folders/FrontendMediaJvmTest.java: Cocoon's and ES-DE's layouts, the folder
picked at any level, names by title ID, update and DLC ID, file name and title, the order of types); it is skipped without a JDK. The source checks say
that the folder kind, the scan, Game options and the settings search keep to it, and that nothing is downloaded."""
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
APP = REPO / 'android/app/src'
JAVA = APP / 'main/java/dev/peanuts'
MEDIA = JAVA / 'folders/FrontendMedia.java'
TEST = APP / 'jvmtest/java/dev/peanuts/folders/FrontendMediaJvmTest.java'


def read(p):
    return Path(p).read_text(encoding='utf-8')


@unittest.skipUnless(shutil.which('javac') and shutil.which('java'), 'no JDK')
class MediaJvm(unittest.TestCase):
    def test_layouts(self):
        with tempfile.TemporaryDirectory() as d:
            c = subprocess.run(['javac', '-Xlint:all', '-Werror', '-encoding', 'UTF-8', '-d', d, str(MEDIA), str(TEST)], capture_output=True, text=True)
            self.assertEqual(c.returncode, 0, c.stderr)
            r = subprocess.run(['java', '-cp', d, 'dev.peanuts.folders.FrontendMediaJvmTest', d], capture_output=True, text=True, timeout=120)
            self.assertEqual(r.returncode, 0, r.stderr)
            self.assertEqual(r.stdout.strip(), 'ok')


class Wiring(unittest.TestCase):
    def test_no_android_and_no_network_in_the_matcher(self):
        src = read(MEDIA)
        self.assertNotIn('import android', src)
        for word in ('java.net', 'http', 'URL('):
            self.assertNotIn(word, src)

    def test_pictures_never_downloaded(self):
        src = read(JAVA / 'ui/GamePictures.java')
        for word in ('java.net', 'HttpURLConnection', 'URL('):
            self.assertNotIn(word, src)

    def test_folder_kind(self):
        kinds = read(JAVA / 'folders/FolderKinds.java')
        self.assertRegex(kinds, r'new FolderKind\("media", "Frontend pictures", "Frontend pictures", "picture",')
        self.assertIn('Arrays.asList(GAMES, ADDONS, BUILDS, SAVES, MEDIA, FRONTEND)', kinds)
        self.assertIn('PeanutsPrefs.mediaDirs(c)', kinds)
        lib = read(JAVA / 'ui/LibrarySettings.java')
        # a kind's request code may be past 70: the kinds are asked before the 60 to 70 range check
        self.assertLess(lib.index('FolderKinds.ofRequest(request)'), lib.index('if (request < REQ_KEYS || request > REQ_MOD_ZIP) return false;'))

    def test_scan_syncs_after_the_games_own_covers(self):
        lib = read(JAVA / 'ui/Library.java')
        scan = lib[lib.index('private void scan()'):lib.index('private void staleCheck()')]
        self.assertLess(scan.index('LibraryScanner.icon(a, x)'), scan.index('GamePictures.sync(a, t, list);'))
        self.assertLess(scan.index('GamePictures.sync(a, t, list);'), scan.index('CompanionPort.fetch()'))   # not behind the network

    def test_a_stand_in_is_never_kept_beside_a_nup(self):
        self.assertIn('NupIcon.keep(t.base.file, GamePictures.gameIcon(c, t.titleId))', read(JAVA / 'ui/LibraryScanner.java'))

    def test_game_options(self):
        src = read(JAVA / 'ui/GamePictures.java')
        self.assertIn('"Fetch from the frontend again"', src)
        self.assertIn('"From " + cf', src)
        # the player's own picture, "From the game" and "Remove" each stop the frontend's from replacing it
        self.assertRegex(src, r'setBanner\(a, id, in\);\s*mark\(from\(a, id, request == REQ_COVER \? "cover" : "banner"\), "own"\);')
        self.assertIn('mark(from(c, id, "cover"), "game");', src)
        self.assertIn('mark(from(a, id, "banner"), "none");', src)

    def test_settings_row_and_help(self):
        self.assertIn('r("Frontend pictures", "picture")', read(JAVA / 'ui/SettingsSections.java'))
        self.assertIn('put(m, "Frontend pictures",', read(JAVA / 'ui/SettingsHelp.java'))


if __name__ == '__main__':
    unittest.main()
