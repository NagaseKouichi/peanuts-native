"""Build › Game files: the three cards are as tall as the tallest of them, not as the screen.

On a wide page the Base, Update and DLC cards stand in one row, each as tall as the row (MATCH_PARENT), with a weighted gap that puts a card's action at its
bottom. The page's ScrollView fills its viewport (Ui.page), so a page shorter than the screen (a tablet held upright) is measured again at the screen's
height, and the row is offered what is left of it (AT_MOST). A plain View takes all an AT_MOST measure offers (View.getDefaultSize), so the gap, measured
as it wraps before the weights are shared, made its card as tall as the screen and the sections under the row left it. A Space takes nothing it is not given
(Space.getDefaultSize2), so the row is as tall as its tallest card again and the gap gets only the height the row leaves."""
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
SHEET = REPO / 'android/app/src/main/java/dev/peanuts/ui/GameSheet.java'


def method(src, signature):
    """The body of the method whose declaration contains signature (up to the closing brace at four spaces)"""
    i = src.index(signature)
    j = src.index('\n    }\n', i)
    return src[i:j]


class FileCard(unittest.TestCase):
    def setUp(self):
        self.src = SHEET.read_text(encoding='utf-8')
        self.card = method(self.src, 'private View fileCard(')

    def test_gap_is_a_space(self):
        self.assertIn('c.addView(new android.widget.Space(a), new LinearLayout.LayoutParams(1, 0, 1));', self.card, 'the gap over the action takes no height of its own')
        self.assertNotIn('PUi.spacer(', self.card, 'a View as the gap takes the whole screen in an AT_MOST measure')
        self.assertNotIn('new View(a)', self.card)

    def test_cards_share_the_row_height(self):
        place = method(self.src, 'private void place(')
        self.assertIn('new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 1)', place, 'each card as tall as the row, so the actions line up')


if __name__ == '__main__':
    unittest.main()
