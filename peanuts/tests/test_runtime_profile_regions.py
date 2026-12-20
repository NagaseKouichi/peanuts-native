"""The generic host's runtime profile C files (dm/peanuts/profile): the struct fields in profile_rt.h, the scalar #defines in game_profile_generic.h and the scalar print
lines in test/dump_const.c and test/dump_runtime.c are generated from SCALAR and LAYOUT in gen_runtime_profile.py, so a new key cannot be added to one and forgotten in
another. Fails when a file differs from what the tables generate: run `python3 dm/peanuts/profile/gen_runtime_profile.py c-regions --write`."""
import importlib.util
import re
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('gen_runtime_profile_mod', REPO / 'dm/peanuts/profile/gen_runtime_profile.py')
gen = importlib.util.module_from_spec(spec)
spec.loader.exec_module(gen)


class RuntimeProfileRegions(unittest.TestCase):
    def test_regions_are_current(self):
        for path in gen.C_REGION_FILES:
            text = (REPO / path).read_text()
            self.assertEqual(gen.splice(path, text, gen.region_text(path)), text, f'{path}: run python3 dm/peanuts/profile/gen_runtime_profile.py c-regions --write')

    def test_markers_once_per_file(self):
        for path, name in gen.C_REGION_FILES.items():
            lines = (REPO / path).read_text().split('\n')
            self.assertEqual(lines.count(gen.REGION_BEGIN + name), 1, path)
            self.assertEqual(lines.count(gen.REGION_END + name), 1, path)

    def test_every_scalar_has_a_layout_field(self):
        layout = dict(gen.LAYOUT)
        for macro, (field, kind) in gen.SCALAR.items():
            self.assertIn(field, layout, f'{macro}: SCALAR names field {field}, which LAYOUT does not have')
            self.assertEqual(layout[field].startswith('char'), kind == 'str', f'{macro}: kind {kind} against LAYOUT type {layout[field]}')

    def test_no_layout_field_twice(self):
        names = [n for n, _ in gen.LAYOUT]
        self.assertEqual(len(names), len(set(names)))

    def test_layout_guards(self):
        # today's layout packs; a key inserted before drs_ctl, an appended string, or an appended field without a SCALAR row is refused before generating
        self.assertEqual(gen.layout_problems(), [])
        keep = (list(gen.LAYOUT), dict(gen.SCALAR), dict(gen.FIELD_MACRO))
        try:
            gen.LAYOUT.insert(5, ('early_key', 'u32')); gen.FIELD_MACRO['early_key'] = 'EARLY_KEY'
            self.assertIn('inserted before drs_ctl', ' '.join(gen.layout_problems()))
            gen.LAYOUT[:] = keep[0] + [('text_key', 'char[16]')]; gen.FIELD_MACRO['text_key'] = 'TEXT_KEY'
            self.assertIn('is a number (u32 or u64)', ' '.join(gen.layout_problems()))
            gen.LAYOUT[:] = keep[0] + [('lonely_key', 'u32')]
            self.assertIn('has no SCALAR row', ' '.join(gen.layout_problems()))
        finally:
            gen.LAYOUT[:] = keep[0]; gen.SCALAR.clear(); gen.SCALAR.update(keep[1]); gen.FIELD_MACRO.clear(); gen.FIELD_MACRO.update(keep[2])

if __name__ == '__main__':
    unittest.main()
