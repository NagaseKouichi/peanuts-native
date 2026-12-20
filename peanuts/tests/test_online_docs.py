"""Peanuts Online's docs: its own README (peanuts-docs/multiplayer/online/README.md) with the credit line at its end, the players' index
pointing to it, and the README's labels being the app's own words (dev.peanuts.online and the quick menu's Players tab)."""
import re
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
README = REPO / 'peanuts-docs/multiplayer/online/README.md'
JAVA = REPO / 'android/app/src/main/java/dev/peanuts'


def read(p): return p.read_text(encoding='utf-8')


class Docs(unittest.TestCase):
    def test_readme_ends_with_the_credit(self):
        self.assertTrue(read(README).rstrip().endswith('Peanuts Online was designed and built by [davdxpx](https://github.com/davdxpx).'))

    def test_labels_are_the_apps(self):
        app = ''.join(read(p) for p in sorted((JAVA / 'online').glob('*.java'))) + read(JAVA / 'ingame/PlayersTab.java') + \
            read(JAVA / 'ingame/OnlineCard.java')
        for label in re.findall(r'\*\*([^*]+)\*\*', read(README)):
            self.assertNotIn('\n', label, f'"{label}" is broken over two lines')
            self.assertIn(label.rstrip('.'), app, f'"{label}" is not a label of the app')

    def test_no_address_written_out(self):
        self.assertIsNone(re.search(r'(^|[^0-9.])(\d{1,3}\.){3}\d{1,3}([^0-9.]|$)', read(README)))

    def test_links_lead_somewhere(self):
        for target in re.findall(r'\]\((?!https?://)([^)#]+)', read(README)):
            self.assertTrue((README.parent / target).resolve().exists(), f'{target} does not exist')

    def test_players_pages_point_to_it(self):
        self.assertIn('(../multiplayer/online/README.md)', read(REPO / 'peanuts-docs/players/README.md'))


if __name__ == '__main__':
    unittest.main()
