"""The frame rate caps every release game offers (peanuts/release-titles.txt), pinned: each profile's game.tsv turned into the launcher's profile columns the way
android/app/build.gradle does (checked against build.gradle's own closures when Gradle's Groovy is at hand), parsed by Profile.java and passed through FrameRateCaps.java,
the policy Game settings, the in-game panel, the stats page and adb share (Prefs.offeredCaps). Before a first run and before Prepare: the fps_target list from the profile
alone (FrameRateCaps.startRates with no pack), Game owned alone unless every main has an fps_lock row of a rate kind; Prepare's main.fixups.tsv and a run add the
rest (GitHub issue #2238). From the fps cap audit (pn-build/fps-cap-audit.md, 2026-11-24): B1 opt-in present pacing up to 60, B3 the profile's
fps_target as the default, B4 a frame step only from a FRAME_STEP the patches define, B5 caps above 60 only on a display that shows them, 40 and 45 where engine rows hold them."""
import glob
import os
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
JAVA = REPO / 'android/app/src/main/java/dev/nxnative/android'
GRADLE = REPO / 'android/app/build.gradle'
GAMES = REPO / 'dm/games'
VSYNC_KINDS = {'vsyncs_i32', 'min_vsyncs_i32', 'extra_vsyncs_u8', 'mode_u32', 'ticks_u32', 'interval_i32', 'interval_mode_u32'}   # build.gradle vsyncKinds (ticks_u32 presents in whole vsyncs)
STUB = 'package dev.nxnative.android;\npublic final class BuildConfig { public static final String NX_PROFILES = ""; }\n'
HARNESS = r'''package dev.nxnative.android;
import java.nio.file.*;
import java.util.*;
public class FrameRateGames {
    static String word(int v, boolean limited) { return limited ? (v == -2 ? "own" : v == 0 ? "60" : String.valueOf(v)) : (v == 0 ? "own" : String.valueOf(v)); }
    static String list(int[] menu, int[] offered, boolean limited) {
        StringBuilder b = new StringBuilder();
        for (int v : menu) if (FrameRateCaps.contains(offered, v)) b.append(b.length() > 0 ? "," : "").append(word(v, limited));
        return b.toString();
    }
    public static void main(String[] a) throws Exception {
        for (Profile p : Profile.parse(new String(Files.readAllBytes(Paths.get(a[0])), "UTF-8"))) {
            boolean lim = FrameRateCaps.limited(p);
            StringBuilder out = new StringBuilder(p.titleId).append('|').append(lim ? "limit" : "target").append('|').append(FrameRateCaps.steps(p) ? "steps" : "-");
            for (int hz : new int[] {60, 90, 120}) {
                int[] offered = lim ? FrameRateCaps.paceOffered(p, hz) : FrameRateCaps.targetCaps(p, FrameRateCaps.startRates(p, null));
                out.append('|').append(list(lim ? FrameRateCaps.menu() : FrameRateCaps.targetMenu(), offered, lim));
            }
            int d = FrameRateCaps.targetDefault(p, null);
            out.append('|').append(lim ? "-" : d < 0 ? "profile " + p.fpsTarget : String.valueOf(d));
            out.append('|').append(FrameRateCaps.above60(lim ? FrameRateCaps.paceOffered(p, 120) : new int[0]) ? "high" : "-");
            System.out.println(out);
        }
    }
}
'''

# Per release game: list (frame limit list "limit", fps_target list "target"), Hold 60 fps row, the caps on a 60 Hz / 90 Hz / 120 Hz display, the fps_target list's default
# with no choice and no main screen cap set ("profile N": the profile's own target), whether "Above 60 fps is experimental" shows on a 120 Hz display


def rows(t, key):
    p = GAMES / t / 'game.tsv'
    if not p.is_file(): return []
    return [l.rstrip('\n').split('\t') for l in p.read_text(encoding='utf-8').splitlines() if l.startswith(key + '\t')]


def lock_kinds():
    """{main build: [kind, ...]} of every profile's fps_lock rows (build.gradle lockKinds)"""
    kinds = {}
    for t in sorted(p.parent.name for p in GAMES.glob('*/game.tsv')):
        for c in rows(t, 'fps_lock'):
            if len(c) > 2: kinds.setdefault(c[1].strip(), []).append(c[2].strip())
    return kinds


def columns(t, kinds):
    """The frame rate columns of t's BuildConfig.NX_PROFILES line, as build.gradle writes them: {column index: value}"""
    def one(k):
        rs = rows(t, k)
        return rs[0][1].strip() if rs and len(rs[0]) > 1 else ''
    fl = one('fps_limit')
    ft = rows(t, 'fps_target')
    pp, pt = GAMES / t / 'patches.py', GAMES / t / 'patches.tsv'
    text = pp.read_text(encoding='utf-8', errors='replace') if pp.is_file() else ''
    table = pt.read_text(encoding='utf-8', errors='replace') if pt.is_file() else ''
    stub = re.search(r'(?m)^\s*FRAME_STEP\s*=', text) is not None or re.search(r'(?m)^step_(put|reloc_site)\t', table) is not None   # as build.gradle stepsOf
    steps = bool(rows(t, 'fps_steps')) or (bool(ft) and len(ft[0]) > 1 and ft[0][1].strip() != '0' and stub)
    only = [w for r in rows(t, 'android_builds') for v in r[1:] for w in v.split()]
    mains = [next((x[5:] for x in c[3:] if x.startswith('main=')), None) for c in rows(t, 'build') if not only or c[1].strip() in only]
    mains = [m for m in mains if m]
    rates = '40,45' if mains and all(any(k not in VSYNC_KINDS for k in kinds.get(m, [])) for m in mains) else ''
    target = one('fps_target')
    return {13: '1' if rows(t, 'fps_decouple') else '', 15: '' if fl in ('', '0') else fl, 17: '1' if rows(t, 'fps_limit_present') else '', 18: '1' if steps else '',
            31: one('fps_limit_max'), 32: ';'.join(','.join(c[1:6]) for c in rows(t, 'fpslocker') + rows(t, 'fps_memory')),
            33: ';'.join(','.join(c[1:5]) for c in rows(t, 'fpslocker_plan') + rows(t, 'fps_plan')), 34: one('fps_limit_min'), 35: one('fps_modes'),
            36: ';'.join(','.join(c[1:5]) for c in rows(t, 'fps_plan_120')), 37: '1' if rows(t, 'fps_step_elapsed') else '', 38: '1' if rows(t, 'fps_owned_default') else '',
            41: target if re.fullmatch(r'[1-9][0-9]*', target) else '', 42: rates, 54: ';'.join(','.join(c[1:7]) for c in rows(t, 'fps_lock')), 55: ';'.join(','.join(c[1:6]) for c in rows(t, 'drs_floor'))}


def release():
    return [t for t in (REPO / 'peanuts/release-titles.txt').read_text().split() if t.strip()]


def table(titles):
    kinds = lock_kinds()
    out = []
    for t in titles:
        c = ['' for _ in range(56)]
        c[0], c[1], c[2] = t, t, '0'
        for k, v in columns(t, kinds).items(): c[k] = v
        out.append('\t'.join(c))
    return '\n'.join(out)


def run_harness(titles):
    with tempfile.TemporaryDirectory() as d:
        (Path(d) / 'BuildConfig.java').write_text(STUB)
        (Path(d) / 'FrameRateGames.java').write_text(HARNESS)
        (Path(d) / 'table.tsv').write_text(table(titles), encoding='utf-8')
        subprocess.run(['javac', '-encoding', 'UTF-8', '-d', d, str(JAVA / 'Profile.java'), str(JAVA / 'FrameRateCaps.java'), str(Path(d) / 'BuildConfig.java'), str(Path(d) / 'FrameRateGames.java')],
                       check=True, capture_output=True, text=True)
        r = subprocess.run(['java', '-cp', d, 'dev.nxnative.android.FrameRateGames', str(Path(d) / 'table.tsv')], capture_output=True, text=True, check=True)
        return {l.split('|')[0]: tuple(l.split('|')[1:]) for l in r.stdout.splitlines()}


def groovy_jar():
    found = sorted(glob.glob(os.path.expanduser('~/.gradle/wrapper/dists/gradle-*/*/gradle-*/lib/groovy-3*.jar')))
    found = [f for f in found if re.search(r'/groovy-3[0-9.]*\.jar$', f)]
    return found[-1] if found else None


@unittest.skipUnless(shutil.which('javac') and shutil.which('java'), 'needs a JDK')
class ReleaseGameCaps(unittest.TestCase):
    def test_every_release_game_offers_its_pinned_caps(self):
        got = run_harness(release())
        self.assertEqual(sorted(got), sorted(release()))
        for t in release():
            with self.subTest(game=t, name=EXPECTED[t][0]):
                self.assertEqual(got[t], EXPECTED[t][1:])

    def test_must_haves_where_the_game_holds_them(self):
        """30 and 60 on every game whose list has more than Game owned, unless its profile names the rates (fps_modes: Sparking! ZERO's battle step is 1/60 s)"""
        got = run_harness(release())
        for t, v in got.items():
            caps = v[3].split(',')
            if caps != ['own'] and not rows(t, 'fps_modes'):
                with self.subTest(game=t):
                    self.assertIn('30', caps); self.assertIn('60', caps)

    def test_b1_present_pacing_profiles_reach_the_frame_limit_list(self):
        got = run_harness(release())
        for t in release():
            if rows(t, 'fps_limit_present'):
                with self.subTest(game=t):
                    self.assertEqual(got[t][0], 'limit')
                    self.assertTrue(got[t][3].startswith('own,'))

    def test_b4_only_a_defined_frame_step_gives_hold_60(self):
        """Hold 60 fps (Prefs.steps): Age of Calamity only. Link's Awakening's patches.py names FRAME_STEP in its header comment only (it had the row, doing nothing);
        Astral Chain, Breath of the Wild, Metroid Dread and Tears of the Kingdom define a frame step but step by elapsed time or a clock plan"""
        got = run_harness(release())
        # PEANUTS: Paper Mario: The Thousand-Year Door defines a frame step too (its patches.py FRAME_STEP, on the release list 2026-12-01)
        self.assertEqual(sorted(t for t, v in got.items() if v[1] == 'steps'), ['01002B00111A2000', '0100ECD018EBE000'])
        kinds = lock_kinds()
        # PEANUTS: plus Paper Mario: The Thousand-Year Door (frame step, 2026-12-01)
        self.assertEqual(sorted(t for t in release() if columns(t, kinds)[18] == '1'),
                         sorted(['01002B00111A2000', '01007300020FA000', '01007EF00011E000', '010093801237C000', '0100ECD018EBE000', '0100F2C0115B6000']))

    def test_b5_nothing_above_the_display(self):
        got = run_harness(release())
        for t, v in got.items():
            with self.subTest(game=t):
                self.assertFalse({'90', '120'} & set(v[2].split(',')))
                self.assertNotIn('120', v[3].split(','))

    @unittest.skipUnless(groovy_jar(), "needs Gradle's Groovy (~/.gradle/wrapper/dists)")
    def test_columns_match_build_gradle(self):
        """The emulation above against build.gradle's own closures, run by Groovy, for every release game"""
        src = GRADLE.read_text(encoding='utf-8').splitlines()
        names = ['tsvRows', 'androidBuildsOf', 'decoupleOf', 'fpsLimitOf', 'fpsLimitMaxOf', 'fpsLockerOf', 'fpsLimitMinOf', 'fpsModesOf', 'fpsPlan120Of', 'fpsLockerPlanOf',
                 'presentOnlyOf', 'stepsOf', 'fpsTargetOf', 'lockKinds', 'vsyncKinds', 'fpsRatesOf', 'fpsLockOf', 'drsFloorOf']
        picked = []
        for n in names:
            i = next(k for k, l in enumerate(src) if l.startswith('def ' + n + ' '))
            if src[i].rstrip().endswith(('->', '{')):
                j = next(k for k in range(i + 1, len(src)) if src[k] == '}')
                picked += src[i:j + 1]
            else:
                picked.append(src[i])
        cols = {13: 'decoupleOf', 15: 'fpsLimitOf', 17: 'presentOnlyOf', 18: 'stepsOf', 31: 'fpsLimitMaxOf', 32: 'fpsLockerOf', 33: 'fpsLockerPlanOf', 34: 'fpsLimitMinOf',
                35: 'fpsModesOf', 36: 'fpsPlan120Of', 41: 'fpsTargetOf', 42: 'fpsRatesOf', 54: 'fpsLockOf', 55: 'drsFloorOf'}
        script = ['class GradleException extends RuntimeException { GradleException(String m) { super(m) } }', f'def repo = new File({str(REPO)!r})'] + picked
        script.append('args.each { g -> println(([g] + [' + ', '.join(f'{f}(g)' for f in cols.values()) + "]).join('|')) }")
        with tempfile.TemporaryDirectory() as d:
            (Path(d) / 'cols.groovy').write_text('\n'.join(script).replace("'" + str(REPO) + "'", '"' + str(REPO) + '"'), encoding='utf-8')
            r = subprocess.run(['java', '-cp', groovy_jar(), 'groovy.ui.GroovyMain', str(Path(d) / 'cols.groovy')] + release(), capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr[-2000:])
        kinds = lock_kinds()
        for line in r.stdout.splitlines():
            f = line.split('|')
            mine = columns(f[0], kinds)
            with self.subTest(game=f[0]):
                self.assertEqual(f[1:], [mine[k] for k in cols])


EXPECTED = {
    '0100000000010000': ('Super Mario Odyssey', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '0100000011D90000': ('Pokémon Brilliant Diamond', 'limit', '-', 'own,60,45,40,30', 'own,90,60,45,40,30', 'own,120,90,60,45,40,30', '-', 'high'),
    '010015100B514000': ('Super Mario Bros. Wonder', 'limit', '-', 'own,60,45,40,30,20', 'own,90,60,45,40,30,20', 'own,120,90,60,45,40,30,20', '-', 'high'),
    '0100152000022000': ('Mario Kart 8 Deluxe', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '010018E011D92000': ('Pokémon Shining Pearl', 'limit', '-', 'own,60,45,40,30', 'own,90,60,45,40,30', 'own,120,90,60,45,40,30', '-', 'high'),
    '01001B300B9BE000': ('Diablo III: Eternal Collection', 'limit', '-', 'own,60,45,40,30,20', 'own,90,60,45,40,30,20', 'own,120,90,60,45,40,30,20', '-', 'high'),
    '01001F5010DFA000': ('Pokémon Legends: Arceus', 'limit', '-', 'own,60,45,40,30,20', 'own,90,60,45,40,30,20', 'own,120,90,60,45,40,30,20', '-', 'high'),
    '010028600EBDA000': ("Super Mario 3D World + Bowser's Fury", 'target', '-', 'own', 'own', 'own', '60', '-'),
    '01002DA013484000': ('The Legend of Zelda: Skyward Sword HD', 'limit', '-', 'own,60,45,40,30,20', 'own,90,60,45,40,30,20', 'own,120,90,60,45,40,30,20', '-', 'high'),
    '01003E601E324000': ('DRAGON QUEST III HD-2D Remake', 'limit', '-', 'own,60,45,40,30,20', 'own,90,60,45,40,30,20', 'own,120,90,60,45,40,30,20', '-', 'high'),
    '0100453019AA8000': ('Xenoblade Chronicles X: Definitive Edition', 'limit', '-', 'own,60,30', 'own,60,30', 'own,120,60,30', '-', 'high'),
    '01004D300C5AE000': ('Kirby and the Forgotten Land', 'limit', '-', 'own,60,45,40,30,20', 'own,90,60,45,40,30,20', 'own,120,90,60,45,40,30,20', '-', 'high'),
    '010051F0207B2000': ('Tomodachi Life: Living the Dream', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '01005270232F2000': ('OCTOPATH TRAVELER 0', 'limit', '-', 'own,60,45,40,30,20', 'own,90,60,45,40,30,20', 'own,120,90,60,45,40,30,20', '-', 'high'),
    '010055D009F78000': ('Fire Emblem: Three Houses', 'limit', '-', 'own,60,45,40,30,20', 'own,60,45,40,30,20', 'own,60,45,40,30,20', '-', '-'),
    '01005CA01580E000': ('Persona 5 Royal', 'limit', '-', 'own,60,45,40,30,20', 'own,90,60,45,40,30,20', 'own,120,90,60,45,40,30,20', '-', 'high'),
    '0100606026F12000': ('FINAL FANTASY RESONANCE', 'limit', '-', 'own,60,45,40,30,20', 'own,90,60,45,40,30,20', 'own,120,90,60,45,40,30,20', '-', 'high'),
    '010069401ADB8000': ('Unicorn Overlord', 'limit', '-', 'own,60,45,40,30,20', 'own,90,60,45,40,30,20', 'own,120,90,60,45,40,30,20', '-', 'high'),
    '01006B601380E000': ("Kirby's Return to Dream Land Deluxe", 'target', '-', 'own', 'own', 'own', '60', '-'),
    '01006BB00C6F0000': ("The Legend of Zelda: Link's Awakening", 'limit', '-', 'own,60,30', 'own,60,30', 'own,60,30', '-', '-'),
    '01006F8002326000': ('Animal Crossing: New Horizons', 'limit', '-', 'own,60', 'own,60', 'own,60', '-', '-'),   # PEANUTS: Game owned or the 60 fps variant (speedfix60)
    '01007300020FA000': ('Astral Chain', 'limit', '-', 'own,60,45,40,30,20', 'own,90,60,45,40,30,20', 'own,120,90,60,45,40,30,20', '-', 'high'),
    '01007EF00011E000': ('The Legend of Zelda: Breath of the Wild', 'limit', '-', 'own,60,45,40,30,20', 'own,90,60,45,40,30,20', 'own,120,90,60,45,40,30,20', '-', 'high'),
    '01008CF01BAAC000': ('The Legend of Zelda: Echoes of Wisdom', 'target', '-', 'own', 'own', 'own', 'profile 60', '-'),
    '01008DB008C2C000': ('Pokémon Shield', 'target', '-', 'own', 'own', 'own', 'profile 60', '-'),
    '010093801237C000': ('Metroid Dread', 'limit', '-', 'own,60,45,40,30,20', 'own,90,60,45,40,30,20', 'own,120,90,60,45,40,30,20', '-', 'high'),
    '01009720213B0000': ('Captain Tsubasa 2: World Fighters', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '010097F018538000': ('DAVE THE DIVER', 'limit', '-', 'own,60,45,40,30,20', 'own,90,60,45,40,30,20', 'own,120,90,60,45,40,30,20', '-', 'high'),
    '010099A00BC1E000': ('Resident Evil 4', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '0100A0F00DA68000': ('Monster Sanctuary', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '0100A6301214E000': ('Fire Emblem Engage', 'limit', '-', 'own,60,30,20', 'own,60,30,20', 'own,60,30,20', '-', '-'),
    '0100ABF008968000': ('Pokémon Sword', 'target', '-', 'own', 'own', 'own', 'profile 60', '-'),
    '0100AD80208A8000': ('Demon Slayer -Kimetsu no Yaiba- The Hinokami Chronicles 2', 'limit', '-', 'own,60,45,40,30,20', 'own,90,60,45,40,30,20', 'own,120,90,60,45,40,30,20', '-', 'high'),
    '0100B63016916000': ('My Time at Sandrock', 'limit', '-', 'own,60,45,40,30,20', 'own,90,60,45,40,30,20', 'own,120,90,60,45,40,30,20', '-', 'high'),
    '0100B8E016F76000': ('NieR:Automata The End of YoRHa Edition (Asian release)', 'limit', '-', 'own,60,45,40,30', 'own,60,45,40,30', 'own,60,45,40,30', '-', '-'),
    '0100BA4026E94000': ("Castlevania: Belmont's Curse", 'limit', '-', 'own,60,45,40,30', 'own,60,45,40,30', 'own,60,45,40,30', '-', '-'),   # PEANUTS: fps_limit 60, fps_limit_min 30
    '0100C2901153C000': ('Yoru, Tomosu', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '0100C49025D3E000': ('EA Sports FC 27', 'target', '-', 'own,60,45,40,30,20,15', 'own,60,45,40,30,20,15', 'own,60,45,40,30,20,15', 'profile 30', '-'),
    '0100C510166F0000': ('Chained Echoes', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '0100DCA0064A6000': ("Luigi's Mansion 3", 'limit', '-', 'own,60,45,40,30,20', 'own,90,60,45,40,30,20', 'own,120,90,60,45,40,30,20', '-', 'high'),
    '0100F2C0115B6000': ('The Legend of Zelda: Tears of the Kingdom', 'limit', '-', 'own,60,45,40,30,20', 'own,90,60,45,40,30,20', 'own,120,90,60,45,40,30,20', '-', 'high'),
    '0100F43008C44000': ('Pokémon Legends: Z-A', 'limit', '-', 'own,60,45,40,30,20', 'own,90,60,45,40,30,20', 'own,120,90,60,45,40,30,20', '-', 'high'),
    '0100F9F00C696000': ('Crash Team Racing Nitro-Fueled', 'limit', '-', 'own,60,45,40,30,20', 'own,90,60,45,40,30,20', 'own,120,90,60,45,40,30,20', '-', 'high'),
    '0100DAE01E4C8000': ('STORY OF SEASONS: Grand Bazaar', 'limit', '-', 'own,60,45,40,30,20', 'own,90,60,45,40,30,20', 'own,120,90,60,45,40,30,20', '-', 'high'),
    '01006AE02236C000': ('Double Dragon Revive', 'limit', '-', 'own,60,45,40,30,20', 'own,90,60,45,40,30,20', 'own,120,90,60,45,40,30,20', '-', 'high'),
    '01007A2027548000': ('Trails in the Sky 2nd Chapter', 'limit', '-', 'own,60,45,40,30,20', 'own,90,60,45,40,30,20', 'own,120,90,60,45,40,30,20', '-', 'high'),
    '010035F022078000': ('DRAGON BALL: Sparking! ZERO', 'limit', '-', 'own,60', 'own,60', 'own,60', '-', '-'),
    '0100A3D008C5C000': ('Pokémon Scarlet', 'limit', '-', 'own,60,45,40,30,20', 'own,90,60,45,40,30,20', 'own,120,90,60,45,40,30,20', '-', 'high'),
    '01008F6008C5E000': ('Pokémon Violet', 'limit', '-', 'own,60,45,40,30,20', 'own,90,60,45,40,30,20', 'own,120,90,60,45,40,30,20', '-', 'high'),
    '010051C0134F8000': ('DRAGON BALL Z: KAKAROT + A NEW POWER AWAKENS SET', 'limit', '-', 'own,60,45,40,30,20', 'own,90,60,45,40,30,20', 'own,120,90,60,45,40,30,20', '-', 'high'),
    '01008BC024FDE000': ('STEINS;GATE RE:BOOT', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '01002B00111A2000': ('Hyrule Warriors: Age of Calamity', 'limit', 'steps', 'own,60,30', 'own,60,30', 'own,60,30', '-', '-'),
    '01002C9022770000': ('Trails in the Sky 1st Chapter', 'limit', '-', 'own,60,45,40,30,20', 'own,60,45,40,30,20', 'own,60,45,40,30,20', '-', '-'),
    '01006000040C2000': ("Yoshi's Crafted World", 'limit', '-', 'own,60,45,30,20', 'own,60,45,30,20', 'own,60,45,30,20', '-', '-'),
    '0100DE501433A000': ('Tetris Effect: Connected', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '0100F4300BF2C000': ('New Pokémon Snap', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '010062E01FE0C000': ('Digimon Story Time Stranger', 'limit', '-', 'own,60,45,40,30,20', 'own,90,60,45,40,30,20', 'own,120,90,60,45,40,30,20', '-', 'high'),
    '0100F7E00C70E000': ('Hogwarts Legacy', 'limit', '-', 'own,60,45,40,30,20', 'own,60,45,40,30,20', 'own,60,45,40,30,20', '-', '-'),
    '010065301A2E0000': ('Star Ocean The Second Story R', 'limit', '-', 'own,60,30,20', 'own,60,30,20', 'own,60,30,20', '-', '-'),
    '010075101EF84000': ('Stray', 'target', '-', 'own', 'own', 'own', 'profile 60', '-'),
    '01003FC01670C000': ('13 Sentinels: Aegis Rim', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '01009BF0072D4000': ('Captain Toad: Treasure Tracker', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '0100300012F2A000': ('Advance Wars 1+2: Re-Boot Camp', 'limit', '-', 'own,60,30,20', 'own,60,30,20', 'own,60,30,20', '-', '-'),
    '0100755017EE0000': ('FANTASY LIFE i: The Girl Who Steals Time', 'limit', '-', 'own,60,45,40,30,20', 'own,60,45,40,30,20', 'own,60,45,40,30,20', '-', '-'),
    '010003F003A34000': ("Pokémon: Let's Go, Pikachu!", 'target', '-', 'own', 'own', 'own', '60', '-'),
    '0100187003A36000': ("Pokémon: Let's Go, Eevee!", 'target', '-', 'own', 'own', 'own', '60', '-'),
    '0100F9D023176000': ('Viewfinder', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '010089B01AB44000': ('SPY×ANYA: Operation Memories', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '0100BC0018138000': ('Super Mario RPG', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '0100563010E0C000': ('WarioWare: Get It Together!', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '0100739018020000': ('LEGO 2K Drive', 'limit', '-', 'own,60,45,40,30,20', 'own,60,45,40,30,20', 'own,60,45,40,30,20', '-', '-'),
    '010085500130A000': ('LEGO CITY UNDERCOVER', 'limit', '-', 'own,60,45,40,30,20', 'own,90,60,45,40,30,20', 'own,120,90,60,45,40,30,20', '-', 'high'),
    '01006F600FFC8000': ('LEGO MARVEL Super Heroes', 'limit', '-', 'own,60,45,40,30,20', 'own,90,60,45,40,30,20', 'own,120,90,60,45,40,30,20', '-', 'high'),
    '0100A7C01B792000': ('Minecraft Dungeons II', 'limit', '-', 'own,60,45,40,30,20', 'own,60,45,40,30,20', 'own,60,45,40,30,20', '-', '-'),
    '01003D100E9C6000': ('The Witcher 3: Wild Hunt — Complete Edition', 'limit', '-', 'own,60,45,40,30,20', 'own,90,60,45,40,30,20', 'own,120,90,60,45,40,30,20', '-', 'high'),
    '01003D200BAA2000': ('Pokémon Mystery Dungeon: Rescue Team DX', 'target', '-', 'own', 'own', 'own', '60', '-'),
    # PEANUTS: the eleven games on the 0.1.9 release list (2026-11-27)
    '01008FE00E2F6000': ('One Piece: Pirate Warriors 4', 'limit', '-', 'own,60,30', 'own,60,30', 'own,60,30', '-', '-'),
    '0100EB100AB42000': ('FINAL FANTASY XII THE ZODIAC AGE', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '01000EA014150000': ('FINAL FANTASY (Pixel Remaster)', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '0100C5000F294000': ('Battle Brothers', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '010093C0215B4000': ('The Hundred Line -Last Defense Academy-', 'limit', '-', 'own,60,30', 'own,60,30', 'own,60,30', '-', '-'),
    '0100A9D01C446000': ('DRAGON QUEST VII Reimagined', 'target', '-', 'own', 'own', 'own', 'profile 60', '-'),
    '01008C0016544000': ('Sea of Stars', 'limit', '-', 'own,60,45,40,30', 'own,90,60,45,40,30', 'own,120,90,60,45,40,30', '-', 'high'),   # PEANUTS: #937, present pacing, fps_limit 60, 30 to 120
    '01001BB01E8E2000': ('FANTASIAN Neo Dimension', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '01004BC0166CC000': ('CRISIS CORE –FINAL FANTASY VII– REUNION', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '0100ACD0163D0000': ('Batman: Arkham Knight', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '010057D006492000': ('OCTOPATH TRAVELER', 'limit', '-', 'own,60,45,40,30', 'own,60,45,40,30', 'own,60,45,40,30', '-', '-'),   # PEANUTS: #886, the Warehouse t.MaxFPS row, fps_limit 60, 30 to 60
    # PEANUTS: Xenoblade Chronicles 2 and 3 on the 0.1.10 release list (2026-11-27)
    '0100E95004038000': ('Xenoblade Chronicles 2', 'limit', '-', 'own,60,30', 'own,60,30', 'own,60,30', '-', '-'),
    '010074F013262000': ('Xenoblade Chronicles 3', 'limit', '-', 'own,60,30', 'own,60,30', 'own,60,30', '-', '-'),
    # PEANUTS: Cult of the Lamb, Super Smash Bros. Ultimate and OCTOPATH TRAVELER II on the 0.1.10 release list (2026-11-28)
    '01002E7016C46000': ('Cult of the Lamb', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '01006A800016E000': ('Super Smash Bros. Ultimate', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '0100A3501946E000': ('OCTOPATH TRAVELER II', 'target', '-', 'own', 'own', 'own', 'profile 60', '-'),
    # PEANUTS: THE HOUSE OF THE DEAD: Remake and 2: Remake, and Trails through Daybreak II on the 0.1.10 release list (2026-11-28)
    '010088401495E000': ('THE HOUSE OF THE DEAD: Remake', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '01007A3024D10000': ('THE HOUSE OF THE DEAD 2: Remake', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '0100F6701FED4000': ('The Legend of Heroes: Trails through Daybreak II', 'target', '-', 'own', 'own', 'own', '60', '-'),
    # PEANUTS: Resident Evil 6, Ōkami HD, MotoGP 25, Bluey: The Videogame, DRAGON BALL FIGHTERZ and Crash Bandicoot N. Sane Trilogy on the 0.1.10 release list (2026-11-29)
    '01002A000CD48000': ('Resident Evil 6', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '0100276009872000': ('Ōkami HD', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '01006C7021024000': ('MotoGP 25', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '01008C2019598000': ('Bluey: The Videogame', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '0100A250097F0000': ('DRAGON BALL FIGHTERZ', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '0100D1B006744000': ('Crash Bandicoot N. Sane Trilogy', 'limit', '-', 'own,60,30', 'own,60,30', 'own,60,30', '-', '-'),
    # PEANUTS: NARUTO X BORUTO Ultimate Ninja STORM CONNECTIONS (EU and US releases), Mega Man Star Force Legacy Collection and Untitled Goose Game on the 0.1.10 release list (2026-11-29)
    '01005A20190A6000': ('NARUTO X BORUTO Ultimate Ninja STORM CONNECTIONS', 'limit', '-', 'own,60,45,40,30,20', 'own,60,45,40,30,20', 'own,60,45,40,30,20', '-', '-'),
    '0100D2D0190A4000': ('NARUTO X BORUTO Ultimate Ninja STORM CONNECTIONS (US release)', 'limit', '-', 'own,60,45,40,30,20', 'own,60,45,40,30,20', 'own,60,45,40,30,20', '-', '-'),
    '0100C99024EDE000': ('Mega Man Star Force Legacy Collection', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '010082400BCC6000': ('Untitled Goose Game', 'limit', '-', 'own,60,45,40,30', 'own,90,60,45,40,30', 'own,120,90,60,45,40,30', '-', 'high'),
    # PEANUTS: Kirby Star Allies, Bayonetta 3 and Xenoblade Chronicles: Definitive Edition on the 0.1.10 release list (2026-11-29)
    '01007E3006DDA000': ('Kirby Star Allies', 'limit', '-', 'own,60,30,20', 'own,60,30,20', 'own,60,30,20', '-', '-'),
    '01004A4010FEA000': ('Bayonetta 3', 'limit', '-', 'own,60,30', 'own,60,30', 'own,60,30', '-', '-'),
    '0100FF500E34A000': ('Xenoblade Chronicles: Definitive Edition', 'limit', '-', 'own,60,30', 'own,60,30', 'own,60,30', '-', '-'),
    # PEANUTS: Bayonetta, Bayonetta 2 and Dead Cells on the 0.1.10 release list (2026-11-30)
    '010076F0049A2000': ('Bayonetta', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '01007960049A0000': ('Bayonetta 2', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '0100646009FBE000': ('Dead Cells', 'target', '-', 'own', 'own', 'own', '60', '-'),
    # PEANUTS: SHIN MEGAMI TENSEI V: Vengeance on the 0.1.10 release list (2026-11-30)
    '010069C01AB82000': ('SHIN MEGAMI TENSEI V: Vengeance', 'target', '-', 'own', 'own', 'own', 'profile 60', '-'),
    # PEANUTS: Hollow Knight and Hollow Knight: Silksong on the 0.1.10 release list (2026-11-30)
    '0100633007D48000': ('Hollow Knight', 'limit', '-', 'own,60,45,40,30', 'own,90,60,45,40,30', 'own,120,90,60,45,40,30', '-', 'high'),
    '010013C00E930000': ('Hollow Knight: Silksong', 'limit', '-', 'own,60,45,40,30', 'own,90,60,45,40,30', 'own,120,90,60,45,40,30', '-', 'high'),
    # PEANUTS: twelve games, Mega Man 11 to Hades, on the 0.1.10 release list (2026-11-30)
    # PEANUTS: Mega Man 11 offers Game owned and 60 only (fps_modes 60): a 30 cap ran it slow on the AYN Thor (2026-11-30)
    '0100B0C0086B0000': ('Mega Man 11', 'limit', '-', 'own,60', 'own,60', 'own,60', '-', '-'),
    '01008DD013200000': ('Ori and the Will of the Wisps', 'limit', '-', 'own,60,45,40,30', 'own,90,60,45,40,30', 'own,120,90,60,45,40,30', '-', 'high'),
    '0100C8E01DD16000': ('Europa', 'limit', '-', 'own,60,45,40,30,20', 'own,90,60,45,40,30,20', 'own,120,90,60,45,40,30,20', '-', 'high'),
    '01007C600EB42000': ('No More Heroes 3', 'limit', '-', 'own,60,45,40,30,20', 'own,90,60,45,40,30,20', 'own,120,90,60,45,40,30,20', '-', 'high'),
    '0100149019460000': ('Master Detective Archives: RAIN CODE', 'limit', '-', 'own,60,45,40,30,20', 'own,90,60,45,40,30,20', 'own,120,90,60,45,40,30,20', '-', 'high'),
    '0100EAE010560000': ('Captain Tsubasa: Rise of New Champions', 'limit', '-', 'own,60,45,40,30,20', 'own,60,45,40,30,20', 'own,60,45,40,30,20', '-', '-'),
    '0100DCD01F306000': ('Mina the Hollower', 'limit', '-', 'own,60,45,40,30', 'own,60,45,40,30', 'own,60,45,40,30', '-', '-'),
    '0100D9601A994000': ('One Piece Odyssey Deluxe Edition', 'limit', '-', 'own,60,45,40,30,20', 'own,90,60,45,40,30,20', 'own,120,90,60,45,40,30,20', '-', 'high'),
    '010021C000B6A000': ('The Binding of Isaac: Afterbirth+', 'limit', '-', 'own,60,30,20', 'own,60,30,20', 'own,60,30,20', '-', '-'),
    '0100713016CCC000': ('AI: THE SOMNIUM FILES - nirvanA Initiative', 'limit', '-', 'own,60', 'own,60', 'own,60', '-', '-'),
    '01006C300E9F0000': ('DRAGON QUEST XI S', 'limit', '-', 'own,60,45,40,30,20', 'own,90,60,45,40,30,20', 'own,120,90,60,45,40,30,20', '-', 'high'),
    '0100535012974000': ('Hades', 'limit', '-', 'own,60,45,40,30,20', 'own,90,60,45,40,30,20', 'own,120,90,60,45,40,30,20', '-', 'high'),
    # PEANUTS: ten games on the 0.1.10 release list (2026-12-01)
    '010012101468C000': ('Metroid Prime Remastered', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '0100189018E56000': ('GrimGrimoire OnceMore', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '010060A00B53C000': ('Broforce', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '01006D0017F7A000': ('Mario & Luigi: Brothership', 'limit', '-', 'own,60,45,40,30,20', 'own,60,45,40,30,20', 'own,60,45,40,30,20', '-', '-'),
    '010086A022444000': ('BALL x PIT', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '01008BA02525A000': ('Dispatch', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '01009D901BC56000': ('Donkey Kong Country Returns HD', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '0100B8A026F14000': ('FINAL FANTASY RESONANCE (Asian release)', 'limit', '-', 'own,60,45,40,30,20', 'own,90,60,45,40,30,20', 'own,120,90,60,45,40,30,20', '-', 'high'),
    '0100B98019068000': ('Pepper Grinder', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '0100CAC01C2E4000': ("Mighty Morphin Power Rangers: Rita's Rewind", 'target', '-', 'own', 'own', 'own', '60', '-'),
    # PEANUTS: ten more games on the 0.1.10 release list (2026-12-01)
    '0100ECD018EBE000': ('Paper Mario: The Thousand-Year Door', 'limit', 'steps', 'own,60,30', 'own,60,30', 'own,60,30', '-', '-'),
    '0100CC80140F8000': ('TRIANGLE STRATEGY', 'target', '-', 'own', 'own', 'own', 'profile 60', '-'),
    '01009CC00C97C000': ('DEAD OR ALIVE Xtreme 3 Scarlet', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '0100C9302832C000': ('K-Pop Rising - Dream to Shine', 'limit', '-', 'own,60', 'own,60', 'own,60', '-', '-'),
    '0100C9600A88E000': ('PICROSS S2', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '0100AC30133EC000': ('PICROSS S5', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '01002CE017D26000': ('PICROSS S8', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '0100BA0003EEA000': ('PICROSS S', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '0100C250115DC000': ('PICROSS S4', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '010025901432A000': ('PICROSS S6', 'target', '-', 'own', 'own', 'own', '60', '-'),
    # PEANUTS: five more games on the 0.1.10 release list (2026-12-01)
    '010079200D330000': ('PICROSS S3', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '01009B2016104000': ('PICROSS S7', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '010021A0197BA000': ('PICROSS S9', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '010089701567A000': ('PICROSS S GENESIS & Master System edition', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '0100F8D01A06E000': ('ASTLIBRA Revision', 'target', '-', 'own', 'own', 'own', '60', '-'),
    # PEANUTS: Hades II and Tiebreak on the 0.1.10 release list (2026-12-02)
    '0100A00019DE0000': ('Hades II', 'limit', '-', 'own,60,45,40,30,20', 'own,90,60,45,40,30,20', 'own,120,90,60,45,40,30,20', '-', 'high'),
    '010008301AA96000': ('Tiebreak: Official Game of the ATP and WTA', 'limit', '-', 'own,60,45,40,30,20', 'own,90,60,45,40,30,20', 'own,120,90,60,45,40,30,20', '-', 'high'),
    # PEANUTS: fourteen games on the 0.2.0 release list (2026-12-09)
    '010008C00B2F2000': ('Steven Universe: Save the Light', 'limit', '-', 'own,60,30', 'own,90,60,30', 'own,120,90,60,30', '-', 'high'),
    '010012301932A000': ('Melatonin', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '010032B01C6F2000': ('Dreadout 2', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '01003DC0144B6000': ('Outer Wilds', 'limit', '-', 'own,60,40,30', 'own,60,40,30', 'own,60,40,30', '-', '-'),
    '0100599012F08000': ('Steven Universe: Unleash the Light', 'limit', '-', 'own,60,30', 'own,90,60,30', 'own,120,90,60,30', '-', 'high'),
    '010073700E412000': ('Doraemon Story of Seasons', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '010089D018D18000': ('We Love Katamari REROLL + Royal Reverie', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '01009B50139A8000': ('Doraemon Story of Seasons - Friends of the Great Kingdom', 'limit', '-', 'own,60,30', 'own,60,30', 'own,60,30', '-', '-'),
    '0100BDF0197C8000': ('Once Upon a Katamari', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '0100D2D009028000': ('INSIDE', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '0100D7000C2C6000': ('Katamari Damacy REROLL', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '0100DA801624E000': ('TUNIC', 'limit', '-', 'own,60,45,40,30,20', 'own,60,45,40,30,20', 'own,60,45,40,30,20', '-', '-'),
    '0100DBF01000A000': ('Burnout Paradise Remastered', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '0100ED400EEC2000': ('Story of Seasons: Friends of Mineral Town', 'target', '-', 'own', 'own', 'own', '60', '-'),
    # PEANUTS: FINAL FANTASY TACTICS - The Ivalice Chronicles, INAZUMA ELEVEN: Victory Road on the 0.2.0 release list (2026-12-10)
    '010038B015560000': ('FINAL FANTASY TACTICS - The Ivalice Chronicles', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '0100B36008F90000': ('INAZUMA ELEVEN: Victory Road', 'limit', '-', 'own,60,45,40,30,20', 'own,90,60,45,40,30,20', 'own,120,90,60,45,40,30,20', '-', 'high'),
    # Professor Layton and the New World of Steam on the 0.2.0 release list (2026-12-10): time-based, display pacing
    '01007E301AA90000': ('Professor Layton and the New World of Steam', 'limit', '-', 'own,60,45,40,30,20', 'own,90,60,45,40,30,20', 'own,120,90,60,45,40,30,20', '-', 'high'),
    # Brotato, Iconoclasts, Inscryption, Is This Seat Taken?, Crash Bandicoot 4, Story of Seasons: A Wonderful Life, Ori and the Blind Forest on the 0.2.0 release list (2026-12-10): Game owned
    '01002EF01A316000': ('Brotato', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '0100BC60099FE000': ('Iconoclasts', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '010027F017B12000': ('Inscryption', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '0100B1F023E08000': ('Is This Seat Taken?', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '010073401175E000': ("Crash Bandicoot 4: It's About Time", 'target', '-', 'own', 'own', 'own', '60', '-'),
    '010076801929A000': ('Story of Seasons: A Wonderful Life', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '010061D00DB74000': ('Ori and the Blind Forest: Definitive Edition', 'target', '-', 'own', 'own', 'own', '60', '-'),
    # Eleven profiles already on dev put on the 0.2.0 release list (owner, 2026-12-10): pins as the harness computes them
    '010062B01525C000': ('Persona 4 Golden', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '010067300059A000': ('Mario + Rabbids Kingdom Battle', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '0100D9F01D474000': ('Rhythm Heaven Groove', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '0100C1F0051B6000': ('Donkey Kong Country: Tropical Freeze', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '0100B99019412000': ('Mario vs. Donkey Kong', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '0100B04011742000': ('Monster Hunter Rise', 'target', '-', 'own,60,45,40,30,20,15', 'own,60,45,40,30,20,15', 'own,60,45,40,30,20,15', 'profile 60', '-'),
    '0100D7C01F254000': ('DRAGON QUEST I & II HD-2D Remake', 'limit', '-', 'own,60,45,40,30,20', 'own,60,45,40,30,20', 'own,60,45,40,30,20', '-', '-'),
    '0100BDE00862A000': ('Mario Tennis Aces', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '0100E870163CA000': ('Batman: Arkham Asylum', 'limit', '-', 'own,60,40,30', 'own,60,40,30', 'own,60,40,30', '-', '-'),
    '01007B102141A000': ('The Legend of Heroes: Trails beyond the Horizon', 'limit', '-', 'own,60,30', 'own,60,30', 'own,60,30', '-', '-'),
    '010047000E9AA000': ('AO Tennis 2', 'target', '-', 'own', 'own', 'own', '60', '-'),
    # Monster Hunter Stories 2: Wings of Ruin on the 0.2.0 release list (2026-12-10): the profile's caps 30 to 60, 30 by default
    '0100E21011446000': ('Monster Hunter Stories 2: Wings of Ruin', 'limit', '-', 'own,60,45,40,30', 'own,60,45,40,30', 'own,60,45,40,30', '-', '-'),
    # tapionallanaire's seven games on the 0.2.0 release list (2026-12-10): each game owns its pace (NBA 2K26 and Borderlands 3 hold their profile's 30)
    '0100D560102C8000': ('BioShock Infinite: The Complete Edition', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '01007820196A6000': ('Red Dead Redemption', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '0100CBF022E18000': ('NBA 2K26', 'target', '-', 'own', 'own', 'own', 'profile 30', '-'),
    '010006E0230AC000': ('Tales of Eternia Remastered', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '01009970122E4000': ('Borderlands 3 Ultimate Edition', 'target', '-', 'own', 'own', 'own', 'profile 30', '-'),
    '010090C022978001': ('Kingdom Hearts Final Mix', 'target', '-', 'own', 'own', 'own', '60', '-'),
    '010090C022978003': ('Kingdom Hearts II Final Mix', 'target', '-', 'own', 'own', 'own', '60', '-'),
    # PEANUTS: SONIC X SHADOW GENERATIONS on the 0.2.0 release list (2026-12-10)
    '01005EA01C0FC000': ('SONIC X SHADOW GENERATIONS', 'limit', '-', 'own,60,45,40,30,20', 'own,90,60,45,40,30,20', 'own,120,90,60,45,40,30,20', '-', 'high'),
    '01005EA01C0FC001': ('SONIC X SHADOW GENERATIONS - Sonic Generations', 'target', '-', 'own', 'own', 'own', '60', '-'),
}

if __name__ == '__main__':
    unittest.main()
