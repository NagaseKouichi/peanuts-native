"""Home's five views (dev.peanuts.ui.HomeViews; on the JVM with android/app/src/jvmtest's HomeViewsJvmTest, skipped without a JDK): Grid, Row, Compact,
Carousel and Covers, the View button and Settings › App › Look › Home view, the dock on a phone held upright, the one-screen rule (Row and Carousel
take the chosen game's facts to its cover when no bottom screen shows its card), the strip's keys and swipes, the covers' marks and the NO SUPPORT tape.
The checks below read the sources: what must stay wired for the views to work."""
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
UI = REPO / 'android/app/src/main/java/dev/peanuts/ui'
TEST = REPO / 'android/app/src/jvmtest/java/dev/peanuts/ui/HomeViewsJvmTest.java'
LEDGER = REPO / 'android/app/src/main/java/dev/peanuts/launch/PlayLedger.java'


def method(src, signature):
    """The body of the method whose declaration contains signature (up to the closing brace at four spaces)"""
    i = src.index(signature)
    j = src.index('\n    }\n', i)
    return src[i:j]


@unittest.skipUnless(shutil.which('javac') and shutil.which('java'), 'no JDK')
class Rules(unittest.TestCase):
    def test_jvm(self):
        with tempfile.TemporaryDirectory(prefix='homeviews_') as t:
            subprocess.run(['javac', '-encoding', 'UTF-8', '-Xlint:all', '-Werror', '-d', t, str(UI / 'HomeViews.java'), str(LEDGER), str(TEST)], check=True)
            r = subprocess.run(['java', '-cp', t, 'dev.peanuts.ui.HomeViewsJvmTest'], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertRegex(r.stdout, r'^ok \d+')


class Library(unittest.TestCase):
    def setUp(self):
        self.src = (UI / 'Library.java').read_text(encoding='utf-8')
        self.render = method(self.src, 'private void render() {')

    def test_views_drawn(self):
        r = self.render
        self.assertIn('view = HomeViews.of(PeanutsPrefs.homeView(a));', r)
        self.assertIn('dual = BottomScreen.twoScreens(a);', r, 'the one-screen rule asks the bottom screen')
        self.assertIn('else if (HomeViews.shelf(view)) shelf(show);', r)
        self.assertIn('lazyGrid(show.size(), cols, 10, PUi.GAP, 48, i -> compactCell(show.get(i)));', r)
        self.assertIn('lazyGrid(show.size(), cols, named ? 16 : gap, gap, cell, i -> coverCell(show.get(i), cell, named));', r, 'Grid and Covers build their rows as they come near (LazyGrid)')
        self.assertIn('boolean named = view != HomeViews.COVERS;', r, 'Covers carries no names')
        self.assertIn('if (show.isEmpty() && !find.isEmpty()) noHit();', r, 'Find with no game: a sentence and Clear')
        self.assertLess(r.index('if (filter == BUILDING) {'), r.index('else if (HomeViews.shelf(view)) shelf(show);'), 'the Building tab keeps its cards in every view')

    def test_signature_follows_the_view(self):
        sig = method(self.src, 'private String signature(')
        self.assertIn('.append(view).append(dual).append(docked())', sig, 'a new view, a bottom screen that went, a turn of the phone: drawn again')

    def test_one_screen_rule(self):
        facts = method(self.src, 'private void fillFacts(Cover k) {')
        self.assertIn('if (dual) return;   // the bottom screen\'s card has the rest', facts)
        self.assertLess(facts.index('if (dual) return;'), facts.index('TextView pt = playText(e);'), 'the play time and the buttons only on one screen')
        self.assertIn('static void screensChanged() {', self.src)
        bs = (UI / 'BottomScreen.java').read_text(encoding='utf-8')
        self.assertIn('static boolean twoScreens(Activity a) {', bs)
        self.assertGreaterEqual(bs.count('screensChanged();'), 4, 'the setting, a display that came, went or turned off, a game on the screen')

    def test_strip(self):
        shelf = (UI / 'HomeShelf.java').read_text(encoding='utf-8')
        self.assertIn('HomeViews.settle(pos, v, covers.size())', shelf, 'a swipe settles on a game, never past the ends')
        self.assertIn('getParent().requestDisallowInterceptTouchEvent(true);', shelf, 'a sideways drag is the strip\'s, not the page\'s')
        self.assertIn('case KeyEvent.KEYCODE_DPAD_LEFT:', shelf)
        self.assertIn('ACTION_SCROLL_FORWARD', shelf, 'TalkBack scrolls it')
        self.assertIn('setDescendantFocusability(FOCUS_BLOCK_DESCENDANTS);', shelf, 'one focus stop for a controller')
        lib = method(self.src, 'private void shelf(List<Row> show) {')
        self.assertIn('sh.setFocusedByDefault(true);', lib)
        self.assertIn('return shoulders.onKey(v, code, ev);', lib, 'L and R still switch the tabs')

    def test_buttons_and_dock(self):
        tools = method(self.src, 'private void tools(List<Row> rows, boolean any) {')
        self.assertIn('canBuildAll = any && offersBuildAll(rows)', tools)
        self.assertIn('headerTools.show(a, find, view, HomeViews.tools(any && !docked, several, !find.isEmpty(), canBuildAll));', tools,
                      "no library buttons in the bar without games, nor on a phone upright (the dock's then)")
        self.assertIn('dockTools.show(a, find, view, HomeViews.tools(true, several, !find.isEmpty(), canBuildAll));', tools)
        show = method(self.src, 'void show(Activity a, String findText, int homeView, boolean[] on) {')
        self.assertIn('for (int i = 0; i < all.length; i++) all[i].setVisibility(on[i] ? View.VISIBLE : View.GONE);', show, 'HomeViews.tools says which show')
        self.assertIn('if (!dock) findCaption.setVisibility(findText.isEmpty() ? View.GONE : View.VISIBLE);', show, "the bar: Find's words beside its icon while it filters")
        self.assertIn('column.setMinimumWidth(PUi.dp(a, HEADER_CELL));', self.src, "the dock's buttons in a cell of one width, so the gaps look the same")
        self.assertIn('d.shown(docked && any);', tools)
        main = (REPO / 'android/app/src/main/java/dev/nxnative/android/MainActivity.java').read_text(encoding='utf-8')
        self.assertIn('LinearLayout trailing = dev.peanuts.ui.Library.headerTools(this);', main, 'the hook in buildHome')
        self.assertIn('headerButtons(trailing);', main, 'FAQ, Settings and the user playing now in the same bar')

    def test_one_bar(self):
        """Home's buttons at the top right are one bar (HomeBar), not a row of squares in wide cells: a button with nothing to do leaves no gap, and each
        button is a focus stop of its own"""
        bar = (UI / 'HomeBar.java').read_text(encoding='utf-8')
        self.assertIn('setShowDividers(SHOW_DIVIDER_MIDDLE);', bar, 'LinearLayout draws no divider at a gone child: no gap where a button went')
        self.assertIn('setDividerDrawable(line);', bar, 'a thin line between every two buttons')
        self.assertIn('ThemeParts.surface(c, ThemeParts.Part.PILL, PUi.col(c, R.color.bn_tint), PUi.dp(c, 999), 0, 0)', bar, "the theme's pill, in the squares' tint")
        self.assertIn('ThemeParts.pressable(c, ThemeParts.Part.BUTTON, Color.TRANSPARENT', bar, "each button presses in the theme's look")
        item = bar[bar.index('Item(Context c, View content'):bar.index('/** Its icon or face')]
        self.assertIn('setFocusable(true);', item, 'a focus stop for a controller')
        self.assertIn('setContentDescription(description);', item, 'TalkBack reads what an icon does')
        self.assertIn('if (has && !v.isInTouchMode()) say(v);', item, 'the button a controller reaches says its name')
        self.assertIn('HomeDock.toast((FrameLayout) f, v, ((Item) v).name, false);', bar, 'its name, not read twice by TalkBack')
        lib = method(self.src, 'public static LinearLayout headerTools(Activity a) {')
        self.assertIn('HomeBar bar = new HomeBar(a);', lib)
        self.assertLess(lib.index('headerTools.find, headerTools.sort, headerTools.view, headerTools.buildAll'), lib.index('bar.addView(UpdateHint.button(a));'))
        main = (REPO / 'android/app/src/main/java/dev/nxnative/android/MainActivity.java').read_text(encoding='utf-8')
        buttons = main[main.index('private void headerButtons(LinearLayout bar) {'):main.index('// PEANUTS end', main.index('private void headerButtons(LinearLayout bar) {'))]
        order = [buttons.index(w) for w in ('"FAQ"', '"Settings"', 'ProfileButton.make(this')]
        self.assertEqual(order, sorted(order), 'Find, Sort, View, Build all, the update, then FAQ, Settings and the user playing now')
        self.assertNotIn('HEADER_GAP', main + self.src, 'no margins to keep in step: the bar spaces its buttons')
        update = (UI / 'UpdateHint.java').read_text(encoding='utf-8')
        self.assertIn('HomeBar.Item b = HomeBar.item(a, R.drawable.ic_build, "Update"', update)
        dock = (UI / 'HomeDock.java').read_text(encoding='utf-8')
        self.assertIn('HomeBar.lines(bar, 14);', dock, "the phone's dock: the same capsule with a line between two buttons")
        tool = method(self.src, 'private static View tool(Activity a, boolean dock, int icon, String label, String description, View.OnClickListener l) {')
        self.assertIn('ThemeParts.pressable(a, ThemeParts.Part.BUTTON, Color.TRANSPARENT', tool, "the dock's buttons have no squares of their own")
        pill = method(self.src, 'private View continuePill(Row r) {')
        self.assertIn('ThemeParts.pressable(a, ThemeParts.Part.PILL, PUi.col(a, R.color.bn_tint)', pill, "Continue is the theme's pill, as the bar")
        self.assertIn('Math.max(220, widthDp() * 2 / 5)', pill, "the game's whole name where the tabs leave room")
        profile = (REPO / 'android/app/src/main/java/dev/peanuts/users/ProfileButton.java').read_text(encoding='utf-8')
        self.assertIn('item.content(UserFace.box(', profile, 'the face in the bar\'s cell')
        self.assertNotIn('screensOffButton', main + self.src, 'Screens off is on the Builds page only')
        dock = (UI / 'HomeDock.java').read_text(encoding='utf-8')
        self.assertIn('WindowInsets.Type.ime()', dock, 'the search field stays above the keyboard')

    def test_build_all_only_with_something_to_build(self):
        # a library whose games were all built showed Build all, which then said "Every game is built": a ready game counts only when its pack is behind
        offer = method(self.src, 'private boolean offersBuildAll(List<Row> rows) {')
        self.assertNotIn('r.status() == READY) && !isQueuedOrRunning(r)) return true;', offer)
        self.assertIn('if (r.status() != READY) { if (!offer && !asksFirst(t)) offer = true; continue; }', offer, 'a game whose sheet asks first is left out, as Build all leaves it out')
        self.assertIn('if (fits == null) unknown.add(t);', offer)
        self.assertIn('else offer |= !fits;', offer, 'a built game: only when an app update left its pack behind')
        self.assertIn('if (!unknown.isEmpty()) checkPacks(unknown);', offer)
        self.assertIn('packFits.remove(t.packDir.getPath())', offer, 'a game that builds is checked again after its build')
        check = method(self.src, 'private void checkPacks(List<LibraryScanner.Title> ts) {')
        self.assertIn('new Thread(', check, 'packs are read off the main thread')
        self.assertIn('BuildPipeline.upToDateKept(app, t.launch, t.titleId, t.packDir)', check, 'the check Build all makes, kept across starts (PackFits)')
        self.assertIn('android.os.Process.setThreadPriority(android.os.Process.THREAD_PRIORITY_BACKGROUND);', check, 'not against Home')
        self.assertIn('if (!forget.isEmpty()) BuildPipeline.forgetFits(a, forget);', offer, "a queued game's kept answer goes too")
        self.assertIn('if (!packsBuilt.contains(e.getKey())) packFits.put(e.getKey(), e.getValue());', check, 'a game queued while its pack was read: that answer is of the old pack')
        ask = method(self.src, 'private void buildAllAsk() {')
        self.assertIn('if (asksFirst(t)) asks.add(t.name);', ask, 'the same rule as the button')
        self.assertIn('packFits.clear();', method(self.src, 'private void kits() {'), 'a newer kit: the packs are checked again')

    def test_settings(self):
        sec = (UI / 'SettingsSections.java').read_text(encoding='utf-8')
        self.assertIn('new Group("Look", r("Home view", "library"), r("Theme", "contrast")),', sec)
        lib = (UI / 'LibrarySettings.java').read_text(encoding='utf-8')
        self.assertIn('"Home view"', lib)
        self.assertIn('Library.chooseView(a, LibrarySettings::refreshRows)', lib)

    def test_marks(self):
        cover = method(self.src, 'private Cover cover(Row r, int coverDp, int padDp, boolean marks) {')
        self.assertIn('CoverMarks.greyed(tile);', cover)
        self.assertIn('new CoverMarks.Tape(', cover, 'no profile: the NO SUPPORT tape')
        mark = method(self.src, 'private View mark(Cover k, int markDp) {')
        for icon in ('"stop"', '"update"', '"check"', '"folder"', '"layers"', '"build"'):
            self.assertIn(icon, mark)
        self.assertIn('pill.grow();', mark, 'a build that starts grows its mark into the pill')
        marks = (UI / 'CoverMarks.java').read_text(encoding='utf-8')
        self.assertIn('hammer.still(!Motion.on());', marks, 'Motion off: the hammer stands still')

    def test_marks_on_a_letter_cover(self):
        """A cover without its picture is PUi.tile's letter on banana yellow, the yellow marks' own colour: the pill, Build needed and a new update keep an edge there"""
        pui = (UI / 'PUi.java').read_text(encoding='utf-8')
        self.assertIn('t.setBackground(ThemeParts.cover(c, round(col(c, R.color.bn_banana), ThemeParts.radius(c, ThemeParts.Part.COVER, dp(c, 16)), 0, 0), dp(c, 16)));',
                      method(pui, 'public static TextView tile('),
                      'the letter tile is banana yellow: if that changes, so does the reason for the edge')
        cover = method(self.src, 'private Cover cover(Row r, int coverDp, int padDp, boolean marks) {')
        self.assertLess(cover.index('k.letter = bm == null;'), cover.index('mark(k, '), 'known before the mark is made')
        mark = method(self.src, 'private View mark(Cover k, int markDp) {')
        self.assertIn('int edge = k.letter ? R.color.bn_on_banana : 0;', mark)
        self.assertIn('new CoverMarks.BuildPill(a, markDp, k.ownBuild ? Math.max(0, b.percent) : -1, k.letter);', mark)
        self.assertIn('round(markDp, R.color.bn_banana, edge, "update", R.color.bn_on_banana)', mark, 'a new update')
        self.assertIn('round(markDp, R.color.bn_banana, edge, "build", R.color.bn_on_banana)', mark, 'Build needed')
        self.assertNotIn('round(markDp, R.color.bn_banana, 0,', mark, 'no yellow mark without the edge on a letter tile')
        marks = (UI / 'CoverMarks.java').read_text(encoding='utf-8')
        pill = marks[marks.index('static final class BuildPill'):marks.index('// ---- The NO SUPPORT tape ----')]
        self.assertIn('BuildPill(Context c, int markDp, int percent, boolean edged) {', pill)
        self.assertIn('edge = edged ? onBanana : 0;', pill)
        draw = pill[pill.index('@Override protected void onDraw(Canvas c) {'):]
        self.assertLess(draw.index('c.restoreToCount(save);'), draw.index('c.drawRoundRect(r, h / 2f - sw, h / 2f - sw, stroke);'),
                        'the edge is drawn after the clip, inside the pill')

    def test_icons(self):
        icons = (REPO / 'peanuts/scripts/icons.py').read_text(encoding='utf-8')
        views = (UI / 'HomeViews.java').read_text(encoding='utf-8')
        for name in ('view_row', 'view_carousel', 'view_covers', 'stop'):
            self.assertIn(f'"{name}":', icons)
        self.assertIn('{"library", "view_row", "list", "view_carousel", "view_covers"}', views)


if __name__ == '__main__':
    unittest.main()
