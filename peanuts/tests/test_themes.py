"""Themes (Settings › App › Look › Theme, dev.peanuts.ui.Themes): every one of Banana's bn_* colours is a theme colour list in the Peanuts overlay,
every theme sets every colour, Classic stays equal to upstream's two sets, text stays readable on every theme, and BananaBackgroundView keeps its
three Backdrop lines."""
import math
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
APP = REPO / 'android/app/src'
MAIN_RES = APP / 'main/res'
RES = APP / 'peanuts/res'
THEMES_XML = RES / 'values/peanuts_themes.xml'
THEMES_JAVA = APP / 'main/java/dev/peanuts/ui/Themes.java'
BACKGROUND = APP / 'main/java/dev/nxnative/android/BananaBackgroundView.java'
COLOR = re.compile(r'<color name="(bn_[a-z0-9_]+)">(#[0-9A-Fa-f]{8})</color>')


def upstream(night=False):
    return dict(COLOR.findall((MAIN_RES / ('values-night' if night else 'values') / 'colors.xml').read_text(encoding='utf-8')))


def attr_of(name):
    return 'pn' + ''.join(p.capitalize() for p in name[3:].split('_'))


def styles():
    text = THEMES_XML.read_text(encoding='utf-8')
    out = {}
    for name, body in re.findall(r'<style name="PeanutsColors\.([A-Za-z]+)" parent="">(.*?)</style>', text, re.S):
        out[name] = dict(re.findall(r'<item name="(pn[A-Za-z0-9]+)">([^<]+)</item>', body))
    return out


def classic(night):
    text = (RES / ('values-night' if night else 'values') / 'peanuts_classic_colors.xml').read_text(encoding='utf-8')
    return dict(re.findall(r'<color name="pn_classic_([a-z0-9_]+)">(#[0-9A-Fa-f]{8})</color>', text))


def lum(argb):
    r, g, b = (int(argb[i:i + 2], 16) / 255 for i in (3, 5, 7))
    f = lambda c: c / 12.92 if c <= 0.03928 else ((c + 0.055) / 1.055) ** 2.4
    return 0.2126 * f(r) + 0.7152 * f(g) + 0.0722 * f(b)


def contrast(a, b):
    la, lb = sorted((lum(a), lum(b)), reverse=True)
    return (la + 0.05) / (lb + 0.05)


class ThemeColours(unittest.TestCase):
    def test_every_bn_colour_is_a_theme_colour_list_day_and_night(self):
        names = upstream().keys()
        self.assertEqual(len(names), 15)
        for q in ('color', 'color-night'):
            for n in names:
                f = RES / q / (n + '.xml')
                self.assertTrue(f.is_file(), f)
                self.assertIn('?attr/%s"' % attr_of(n), f.read_text(encoding='utf-8'), f)

    def test_every_theme_sets_every_colour(self):
        attrs = {attr_of(n) for n in upstream()}
        declared = set(re.findall(r'<attr name="(pn[A-Za-z0-9]+)" format="color" />', THEMES_XML.read_text(encoding='utf-8')))
        self.assertEqual(declared, attrs)
        s = styles()
        self.assertEqual(sorted(s), sorted(['Classic', 'Black', 'Aurora', 'Contours', 'Horizon', 'Paper', 'Monochrome', 'Frost', 'Iridescent', 'Glass', 'GameArt', 'Winter']))
        for name, items in s.items():
            self.assertEqual(set(items), attrs, name)

    def test_classic_is_upstream(self):
        """The drift check: Classic's copies are upstream's bn_* values, day and night (re-copy them when upstream changes a colour)"""
        for night in (False, True):
            up = upstream(night)
            self.assertEqual({'bn_' + k: v for k, v in classic(night).items()}, up, 'night' if night else 'day')
        for k, v in styles()['Classic'].items():
            self.assertTrue(v.startswith('@color/pn_classic_'), k)

    def test_theme_banana_is_upstreams_plus_classic(self):
        """The overlay's Theme.Banana (so the window Android draws before the app runs resolves the colour lists) is upstream's item for item"""
        item = re.compile(r'<item name="([^"]+)">([^<]+)</item>')
        style = re.compile(r'<style name="Theme\.Banana" parent="([^"]+)">(.*?)</style>', re.S)
        for q in ('', '-night'):
            up = style.search((MAIN_RES / ('values%s/themes.xml' % q)).read_text(encoding='utf-8'))
            ours = style.search((RES / ('values%s/peanuts_theme_banana.xml' % q)).read_text(encoding='utf-8'))
            self.assertEqual(ours.group(1), up.group(1), q)
            mine = dict(item.findall(ours.group(2)))
            self.assertEqual({k: v for k, v in mine.items() if not k.startswith('pn')}, dict(item.findall(up.group(2))), q)
            self.assertEqual({k: v for k, v in mine.items() if k.startswith('pn')}, {attr_of(n): '@color/pn_classic_' + n[3:] for n in upstream()}, q)

    def test_java_knows_every_theme_and_its_mark(self):
        java = THEMES_JAVA.read_text(encoding='utf-8')
        keys = re.findall(r'(\w+) = "([a-z]+)"', java.split('ALL')[0])
        names = {'classic': 'Classic', 'black': 'Black', 'aurora': 'Aurora', 'contours': 'Contours', 'horizon': 'Horizon', 'paper': 'Paper',
                 'mono': 'Monochrome', 'frost': 'Liquid frost', 'iridescent': 'Iridescent', 'glass': 'Lens', 'gameart': 'Game art', 'custom': 'Custom',
                 'winter': 'Winter'}
        self.assertEqual(sorted(v for _, v in keys), sorted(names))
        for k, n in names.items():
            self.assertIn('return "%s";' % n, java) if k != 'classic' else None
            if k != 'classic':
                self.assertTrue((RES / 'drawable' / ('pn_icon_%s.xml' % k)).is_file(), k)


class Readable(unittest.TestCase):
    """Text 4.5 : 1 on the ground and on cards, the button's text on the button, the focus 3 : 1, the ready and danger marks 3 : 1"""

    def check(self, name, c):
        need = [('text', 'bg', 4.5), ('text_2', 'bg', 4.5), ('text', 'card', 4.5), ('text_2', 'card', 4.5), ('on_banana', 'banana', 4.5),
                ('text', 'tint', 4.5), ('accent', 'bg', 3), ('accent', 'card', 3), ('leaf', 'card', 3), ('danger', 'card', 3)]
        for a, b, least in need:
            self.assertGreaterEqual(round(contrast(c[a], c[b]), 2), least, '%s: %s on %s' % (name, a, b))

    def test_every_theme(self):
        back = {attr_of('bn_' + k): k for k in classic(False)}
        for name, items in styles().items():
            if name == 'Classic':
                continue
            self.check(name, {back[a]: v for a, v in items.items()})

    def test_classic_day_and_night(self):
        self.check('Classic day', classic(False))
        self.check('Classic night', classic(True))


class BackgroundHooks(unittest.TestCase):
    def test_four_marked_lines(self):
        lines = [l for l in BACKGROUND.read_text(encoding='utf-8').splitlines() if 'dev.peanuts.ui.Backdrop.' in l]
        self.assertEqual(len(lines), 4, lines)
        for l in lines:
            self.assertIn('// PEANUTS', l)
        joined = '\n'.join(lines)
        for call in ('Backdrop.draw(this, canvas)', 'Backdrop.moves(this)', 'Backdrop.frameNs(this, MIN_FRAME_NS)', 'Backdrop.taps(this, x, y)'):
            self.assertIn(call, joined)


class AfterAChoice(unittest.TestCase):
    """Choosing a theme makes Home again (Activity.recreate), and Android keeps its window: what hung on the old window must not stay twice"""
    UI = APP / 'main/java/dev/peanuts/ui'

    def test_one_focus_watcher_per_window(self):
        pad = (APP / 'main/java/dev/nxnative/android/PadFocus.java').read_text(encoding='utf-8')
        self.assertNotIn('addOnGlobalFocusChangeListener', pad)
        hook = [l for l in pad.splitlines() if 'FocusFrame.watch(' in l]
        self.assertEqual(len(hook), 1, hook)
        self.assertIn('dev.peanuts.ui.FocusFrame.watch(w.getDecorView(), (was, now) -> {', hook[0])
        self.assertIn('// PEANUTS', hook[0])
        frame = (self.UI / 'FocusFrame.java').read_text(encoding='utf-8')
        self.assertRegex(frame, r'was = WATCHERS\.put\(decor, new java\.lang\.ref\.WeakReference<>\(l\)\);\s*'
                                r'[^\n]*before = was == null \? null : was\.get\(\);\s*'
                                r'if \(before != null && o\.isAlive\(\)\) o\.removeOnGlobalFocusChangeListener\(before\);')

    def test_the_bottom_screen_stays_with_the_theme_page(self):
        self.assertIn('ThemePage.class.getName()', (self.UI / 'AppScreens.java').read_text(encoding='utf-8'))
        page = (self.UI / 'ThemePage.java').read_text(encoding='utf-8')
        self.assertRegex(page, r'Themes\.choose\(this, k\);\s*BottomScreen\.restyle\(\);')


def layered(prefix):
    """The styles PeanutsGround.* or PeanutsAccent.*: name -> {attr: colour}"""
    text = THEMES_XML.read_text(encoding='utf-8')
    return {n: dict(re.findall(r'<item name="(pn[A-Za-z0-9]+)">([^<]+)</item>', body))
            for n, body in re.findall(r'<style name="%s\.([A-Za-z]+)" parent="">(.*?)</style>' % prefix, text, re.S)}


def java_strings(java, name):
    return re.findall(r'"([a-z]+)"', re.search(r'%s = \{([^}]*)\}' % name, java).group(1))


def java_ints(java, name):
    return ['#' + x.upper() for x in re.findall(r'0x([0-9A-Fa-f]{8})', re.search(r'%s = \{([^}]*)\}' % name, java).group(1))]


class Custom(unittest.TestCase):
    """Custom is a ground and an accent put on one after the other (Themes.colours): together they set every colour, every pair is readable, and
    CustomTheme's lists are the overlay's styles"""
    JAVA = (APP / 'main/java/dev/peanuts/ui/CustomTheme.java').read_text(encoding='utf-8')

    def test_a_ground_and_an_accent_set_every_colour(self):
        attrs = {attr_of(n) for n in upstream()}
        grounds, accents = layered('PeanutsGround'), layered('PeanutsAccent')
        g_attrs = {frozenset(v) for v in grounds.values()}
        a_attrs = {frozenset(v) for v in accents.values()}
        self.assertEqual(len(g_attrs), 1)
        self.assertEqual(len(a_attrs), 1)
        g, a = next(iter(g_attrs)), next(iter(a_attrs))
        self.assertFalse(g & a)
        self.assertEqual(set(g | a), attrs)

    def test_the_lists_are_the_styles(self):
        grounds, accents = layered('PeanutsGround'), layered('PeanutsAccent')
        names = java_strings(self.JAVA, 'GROUNDS')
        self.assertEqual(sorted(n.capitalize() for n in names), sorted(grounds))
        self.assertEqual([grounds[n.capitalize()]['pnBg'] for n in names], java_ints(self.JAVA, 'GROUND_BG'))
        self.assertEqual([grounds[n.capitalize()]['pnText2'] for n in names], java_ints(self.JAVA, 'GROUND_QUIET'))
        acc = java_strings(self.JAVA, 'ACCENTS')
        self.assertEqual(sorted(accents), sorted([a.capitalize() + v for a in acc for v in ('Dark', 'Light')]))
        self.assertEqual([accents[a.capitalize() + 'Dark']['pnBanana'] for a in acc], java_ints(self.JAVA, 'ACCENT_COLOURS'))

    def test_every_pair_is_readable(self):
        back = {attr_of('bn_' + k): k for k in classic(False)}
        for g, gi in layered('PeanutsGround').items():
            for a, ai in layered('PeanutsAccent').items():
                if (g == 'Light') != a.endswith('Light'):
                    continue
                Readable().check('Custom %s %s' % (g, a), {back[k]: v for k, v in {**gi, **ai}.items()})

    def test_light_ground_takes_light_accents_and_bars(self):
        themes = THEMES_JAVA.read_text(encoding='utf-8')
        self.assertIn('(CustomTheme.light(c) ? "Light" : "Dark")', themes)
        self.assertIn('CUSTOM.equals(k) && CustomTheme.light(c)', themes)


class GameArtAndPictures(unittest.TestCase):
    UI = APP / 'main/java/dev/peanuts/ui'

    def test_game_art_colours_are_its_style(self):
        java = (self.UI / 'GameArt.java').read_text(encoding='utf-8')
        ga = styles()['GameArt']
        self.assertIn('GROUND = 0x%s' % ga['pnBg'][1:], java)
        self.assertIn('QUIET = 0x%s' % ga['pnText2'][1:], java)

    def test_a_banner_is_shown_sharp_and_whole_on_each_screen(self):
        java = (self.UI / 'GameArt.java').read_text(encoding='utf-8')
        self.assertIn('wide ? src.copy(Bitmap.Config.ARGB_8888, true) : Shade.blurred(', java)
        self.assertIn('new RectF(ox, oy, ox + vw, oy + vh)', java)
        self.assertIn('GameArt.paint(c, ctx, ox, oy, vw, vh)', (self.UI / 'Backdrop.java').read_text(encoding='utf-8'))

    def test_home_shows_the_theme_alone(self):
        self.assertNotIn('page.setBackground(', (self.UI / 'Library.java').read_text(encoding='utf-8'))

    def test_the_files_icons_have_their_colours(self):
        page = (self.UI / 'ThemePage.java').read_text(encoding='utf-8')
        self.assertEqual(page.count('r.addView(fileButton(') + page.count('if (custom) r.addView(fileButton('), 3)   # export counts twice
        self.assertIn('Icons.get(this, icon, Icons.Ink.NORMAL)', page)

    def test_game_art_hears_the_focus(self):
        bottom = (self.UI / 'BottomScreen.java').read_text(encoding='utf-8')
        self.assertRegex(bottom, r'static void focus\(Card c, BuildInfo b\) \{\s*if \(c != null\) GameArt\.focus\(c\.titleId\);')

    def test_pictures_come_back_to_game_options(self):
        lib = (self.UI / 'LibrarySettings.java').read_text(encoding='utf-8')
        self.assertIn('if (GamePictures.result(a, request, result, data)) return true;', lib)
        page = (self.UI / 'GamePage.java').read_text(encoding='utf-8')
        self.assertRegex(page, r'case GameAreas\.OPTIONS:\s*GamePictures\.rows\(a, body, f\.titleId, f\.again\);')
        pics = (self.UI / 'GamePictures.java').read_text(encoding='utf-8')
        self.assertEqual(re.search(r'REQ_COVER = (\d+), REQ_BANNER = (\d+)', pics).groups(), ('88', '89'))   # after the Theme page's 87

    def test_a_chosen_cover_stays_where_the_games_own_icon_comes_later(self):
        panel = (APP / 'main/java/dev/nxnative/android/InGamePanel.java').read_text(encoding='utf-8')
        hook = [l for l in panel.splitlines() if 'GamePictures.ownCover' in l]
        self.assertEqual(len(hook), 1, hook)
        self.assertIn('m.icon != null && !dev.peanuts.ui.GamePictures.ownCover(a, id)', hook[0])
        self.assertTrue(hook[0].rstrip().endswith('// PEANUTS: a cover the player chose stays (dev.peanuts.ui.GamePictures)'))
        page = (self.UI / 'GamePage.java').read_text(encoding='utf-8')
        self.assertIn('icon != null && !chosen && cover.getDrawable() == null', page)



class Winter(unittest.TestCase):
    """Winter, the limited theme: not on the Theme page until a file unlocks it (ThemeUnlock, on the JVM), the file peanuts/scripts/theme_unlock.py makes"""
    UI = APP / 'main/java/dev/peanuts/ui'

    def test_hidden_until_unlocked(self):
        java = THEMES_JAVA.read_text(encoding='utf-8')
        self.assertNotIn('WINTER', re.search(r'String\[\] ALL = \{([^}]*)\}', java).group(1))
        self.assertIn('static final String[] LIMITED = {WINTER};', java)
        self.assertIn('if (WINTER.equals(k) && !unlocked(c, k)) k = CLASSIC;', java)
        page = (self.UI / 'ThemePage.java').read_text(encoding='utf-8')
        self.assertIn('for (String k : Themes.shown(this))', page)
        self.assertNotIn('Themes.ALL', page)

    def test_import_tries_the_unlock_first(self):
        page = (self.UI / 'ThemePage.java').read_text(encoding='utf-8')
        i = page.index('ThemeUnlock.themeOf(file, ThemeUnlock.KNOWN)')
        self.assertLess(i, page.index('CustomTheme.importFrom(app, new java.io.ByteArrayInputStream(file))'))
        self.assertIn('files(false)', page)   # Import on the Theme page, whatever theme is in use
        self.assertIn('files(true)', page)   # and on Custom's page beside Export

    def test_the_app_has_only_the_hash(self):
        src = (self.UI / 'ThemeUnlock.java').read_text(encoding='utf-8')
        known = re.findall(r'\{"(\w+)", "([0-9a-f]+)"\}', src)
        self.assertEqual([k for k, _ in known], ['winter'])
        self.assertEqual(len(known[0][1]), 64)

    def test_the_script_writes_what_the_app_reads(self):
        import importlib.util
        import io
        import zipfile
        spec = importlib.util.spec_from_file_location('theme_unlock', REPO / 'peanuts/scripts/theme_unlock.py')
        mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mod)
        src = (self.UI / 'ThemeUnlock.java').read_text(encoding='utf-8')
        self.assertIn('ENTRY = "%s"' % mod.ENTRY, src)
        b = io.BytesIO()
        mod.make('winter', 'TEST-CODE', b)
        with zipfile.ZipFile(b) as z:
            self.assertEqual(z.read(mod.ENTRY).decode(), 'theme=winter\ncode=TEST-CODE\n')
        self.assertRegex(mod.new_code(), r'^([A-Z2-9]{5}-){4}[A-Z2-9]{5}$')

    @unittest.skipUnless(shutil.which('javac') and shutil.which('java'), 'no JDK')
    def test_jvm(self):
        with tempfile.TemporaryDirectory(prefix='themeunlock_') as t:
            subprocess.run(['javac', '-encoding', 'UTF-8', '-Xlint:all', '-Werror', '-d', t, str(self.UI / 'ThemeUnlock.java'),
                            str(APP / 'jvmtest/java/dev/peanuts/ui/ThemeUnlockJvmTest.java')], check=True)
            r = subprocess.run(['java', '-cp', t, 'dev.peanuts.ui.ThemeUnlockJvmTest'], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertRegex(r.stdout, r'^ok \d+')

    def test_every_part_follows_the_theme(self):
        self.assertIn('case Themes.WINTER: Winter.paint(', (self.UI / 'Backdrop.java').read_text(encoding='utf-8'))
        self.assertIn('Winter.ring(c, p, cx, cy, r, d, alpha, corner);', (self.UI / 'ThemeRing.java').read_text(encoding='utf-8'))
        self.assertIn('winter ? Winter.cane(c) : new ClipDrawable(', (self.UI / 'Strip.java').read_text(encoding='utf-8'))
        self.assertTrue((RES / 'drawable/pn_icon_winter.xml').is_file())



class StartFrame(unittest.TestCase):
    """The frame round a starting game's cover (StartView: the bottom screen while the game and its companion start, the game's own start page):
    every theme draws it in the cover's rounded square, its corners round the cover's, with the Glass switch on and off. Glass rounds the cover's
    corners a little more (ThemeParts' COVER radius); the frame follows. The cover keeps the shape PUi.tileIcon gives every cover"""
    UI = APP / 'main/java/dev/peanuts/ui'
    COVER = 'ThemeParts.radius(c, ThemeParts.Part.COVER, '

    def src(self, name):
        return (self.UI / name).read_text(encoding='utf-8')

    def keys(self):
        """Themes' constants, name to key"""
        return dict(re.findall(r'\b([A-Z]+) = "([a-z]+)"', THEMES_JAVA.read_text(encoding='utf-8')))

    def themes(self):
        java = THEMES_JAVA.read_text(encoding='utf-8')
        names = [n.strip() for which in ('ALL', 'LIMITED') for n in re.search(r'String\[\] ' + which + r' = \{([^}]*)\}', java).group(1).split(',')]
        return [self.keys()[n] for n in names]

    def frame(self, k):
        """The frame's shape in theme k, read off the code that draws it: StartView's own frame for a theme ThemeRing leaves alone, else Ring.draw's
        case for k (or its default), whose lines go through stroke or Winter.ring"""
        names = {v: n for n, v in self.keys().items()}
        ring, start = self.src('ThemeRing.java'), self.src('StartView.java')
        apply = re.search(r'static void apply\(View ring, float corner\) \{(.*?)\n    \}', ring, re.S).group(1)
        if names[k] in re.findall(r'if \(Themes\.([A-Z]+)\.equals\(k\)\) return;', apply):
            return 'rounded square' if 'ring.setBackground(PUi.round(Color.TRANSPARENT, corner, ' in start else 'other'
        draw = re.search(r'public void draw\(Canvas c\) \{(.*?)\n        \}\n', ring, re.S).group(1)
        case = re.search(r'case Themes\.%s:(.*?)break;' % names[k], draw, re.S) or re.search(r'default:(.*?)break;', draw, re.S)
        calls = re.findall(r'\b(stroke|Winter\.ring|c\.draw\w+)\(', case.group(1))
        stroke = re.search(r'private void stroke\(Canvas c, float cx, float cy, float r, float widthDp\) \{(.*?)\n        \}', ring, re.S).group(1)
        wreath = re.search(r'static void ring\(Canvas c, Paint p, float cx, float cy, float r, float d, int alpha, float corner\) \{(.*?)\n        // the bow', self.src('Winter.java'), re.S).group(1)
        drawn = {'stroke': 'c.drawRoundRect(at, k, k, p);' in stroke and 'drawCircle' not in stroke,
                 'Winter.ring': 'band.addRoundRect(cx - rr, cy - rr, cx + rr, cy + rr, k, k, Path.Direction.CW);' in wreath and 'c.drawPath(band, p);' in wreath}
        return 'rounded square' if calls and all(drawn.get(x) for x in calls) else 'other'

    def cover(self):
        """The cover's shape once its picture landed (PUi.tileIcon), and the radius its corners take"""
        icon = re.search(r'public static void tileIcon\(TextView t, android.graphics.Bitmap b\) \{(.*?)\n    \}', self.src('PUi.java'), re.S).group(1)
        return 'rounded square' if 'o.setRoundRect(0, 0, v.getWidth(), v.getHeight(), ' + self.COVER + 'dp(c, 16))' in icon else 'other'

    def test_every_frame_is_the_covers_shape_with_glass_on_and_off(self):
        themes = self.themes()
        self.assertGreaterEqual(len(themes), 13)
        start = self.src('StartView.java')
        # the frame's corner at its bounds is the cover's corner, in the chosen look (Glass or not), plus the gap between them; Classic's frame takes it too
        self.assertIn('float corner = ' + self.COVER + 'PUi.dp(c, 16)) + gap;', start)
        self.assertIn('ThemeRing.apply(ring, corner);', start)
        for k in themes:
            for glass in (False, True):   # the look changes the COVER radius both read, never which shape is drawn
                with self.subTest(theme=k, glass=glass):
                    self.assertEqual(self.frame(k), 'rounded square')
                    self.assertEqual(self.cover(), 'rounded square')

    def test_the_lines_keep_the_frames_corners(self):
        """A line inside or outside the frame (Contours' and Monochrome's outer lines, Glass's glow and hairline, Winter's band) keeps its corners round
        the frame's: its radius is the frame's plus how far out it lies"""
        ring = self.src('ThemeRing.java')
        self.assertIn('static float cornerAt(float corner, float offset) { return Math.max(0f, corner + offset); }', ring)
        self.assertIn('k = cornerAt(corner, r - Math.min(getBounds().width(), getBounds().height()) / 2f - w / 2);', ring)
        self.assertIn('k = ThemeRing.cornerAt(corner, rr - r);', self.src('Winter.java'))
        self.assertIn('float bx = cx, by = cy + rr;', self.src('Winter.java'))   # the bow on the band, not under the cover
        self.assertIn('ring.forceHasOverlappingRendering(false);', ring)   # no layer cut at the bounds: the outer lines show all the way round
        for shape in ('drawCircle', 'addCircle', 'setOval', 'addOval', 'setOutlineProvider'):
            self.assertNotIn(shape, ring)   # no round frame left, and the cover's tile is not touched



class Parts(unittest.TestCase):
    """Theme parts (dev.peanuts.ui.ThemeParts): every theme before them keeps its look to the pixel, the shared builders ask for every surface they
    make, Lens and Custom bring parts of their own, glass keeps quiet text readable over Lens's moving light, and every short note goes through Toasts"""
    UI = APP / 'main/java/dev/peanuts/ui'
    UPSTREAM = APP / 'main/java/dev/nxnative/android'

    def src(self, name, upstream=False):
        return ((self.UPSTREAM if upstream else self.UI) / name).read_text(encoding='utf-8')

    def test_parts_only_with_the_glass_switch_or_custom(self):
        """Every theme is as built unless the Theme page's Glass switch is on (and the theme has a background to bend) or it is Custom with parts; the switch
        is off until the player sets it or picks Lens"""
        body = re.search(r'static Look lookOf\(Context c, String k\) \{(.*?)\n    \}', self.src('ThemeParts.java'), re.S).group(1)
        lines = [l.strip() for l in body.strip().splitlines() if not l.strip().startswith(('/**', '*'))]
        self.assertEqual(lines, ['boolean glass = Themes.bends(k) && PeanutsPrefs.glassPanels(c);', 'if (Themes.CUSTOM.equals(k)) return CustomTheme.look(c, glass);',
                                 'if (glass) return GLASS;', 'return Look.BUILT;'])
        prefs = (APP / 'main/java/dev/peanuts/PeanutsPrefs.java').read_text(encoding='utf-8')
        self.assertIn('public static boolean glassPanels(Context c) { return of(c).getBoolean("glass_panels", false); }', prefs)
        themes = THEMES_JAVA.read_text(encoding='utf-8')
        self.assertIn('public static boolean bends(String k) { return !CLASSIC.equals(k) && !BLACK.equals(k); }', themes)
        self.assertIn('if (GLASS.equals(k) && !PeanutsPrefs.glassPanelsSet(c)) PeanutsPrefs.glassPanels(c, true);', themes)
        java = self.src('CustomTheme.java')
        self.assertIn('static final String[] PANELS = {"solid", "frost", "glass"}, CORNERS = {"standard", "round", "square"}, FOCUSES = {"frame", "glide"};', java)
        self.assertIn('static final float[] CORNER_SCALES = {1f, 1.45f, 0.4f};', java)

    def test_as_built_every_call_gives_the_builders_own_drawable(self):
        java = self.src('ThemeParts.java')
        for line in ('if (l.built) return PUi.round(fill, radiusPx, stroke, strokePx);',
                     'if (l.built) return PUi.ripple(c, PUi.round(fill, radiusPx, stroke, strokePx));',
                     'if (l.built || l.of(p) == Material.SOLID) v.setBackgroundColor(color);',
                     'return l.built ? builtPx : l.radius(p, builtPx);',
                     'if (l.built || l.of(Part.COVER) == Material.SOLID) return picture;',
                     'if (l.built || l.focus == Focus.FRAME) return null;',
                     'public static int selected(Context c, int fill) { return look(c).built ? Color.TRANSPARENT : fill; }',
                     # Custom on its first values (solid, standard corners, the frame) is a built look, so it too keeps its look
                     'boolean plain = material == Material.SOLID && corners == 1f && focus == Focus.FRAME && feel == Feel.EASED && !capsules;',
                     'static final Look BUILT = new Look(new EnumMap<>(Part.class), new EnumMap<>(Part.class), 1f, Focus.FRAME, Feel.EASED, BUILT_PRESS, true);',
                     'static final int BUILT_PRESS = 0x336B4423;'):
            self.assertIn(line, java)
        self.assertIn('return new RippleDrawable(ColorStateList.valueOf(0x336B4423), shape, mask);', self.src('PUi.java'))
        self.assertIn('Drawable theme = dev.peanuts.ui.ThemeParts.focusFrame(c);', self.src('PadFocus.java', True))
        self.assertIn('if (dev.peanuts.ui.ThemeParts.glides(w.getContext())) { dev.peanuts.ui.FocusGlide.follow(w.getDecorView(), now); return; }',
                      self.src('PadFocus.java', True))
        # the sliding picked mark: none as built, where every choice keeps drawing its own
        self.assertIn('static boolean springs(Context c) {\n        Look l = look(c);\n        return !l.built && l.feel == Feel.SPRING;', java)
        self.assertIn('public static boolean slides(Context c) { return springs(c); }', java)
        self.assertIn('        if (!slides(c)) return;\n        Slide.to(group, chosen, made(c, look(c), p, fill, radiusPx, 0, 0));', java)
        picked = 'items[i].setBackground(on && !ThemeParts.slides(c) ? ThemeParts.surface(c, ThemeParts.Part.PRIMARY, col(c, R.color.bn_banana), dp(c, 11), 0, 0) : '
        self.assertIn(picked, self.src('Ui.java', True))
        self.assertIn(picked, self.src('PUi.java'))
        self.assertIn('l.setBackground(on && !ThemeParts.slides(a) ? ThemeParts.surface(a, ThemeParts.Part.PRIMARY, ', self.src('SettingsPage.java'))
        motion = self.src('Motion.java')
        self.assertIn('private static Interpolator ease() { fresh(); return spring ? ThemeParts.SPRING : OUT; }', motion)
        self.assertIn('private static int time(int ms) { fresh(); return spring ? Math.round(ms * ThemeParts.SPRING_TIME) : ms; }', motion)

    def test_the_shared_builders_ask_for_their_parts(self):
        """Every surface Ui and PUi make goes through ThemeParts; a plain round() is left only where no part applies (a mark's dot, a divider)"""
        want = {'Ui.java': {'CARD': 2, 'INNER': 1, 'TILE': 1, 'PILL': 6, 'ROW': 4, 'TAB': 1, 'TOPBAR': 1, 'COVER': 3, 'PRIMARY': 2},
                'PUi.java': {'CARD': 1, 'INNER': 1, 'TILE': 1, 'PILL': 3, 'ROW': 2, 'TOPBAR': 1, 'COVER': 3, 'PRIMARY': 2}}
        for name, parts in want.items():
            java = self.src(name, name == 'Ui.java')
            for part, n in parts.items():
                self.assertGreaterEqual(java.count('ThemeParts.Part.' + part), n, '%s %s' % (name, part))
            self.assertIn('ThemeParts.pressable(c, k == Kind.PRIMARY ? ThemeParts.Part.PRIMARY : ThemeParts.Part.BUTTON, fill', java, name)
            self.assertEqual(java.count('ThemeParts.cover(c, '), 3, name)   # a letter tile, a tile losing its picture, a picture
        for name, part in (('Strip.java', 'PROGRESS'), ('HomeDock.java', 'FIELD'), ('BottomPanel.java', 'TILE'), ('GamePage.java', 'CARD'),
                           ('GameSheet.java', 'CARD'), ('SettingsPage.java', 'CARD')):
            self.assertIn('ThemeParts.Part.' + part, self.src(name), name)
        self.assertIn('implements FocusGlide.Part', self.src('HomeShelf.java'))

    def test_widget_styles_and_their_drawables(self):
        xml = (RES / 'values/peanuts_parts.xml').read_text(encoding='utf-8')
        for style in ('PeanutsParts.Frost', 'PeanutsParts.Glass', 'PeanutsNoteWindow', 'PeanutsNote', 'PeanutsNoteReduced'):
            self.assertIn('<style name="%s"' % style, xml)
        for attr in ('switchStyle', 'seekBarStyle', 'checkboxStyle', 'radioButtonStyle', 'editTextStyle', 'alertDialogTheme'):
            self.assertIn('<item name="android:%s">' % attr, xml)
        for kind, name in re.findall(r'@(drawable|color|anim)/([a-z0-9_]+)', xml):
            folder = {'drawable': 'drawable', 'color': 'color', 'anim': 'anim'}[kind]
            self.assertTrue((RES / folder / (name + '.xml')).is_file(), name)
        parts = self.src('ThemeParts.java')
        for name in re.findall(r'return "(PeanutsParts\.[A-Za-z]+)";', parts):
            self.assertIn('<style name="%s"' % name, xml)
        self.assertIn('parts(c, t, k);', THEMES_JAVA.read_text(encoding='utf-8'))
        # a drawable made by a class of the app (the switch): the class is there, public, with the constructor the inflater calls
        for f in (RES / 'drawable').glob('pn_parts_*.xml'):
            for outer, inner in re.findall(r'class="dev\.peanuts\.ui\.([A-Za-z]+)\$([A-Za-z]+)"', f.read_text(encoding='utf-8')):
                java = self.src(outer + '.java')
                self.assertIn('public static final class %s extends Drawable {' % inner, java, f.name)
                self.assertNotRegex(java, r'\b%s\(\s*[A-Za-z]' % inner, '%s: only the no-argument constructor' % f.name)

    def test_the_switch_stands_still_under_reduced_motion(self):
        java = self.src('GlassSwitch.java')
        self.assertIn('boolean still = !Motion.on();', java)
        self.assertIn('if (Float.isNaN(pos) || still) { pos = goal; vel = 0; held = still ? 0f : heldGoal; heldVel = 0; }', java)
        self.assertIn('boolean moving = !still && ', java)
        xml = (RES / 'values/peanuts_parts.xml').read_text(encoding='utf-8')
        self.assertIn('<item name="android:track">@drawable/pn_parts_switch_track</item>', xml)
        self.assertIn('<item name="android:thumb">@drawable/pn_parts_switch_thumb</item>', xml)

    def test_quiet_text_is_readable_on_lens_glass(self):
        """Lens's field (Backdrop.lens: its ground and five pools of light moving over two minutes) under a glass panel's tint (Glass.READ of the card's
        colour): text and quiet text 4.5 : 1 and the focus 3 : 1 at every point, on a Thor's two screens, a phone held upright and a tablet"""
        back = self.src('Backdrop.java')
        pools = [[float(x.rstrip('f')) for x in row.split(',')] for row in
                 re.findall(r'\{(0\.\d+f(?:, *-?[\d.]+f){6})\}', back.split('POOLS = {')[1].split('};')[0])]
        cols = [int(x, 16) for x in re.findall(r'0x([0-9A-F]{8})', back.split('POOL_COLOURS = {')[1].split('};')[0])]
        ground = [int(x, 16) for x in re.findall(r'0x([0-9A-F]{8})', back.split('"lens-ground"')[1].split(';')[0])]
        self.assertEqual((len(pools), len(cols), len(ground)), (5, 5, 3))
        read = float(re.search(r'static final float READ = ([\d.]+)f;', self.src('Glass.java')).group(1))
        lens = styles()['Glass']
        rgb = lambda c: [(c >> 16) & 255, (c >> 8) & 255, c & 255]
        hexa = lambda v: '#FF%02X%02X%02X' % tuple(round(x) for x in v)
        card = rgb(int(lens['pnCard'][3:], 16))

        def field(x, y, fw, fh, t):
            dx, dy = fw * 0.35, fh
            k = max(0.0, min(1.0, (x * dx + y * dy) / (dx * dx + dy * dy)))
            i = 0 if k <= 0.55 else 1
            u = k / 0.55 if i == 0 else (k - 0.55) / 0.45
            a, b = rgb(ground[i]), rgb(ground[i + 1])
            out = [a[j] + (b[j] - a[j]) * u for j in range(3)]
            for n, p in enumerate(pools):
                ang = t * p[5] + p[6]
                px, py, r = fw * (p[0] + p[3] * math.sin(ang)), fh * (p[1] + p[4] * math.cos(ang * 1.31 + n)), max(fw, fh) * p[2]
                d = math.hypot(x - px, y - py) / r
                if d >= 1:
                    continue
                al = (cols[n] >> 24) / 255
                al = al * (1 - 0.6 * d / 0.45) if d < 0.45 else al * 0.4 * (1 - (d - 0.45) / 0.55)
                c = rgb(cols[n])
                out = [out[j] * (1 - al) + c[j] * al for j in range(3)]
            return out

        # the thin lines of light: the brightest one counted at every point, as if a line ran under every word (the glass blurs them by about their
        # width, so at 60 % of their own alpha)
        lines = [int(x, 16) for x in re.findall(r'0x([0-9A-F]{8})', back.split('LENS_LINES = {')[1].split('};')[0])]
        self.assertEqual(len(lines), 3)
        line = max(lines, key=lambda c: (c >> 24) * sum(rgb(c)))

        def lit(b):
            al = (line >> 24) / 255 * 0.6
            return [b[j] * (1 - al) + rgb(line)[j] * al for j in range(3)]

        for screen, fw, fh in (('Thor', 731, 822), ('phone', 412, 915), ('tablet', 1280, 800)):
            worst = None
            for t in range(0, 120, 10):
                for yi in range(0, 25):
                    for xi in range(0, 25):
                        b = lit(field(fw * xi / 24, fh * yi / 24, fw, fh, t))
                        panel = hexa([b[j] * (1 - read) + card[j] * read for j in range(3)])
                        if worst is None or contrast(lens['pnText2'], panel) < contrast(lens['pnText2'], worst):
                            worst = panel
            self.assertGreaterEqual(contrast(lens['pnText2'], worst), 4.5, '%s: quiet text on %s' % (screen, worst))
            self.assertGreaterEqual(contrast(lens['pnText'], worst), 4.5, '%s: text on %s' % (screen, worst))
            self.assertGreaterEqual(contrast(lens['pnAccent'], worst), 3, '%s: the focus on %s' % (screen, worst))

    def test_lens_moves_and_stops(self):
        back = self.src('Backdrop.java')
        self.assertIn('case Themes.GLASS: lens(c, ox, oy, fw, fh, vw, vh, t); break;', back)
        self.assertIn('Themes.GLASS.equals(k) || Themes.WINTER.equals(k))) return false;\n        return !reduced(c);', back)
        glass = self.src('Glass.java')
        self.assertIn('boolean live = now - liveAt >= LIVE_MS && Backdrop.live(r);', glass)
        self.assertIn('if (live || was == null || was != at) { e.setValue(at); v.invalidate(); }', glass)
        self.assertIn('if (Build.VERSION.SDK_INT >= 33 && !benderFailed) {', glass)
        self.assertIn('@android.annotation.TargetApi(33)\n    private static final class Bender {', glass)
        glide = self.src('FocusGlide.java')
        self.assertIn('boolean jump = alpha < 0.05f || was == null || !Motion.on();', glide)
        self.assertIn('|| !Motion.on()) { alpha = goal; invalidateSelf(); return; }', glide)   # no fade under reduced motion either
        self.assertIn('dev.peanuts.ui.FocusGlide.follow(w.getDecorView(), null);', self.src('PadFocus.java', True))   # a kept window loses its ring

    def test_every_note_goes_through_toasts(self):
        """Toasts shows a theme's glass note or Android's own Toast, so a screen that called Toast.makeText itself would skip the theme"""
        bad = []
        for f in sorted(APP.glob('*/java/**/*.java')):
            if f.name in ('Toasts.java',) or 'jvmtest' in f.parts:
                continue
            for n, line in enumerate(f.read_text(encoding='utf-8').splitlines(), 1):
                if re.search(r'(?<![\w.])Toast\.makeText\(', line):
                    bad.append('%s:%d' % (f.relative_to(APP), n))
        self.assertEqual(bad, [])
        toasts = self.src('Toasts.java')
        self.assertIn('if (a == null || a.isFinishing() || a.isDestroyed() || !ThemeParts.glassNotes(a)) { Toast.makeText(c, text, duration).show(); return; }', toasts)
        self.assertIn('w.addFlags(WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE | WindowManager.LayoutParams.FLAG_NOT_TOUCHABLE);', toasts)
        self.assertIn('lp.windowAnimations = style(a, Motion.on() ? "PeanutsNote" : "PeanutsNoteReduced");', toasts)

    def test_custom_exports_and_imports_its_parts(self):
        java = self.src('CustomTheme.java')
        self.assertIn('j.put("version", 2)', java)
        self.assertIn('.put("panels", panels(c)).put("corners", corners(c)).put("focus", focus(c));', java)
        self.assertIn('String panels = j.optString("panels", PANELS[0]), corners = j.optString("corners", CORNERS[0]), focus = j.optString("focus", FOCUSES[0]);', java)
        self.assertIn('if (!known(panels, PANELS).equals(panels) || !known(corners, CORNERS).equals(corners) || !known(focus, FOCUSES).equals(focus)) return false;', java)

    @unittest.skipUnless(shutil.which('javac') and shutil.which('java'), 'no JDK')
    def test_spring_jvm(self):
        with tempfile.TemporaryDirectory(prefix='spring_') as t:
            subprocess.run(['javac', '-encoding', 'UTF-8', '-Xlint:all', '-Werror', '-d', t, str(self.UI / 'Spring.java'),
                            str(APP / 'jvmtest/java/dev/peanuts/ui/SpringJvmTest.java')], check=True)
            r = subprocess.run(['java', '-cp', t, 'dev.peanuts.ui.SpringJvmTest'], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertRegex(r.stdout, r'^ok \d+')


if __name__ == '__main__':
    unittest.main()
