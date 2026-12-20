"""The cheat loader of a game's page (SPEC-mod-menu.md, Package B: dev.peanuts.mods.CheatFile, CheatImport, CheatSources, the launcher's ModCheats): the JVM
part (android/app/src/jvmtest's CheatLoaderJvmTest; skipped without a JDK) reads a made-up cheat file of a cheat site's shape, the import's layouts and its
choice of build, the sources and the merged file. PEANUTS_CHEATS_REAL=<file> also reads a real cheat file as a smoke test (it is never part of the
repository). Then the sources: the gate that only a profile's games took cheats is gone, a start merges through CheatSources, and the text the player reads
(CheatFile.describe) keeps UI-RULES.md."""
import os
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
APP = REPO / 'android/app/src'
MODS = APP / 'main/java/dev/peanuts/mods'
LAUNCHER = APP / 'main/java/dev/nxnative/android'
TEST = APP / 'jvmtest/java/dev/peanuts/mods/CheatLoaderJvmTest.java'
CORE = [MODS / 'CheatFile.java', MODS / 'CheatImport.java', MODS / 'CheatSources.java', MODS / 'CheatStatus.java', MODS / 'CheatValues.java',
        MODS / 'MncfBuild.java', MODS / 'MncfConvert.java', MODS / 'MncfMain.java', MODS / 'MncfWords.java']
MISTEL = REPO / 'dm/third_party/mistel/java'   # Mistel's MIT library, shipped unchanged (test_mncf_vendor.py): the check data beside each file


def compile_mistel(out):
    """Mistel's library into out (its own code: its warnings are Mistel's to fix, so not -Werror here)"""
    subprocess.run(['javac', '-nowarn', '-encoding', 'UTF-8', '-d', str(out), *map(str, sorted(MISTEL.rglob('*.java')))], check=True, capture_output=True, text=True)
UI_FILES = [MODS / 'CheatPick.java', LAUNCHER / 'CheatsBridge.java', MODS / 'CheatsPage.java', MODS / 'CheatImportUi.java',
            MODS / 'ModsTab.java', LAUNCHER / 'ModsPanel.java']   # the words the player reads


@unittest.skipUnless(shutil.which('javac') and shutil.which('java'), 'needs a JDK')
class Jvm(unittest.TestCase):
    def test_cheat_loader(self):
        with tempfile.TemporaryDirectory() as t:
            d = Path(t)
            compile_mistel(d / 'classes')
            r = subprocess.run(['javac', '-Xlint:all', '-Werror', '-encoding', 'UTF-8', '-cp', str(d / 'classes'), '-d', str(d / 'classes'), *map(str, CORE), str(TEST)],
                               capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr)
            (d / 'work').mkdir()
            args = ['java', '-cp', str(d / 'classes'), 'dev.peanuts.mods.CheatLoaderJvmTest', str(d / 'work')]
            real = os.environ.get('PEANUTS_CHEATS_REAL')
            if real:
                args.append(real)
            r = subprocess.run(args, capture_output=True, text=True, encoding='utf-8')
            self.assertEqual(r.returncode, 0, r.stderr)
            self.assertEqual(r.stdout.strip(), 'ok')
            if real:
                print(r.stderr)


class Sources(unittest.TestCase):
    def test_every_game_takes_cheats(self):
        prefs = (LAUNCHER / 'Prefs.java').read_text(encoding='utf-8')
        self.assertRegex(prefs, r'static boolean cheatsGame\(String titleId\) \{ return true; \}\s+// PEANUTS')

    def test_the_cheat_rows_read_the_sources(self):
        ui = (LAUNCHER / 'CheatsUi.java').read_text(encoding='utf-8')
        self.assertRegex(ui, r'add\.accept\(CheatsBridge\.filesRow\(a, g, again\)\);\s+// PEANUTS')
        lib = (APP / 'main/java/dev/peanuts/ui/LibrarySettings.java').read_text(encoding='utf-8')
        self.assertIn('dev.nxnative.android.CheatsBridge.result(a, request, result, data)', lib, "the sheet's pickers come back through LibrarySettings.result")
        mc = (LAUNCHER / 'ModCheats.java').read_text(encoding='utf-8')
        self.assertIn('CheatSources.migrate(', mc, "upstream's imported/ files become sources")
        bridge = (LAUNCHER / 'CheatsBridge.java').read_text(encoding='utf-8')
        self.assertIn('Icons.tile(row.tile, "folder")', bridge, "the Cheat files row's tile is the Peanuts folder icon, no emoji")

    def test_the_page_replaces_the_rows(self):   # Part D
        prefs = (LAUNCHER / 'Prefs.java').read_text(encoding='utf-8')
        self.assertIn('CheatsBridge.wanted(c, titleId', prefs, 'a start passes cheats when a source is on')
        settings = (LAUNCHER / 'GameSettings.java').read_text(encoding='utf-8')
        self.assertNotRegex(settings, r'(?m)^\s*if \(Prefs\.cheatsGame\(id\)\) CheatsUi\.rows', 'the Game tab has the page row, not the cheat rows (only the comment says what it was)')
        self.assertIn('dev.peanuts.mods.CheatsPage.entry(', settings)
        self.assertIn('dev.peanuts.mods.CheatsPage.build(', settings)
        self.assertIn('dev.peanuts.mods.CheatsPage.stepTab(', settings)
        page = (MODS / 'CheatsPage.java').read_text(encoding='utf-8')
        self.assertIn('stick(content, top);', page, "the page's top stays while the rest scrolls under it (the canvas)")
        lib = (APP / 'main/java/dev/peanuts/ui/LibrarySettings.java').read_text(encoding='utf-8')
        self.assertLess(lib.index('CheatImportUi.result('), lib.index('CheatsBridge.result('), "the page's Add is asked before the rows' sheet (the same request codes)")

    def test_the_panel_has_a_mods_tab(self):   # Part E
        panel = (LAUNCHER / 'SidePanel.java').read_text(encoding='utf-8')
        for call in ('ModsPanel.opening(', 'ModsPanel.build(', 'ModsPanel.padKey(', 'ModsPanel.shows()', 'ModsPanel.afterLayout('):
            self.assertRegex(panel, re.escape(call) + r'.*// PEANUTS', f'SidePanel: the marked hook {call}')
        self.assertRegex(panel, r'static String\[\] TAB_NAMES = .*// PEANUTS')
        self.assertRegex(panel, r'static int TAB_PERF = 0, TAB_DISPLAY = 1, TAB_CONTROLS = 2, TAB_GENERAL = 3;\s+// PEANUTS')
        self.assertRegex(panel, r'if \(!ModsPanel\.shows\(\)\) cheatRows\(\);', "General keeps upstream's cheat switches only without the Mods tab")
        mp = (LAUNCHER / 'ModsPanel.java').read_text(encoding='utf-8')
        self.assertRegex(mp, r'if \(shows\) names\.add\(CHEATS\);\s+if \(mods\) names\.add\(MODS\);\s+'
                             r'(?:if \(dev\.peanuts\.amiibo\.AmiiboTab\.wanted\(a, titleId\)\) names\.add\(dev\.peanuts\.amiibo\.AmiiboTab\.NAME\);[^\n]*\s+)?'
                             r'(?:if \((?:dev\.peanuts\.local\.LocalStart\.on\(\) \|\| )?dev\.peanuts\.Bridge\.localRoomSafe\(\)\.present(?: \|\| dev\.peanuts\.play\.PlayMode\.online\(\)\.offered\(\))?\) names\.add\(PLAYERS\);[^\n]*\s+)?'
                             r'names\.add\("Controls"\);',
                         'the quick menu: Cheats, then Mods, before Controls (the canvas page "In-game menus"); the amiibo tab (#582) and Peanuts Local\'s Players between Mods and Controls')
        bridge = (LAUNCHER / 'CheatsBridge.java').read_text(encoding='utf-8')
        for call in ('Native.cheatStatus()', 'Native.cheatsReload()', 'Native.cheatSet('):
            self.assertIn(call, bridge, f'the tab reaches {call} through CheatsBridge (Native is package-private)')
        tab = (MODS / 'ModsTab.java').read_text(encoding='utf-8')
        self.assertIn('CheatStatus.parse(CheatsBridge.status())', tab, "the chips come from the host's status")
        self.assertIn('R.style.Theme_Banana_Dialog', tab, "the tab's dialogs are the app's sheet, also in the game's process")
        self.assertIn('dev.peanuts.ui.Sheet.Body box = new dev.peanuts.ui.Sheet.Body(c);', tab, "the details' text starts under the sheet's title, in the sheet's column")
        sections = (APP / 'main/java/dev/peanuts/ui/SettingsSections.java').read_text(encoding='utf-8')
        app = sections[sections.index('new Section("app"'):sections.index('new Section("help"')]
        controls = sections[sections.index('new Section("controls"'):sections.index('new Section("screens"')]
        self.assertIn('new Group("In-game panel", r("Mods tab", "mods"))', app, 'Settings › App › In-game panel has the Mods tab row')
        self.assertNotIn('Mods tab', controls, "Settings › Controls is the controller's: buttons, touch and the controller")

    def test_a_value_cheat_has_a_number(self):   # Part F
        mc = (LAUNCHER / 'ModCheats.java').read_text(encoding='utf-8')
        self.assertIn('CheatSources.merge(blocks(s, folder, build, mods, -1), dev.peanuts.mods.CheatValues.read(folder))', mc, 'a start writes the kept numbers')
        tab = (MODS / 'ModsTab.java').read_text(encoding='utf-8')
        self.assertRegex(tab, r'public View focusSearch\(int direction\)', "the field steps on SidePanel's left / right (its focusSearch)")
        self.assertIn('CheatValues.plain(b.cheat)', tab, 'only a Value cheat with a plain number has the field; a code cheat keeps its words')
        self.assertIn('CheatsBridge.reload()', tab, 'the host reads the merged file again after a new number')
        self.assertIn('setNeutralButton("Reset"', tab, "the details give the file's own number back")
        self.assertIn('"File: " + b.cheat.value()', tab, "a set number is marked with the file's own beside it")

    def test_the_start_merges_the_sources(self):
        mc = (LAUNCHER / 'ModCheats.java').read_text(encoding='utf-8')
        self.assertIn('CheatSources.merge(', mc)

    def test_ui_text_rules(self):
        for f in UI_FILES + CORE:
            src = f.read_text(encoding='utf-8')
            strings = re.findall(r'"((?:[^"\\]|\\.)*)"', src)
            for s in strings:
                for bad, what in (('\u2014', 'an em dash'), ('\u2013', 'an en dash'), ('\u00b7', 'a middle dot'), (' \u2022 ', 'a bullet')):
                    self.assertNotIn(bad, s, f'{f.name}: {what} in "{s}"')
                self.assertFalse(re.search('[\U0001F300-\U0001FAFF\u2600-\u27bf]', s), f'{f.name}: an emoji in "{s}"')
                if f in UI_FILES and ' ' in s and not s.startswith('(?'):
                    self.assertNotIn('!', s, f'{f.name}: an exclamation mark in "{s}"')


if __name__ == '__main__':
    unittest.main()
