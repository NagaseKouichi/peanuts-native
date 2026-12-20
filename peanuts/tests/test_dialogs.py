"""Every dialog of the app is one component (dev.peanuts.ui.Sheet): the same panel, the same spacing, the same controller handling.

Sheet extends Android's AlertDialog.Builder, so a dialog keeps every behaviour of it (its list, its buttons, getButton before show); it lays the
dialog out by fixed rules: one side edge for the title, the text, the rows, a list's items and the buttons' words; the title as the panel's own
heading; the message and the dialog's own view as one column that scrolls; a gap between groups, a smaller one under a heading and over a helper
text; rows of a list without a gap. The source checks say that no dialog is built any other way, that the shared helpers (Ui and PUi's sheet,
explain and confirmDanger) and the slider dialogs go through it, and that a title or message that changes while the dialog shows changes in
Sheet's own views."""
import re
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
SRC = REPO / 'android/app/src'
JAVA = SRC / 'main/java'
UI = JAVA / 'dev/peanuts/ui'
NX = JAVA / 'dev/nxnative/android'


def read(p):
    return Path(p).read_text(encoding='utf-8')


def sources():
    return {p: read(p) for p in SRC.glob('*/java/**/*.java')}   # every source set: main, ondevice, the tests


class OneComponent(unittest.TestCase):
    def test_no_other_builder(self):
        for p, s in sources().items():
            if p.name in ('Sheet.java', 'PlayersTab.java'):   # the in-game Players tab compiles on its own (test_local_players), without the app's resources that Sheet uses
                continue
            for bad in ('new AlertDialog.Builder(', 'new android.app.AlertDialog.Builder(', 'new PadFocus.Builder('):
                self.assertNotIn(bad, s, f'{p.relative_to(SRC)}: a dialog built without Sheet ({bad})')

    def test_padfocus_builder_gone(self):
        pf = read(NX / 'PadFocus.java')
        self.assertNotIn('class Builder', pf, "the controller handling is Sheet's now")
        self.assertIn('public static Drawable frame(Context c)', pf, "Sheet puts the focus frame on a choice list")

    def test_controller(self):
        s = read(UI / 'Sheet.java')
        self.assertIn('public class Sheet extends AlertDialog.Builder', s)
        self.assertIn('k != KeyEvent.KEYCODE_BUTTON_B', s, 'B is Back')
        self.assertIn('d.onBackPressed();   // as Back: a dialog that is not cancelable stays', s)
        self.assertIn('dev.nxnative.android.PadFocus.watch(w)', s, 'the focus frame shows')
        self.assertIn('l.setSelector(dev.nxnative.android.PadFocus.frame(d.getContext()))', s, 'a choice list shows its selection')
        self.assertIn('Feel.dialog(d);', s, 'a choice picked in the list clicks')
        self.assertIn('super.setPositiveButton(s, Feel.confirm(l))', s, 'a confirm button clicks')
        self.assertIn('own != null && own.onKey(di, k, e)', s, "a key listener set on the builder still runs first")


class Spacing(unittest.TestCase):
    def test_rules(self):
        s = read(UI / 'Sheet.java')
        self.assertIn('public static final int SIDE = 24, TOP = 24, TITLE_GAP = 12, GROUP = 20, LABEL = 6, NOTE = 6, BOTTOM = 8, BOTTOM_ALONE = 24;', s)
        self.assertIn('t.setPadding(dp(c, SIDE), dp(c, TOP), dp(c, SIDE)', s, 'the title on the side edge, the top room above it')
        self.assertIn('body.setPadding(dp(c, SIDE), dp(c, hasTitle ? 4 : TOP), dp(c, SIDE), dp(c, buttons ? BOTTOM : BOTTOM_ALONE))', s,
                      'the column on the same edge, the room under it for the buttons or the panel')
        self.assertIn('setPadding(dp(c, SIDE - 8), dp(c, 4), dp(c, SIDE - 8), dp(c, 12))', s, "the buttons' words on the edge (8 dp inside each button)")
        self.assertIn('public <V extends View> V group(V v) { return add(v, GROUP); }', s)
        self.assertIn('public <V extends View> V under(V v) { return add(v, LABEL); }', s)
        self.assertIn('return add(t, NOTE);', s, 'a helper text under what it explains')
        self.assertIn('return add(v, list ? 0 : GROUP);', s, 'rows of a list follow each other without a gap')
        self.assertIn('lp.leftMargin = -v.getPaddingLeft();', s, "a row's inner room reaches into the panel's side room")

    def test_message_in_the_column(self):
        s = read(UI / 'Sheet.java')
        self.assertIn('if (message != null) laid[1] = body.text(message);', s, 'a message is the first paragraph of the column')
        self.assertIn('if (message != null && (list || scrolls)) super.setMessage(message);', s, "with a list Android's message stays (the list does not show)")

    def test_slider(self):
        s = read(UI / 'Sheet.java')
        self.assertIn('lp.leftMargin = -bar.getPaddingLeft();', s, "the track's ends on the text's edges")
        self.assertIn('value.setTextColor(attr(c, android.R.attr.colorAccent));', s, 'the step in the accent at the end of the line')
        self.assertIn('bar.setStateDescription(names[index]);', s, 'TalkBack says the step')
        self.assertIn('setClipChildren(false);', s, "the thumb is not cut at the track's ends")

    def test_theme_colours(self):
        s = read(UI / 'Sheet.java')
        self.assertIn('attr(c, android.R.attr.textColorPrimary)', s, "the dialog theme's own text colour: the launcher's or the game's")
        self.assertIn('attr(getContext(), android.R.attr.textColorSecondary)', s)


class Helpers(unittest.TestCase):
    def test_sheet_explain(self):
        for p, pre in ((NX / 'Ui.java', 'dev.peanuts.ui.'), (UI / 'PUi.java', '')):
            s = read(p)
            self.assertIn(f'return new {pre}Sheet(a).setTitle(title).setView(content);', s, p.name)
            self.assertIn("if (content instanceof ViewGroup) content.setPadding(0, 0, 0, 0);", s, f"{p.name}: the column's room is the sheet's, a lone field keeps its own")
            self.assertIn(f'box.add(details(a, detail), {pre}Sheet.LABEL);', s, p.name)
            self.assertNotIn('new ScrollView(a)', s.split('// ---- Dialogs ----')[1], f'{p.name}: the scroll is the sheet\'s')

    def test_sliders(self):
        for name in ('StepSlider.java', 'DrsSlider.java'):
            s = read(NX / name)
            self.assertIn('dev.peanuts.ui.Sheet.slider(c, null, ', s, name)
            self.assertIn('dev.peanuts.ui.Sheet.title(dlg[0], ', s, f'{name}: the title says the step as before')
            self.assertNotIn('box.setPadding(', s, name)

    def test_live_title_and_message(self):
        self.assertIn('Sheet.title(dialog, PUi.joined("Versions", gameName));', read(UI / 'CompanionVersions.java'))
        self.assertIn('Sheet.title(d, on ? "Downloading build kits" : "Build kits");', read(UI / 'KitsUi.java'))
        self.assertIn('Sheet.message(d, no + " Press another button, or Back to cancel.");', read(UI / 'QuickButton.java'))
        for p, s in sources().items():
            if p.name == 'Sheet.java':
                continue
            for m in re.finditer(r'\b(d|dialog|dlg\[0\])\.set(Title|Message)\(', s):
                self.fail(f'{p.relative_to(SRC)}: {m.group(0)} changes a view Sheet hid; use Sheet.title / Sheet.message')


if __name__ == '__main__':
    unittest.main()
