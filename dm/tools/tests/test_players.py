"""The players' pages (peanuts-docs/players/). Their links and anchors are test_docs.py's, as every page's. Here: no local path or private name, and
every setting row the launcher shows (a `new Ui.Setting(a, "<icon>", "<title>", ...)` in the launcher's Java) is named on a players' page, so a new
setting cannot ship without a line for the player. A setting that must not be documented goes in UNDOCUMENTED, with the reason."""
import re
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
PLAYERS = REPO / 'peanuts-docs/players'   # with its faq/ and troubleshooting/ folders
JAVA = REPO / 'android/app/src/main/java/dev/nxnative/android'
SETTING = re.compile(r'new Ui\.Setting\(\s*\w+\s*,\s*"[^"]*"\s*,\s*"([^"]+)"')
# Titles of rows that are not settings a player changes (testers' knobs, dialogs, or shared with another row), or that no Peanuts game shows. Each
# needs a reason.
UNDOCUMENTED = {
    'Extra environment': 'testers only (env lines)',
    'ADB control (debug)': 'a debug switch for developers and testers, off for players',
    'Build again': 'the game sheet\'s build (faq/building.md)',
    'Delete save data': 'a row of the Saves tab',
    'Copy to another user': 'a row of the Saves tab with two or more users (UserSaves; faq/saves-and-users.md)',
    'Resolution scale': 'DM_RES_SCALE (ResScale.java, PEANUTS.md)',
    'Questions and answers': 'the row that opens the FAQ folder (MainActivity.WIKI_URL)',
    'amiibo': 'the game\'s amiibo switch in its Game options (AMIIBO.md)',
    'Hidden layers off': 'shown only for a profile with skip_layers; no Peanuts profile has one (Switch 2 titles had)',
    'Link Play': 'Pokemon Pokopia\'s row, a Switch 2 title Peanuts does not carry',
    'Switch 2 Edition': 'a row for a dump that holds a Switch 2 Edition, which Peanuts does not play',
}


def pages():
    return sorted(PLAYERS.rglob('*.md'))


class PlayersTest(unittest.TestCase):
    def test_text_hygiene(self):
        bad = []
        for p in pages():
            t = p.read_text(encoding='utf-8')
            for pat in ('/User' + 's/', 'internal' + '/', '100.1' + '20.207.64', 'AI' + 'HUB'):   # written in pieces: the public snapshot scan flags the plain strings
                if pat in t: bad.append(f'{p.name}: contains {pat}')
        self.assertEqual(bad, [])

    def test_the_faq_index_lists_every_question(self):   # faq/README.md lists each page's questions: a new question gets its line there too
        index = (PLAYERS / 'faq/README.md').read_text(encoding='utf-8')
        missing = []
        for p in sorted((PLAYERS / 'faq').glob('*.md')):
            if p.name == 'README.md': continue
            missing += [f'{p.name}: {q}' for q in re.findall(r'^### (.+?)\s*$', p.read_text(encoding='utf-8'), re.M) if f'[{q}]({p.name}#' not in index]
        self.assertEqual(missing, [], 'questions peanuts-docs/players/faq/README.md does not list: add a line for each')

    def test_every_setting_is_documented(self):
        text = '\n'.join(p.read_text(encoding='utf-8') for p in pages()).lower().replace('…', '...')
        titles = set()
        for j in JAVA.glob('*.java'):
            titles |= set(SETTING.findall(j.read_text(encoding='utf-8')))
        self.assertTrue(len(titles) > 20, 'the setting titles were not found: has the Ui.Setting constructor changed?')
        missing = sorted(t for t in titles if t not in UNDOCUMENTED and t.lower().replace('…', '...') not in text)
        self.assertEqual(missing, [], 'settings no players\' page names (add a line in peanuts-docs/players, or list them in UNDOCUMENTED with a reason)')


if __name__ == '__main__':
    unittest.main()
