"""The frozen API of a profile's own code (dm/games/<title ID>/patches.py, peanuts-docs/project/ARCHITECTURE.md "Profile code"): it imports only nso_asm and struct,
takes only names nso_asm defines, and reaches the rewriter only through the ctx helpers below. Profile code ships with the app (owner decision D1 a) and
is to shrink; a new need goes into the rewriter as a helper, not into one game's file."""
import ast
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
IMPORTS = {'nso_asm', 'struct'}
CTX = {'here', 'emit', 'state', 'site', 'put', 'render_scale', 'limit_only'}
# a profile that may import more, with the reason (none: Animal Crossing's pinned rows files are patches.tsv variant_rows now)
EXCEPTIONS = {}


def nso_asm_names():
    t = ast.parse((REPO / 'dm/tools/nso_asm.py').read_text(encoding='utf-8'))
    out = set()
    for n in t.body:
        if isinstance(n, (ast.FunctionDef, ast.ClassDef)): out.add(n.name)
        if isinstance(n, ast.Assign): out |= {x.id for x in n.targets if isinstance(x, ast.Name)}
    return out


class PatchApi(unittest.TestCase):
    def test_every_patches_py_keeps_to_the_api(self):
        defined, problems = nso_asm_names(), []
        for f in sorted((REPO / 'dm/games').glob('*/patches.py')):
            gid = f.parent.name
            allowed = IMPORTS | EXCEPTIONS.get(gid, (set(), ''))[0]
            t = ast.parse(f.read_text(encoding='utf-8'))
            for n in ast.walk(t):
                if isinstance(n, ast.Import):
                    problems += [f'{gid}: import {a.name}' for a in n.names if a.name.split('.')[0] not in allowed]
                elif isinstance(n, ast.ImportFrom):
                    if (n.module or '').split('.')[0] not in allowed: problems.append(f'{gid}: from {n.module} import ...')
                    elif n.module == 'nso_asm': problems += [f'{gid}: nso_asm has no {a.name}' for a in n.names if a.name != '*' and a.name not in defined]
                elif isinstance(n, ast.Attribute) and isinstance(n.value, ast.Name) and n.value.id == 'ctx' and n.attr not in CTX:
                    problems.append(f'{gid}: ctx.{n.attr} is not part of the frozen helper API')
        self.assertEqual(problems, [], 'profile code outside its API: add the helper to the rewriter (nso_asm or ctx) instead')

    def test_exceptions_still_needed(self):
        for gid, (extra, _) in EXCEPTIONS.items():
            text = (REPO / 'dm/games' / gid / 'patches.py').read_text(encoding='utf-8')
            for m in extra: self.assertIn(m, text, f'{gid} no longer uses {m}: drop it from EXCEPTIONS')


if __name__ == '__main__':
    unittest.main()
