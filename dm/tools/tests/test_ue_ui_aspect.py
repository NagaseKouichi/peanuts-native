"""dm/tools/ue_ui_aspect.py: the written pak reads back, the zones, and an edit keeps a slot's 16:9 box (offsets and margin keys mapped alike)"""
import os, sys, tempfile, unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import ue_ui_aspect as u   # noqa: E402


def slot(mn, mx, off, al=(0.0, 0.0)):
    s = u.Slot(); s.cls = 'CanvasPanelSlot'; s.auto = False; s.mn, s.mx, s.off, s.al = mn, mx, list(off), al
    return s


class PakTest(unittest.TestCase):
    def test_round_trip(self):
        data = [('RED/Content/UI/A.uasset', os.urandom(70000) + b'x' * 200000), ('RED/Content/UI/A.uexp', b''), ('RED/Content/UI/B.uexp', b'abc' * 5)]
        with tempfile.TemporaryDirectory() as d:
            p = os.path.join(d, 'z_P.pak'); u.write_pak(data, p)
            pak = u.Pak(p)
            self.assertEqual(pak.mount, '../../../')
            for name, b in data: self.assertEqual(pak.read(name), b, name)
            pak.f.close()


class ZoneTest(unittest.TestCase):
    def test_edges(self):
        H = u.FH
        self.assertEqual(u.zone(0.05 * H, 0.6 * H, H), 0.0)    # touches the top, reaches past the middle: still the top's (the results column)
        self.assertEqual(u.zone(0.68 * H, 0.95 * H, H), 1.0)   # the dialogue box with its bottom near the edge
        self.assertEqual(u.zone(0.2 * H, 0.83 * H, H), 0.5)    # a list panel across the middle
        self.assertEqual(u.zone(0.15 * H, 0.3 * H, H), 0.0)    # in the top quarter, above the middle
        self.assertEqual(u.zone(0.55 * H, 0.7 * H, H), 0.5)    # below the middle but short of the bottom quarter


class EditTest(unittest.TestCase):
    def box_after(self, s, e):   # the edited slot's box in the 16:9 frame
        t = slot(e.mn, e.mx, e.off, s.al); return u.box(t, u.P0)

    def test_point_to_bottom_keeps_the_box(self):
        s = slot((0.5, 0.5), (0.5, 0.5), (0, 600, 1200, 300), (0.5, 0.5))
        b = u.box(s, u.P0); zy = 1.0; h = b[3] - b[1]
        e = u.Edit(s, (0.5, zy), (0.5, zy), (s.off[0], b[1] - zy * u.FH + s.al[1] * h, s.off[2], h), None)
        self.assertEqual(tuple(round(v, 3) for v in self.box_after(s, e)), tuple(round(v, 3) for v in b))
        n0, n1 = u.axis_map(s, e)   # the margin keys of a slide map as the base offsets do
        self.assertAlmostEqual(n0[0] * s.off[1] + n0[1] * s.off[3] + n0[2], e.off[1])
        self.assertAlmostEqual(n1[0] * s.off[1] + n1[1] * s.off[3] + n1[2], e.off[3])

    def test_frame_to_stretch_keeps_the_box(self):
        s = slot((0.5, 0.5), (0.5, 0.5), (0, 0, 3840, 2160), (0.5, 0.5))
        e = u.Edit(s, (0.5, 0.0), (0.5, 1.0), (0, 0.0, 3840, 0.0), None)
        self.assertEqual(self.box_after(s, e), u.P0)
        n0, n1 = u.axis_map(s, e)
        self.assertAlmostEqual(n0[0] * 0 + n0[1] * 2160 + n0[2], 0.0)
        self.assertAlmostEqual(n1[0] * 0 + n1[1] * 2160 + n1[2], 0.0)


if __name__ == '__main__':
    unittest.main()
