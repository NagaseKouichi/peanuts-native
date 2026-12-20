"""PEANUTS: DM_VK_BAR_SPLIT=1 (a game option) is DM_VK_BAR_KEEP=0 in the game's environment: GameActivity.settingsEnv adds it after the option lines, and the game's start
takes settingsEnv before the user's lines, so a DM_VK_BAR_KEEP line of theirs wins."""
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
ACT = REPO / 'android/app/src/main/java/dev/nxnative/android/GameActivity.java'
LINE = 'if (env.contains("DM_VK_BAR_SPLIT=1")) env.add("DM_VK_BAR_KEEP=0");'


class BarSplit(unittest.TestCase):
    def test_settings_env_adds_it_after_the_option_lines(self):
        s = ACT.read_text(encoding='utf-8')
        body = s[s.index('private String settingsEnv('):]
        self.assertLess(body.index('prof.optionsEnv('), body.index(LINE))
        self.assertLess(body.index(LINE), body.index('fpsModeAtStart = onScreen('), 'the line is inside settingsEnv')


if __name__ == '__main__':
    unittest.main()
