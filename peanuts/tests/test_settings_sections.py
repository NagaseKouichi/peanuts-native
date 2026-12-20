"""Settings in ten sections (dev.peanuts.ui.SettingsSections, laid out by SettingsPage): the table on the JVM (android/app/src/jvmtest's
SettingsSectionsJvmTest; skipped without a JDK), and against the sources: every row Settings builds (upstream's MainActivity.buildSettings, the two
default rows it adds, LibrarySettings.add) has its place in the table and the table names no row that is not built; every icon is in the Peanuts
resources; the one upstream hook; the control interface's section names; the new text keeps UI-RULES.md."""
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
APP = REPO / 'android/app/src'
UI = APP / 'main/java/dev/peanuts/ui'
MAIN = APP / 'main/java/dev/nxnative/android/MainActivity.java'
TABLE = UI / 'SettingsSections.java'
ROW = re.compile(r'new P?Ui\.Setting\((?:this|a), "[^"]*", "([^"]+)"')


def between(text, start, end):
    i = text.index(start)
    return text[i:text.index(end, i)]


def built_rows():
    main = MAIN.read_text(encoding='utf-8')
    body = between(main, 'private void buildSettings(LinearLayout content)', '/** A settings group\'s card of rows')
    rows = ROW.findall(body)
    for owner in ('ScreenMode', 'ResScale'):   # perf.addView(ScreenMode.defaultRow(this).view): the row is built in its own file
        if f'{owner}.defaultRow(this)' in body:
            src = (MAIN.parent / f'{owner}.java').read_text(encoding='utf-8')
            rows += ROW.findall(between(src, 'static Ui.Setting defaultRow(', '\n    }\n'))
    lib = (UI / 'LibrarySettings.java').read_text(encoding='utf-8')
    rows += ROW.findall(between(lib, 'public static void add(Activity a, LinearLayout content)', 'private static CharSequence companionsValue'))
    if 'card.addView(KitsUi.row(a))' in lib:   # Build kits: the row is built in its own file (an APK that downloads kits only)
        kits = (UI / 'KitsUi.java').read_text(encoding='utf-8')
        rows += ROW.findall(between(kits, 'static View row(Activity a) {', '\n    }\n'))
        rows += ROW.findall(between(kits, 'static View modRow(Activity a) {', '\n    }\n'))   # in its place in an APK that brings its build kits
    # the folder rows (LibraryFolders.rows, called from add): Add folder, and one row of each folder titled by its kind (FolderKinds, issue #546)
    folders = (UI / 'LibraryFolders.java').read_text(encoding='utf-8')
    rows += ROW.findall(between(folders, 'static void rows(Activity a, LinearLayout card) {', '\n    }\n'))
    kinds = (APP / 'main/java/dev/peanuts/folders/FolderKinds.java').read_text(encoding='utf-8')
    rows += re.findall(r'new FolderKind\("\w+", "([^"]+)"', kinds)
    # the pop-ups' rows (Popups.rows, called from add): each a switch or a choice
    if 'Popups.rows(a, card);' in lib:
        popups = (UI / 'Popups.java').read_text(encoding='utf-8')
        rows += re.findall(r'(?:toggle|choice)\(a, card, "([^"]+)"', between(popups, 'public static void rows(Activity a, LinearLayout card) {', '\n    }\n'))
    return rows


def table():
    """(section key, label, icon) of each section, (title, icon) of each row"""
    src = TABLE.read_text(encoding='utf-8')
    sections = re.findall(r'new Section\("(\w+)", "([^"]+)", "([\w-]+)"', src)
    rows = re.findall(r'\br\("([^"]+)", "([\w-]+)"\)', src)
    return sections, rows


def by_value():
    """SettingsSections.BY_VALUE: the rows whose icon follows their value, each [title, start, icon, start, icon, ...]"""
    body = between(TABLE.read_text(encoding='utf-8'), 'static final String[][] BY_VALUE = {', '};')
    return [re.findall(r'"([^"]*)"', r) for r in re.findall(r'\{([^{}]+)\}', body)]


@unittest.skipUnless(shutil.which('javac') and shutil.which('java'), 'no JDK')
class Jvm(unittest.TestCase):
    def test_jvm(self):
        with tempfile.TemporaryDirectory(prefix='settingssections_') as t:
            subprocess.run(['javac', '-encoding', 'UTF-8', '-Xlint:all', '-Werror', '-d', t, str(TABLE), str(UI / 'DeviceScreens.java'),
                            str(APP / 'jvmtest/java/dev/peanuts/ui/SettingsSectionsJvmTest.java')], check=True)
            r = subprocess.run(['java', '-cp', t, 'dev.peanuts.ui.SettingsSectionsJvmTest'], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertRegex(r.stdout, r'^ok \d+')


class Mapping(unittest.TestCase):
    def test_every_built_row_has_a_place(self):
        built = built_rows()
        self.assertGreater(len(built), 40, 'the parser still finds the rows')
        _, rows = table()
        placed = [t for t, _ in rows]
        self.assertEqual(sorted(set(built) - set(placed)), [], 'rows Settings builds that the table does not place (they would land in "More")')
        self.assertEqual(sorted(set(placed) - set(built)), [], 'rows in the table that Settings no longer builds')
        self.assertEqual(len(placed), len(set(placed)), 'a row in two places')

    def test_icons_are_in_the_resources(self):
        sections, rows = table()
        self.assertEqual([s[1] for s in sections], ['Library', 'Console', 'Graphics', 'Controls', 'Screens', 'Users', 'App', 'Help', 'Developer', 'About'])
        icons = {s[2] for s in sections} | {i for _, i in rows} | {'menu', 'close'}
        icons |= set(re.findall(r'\("[^"]+", "([\w-]+)", "\w+"\)', (UI / 'DeviceScreens.java').read_text(encoding='utf-8')))   # Screens on each kind of device
        icons |= {i for r in by_value() for i in r[2::2]}
        res = APP / 'peanuts/res/drawable'
        for i in sorted(icons):
            f = res / f'pi_{i.replace("-", "_")}.xml'
            self.assertTrue(f.is_file(), f'{f.name} for the icon {i}')
            xml = f.read_text(encoding='utf-8')
            self.assertIn('?attr/pnIconInk', xml)
        styles = (APP / 'peanuts/res/values/peanuts_icons.xml').read_text(encoding='utf-8')
        page = (UI / 'Icons.java').read_text(encoding='utf-8')
        for style in re.findall(r'\("(PeanutsIcon\w*)"\)', page):
            self.assertIn(f'<style name="{style}"', styles)


class Values(unittest.TestCase):
    def test_icons_follow_values_settings_writes(self):
        """Each start of a value BY_VALUE knows is how Settings starts that row's value line (after an upstream change of that text the row would only
        keep the table's icon; this says so); a row with "on" and "off" has a switch"""
        rules = by_value()
        self.assertGreaterEqual(len(rules), 6)
        built = set(built_rows())
        src = ''.join((MAIN.parent / f).read_text(encoding='utf-8') for f in ('MainActivity.java', 'ScreenMode.java'))
        src += (UI / 'LibrarySettings.java').read_text(encoding='utf-8')
        for r in rules:
            title, pairs = r[0], list(zip(r[1::2], r[2::2]))
            self.assertIn(title, built, f'{title} is a row Settings builds')
            if [p for p, _ in pairs] == ['on', 'off']:
                self.assertRegex(src, re.escape(f'"{title}"') + r'[^\n]*\.toggle\(', f'{title} has a switch')
                continue
            for start, _ in pairs:
                self.assertRegex(src, '"' + re.escape(start) + '(?![A-Za-z])', f'{title}: Settings writes a value that starts "{start}"')


class Wiring(unittest.TestCase):
    def test_the_two_hooks(self):
        """One at the end of buildSettings (the rows into the sections), one in onBackPressed (a tablet or an upright phone: Back from a section to the
        sections), one in onResumeViews (a phone's cards count again: a controller paired in Android's settings meanwhile)"""
        main = MAIN.read_text(encoding='utf-8')
        hooks = [l for l in main.splitlines() if 'dev.peanuts.ui.SettingsPage' in l]
        self.assertEqual(len(hooks), 3)
        for h in hooks:
            self.assertIn('PEANUTS', h)
        self.assertRegex(main, r'refreshSettings\(\);\n\s*dev\.peanuts\.ui\.SettingsPage\.glancesNow\(\);[^\n]*\n\s*\}', 'the resume')
        self.assertRegex(main, r'if \(ReleasePage\.back\(this\)\) return;[^\n]*\n\s*if \(dev\.peanuts\.ui\.SettingsPage\.onBack\(this\)\) return;')
        body = between(main, 'private void buildSettings(LinearLayout content)', '/** A settings group\'s card of rows')
        self.assertRegex(body, r'refreshSettings\(\);\n\s*dev\.peanuts\.ui\.SettingsPage\.lay\(this, content\);[^\n]*\n\s*\}\s*$')

    def test_focus_frame_where_the_view_shows(self):
        """PadFocus.watch puts its frame on through FocusFrame.at (a one-line, centred button or tab scrolls far, and a foreground is drawn scrolled);
        FocusFrame draws it scrolled back and counts as the focus look, so no grey default highlight"""
        pad = (MAIN.parent / 'PadFocus.java').read_text(encoding='utf-8')
        line = [l for l in pad.splitlines() if 'FocusFrame.at' in l]
        self.assertEqual(len(line), 1)
        self.assertIn('now.setForeground(dev.peanuts.ui.FocusFrame.at(now, frame(now.getContext())));', line[0])
        self.assertIn('// PEANUTS', line[0])
        frame = (UI / 'FocusFrame.java').read_text(encoding='utf-8')
        self.assertIn('canvas.translate(sx, sy)', frame)
        self.assertRegex(frame, r'hasFocusStateSpecified\(\) \{ return true; \}')
        self.assertRegex(frame, r'isStateful\(\) \{ return true; \}')

    def test_dpad_between_sidebar_and_page(self):
        """Wide: the page keeps the D-pad going up and down, left goes to the selected entry; right from an entry goes to where the focus was, else the
        page's first item; About marks its tab's first item and the tabs' down goes there"""
        page = (UI / 'SettingsPage.java').read_text(encoding='utf-8')
        self.assertIn('LinearLayout col = new Page(a);', page)
        self.assertIn('ScrollView side = new Side(a);', page)
        self.assertIn('lastFocus.put(current, now)', page)
        about = (UI / 'AboutPage.java').read_text(encoding='utf-8')
        self.assertIn('first.setFocusedByDefault(true);', about)
        self.assertIn('setNextFocusDownId(first.getId())', about)

    def test_sidebar_card_fills_the_height(self):
        """Wide: the sidebar's card reaches down to the page's bottom gutter (it stopped short on the Thor's top screen, a gap under it), its
        entries sharing the room; a window too short for them still scrolls (fillViewport stretches only a column shorter than the sidebar)"""
        side = between((UI / 'SettingsPage.java').read_text(encoding='utf-8'), 'private static void sidebar(Activity a, LinearLayout content) {', '\n    }\n')
        self.assertIn('side.setFillViewport(true);', side)
        grow = 'new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT, 1)'
        self.assertIn(f'PUi.add(card, e, 1, {grow});', side)
        self.assertIn(f'PUi.add(col, card, 6, {grow});', side)
        self.assertIn('edge + i.right, i.bottom + PUi.dp(a, 24));', side, "the page's bottom gutter")
        self.assertIn('side.setPadding(0, i.top + PUi.dp(a, 8), 0, i.bottom + PUi.dp(a, 24));', side, 'the sidebar keeps the same')

    def test_tablet_back_from_advanced_keeps_the_section(self):
        # On a tablet, Advanced replaced Settings' column, its detach was taken for Settings closing, and Back from Advanced landed on the tiles
        # (#315's review). The tiles come back only by Back from a section's page (showHub) and when Home is built (homeBuilt)
        page = (UI / 'SettingsPage.java').read_text(encoding='utf-8')
        detach = between(page, 'public void onViewDetachedFromWindow(View v) {', '\n            }\n')
        self.assertNotIn('atHub', detach, "Settings' column detached (Home, or Advanced over it) changes nothing of what shows")
        on = [m.start() for m in re.finditer(r'(?<!boolean )\batHub = true;', page)]   # not its first value
        self.assertEqual(len(on), 2, 'the tiles come back in two places only')
        show_hub = page.index('private static void showHub(boolean animate) {')
        home = page.index('static void homeBuilt() { atHub = true; direct = false; }')
        self.assertEqual(sorted(on), sorted([page.index('atHub = true;', show_hub), home + len('static void homeBuilt() { ')]))
        bottom = (UI / 'BottomScreen.java').read_text(encoding='utf-8')
        self.assertIn('SettingsPage.homeBuilt();', between(bottom, 'public static void home(Activity a, Runnable settings) {', '\n    }\n'))
        main = MAIN.read_text(encoding='utf-8')
        self.assertIn('dev.peanuts.ui.BottomScreen.home(this, () -> page(true));', between(main, 'private void buildHome(LinearLayout content) {', '\n    }\n'))
        # Back from Advanced builds Settings again (closeAdvanced), and lay() then shows the section it left
        self.assertIn('if (advancedOpen) closeAdvanced();', main)
        self.assertIn('if (!wide && hub) showHub(false);\n        else show(current, false);\n        atHub = hub;', page)

    def test_controls_card_counts_controllers(self):
        """The phone's Controls card: how many controllers are connected, in words that fit a card (the Controllers row names each one)"""
        g = between((UI / 'SettingsPage.java').read_text(encoding='utf-8'), 'private static CharSequence glance(', '\n    }\n')
        self.assertIn('} else if (s.key.equals("controls")) {', g)
        self.assertIn('ControllersActivity.connectedShort(dev.peanuts.controllers.ControllersActivity.connected(a))', g)
        act = (APP / 'main/java/dev/peanuts/controllers/ControllersActivity.java').read_text(encoding='utf-8')
        self.assertIn('public static String connectedShort(int n) { return n <= 0 ? "None connected" : n + " connected"; }', act)
        self.assertIn('List<InputDevice> all = gamepads(a);', between(act, 'public static String summary(Activity a) {', '\n    }\n'))   # the same count as the row
        page = (UI / 'SettingsPage.java').read_text(encoding='utf-8')
        self.assertIn('if (s.key.equals("controls")) followControllers(a, t, g);', page, 'the card follows controllers that come and go')
        f = between(page, 'private static void followControllers(', '\n    }\n')
        self.assertIn('onInputDeviceAdded(int id) { glance.run(); }', f)
        self.assertIn('onInputDeviceRemoved(int id) { glance.run(); }', f)
        self.assertIn('onViewAttachedToWindow(View v) { im.registerInputDeviceListener(l, new android.os.Handler(android.os.Looper.getMainLooper()));', f, 'on the main thread, while the card shows')
        self.assertIn('onViewDetachedFromWindow(View v) { im.unregisterInputDeviceListener(l); }', f, 'no listener left behind')
        self.assertIn('public static void glancesNow()', page)
        for words in ('None connected', '1 connected', '8 connected'):
            self.assertLessEqual(len(words), 26, 'fits a card (SettingsSections.GLANCE_LONGEST)')

    def test_phone_upright_opens_on_the_sections(self):
        """Not wide and not a tablet (a phone upright): Settings opens on cards of its sections (About on top, Developer as a row at the end, the
        others two by two with what they are set to now), a section's page has Back to them, and Back from them goes on to Home; the drawer is gone"""
        page = (UI / 'SettingsPage.java').read_text(encoding='utf-8')
        hub = between(page, 'private static LinearLayout hub(Activity a) {', '\n    }\n')
        self.assertIn('if (!tablet) { overview(a, col); return col; }', hub)
        overview = between(page, 'private static void overview(Activity a, LinearLayout col) {', '\n    }\n')
        self.assertIn('for (SettingsSections.Section s : SettingsSections.ALL) if (!s.key.equals("about") && !s.key.equals("developer")) grid.add(s);',
                      overview, 'every section, as the sidebar has them: the grid, About and Developer')
        self.assertIn('appCard(a)', overview)
        self.assertIn('SettingsSections.section("developer")', overview)
        self.assertIn('r.view.setTag(new Entry(dev.key));', overview)
        for name in ('private static View appCard(Activity a) {', 'private static View card(Activity a, SettingsSections.Section s) {'):
            body = between(page, name, '\n    }\n')
            self.assertIn('setTag(new Entry(s.key));', body, 'Back puts a controller on the card of the section it left (showHub, tileOf)')
            self.assertIn('setOnClickListener(v -> open(v, s.key));', body)
            self.assertIn('setFocusable(true);', body)
            self.assertIn('glances.add(g);', body, 'what it says is written again when the sections show')
        self.assertIn('for (Runnable g : glances) g.run();', between(page, 'private static void showHub(boolean animate) {', '\n    }\n'))
        self.assertIn('facts = SettingsSections.glance(s, SettingsPage::valueNow);', page)
        self.assertIn('facts.add(new String[] {"Games", String.valueOf(lib.gamesShown())});', page, "Library's card counts as Home's All and Rescan do")
        self.assertIn('if (!wide) h.addView(PUi.back(a, v -> { if (direct && !tablet) back(a); else toHub(); }));', between(page, 'private static View top(', '\n    }\n'))
        self.assertIn('if (wide || atHub || (direct && !tablet) || a != owner', between(page, 'public static boolean onBack(Activity a) {', '\n    }\n'))
        self.assertIn('h.addView(PUi.back(a, v -> back(a)));', hub, "the cards' Back: Home")
        self.assertNotIn('openDrawer', page)
        glance = between((UI / 'SettingsSections.java').read_text(encoding='utf-8'), 'private static final String[][] GLANCE = {', '};')
        built = set(built_rows())
        for title in re.findall(r'"[a-z]+", ((?:"[^"]+", "[^"]+"(?:, )?)+)', glance):
            for t in re.findall(r'"([^"]+)", "[^"]+"', title):
                self.assertIn(t, built, f'a card shows the value of {t}, a row Settings builds')

    def test_control_interface_names_sections(self):
        ctl = (REPO / 'android/app/src/main/java/dev/peanuts/ctl/Ctl.java').read_text(encoding='utf-8')
        self.assertIn('dev.peanuts.ui.SettingsPage.go(a, section)', ctl)
        self.assertNotIn('private static boolean scrollTo(', ctl)
        doc = (REPO / 'peanuts-docs/development/CONTROL.md').read_text(encoding='utf-8')
        sections, _ = table()
        for _, label, _ in sections:
            self.assertTrue(f'`{label}`' in doc, f'CONTROL.md names the section {label}')


class Lifetime(unittest.TestCase):
    def test_nothing_of_a_gone_activity_is_kept(self):
        # SettingsPage keeps Settings' activity, rows, pages and sheets in static fields while it shows. Once the activity is destroyed, forget() lets go
        # of every one of them (#315's review: they stayed until the next lay()); the section that shows is kept for the activity made again
        page = (UI / 'SettingsPage.java').read_text(encoding='utf-8')
        held = re.findall(r'^    private static (?:final )?([\w.<>, ]+?) (\w+)(?: = [^;]+)?;', page, re.M)
        views = re.compile(r'\b(Activity|View|LinearLayout|Dialog|AlertDialog|CharSequence)\b')
        names = [n for t, n in held if views.search(t)]
        self.assertGreaterEqual(len(names), 12, names)
        forget = between(page, 'static void forget(Activity a) {', '\n    }\n')
        for n in names:
            self.assertRegex(forget, r'\b' + n + r'(?: = null;|\.clear\(\);)', n + " still holds the gone activity's views")
        for kept in ('current', 'atHub'):
            self.assertNotRegex(forget, r'\b' + kept + r' = ', kept + ' is what shows: kept')
        self.assertIn('if (a != owner) return;', forget, 'a newer activity laid Settings out since: its views stay')
        lay = between(page, 'public static void lay(Activity a, LinearLayout content) {', '\n    }\n')
        self.assertIn('if (owner != a) a.registerActivityLifecycleCallbacks(new Gone());', lay, "the activity's own callbacks, once per activity")
        self.assertIn('@Override public void onActivityDestroyed(Activity x) { forget(x); }', page)


class Text(unittest.TestCase):
    def test_ui_rules(self):
        for f in ('SettingsSections.java', 'SettingsPage.java'):
            src = (UI / f).read_text(encoding='utf-8')
            strings = ''.join(re.findall(r'"((?:[^"\\]|\\.)*)"', src))
            for bad in ('·', '•', ' - ', '–', '—', '!'):
                self.assertNotIn(bad, strings, f'{f}: {bad!r} in its text')
            self.assertIsNone(re.search('[\U0001F300-\U0001FAFF☀-➿]', strings), f'{f}: an emoji in its text')


if __name__ == '__main__':
    unittest.main()
