"""peanuts/scripts/smoke_halve.py: a smoke route written on a phone against the doubled frame count (GitHub issue #2462) halved into the frame count it runs in now.

The 19 routes converted for the fix are reproduced byte for byte: fixtures/smoke_halve_before.tsv holds each one's keys row as it was before (title ID, row, value),
and the rest of the route is the committed file without the tool's comment line (the tool leaves every other row and comment as it is; three comments that named
frames of the keys were edited by hand, before the comment line went in)."""
import sys
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / 'peanuts/scripts'))
import pr_ready  # noqa: E402
import smoke_halve as sh  # noqa: E402

BEFORE = Path(__file__).resolve().parent / 'fixtures/smoke_halve_before.tsv'
DROPPED = {'01003DC0144B6000': 7, '01003F00163CE000': 43, '0100D2D009028000': 74, '0100DBF01000A000': 31, '0100E870163CA000': 13}   # recorded stick sweeps

# routes halved with the tool after the 19 (a contributor's phone recording from before the fix, halved when the game landed): not in the fixture, which holds the 19 only
HALVED_LATER = {'010043B013C5C000', '0100254027E50000', '01003B7023A12000', '01005E9023A14000', '01004B10157F2000', '01001E9023920000', '0100E8B028B54000', '0100BD400DC52000'}


def route(keys, key='keys'):
    return f'# A route.\nsave\tnew\n{key}\t{keys}\nsecs\t90\nreach\t2400@60\nwindow\t45\t15\n'


def keys_of(text, key='keys'):
    return next(ln.split('\t', 1)[1] for ln in text.splitlines() if ln.split('\t')[0] == key)


class Committed(unittest.TestCase):
    def test_the_19_routes_byte_for_byte(self):
        rows = [ln.split('\t', 2) for ln in BEFORE.read_text(encoding='utf-8').splitlines()]
        self.assertEqual(len(rows), 19)
        for gid, key, old in rows:
            with self.subTest(gid):
                now = (REPO / 'dm/games' / gid / 'smoke.tsv').read_text(encoding='utf-8')
                self.assertIn(sh.MARK + '\n', now)
                before = ''.join((f'{key}\t{old}\n' if ln.split('\t')[0] == key else ln) for ln in now.splitlines(True) if ln.rstrip() != sh.MARK)
                notes = []
                self.assertEqual(sh.halve_route(before, notes), now)
                self.assertEqual(sum(n.startswith('dropped') for n in notes), DROPPED.get(gid, 0))
                with self.assertRaises(sh.Refused): sh.halve_route(now)   # never twice

    def test_marked_routes_are_only_the_19_and_those_halved_later(self):
        rows = {ln.split('\t', 1)[0] for ln in BEFORE.read_text(encoding='utf-8').splitlines()}
        marked = {p.parent.name for p in (REPO / 'dm/games').glob('*/smoke.tsv') if sh.MARK in p.read_text(encoding='utf-8')}
        self.assertEqual(marked, rows | HALVED_LATER)


class Rules(unittest.TestCase):
    def k(self, keys):
        return sh.halve_keys(keys)

    def test_starts_halved(self):
        self.assertEqual(self.k('f600:A,f901:B'), 'f300:A,f450:B')

    def test_hold_ends_at_old_end_halved(self):
        self.assertEqual(self.k('f2328:A~f24,f2444:A~f12'), 'f1164:A~f12,f1222:A~f6')
        self.assertEqual(self.k('f7721:A~f16'), 'f3860:A~f8')      # ends at 7737 // 2 = 3868
        self.assertEqual(self.k('f3037:R0/-1~f1'), 'f1518:R0/-1~f1')  # 3038 // 2 - 1518 = 1

    def test_single_frame_tap_kept(self):
        self.assertEqual(self.k('f340:A~f1,f397:A~f4'), 'f170:A~f1,f198:A~f2')
        self.assertEqual(self.k('f340:A~f1'), 'f170:A~f1')

    def test_sub_frame_state_handing_over_dropped(self):
        self.assertEqual(self.k('f702:L0.36/-0.03~f2,f704:L0.60/-0.05~f1,f705:L0.77/-0.07~f1,f706:L1.00/-0.10~f8'),
                         'f351:L0.36/-0.03~f1,f352:L0.77/-0.07~f1,f353:L1.00/-0.10~f4')
        self.assertEqual(self.k('f3094:R-0.10/-1.00~f1,f3095:R-0.13/-0.99~f1,'), 'f1547:R-0.13/-0.99~f1,')
        self.assertEqual(self.k('f340:A~f1,f342:B'), 'f170:A~f1,f171:B')   # a gap after it: a tap, kept
        self.assertEqual(self.k('f1:A~f1,f2:B~f1'), 'f0:A~f1,f1:B~f1')    # different new frames: kept

    def test_repeat_interval_halved(self):
        self.assertEqual(self.k('f600:A*30/120'), 'f300:A*30/60')
        self.assertEqual(self.k('f90:A~0.16*22/30'), 'f45:A~0.16*22/15')
        self.assertEqual(self.k('f17400:Left~f6*120/500'), 'f8700:Left~f3*120/250')

    def test_seconds_unchanged(self):
        self.assertEqual(self.k('f90:A,27:Plus~2.4,42:A*170/2,165:LUp~2'), 'f45:A,27:Plus~2.4,42:A*170/2,165:LUp~2')
        self.assertEqual(self.k('f1526:A~.19,f7376:L-.88/-.5~1.35'), 'f763:A~.19,f3688:L-.88/-.5~1.35')
        self.assertEqual(self.k('42:A~f8'), '42:A~f4')   # a hold in frames still counts frames

    def test_separators_kept(self):
        self.assertEqual(self.k('f600:A f900:B\nf1200:L+R~0.5'), 'f300:A f450:B\nf600:L+R~0.5')

    def test_only_key_rows_change(self):
        r = 'save\tnew\nkeys\tf600:A\nandroid_keys\tf800:B~f4\nsecs\t90\nreach\t2400@60\nandroid_reach\t1200@60\nwindow\t45\t15\nshots\t50,58\ncapture\t2400\n'
        out = sh.halve_route(r)
        self.assertEqual(out, sh.MARK + '\nsave\tnew\nkeys\tf300:A\nandroid_keys\tf400:B~f2\nsecs\t90\nreach\t2400@60\nandroid_reach\t1200@60\nwindow\t45\t15\nshots\t50,58\ncapture\t2400\n')
        self.assertEqual(pr_ready.route_problems(out), [])

    def test_mark_goes_under_the_leading_comment(self):
        out = sh.halve_route(route('f600:A'))
        self.assertTrue(out.startswith('# A route.\n' + sh.MARK + '\nsave\tnew\n'))
        self.assertEqual(keys_of(out), 'f300:A')

    def test_refused(self):
        for text in (route('f600:A') + sh.MARK + '\n',   # already halved
                     route('@rec.keys'),                  # steps in a file
                     route('f600'),                       # not a step
                     'keys\tf600:A\n'):                   # no save or reach: pr_ready refuses it
            with self.subTest(text=text), self.assertRaises(sh.Refused):
                sh.halve_route(text)

    def test_cli(self):
        import io, tempfile, contextlib
        with tempfile.TemporaryDirectory() as d:
            p = Path(d) / 'smoke.tsv'; p.write_text(route('f600:A~f4'), encoding='utf-8')
            err = io.StringIO()
            with contextlib.redirect_stderr(err):
                self.assertEqual(sh.main(['--write', str(p)]), 0)
                self.assertEqual(keys_of(p.read_text(encoding='utf-8')), 'f300:A~f2')
                self.assertEqual(sh.main(['--write', str(p)]), 1)   # the second run refuses and leaves it
            self.assertEqual(keys_of(p.read_text(encoding='utf-8')), 'f300:A~f2')
            self.assertIn('already halved', err.getvalue())


if __name__ == '__main__':
    unittest.main()
