"""Observation gate numbers are append-only (peanuts/obs-gates.tsv, peanuts-docs/project/ARCHITECTURE.md P4): a pack keeps the numbers it was rewritten with, so the
host and the rewriter must never renumber or reuse one. The C enums (dm/host/dm.h, a mod library's dm/mods/<name>/*.h) and the Python copies (patch_nso.py, nso_code.py) agree with the pinned list."""
import re
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]


def pinned():
    rows = [l.split('\t') for l in (REPO / 'peanuts/obs-gates.tsv').read_text(encoding='utf-8').splitlines() if l.strip() and not l.startswith('#')]
    return [(n, int(v)) for n, v in rows]


def c_gates():
    out = {}
    for f in sorted(REPO.glob('dm/host/*.h')) + sorted(REPO.glob('dm/mods/*/*.h')):   # a mod library's gates are in its own header (dm/host/dm_mod.h)
        for n, v in re.findall(r'\b(OBS_[A-Z0-9_]+)\s*=\s*(\d+)', f.read_text(encoding='utf-8', errors='replace')):
            if n != 'OBS_MAX': out[n] = int(v)
    return out


def py_gates():
    out = {}
    for f in ('dm/tools/patch_nso.py', 'dm/tools/nso_code.py'):
        for line in (REPO / f).read_text(encoding='utf-8', errors='replace').splitlines():
            m = re.match(r'\s*((?:OBS_[A-Z0-9_]+\s*,\s*)*OBS_[A-Z0-9_]+)\s*=\s*([\d\s,]+?)\s*(#.*)?$', line)
            if m:
                for n, v in zip([x.strip() for x in m.group(1).split(',')], [x.strip() for x in m.group(2).split(',') if x.strip()]):
                    out[n] = int(v)
    return out


class ObsGates(unittest.TestCase):
    def test_pinned_list_is_well_formed(self):
        nums = [v for _, v in pinned()]
        self.assertEqual(len(nums), len(set(nums)), 'a gate number appears twice in peanuts/obs-gates.tsv')

    def test_c_enum_matches_pinned(self):
        pin = {n: v for n, v in pinned() if n != 'retired'}
        used = {v for _, v in pinned()}
        for n, v in c_gates().items():
            if n in pin: self.assertEqual(v, pin[n], f'{n} renumbered: a pack keeps its gate numbers, append a new one instead')
            else: self.assertNotIn(v, used, f'{n} = {v} reuses a pinned or retired number; take a new one and add it to peanuts/obs-gates.tsv')
        for n in pin: self.assertIn(n, c_gates(), f'{n} is pinned but gone from dm/host and dm/mods: keep its number retired in peanuts/obs-gates.tsv')

    def test_python_copies_match(self):
        c = c_gates()
        for n, v in py_gates().items():
            if n in c: self.assertEqual(v, c[n], f'{n}: the rewriter says {v}, the host {c[n]}')

    def test_max_above_every_gate(self):
        text = (REPO / 'dm/host/dm.h').read_text(encoding='utf-8', errors='replace')
        m = re.search(r'\bOBS_MAX\s*=\s*(\d+)', text)
        self.assertTrue(m)
        self.assertGreater(int(m.group(1)), max(v for _, v in pinned()))


if __name__ == '__main__':
    unittest.main()
