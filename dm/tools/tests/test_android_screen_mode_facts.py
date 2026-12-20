"""The launcher's Console mode row (ScreenMode.java) and firmware-font check (dev.peanuts.ui.FontGate) read game facts from the profile, not title IDs written in the
app (peanuts-docs/project/ARCHITECTURE.md P5): game.tsv screen_mode_free, screen_mode_handheld, screen_mode_note and needs_firmware_fonts (dm/games/README.md), carried by
build.gradle into Profile columns 50-53. The JVM part runs build.gradle's own closures (Groovy) over every profile, parses the rows with Profile.parse and checks
that the sets the keys give are exactly the lists the Java held before (FREE, PREFER_HANDHELD, PREFER_HANDHELD_LOW_RAM, NOTES, NEED_FONTS)."""
import glob
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
JAVA = REPO / 'android/app/src/main/java'
SRC = JAVA / 'dev/nxnative/android'
GRADLE = REPO / 'android/app/build.gradle'
GAMES = REPO / 'dm/games'

# The lists ScreenMode.java, FontGate.java and GameEnv.java held before the keys (the behaviour each game keeps)
OLD_FREE = {'010055D009F78000'}
OLD_NOTES = {'0100000000010000': "Handheld turns off this game's motion moves.",
             '010055D009F78000': 'Docked is 1080p and runs below 60 fps on some devices.',
             '01006BB00C6F0000': 'Docked is 1080p and dips below 60 fps on some devices.'}
OLD_PREFER_HANDHELD = {'01006BB00C6F0000'}
OLD_PREFER_HANDHELD_LOW_RAM = {'0100F7E00C70E000'}
OLD_NEED_FONTS = {'01008CF01BAAC000', '01006B601380E000'}

# Games whose profiles gained these keys after the move (the old lists plus these are what the profiles hold now)
ADDED_FREE = {'0100D9F01D474000'}   # Rhythm Heaven Groove: docked is the player's choice (#1558)
ADDED_NOTES = {'0100D9F01D474000': 'Docked: the game may ask for a TV latency check first (press A on every fourth beat).'}
OLD_FREE = OLD_FREE | ADDED_FREE
OLD_NOTES = {**OLD_NOTES, **ADDED_NOTES}

STUB = '''package dev.nxnative.android;
public final class BuildConfig {
    public static final String NX_PROFILES = "";
}
'''
HARNESS = '''package dev.nxnative.android;
import java.nio.file.*;
public final class ScreenFacts {
    public static void main(String[] a) throws Exception {
        for (Profile p : Profile.parse(new String(Files.readAllBytes(Paths.get(a[0])), "UTF-8")))
            System.out.println(p.titleId + "|" + (p.screenModeFree ? "1" : "") + "|" + p.screenModeHandheld + "|" + p.screenModeNote + "|" + (p.firmwareFonts ? "1" : ""));
    }
}
'''


def rows(t, key):
    return [l.split('\t') for l in (GAMES / t / 'game.tsv').read_text(encoding='utf-8').splitlines() if l.startswith(key + '\t')]


def titles():
    return sorted(p.parent.name for p in GAMES.glob('*/game.tsv'))


def columns(t):
    """build.gradle's columns 50-53 in Python (screenModeFreeOf, screenModeHandheldOf, screenModeNoteOf, firmwareFontsOf)"""
    one = lambda k: rows(t, k)[0][1].strip() if rows(t, k) and len(rows(t, k)[0]) > 1 else ''
    sm = rows(t, 'screen_mode')
    if sm:   # screen_mode <free|always|low_ram|default> [note]: the one row for the three older keys
        mode = sm[0][1].strip()
        note = re.sub(r'[\t\n\\"]', ' ', ' '.join(x.strip() for x in sm[0][2:] if x.strip()))
        return ['1' if mode == 'free' else '', mode if mode in ('always', 'low_ram') else '', note, '1' if one('needs_firmware_fonts') == '1' else '']
    note = rows(t, 'screen_mode_note')
    note = re.sub(r'[\t\n\\"]', ' ', ' '.join(x.strip() for x in note[0][1:] if x.strip())) if note else ''
    return ['1' if one('screen_mode_free') == '1' else '', one('screen_mode_handheld'), note, '1' if one('needs_firmware_fonts') == '1' else '']


def groovy_jar():
    found = sorted(glob.glob(os.path.expanduser('~/.gradle/wrapper/dists/gradle-*/*/gradle-*/lib/groovy-3*.jar')))
    found = [f for f in found if re.search(r'/groovy-3[0-9.]*\.jar$', f)]
    return found[-1] if found else None


def gradle_columns(ts):
    """{title: [columns 50-53]} from build.gradle's own closures, run by Groovy"""
    src = GRADLE.read_text(encoding='utf-8').splitlines()
    picked = []
    for n in ('tsvRows', 'screenModeRowOf', 'screenModeFreeOf', 'screenModeHandheldOf', 'screenModeNoteOf', 'firmwareFontsOf'):
        i = next(k for k, l in enumerate(src) if l.startswith('def ' + n + ' '))
        if src[i].rstrip().endswith(('->', '{')):
            j = next(k for k in range(i + 1, len(src)) if src[k] == '}')
            picked += src[i:j + 1]
        else:
            picked.append(src[i])
    script = ['class GradleException extends RuntimeException { GradleException(String m) { super(m) } }', 'def repo = new File(args[0])'] + picked
    script.append("args.drop(1).each { g -> println(([g, screenModeFreeOf(g), screenModeHandheldOf(g), screenModeNoteOf(g), firmwareFontsOf(g)]).join('|')) }")
    with tempfile.TemporaryDirectory() as d:
        (Path(d) / 'cols.groovy').write_text('\n'.join(script), encoding='utf-8')
        r = subprocess.run(['java', '-cp', groovy_jar(), 'groovy.ui.GroovyMain', str(Path(d) / 'cols.groovy'), str(REPO)] + ts, capture_output=True, text=True)
    if r.returncode: raise AssertionError(r.stderr[-2000:])
    return {l.split('|')[0]: l.split('|')[1:] for l in r.stdout.splitlines()}


def parse_with_profile(cols):
    """{title: (free, handheld, note, fonts)} as Profile.parse reads rows whose columns 50-53 are cols[title] (the others empty)"""
    table = []
    for t, c in cols.items():
        row = ['' for _ in range(54)]
        row[0], row[1], row[2], row[3], row[4] = t, t, '0', '', ''
        row[50:54] = c
        table.append('\t'.join(row))
    with tempfile.TemporaryDirectory() as d:
        (Path(d) / 'BuildConfig.java').write_text(STUB)
        (Path(d) / 'ScreenFacts.java').write_text(HARNESS)
        (Path(d) / 'table.tsv').write_text('\n'.join(table), encoding='utf-8')
        subprocess.run(['javac', '-Xlint:all', '-Werror', '-encoding', 'UTF-8', '-d', d, str(SRC / 'Profile.java'), str(Path(d) / 'BuildConfig.java'), str(Path(d) / 'ScreenFacts.java')],
                       check=True, capture_output=True, text=True)
        r = subprocess.run(['java', '-cp', d, 'dev.nxnative.android.ScreenFacts', str(Path(d) / 'table.tsv')], capture_output=True, text=True, check=True)
    return {l.split('|')[0]: tuple(l.split('|')[1:]) for l in r.stdout.splitlines()}


def sets(parsed):
    return ({t for t, v in parsed.items() if v[0] == '1'}, {t for t, v in parsed.items() if v[1] == 'always'}, {t for t, v in parsed.items() if v[1] == 'low_ram'},
            {t: v[2] for t, v in parsed.items() if v[2]}, {t for t, v in parsed.items() if v[3] == '1'})


class Wiring(unittest.TestCase):
    def test_no_title_ids_in_the_app_code(self):
        tid = re.compile(r'"0[14]00[0-9A-Fa-f]{12}"')
        for f in (SRC / 'ScreenMode.java', JAVA / 'dev/peanuts/ui/FontGate.java', JAVA / 'dev/peanuts/build/GameEnv.java'):
            self.assertIsNone(tid.search(f.read_text(encoding='utf-8')), f)

    def test_columns_after_thread_tuning(self):
        g = GRADLE.read_text(encoding='utf-8')
        self.assertIn('ueMallocOf(g), screenModeFreeOf(g), screenModeHandheldOf(g), screenModeNoteOf(g), firmwareFontsOf(g), ', g)
        p = (SRC / 'Profile.java').read_text(encoding='utf-8')
        for line in ('p.screenModeFree = c.length > 50 && c[50].equals("1");', 'p.screenModeHandheld = c.length > 51 ? c[51] : "";',
                     'p.screenModeNote = c.length > 52 ? c[52] : "";', 'p.firmwareFonts = c.length > 53 && c[53].equals("1");'):
            self.assertIn(line, p)
        sm = (SRC / 'ScreenMode.java').read_text(encoding='utf-8')
        for use in ('p.screenModeFree', 'p.screenModeNote', 'p.screenModeHandheld.equals(when)', 'preferHandheld(id, "low_ram")', 'preferHandheld(id, "always")'):
            self.assertIn(use, sm)
        fg = (JAVA / 'dev/peanuts/ui/FontGate.java').read_text(encoding='utf-8')
        self.assertIn('getDeclaredField("firmwareFonts")', fg)

    def test_python_reading_gives_the_old_lists(self):
        parsed = {t: tuple(columns(t)) for t in titles()}
        self.assertEqual(sets(parsed), (OLD_FREE, OLD_PREFER_HANDHELD, OLD_PREFER_HANDHELD_LOW_RAM, OLD_NOTES, OLD_NEED_FONTS))

    def test_game_py_refuses_bad_rows(self):
        sys.path.insert(0, str(GAMES)); import game
        src = (GAMES / '010055D009F78000/game.tsv').read_text(encoding='utf-8')
        for bad in (src.replace('op_mode\thandheld\n', 'op_mode\tconsole\n'), src.replace('screen_mode\tfree\t', 'screen_mode\tyes\t'),
                    src + 'screen_mode_handheld\tlow_ram\n', src + 'screen_mode_note\tsecond\n', src + 'needs_firmware_fonts\t2\n'):
            with tempfile.TemporaryDirectory() as d:
                (Path(d) / '010055D009F78000').mkdir()
                (Path(d) / '010055D009F78000/game.tsv').write_text(bad, encoding='utf-8')
                with self.assertRaises(SystemExit): game.header(game.Game(Path(d) / '010055D009F78000'))


@unittest.skipUnless(shutil.which('javac') and shutil.which('java'), 'no JDK')
class KeysEqualOldLists(unittest.TestCase):
    def test_profile_parse_of_the_python_columns(self):
        self.assertEqual(sets(parse_with_profile({t: columns(t) for t in titles()})),
                         (OLD_FREE, OLD_PREFER_HANDHELD, OLD_PREFER_HANDHELD_LOW_RAM, OLD_NOTES, OLD_NEED_FONTS))

    @unittest.skipUnless(groovy_jar(), "needs Gradle's Groovy (~/.gradle/wrapper/dists)")
    def test_build_gradle_closures_then_profile_parse(self):
        cols = gradle_columns(titles())
        self.assertEqual(sorted(cols), titles())
        for t in titles():
            self.assertEqual(cols[t], columns(t), t)
        self.assertEqual(sets(parse_with_profile(cols)), (OLD_FREE, OLD_PREFER_HANDHELD, OLD_PREFER_HANDHELD_LOW_RAM, OLD_NOTES, OLD_NEED_FONTS))


if __name__ == '__main__':
    unittest.main()
