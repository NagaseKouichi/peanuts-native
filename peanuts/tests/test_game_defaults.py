"""dm/games/game.py KEY_DEFAULTS: a profile may leave out mem_stack and app_pool when it uses the default (peanuts-docs/project/ARCHITECTURE.md P2); a row it has
still wins, and any other missing key is still an error."""
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / 'dm/games'))
import game  # noqa: E402


class GameDefaults(unittest.TestCase):
    def profile(self, d, rows):
        g = Path(d, '0100ABCD00010000'); g.mkdir(); (g / 'game.tsv').write_text(rows)
        return game.Game(g)

    def test_defaults_and_overrides(self):
        with tempfile.TemporaryDirectory() as d:
            g = self.profile(d, 'title_id\t0100ABCD00010000\napp_pool\t0x40000000\n')
            self.assertEqual(g.int('mem_stack'), 0x10000000)   # left out: the default
            self.assertEqual(g.int('app_pool'), 0x40000000)    # stated: the profile's
            with self.assertRaises(KeyError): g.get('mem_reserve')   # no default for the rest

    def test_defaults_match_most_profiles(self):
        # the defaults are the values most profiles state (a profile that omits the row gets what they have)
        from collections import Counter
        for k, v in game.KEY_DEFAULTS.items():
            c = Counter(game.Game(t.parent).get(k) for t in (REPO / 'dm/games').glob('*/game.tsv'))
            self.assertEqual(int(c.most_common(1)[0][0], 0), int(v, 0), k)


if __name__ == '__main__':
    unittest.main()
