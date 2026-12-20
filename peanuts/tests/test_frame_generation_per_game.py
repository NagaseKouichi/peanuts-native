"""Frame generation on / off per game (#893): the game's own value, else Settings', at the start, on the game's page and in the in-game panel."""
from pathlib import Path
import unittest

SRC = Path(__file__).resolve().parents[2] / 'android/app/src/main/java/dev/nxnative/android'


def read(name):
    return (SRC / name).read_text(encoding='utf-8')


class FrameGenerationPerGame(unittest.TestCase):
    def test_game_value_else_settings(self):
        lsfg = read('Lsfg.java')
        self.assertIn('titleId == null ? on(c) : prefs(c).getBoolean(Prefs.gameKey("lsfg", titleId), on(c))', lsfg)
        self.assertIn('putBoolean(titleId == null ? "lsfg" : Prefs.gameKey("lsfg", titleId), v)', lsfg)
        self.assertIn('env.add("DM_LSFG=" + (on(c, titleId) ? 1 : 0));', lsfg, "the start takes the game's value")
        self.assertIn('boolean enabled = on(c, titleId);', lsfg, 'a change in the running game too')
        for k in ('multiplier', 'target', 'flow'):   # only on / off is per game
            self.assertIn('static int %s(Context c) {' % k, lsfg)

    def test_every_reader_names_the_game(self):
        game = read('GameActivity.java')
        self.assertIn('Lsfg.env(this, id, env);', game)
        self.assertIn('Lsfg.on(this, id)', game)
        self.assertIn('!Lsfg.on(act, titleId())', game)
        self.assertNotIn('Lsfg.on(this)', game)
        self.assertNotIn('Lsfg.on(act)', game)
        self.assertIn('Lsfg.rows(act, box, "", game(), () -> { Lsfg.push(act, game()); refresh(); });', read('SidePanel.java'))
        self.assertIn('null, () -> {});', read('MainActivity.java'), "Settings' dialog keeps the value for every game")
        page = read('GameSettings.java')
        self.assertIn('"Frame generation", null).toggle(a, Lsfg.on(a, id), (b, on) -> Lsfg.on(a, id, on))', page)

    def test_reset_forgets_it_and_extra_environment_wins(self):
        self.assertIn('"lsfg"', read('Prefs.java').split('GAME_SETTINGS')[1].split(';')[0], 'Reset to defaults forgets it')
        game = read('GameActivity.java')
        # the game's Extra environment lines (DM_LSFG=0 / 1) come after the settings' lines, so they still win at its start
        self.assertLess(game.index('String gpuNote = settingsEnv(id, pack, env);'), game.index('env.addAll(user);'))


if __name__ == '__main__':
    unittest.main()
