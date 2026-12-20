"""The rewriter's per-build patch files (dm/tools/sdk_patches.py, dm/games/<id>/patches.tsv and patches.py, loaded by dm/tools/patch_nso.py): no build ID is claimed twice, every
entry has the form patch_nso.py expects, a game's file names only builds of its own profile's non-sdk modules, sdk_patches.py only sdk modules some profile ships, a game's
patches.py holds only code (its tables are patches.tsv rows); patches.tsv's reader takes its rows exactly and refuses malformed ones; and the NSP script's rewrite step keys its
reuse on the patch files of the game's builds only. No game files needed (temporary files only in a temporary folder)."""
import ast
import glob
import importlib.util
import os
from pathlib import Path
import re
import shutil
import sys
import tempfile
import unittest
from unittest import mock

REPO = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(REPO / 'dm/tools')); sys.path.insert(0, str(REPO / 'dm/games'))
import game   # noqa: E402
import docs_patches   # noqa: E402
import nso_match   # noqa: E402

FILES = [REPO / 'dm/tools/sdk_patches.py'] + sorted((REPO / 'dm/games').glob('*/patches.py')) + sorted((REPO / 'dm/games').glob('*/patches.tsv'))
GAME_FILES = ('patches.py', 'patches.tsv')


def load(path, n):
    if path.name == 'patches.tsv': return type(f'patches_{n}', (), nso_match.read_patch_table(str(path)))   # its tables as attributes, as patch_nso.py takes them
    spec = importlib.util.spec_from_file_location(f'patches_{n}', path); m = importlib.util.module_from_spec(spec); spec.loader.exec_module(m)
    return m


MODS = {p: load(p, n) for n, p in enumerate(FILES)}
HEX = re.compile(r'[0-9a-f]+$')

# Execute the driver's actual file discovery and registry without loading a game image.
source = REPO / 'dm/tools/patch_nso.py'; tree = ast.parse(source.read_text())
start = next(i for i, n in enumerate(tree.body) if isinstance(n, ast.Assign) and ast.unparse(n.targets[0]) == 'PATCH_FILES')
end = next(i for i, n in enumerate(tree.body[start:], start) if isinstance(n, ast.Assign) and ast.unparse(n.targets[0]) == 'BUILD_ID')
REGISTRY_CODE = compile(ast.Module(body=tree.body[start:end], type_ignores=[]), str(source), 'exec')


def builds_of(g):   # {build ID: module name} of a profile's build rows and nro_build rows (a profile or its title ID)
    g = game.load(g) if isinstance(g, str) else g
    out = {bid: m for row in g.builds().values() for m, bid in row.items() if m != 'display'}
    out.update({bid: m for _, *mods in g.values('nro_build') for m, bid in (x.split('=', 1) for x in mods)})
    return out


class Registry(unittest.TestCase):
    def test_no_build_claimed_twice(self):
        for kind in ('CUTS', 'OBS', 'FRAME_STEP', 'CAPABILITIES'):
            seen = {}
            for p, m in MODS.items():
                for bid in getattr(m, kind, {}):
                    self.assertNotIn(bid, seen, f'{kind} of {bid} in {seen.get(bid)} and {p}'); seen[bid] = p

    def test_entry_forms(self):
        for p, m in MODS.items():
            for bid, cuts in getattr(m, 'CUTS', {}).items():
                self.assertRegex(bid, r'^[0-9a-f]{32}$')
                for off, ob, nb, why in cuts:
                    self.assertTrue(isinstance(off, int) and HEX.match(ob) and HEX.match(nb) and len(ob) == len(nb) and len(ob) % 8 == 0 and why, f'{p} {bid} {off:#x}')
            for bid, gates in getattr(m, 'OBS', {}).items():
                for off, oid, word, why in gates:
                    self.assertTrue(isinstance(off, int) and isinstance(oid, int) and HEX.match(word) and len(word) == 8 and why, f'{p} {bid} {off:#x}')
            for bid, fn in getattr(m, 'FRAME_STEP', {}).items():
                self.assertTrue(callable(fn), f'{p} {bid}')
            for bid, names in getattr(m, 'CAPABILITIES', {}).items():
                self.assertRegex(bid, r'^[0-9a-f]{32}$')
                self.assertEqual(len(names), len(set(names)))
                for name in names: self.assertRegex(name, r'^[A-Z][A-Z0-9_]*$')
            self.assertFalse({k for k in vars(m) if k.isupper() and not k.startswith('_') and k not in ('CUTS', 'OBS', 'FRAME_STEP', 'CAPABILITIES', 'MATCH_CUTS', 'BINDING', 'VARIANT_CUTS', 'RULES', 'RULE_COUNTS')} - set(dir(__import__('nso_asm'))),
                             f'{p}: a table patch_nso.py does not read')
            # each patch's binding (docs_patches.py "Binding"), and no goal is tighter than the binding now
            for e in getattr(m, 'BINDING', []): self.assertIsNone(docs_patches.binding_error(e, own=p.name in GAME_FILES), f'{p}')
        # every patch file states its patches' binding: sdk_patches.py, and each profile in its patches.tsv or patches.py
        for where in {p.parent if p.name in GAME_FILES else p for p in MODS}:
            self.assertTrue(any(getattr(m, 'BINDING', None) for p, m in MODS.items() if p == where or p.parent == where and p.name in GAME_FILES),
                            f'{where}: no BINDING (peanuts-docs/agents/game-patches.md, "Binding")')

    def test_game_code_files_hold_only_code(self):
        # a game's tables are patches.tsv rows (data a build kit could carry, a variant's pinned rows file included); its patches.py keeps code only: FRAME_STEP functions
        # (dm/games/README.md)
        for p in MODS:
            if p.name != 'patches.py' or p.parent.parent != REPO / 'dm/games': continue
            for n in ast.parse(p.read_text(encoding='utf-8')).body:
                names = [t.id for t in (n.targets if isinstance(n, ast.Assign) else []) if isinstance(t, ast.Name)]
                for k in names:
                    self.assertNotIn(k, ('CUTS', 'OBS', 'CAPABILITIES', 'MATCH_CUTS', 'VARIANT_CUTS'), f'{p}: {k} is data: its rows go in patches.tsv (variant_cut, or variant_rows for a rows file)')

    def test_unreviewed_goals_stay_in_a_games_own_build_bound_patches(self):
        e = {'what': 'a cut', 'now': 'build', 'goal': 'unreviewed', 'purpose': 'memory', 'why': 'found at bring-up'}
        self.assertIsNone(docs_patches.binding_error(e, own=True))
        self.assertIsNotNone(docs_patches.binding_error(e))   # sdk_patches.py, host rows, translator rules and switches review theirs
        self.assertIsNotNone(docs_patches.binding_error(dict(e, now='game'), own=True))
        self.assertIsNotNone(docs_patches.binding_error(dict(e, blocked='why'), own=True))
        self.assertEqual(docs_patches.status(e), 'unreviewed')
        reviewed = (dict(e, goal='sdk'), [], {'a', 'b'})
        self.assertLess(docs_patches.payoff(reviewed), docs_patches.payoff((e, [], {'a', 'b', 'c'})))   # after every reviewed gap

    def test_function_match_rules(self):
        from nso_match import validate
        for p, m in MODS.items():
            for module, rules in getattr(m, 'MATCH_CUTS', {}).items():
                if p.name == 'sdk_patches.py':   # SDK-wide: Nintendo's sdk module of any game
                    self.assertEqual(module, 'sdk')
                else:
                    self.assertIn(p.name, GAME_FILES)
                    self.assertIn(module, game.load(p.parent.name).words('modules'))
                    self.assertNotEqual(module, 'sdk', 'SDK fixes belong in sdk_patches.py, for every game')
                self.assertTrue(rules)
                for rule in rules: validate(rule)

    def test_sdk_wide_rules_change_what_their_names_say(self):
        # the rules were taken from registered SDK cuts, and the builds they reproduce exactly have no row any more: each cut replaces the constant its rule names (0x3fe00000, the node
        # area; 0x400000, 0x2000000 and 0x40000000, the alignments of the 4 MB, 32 MB and 1 GB classes; as movz or orr from wzr) with the reviewed one (62 MB; SDK 20's 2 MB) in the same register
        m = MODS[REPO / 'dm/tools/sdk_patches.py']
        words = {m.node_area: ({'08fca752', '09fca752', 'e8230b32', 'e9230b32'}, {'087ca052', '097ca052'}),
                 m.alignment: ({'0808a052', 'e8030a32', '0b40a052', 'eb030732', '0a00a852', 'ea030232'}, {'0804a052', '0b04a052', '0a04a052'})}
        for rule in m.MATCH_CUTS['sdk']:
            old_words, new_words = words[rule['name']]
            for delta, old, new, why in rule['cuts']:
                self.assertIn(old, old_words, why); self.assertIn(new, new_words, why)
                self.assertEqual(int(old[:2], 16) & 31, int(new[:2], 16) & 31, why)

    def test_game_files_name_their_own_builds(self):
        for p, m in MODS.items():
            if p.name not in GAME_FILES or not (p.parent / 'game.tsv').is_file(): continue
            own = builds_of(p.parent.name)
            for kind in ('CUTS', 'OBS', 'FRAME_STEP', 'CAPABILITIES'):
                for bid in getattr(m, kind, {}):
                    self.assertIn(bid, own, f'{p}: {kind} of {bid}, which is no build of profile {p.parent.name}')
                    self.assertNotEqual(own[bid], 'sdk', f'{p}: {bid} is an sdk build; its patches go in dm/tools/sdk_patches.py')

    def test_sdk_file_names_sdk_builds(self):
        sdk = {bid for g in game.all_games() for bid, m in builds_of(g).items() if m == 'sdk'}
        m = MODS[REPO / 'dm/tools/sdk_patches.py']
        self.assertFalse(getattr(m, 'OBS', {}) or getattr(m, 'FRAME_STEP', {}))
        for bid in m.CUTS: self.assertIn(bid, sdk, f'sdk_patches.py: {bid} is no sdk build of any profile')


class ExternalRegistry(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp()); self.addCleanup(shutil.rmtree, self.tmp)
        self.tools = self.tmp / 'repo/tools'; self.tools.mkdir(parents=True)
        (self.tools / 'sdk_patches.py').write_text('')
        self.gid = '0100000000000000'
        self.external = self.tmp / 'profiles'

    def patch_file(self, root, text, gid=None):
        p = root / (gid or self.gid) / 'patches.py'; p.parent.mkdir(parents=True, exist_ok=True); p.write_text(text)
        return p

    def registry(self, roots=None, game=None):
        ns = dict(__file__=str(self.tools / 'patch_nso.py'), os=os, glob=glob, importlib=importlib)
        with mock.patch.dict(os.environ, DM_GAMES_DIR=os.pathsep.join(map(str, roots or [self.external])), DM_GAME=self.gid if game is None else game):
            exec(REGISTRY_CODE, ns)
        return ns['PATCHES'], ns['PATCH_WHERE']

    def test_only_the_selected_profile_is_loaded(self):
        # a rewrite loads sdk_patches.py and DM_GAME's patches.py, never another game's: a mistake in one game's file cannot change another game's rewrite
        mine, theirs = '5e' * 16, '6f' * 16
        self.patch_file(self.tools.parent / 'games', f"CUTS = {{'{mine}': []}}\n")
        self.patch_file(self.tools.parent / 'games', "raise SystemExit('another game')\n", '0100000000000001')
        self.patch_file(self.external, f"CUTS = {{'{theirs}': []}}\n", '0100000000000002')
        tables, _ = self.registry()
        self.assertEqual(set(tables['CUTS']), {mine})
        tables, _ = self.registry(game='0100000000000002')
        self.assertEqual(set(tables['CUTS']), {theirs})
        tables, _ = self.registry(game='')   # no game selected: sdk_patches.py only
        self.assertEqual(tables['CUTS'], {})

    def test_external_registered_patches_are_loaded(self):
        bid = '5e' * 16
        p = self.patch_file(self.external, f"CUTS = {{'{bid}': []}}\nOBS = {{'{bid}': []}}\nFRAME_STEP = {{'{bid}': lambda ctx: None}}\n")
        tables, where = self.registry()
        for kind in ('CUTS', 'OBS', 'FRAME_STEP'):
            self.assertIn(bid, tables[kind]); self.assertEqual(Path(where[kind, bid]), p)

    def test_derived_profile_keeps_repository_match_rules(self):
        self.patch_file(self.tools.parent / 'games', "MATCH_CUTS = {'main': ['repository']}\n")
        self.patch_file(self.external, "MATCH_CUTS = {'main': ['external']}\n")
        tables, _ = self.registry()
        self.assertEqual(tables['MATCH_CUTS'][self.gid], {'main': ['repository']})

    def test_external_rules_cannot_enroll_a_repository_profile(self):
        (self.tools.parent / 'games' / self.gid).mkdir(parents=True)
        self.patch_file(self.external, "MATCH_CUTS = {'main': ['external']}\n")
        tables, _ = self.registry()
        self.assertNotIn(self.gid, tables['MATCH_CUTS'])

    def test_provisional_profile_can_supply_match_rules(self):
        self.patch_file(self.external, "MATCH_CUTS = {'main': ['external']}\n")
        tables, _ = self.registry()
        self.assertEqual(tables['MATCH_CUTS'][self.gid], {'main': ['external']})

    def test_provisional_rules_follow_the_first_profile(self):
        second = self.tmp / 'second'
        self.patch_file(second, "MATCH_CUTS = {'main': ['second']}\n")
        first = self.patch_file(self.external, "MATCH_CUTS = {'main': ['first']}\n")
        tables, _ = self.registry([self.external, second])
        self.assertEqual(tables['MATCH_CUTS'][self.gid], {'main': ['first']})
        first.unlink()   # a selected profile with no rules must not inherit another directory's rules
        tables, _ = self.registry([self.external, second])
        self.assertNotIn(self.gid, tables['MATCH_CUTS'])

    def test_repeated_roots_do_not_load_a_file_twice(self):
        self.patch_file(self.external, "CUTS = {'" + '5e' * 16 + "': []}\n")
        alias = self.tmp / 'alias'; alias.symlink_to(self.external, target_is_directory=True)
        tables, _ = self.registry([self.external, self.external, alias])
        self.assertEqual(len(tables['CUTS']), 1)

    def test_distinct_files_cannot_claim_the_same_build(self):
        text = "CUTS = {'" + '5e' * 16 + "': []}\n"
        self.patch_file(self.tools.parent / 'games', text)
        self.patch_file(self.external, text)
        with self.assertRaisesRegex(AssertionError, 'in both'):
            self.registry()

    def table_file(self, root, rows, gid=None, builds=('5e' * 16,)):   # a profile folder with a game.tsv (its build rows) and a patches.tsv
        d = root / (gid or self.gid); d.mkdir(parents=True, exist_ok=True)
        (d / 'game.tsv').write_text('modules\tmain sdk\n' + ''.join(f'build\tv{i}\t1.0.{i}\tmain={b}\tsdk={"7a" * 16}\n' for i, b in enumerate(builds)))
        (d / 'patches.tsv').write_bytes(('format\t1\n' + ''.join(r + '\n' for r in rows)).encode('utf-8'))
        return d / 'patches.tsv'

    def test_table_file_beside_the_code(self):
        # the data rows and the code of one profile are merged into the same tables (a build may be in both files, for different tables)
        bid = '5e' * 16
        t = self.table_file(self.external, [f'cut\t{bid}\t0x10\t1f2003d5\t00000000\twhy', f'obs\t{bid}\t0x20\t0x123\td503201f\tgate', f'capability\t{bid}\tDYNAMIC_RESOLUTION'])
        p = self.patch_file(self.external, f"FRAME_STEP = {{'{bid}': lambda ctx: None}}\n")
        tables, where = self.registry()
        self.assertEqual(tables['CUTS'][bid], [(0x10, '1f2003d5', '00000000', 'why')])
        self.assertEqual(tables['OBS'][bid], [(0x20, 0x123, 'd503201f', 'gate')])
        self.assertEqual(tables['CAPABILITIES'][bid], ('DYNAMIC_RESOLUTION',))
        self.assertTrue(callable(tables['FRAME_STEP'][bid]))
        self.assertEqual(Path(where['CUTS', bid]), t); self.assertEqual(Path(where['FRAME_STEP', bid]), p)

    def test_table_file_and_code_cannot_claim_the_same_build(self):
        bid = '5e' * 16
        self.table_file(self.external, [f'cut\t{bid}\t0x10\t1f2003d5\t00000000\twhy'])
        self.patch_file(self.external, f"CUTS = {{'{bid}': []}}\n")
        with self.assertRaisesRegex(AssertionError, 'in both'):
            self.registry()

    def test_match_rules_in_one_file_of_a_profile(self):
        rule = ['match\tmain\tr\t8\t' + 'ab' * 32, 'match_cut\t0x0\t1f2003d5\t00000000\twhy']
        self.table_file(self.external, rule)
        self.patch_file(self.external, "MATCH_CUTS = {'main': ['code']}\n")
        with self.assertRaisesRegex(AssertionError, 'MATCH_CUTS of profile .* in both'):
            self.registry()

    def test_rule_rows_reach_the_rewrite(self):   # PATCHES['RULES']: the selected profile's rule rows; the same rule in its repository and external tables is one rule
        self.assertEqual(self.registry()[0]['RULES'], {})
        self.table_file(self.external, ['rule\tunity_tsb\texternal'])
        self.assertEqual(self.registry()[0]['RULES'], {'unity_tsb': 'external'})
        self.table_file(self.tools.parent / 'games', ['rule\tunity_tsb\trepository'])
        self.assertEqual(set(self.registry()[0]['RULES']), {'unity_tsb'})
        self.assertEqual(self.registry(game='0100000000000001')[0]['RULES'], {})   # another game's rows never
        self.assertEqual(self.registry()[0]['RULE_COUNTS'], {})
        self.table_file(self.external, ['rule\tunity_tsb\t8\texternal'])
        self.assertEqual(self.registry()[0]['RULE_COUNTS'], {'unity_tsb': 8})

    def test_malformed_table_file_stops_the_rewrite(self):
        self.table_file(self.external, ['cut\t' + '6f' * 16 + '\t0x10\t1f2003d5\t00000000\twhy'])   # a build this profile does not have
        with self.assertRaisesRegex(nso_match.TableError, 'no build or nro_build of this profile'):
            self.registry()


class DataFile(unittest.TestCase):
    """patches.tsv (nso_match.py read_patch_table): every table a patches.py defines, with the same types; anything malformed is refused, never guessed"""
    BID, NRO, SDK = '5e' * 16, '6f' * 16, '7a' * 16
    FP = 'ab' * 32

    def setUp(self):
        self.d = Path(tempfile.mkdtemp()); self.addCleanup(shutil.rmtree, self.d)
        (self.d / 'game.tsv').write_text(f'# a profile\nmodules\tmain sdk\nbuild\tv0\t1.0.0\tmain={self.BID}\tsdk={self.SDK}\nnro_build\tv0\tnro0={self.NRO}\n')

    def read(self, rows, head='format\t1'):
        (self.d / 'patches.tsv').write_bytes(('\n'.join([head] + rows) + '\n').encode('utf-8'))
        return nso_match.read_patch_table(str(self.d / 'patches.tsv'))

    GOOD = [
        '# a comment', '',
        f'cut\t{BID}\t0x1b4d0\te0031faa\t1f2003d5\tmov x0, xzr → nop: a reason = with an equals sign',
        f'cut\t{BID}\t0x8\t0800a4d20800a4d2\t1f2003d51f2003d5\ttwo words',
        f'cut\t{NRO}\t0x0\t00000000\t1f2003d5\tan NRO\'s build',
        f'obs\t{BID}\t0x1b4d0\t0x423\td503201f\ta gate',
        f'capability\t{BID}\tDYNAMIC_RESOLUTION', f'capability\t{BID}\tSECOND',
        f'variant_cut\t43\t{BID}\t0x40\t00000000\t11111111\t4:3',
        f'match\tmain\tone function\t16\t{FP},{"cd" * 32}', 'match_cut\t0x4\te0031faa\t1f2003d5\tas 1.0.0 main+0x4',
        f'match\tmain\ttwo functions', f'match_function\t8\t{FP}', 'match_cut\t0x0\te0031faa\t1f2003d5\ta', f'match_function\t12\t{"cd" * 32}', 'match_cut\t0x8\te0031faa\t1f2003d5\tb',
        'binding\twhat=a cut\tnow=build\tgoal=game\tpurpose=frame rate\twhy=its reason, with = and → kept',
    ]

    def test_rows_give_the_tables_a_patches_py_defines(self):
        py = self.d / 'patches.py'
        py.write_text(f"""CUTS = {{'{self.BID}': [(0x1b4d0, 'e0031faa', '1f2003d5', 'mov x0, xzr → nop: a reason = with an equals sign'), (8, '0800a4d20800a4d2', '1f2003d51f2003d5', 'two words')],
        '{self.NRO}': [(0, '00000000', '1f2003d5', "an NRO's build")]}}
OBS = {{'{self.BID}': [(0x1b4d0, 0x423, 'd503201f', 'a gate')]}}
CAPABILITIES = {{'{self.BID}': ('DYNAMIC_RESOLUTION', 'SECOND')}}
VARIANT_CUTS = {{'43': {{'{self.BID}': [(0x40, '00000000', '11111111', '4:3')]}}}}
MATCH_CUTS = {{'main': [{{'name': 'one function', 'size': 16, 'fingerprints': ['{self.FP}', '{"cd" * 32}'], 'cuts': [(4, 'e0031faa', '1f2003d5', 'as 1.0.0 main+0x4')]}},
                       {{'name': 'two functions', 'functions': [{{'size': 8, 'fingerprints': ['{self.FP}'], 'cuts': [(0, 'e0031faa', '1f2003d5', 'a')]}},
                                                              {{'size': 12, 'fingerprints': ['{"cd" * 32}'], 'cuts': [(8, 'e0031faa', '1f2003d5', 'b')]}}]}}]}}
BINDING = [{{'what': 'a cut', 'now': 'build', 'goal': 'game', 'purpose': 'frame rate', 'why': 'its reason, with = and → kept'}}]
""", encoding='utf-8')
        want = nso_match.load_patch_file(str(py))
        got = self.read(self.GOOD)
        self.assertEqual(list(got), ['CUTS', 'OBS', 'CAPABILITIES', 'VARIANT_CUTS', 'MATCH_CUTS', 'BINDING'])
        def typed(v):   # equal with the same types (a list is not a tuple)
            if isinstance(v, dict): return ('dict', [(k, typed(x)) for k, x in v.items()])
            if isinstance(v, (list, tuple)): return (type(v).__name__, [typed(x) for x in v])
            return (type(v).__name__, v)
        for k in got: self.assertEqual(typed(got[k]), typed(want[k]), k)
        for rule in got['MATCH_CUTS']['main']: nso_match.validate(rule)

    def test_a_file_has_only_the_tables_it_has_rows_of(self):
        self.assertEqual(self.read([f'cut\t{self.BID}\t0x0\t00000000\t1f2003d5\tr']), {'CUTS': {self.BID: [(0, '00000000', '1f2003d5', 'r')]}})

    def test_rule_rows(self):   # a rewriter rule the profile opts in to, for every build: not keyed by build
        self.assertEqual(self.read(['rule\tunity_tsb\tUnity 2018 ThreadedStreamBuffer: a reason = kept']), {'RULES': {'unity_tsb': 'Unity 2018 ThreadedStreamBuffer: a reason = kept'}})
        for rows, why in ((['rule\tunity_tsb'], 'cells'), (['rule\tunity_tsb\t '], 'no reason'), (['rule\tacquire_lock\tr'], "rule 'acquire_lock': one of unity_tsb"),
                          (['rule\tunity_tsb\ta', 'rule\tunity_tsb\tb'], 'repeated')):
            with self.assertRaisesRegex(nso_match.TableError, why): self.read(rows)

    def test_rule_rows_with_a_count(self):   # rule <name> <count> <reason>: the loads the rule must change, for its [RED] check (patch_nso.py unity_tsb_red)
        self.assertEqual(self.read(['rule\tunity_tsb\t131\twhy']), {'RULE_COUNTS': {'unity_tsb': 131}, 'RULES': {'unity_tsb': 'why'}})
        for rows, why in ((['rule\tunity_tsb\t0\twhy'], 'count'), (['rule\tunity_tsb\t08\twhy'], 'count'), (['rule\tunity_tsb\tmany\twhy'], 'count'),
                          (['rule\tunity_tsb\t8\t '], 'no reason'), (['rule\tunity_tsb\t8\ta\tb'], 'cells'),
                          (['rule\tunity_tsb\t8\ta', 'rule\tunity_tsb\tb'], 'repeated')):
            with self.assertRaisesRegex(nso_match.TableError, why): self.read(rows)

    def test_malformed_rows_are_refused(self):
        b = self.BID
        bad = {
            f'cut\t{b}\t0x10\t1f2003d5\t00000000': 'cells',   # no reason cell
            f'cut\t{b}\t0x10\t1f2003d5\t00000000\t ': 'no reason',
            f'cut\t{b}\t16\t1f2003d5\t00000000\tr': 'offset',
            f'cut\t{b}\t0x010\t1f2003d5\t00000000\tr': 'leading zeros',
            f'cut\t{b}\t0X10\t1f2003d5\t00000000\tr': 'offset',
            f'cut\t{b}\t0x10\t1F2003D5\t00000000\tr': 'lower-case hex',
            f'cut\t{b}\t0x10\t1f2003\t000000\tr': 'whole 4-byte words',
            f'cut\t{b}\t0x10\t1f2003d5\t0000000000000000\tr': 'differ in length',
            f'cut\t{b.upper()}\t0x10\t1f2003d5\t00000000\tr': '32 lower-case hex',
            f'cut\t{"00" * 16}\t0x10\t1f2003d5\t00000000\tr': 'no build or nro_build',
            f'cut\t{self.SDK}\t0x10\t1f2003d5\t00000000\tr': 'sdk build',
            f'obs\t{b}\t0x10\t291\td503201f\tr': 'gate number',
            f'obs\t{b}\t0x10\t0x123\td503201\tr': 'one word',
            f'capability\t{b}\tdynamic': 'upper case',
            f'variant_cut\t4:3\t{b}\t0x10\t1f2003d5\t00000000\tr': 'variant',
            f'match\tsdk\tr\t8\t{self.FP}': 'sdk_patches.py',
            f'match\tsubsdk9\tr\t8\t{self.FP}': 'modules row',
            f'match\tmain\tr\t0x8\t{self.FP}': 'decimal byte count',
            'match_cut\t0x0\t1f2003d5\t00000000\tr': 'outside a function',
            f'match_function\t8\t{self.FP}': 'outside a match row of several',
            'binding\twhat=a\twho=b': 'binding key',
            'binding\twhat=a\twhat=b': 'twice',
            'binding\twhat': '<key>=<text>',
            'binding\twhat=': 'empty',
            'cuts\tx': 'unknown row',
            f'cut\t{b}\t0x10\t1f2003d5\t00000000\tr\r': 'carriage return',
        }
        for row, why in bad.items():
            with self.assertRaisesRegex(nso_match.TableError, why, msg=row): self.read([row])
        with self.assertRaisesRegex(nso_match.TableError, 'repeated'): self.read([f'cut\t{b}\t0x10\t1f2003d5\t00000000\tr', f'cut\t{b}\t0x10\t1f2003d5\t00000000\ts'])
        with self.assertRaisesRegex(nso_match.TableError, 'repeated'): self.read([f'obs\t{b}\t0x10\t0x1\td503201f\tr', f'obs\t{b}\t0x10\t0x2\td503201f\ts'])
        with self.assertRaisesRegex(nso_match.TableError, 'repeated'): self.read([f'capability\t{b}\tA', f'capability\t{b}\tA'])
        with self.assertRaisesRegex(nso_match.TableError, 'first row must be format'): self.read([], head='format\t2')
        with self.assertRaisesRegex(nso_match.TableError, 'first row must be format'): self.read([f'cut\t{b}\t0x10\t1f2003d5\t00000000\tr'], head='# no format row')
        with self.assertRaisesRegex(nso_match.TableError, 'at least two'): self.read(['match\tmain\tr', f'match_function\t8\t{self.FP}', 'match_cut\t0x0\t1f2003d5\t00000000\tr'])
        with self.assertRaisesRegex(nso_match.TableError, 'no cuts'): self.read([f'match\tmain\tr\t8\t{self.FP}'])
        with self.assertRaisesRegex(nso_match.TableError, 'fingerprint'): self.read([f'match\tmain\tr\t8\tabc', 'match_cut\t0x0\t1f2003d5\t00000000\tr'])
        (self.d / 'game.tsv').unlink()
        with self.assertRaisesRegex(nso_match.TableError, 'no game.tsv'): self.read([])

    STEP_PY = """from nso_asm import ADRP, B, NOP
def frame_step(ctx):
    ctx.site(0x1000, 'fd7bbea9'); ctx.site(0x2000, 'e0031faae0031faa')
    start = ctx.here(); ctx.emit(ADRP(16, ctx.here(), ctx.state)); ctx.emit(0xb9400211)
    ctx.emit(ADRP(17, ctx.here(), 0x1e93890)); ctx.emit(0xf9444a31)
    ctx.emit(B(ctx.here(), 0x1004))
    ctx.put(0x1000, [B(0x1000, start)], 'a stub')
    second = ctx.here(); ctx.emit(0xa9bf47f0); ctx.emit(B(ctx.here(), start)); ctx.emit(B(ctx.here(), second))
    ctx.put(0x2000, [B(0x2000, second), NOP], 'two words'); ctx.render_scale = 1
FRAME_STEP = {'%s': frame_step}
"""
    STEP_ROWS = ['step_site\t{b}\t0x1000\tfd7bbea9', 'step_site\t{b}\t0x2000\te0031faae0031faa', 'step_label\t{b}\tfirst', 'step_adrp\t{b}\tx16\tstate\tthe state page',
                 'step_word\t{b}\tb9400211\tldr w17,[x16]', 'step_adrp\t{b}\tx17\t0x1e93890\ta page', 'step_word\t{b}\tf9444a31\tldr x17,[x17,#0x890]',
                 'step_b\t{b}\t0x1004\tback', 'step_put\t{b}\t0x1000\tb:first\ta stub', 'step_label\t{b}\tsecond', 'step_word\t{b}\ta9bf47f0\tstp',
                 'step_b\t{b}\tfirst\tto the first stub', 'step_b\t{b}\tsecond\ta loop', 'step_put\t{b}\t0x2000\tb:second,d503201f\ttwo words', 'step_render_scale\t{b}']

    @staticmethod
    def record(fn, base, state):
        words, sites, puts, pos = [], [], [], [base]
        def emit(w): words.append(w); pos[0] += 4
        ctx = type('ctx', (), {})(); ctx.here = lambda: pos[0]; ctx.emit = emit; ctx.state = state; ctx.render_scale = 0
        ctx.site = lambda off, orig: sites.append((off, orig)); ctx.put = lambda off, ws, why: puts.append((off, list(ws), why))
        fn(ctx)
        return words, sites, puts, ctx.render_scale

    def test_step_rows_give_the_frame_step_a_patches_py_defines(self):
        py = self.d / 'patches.py'; py.write_text(self.STEP_PY % self.BID, encoding='utf-8')
        want = nso_match.load_patch_file(str(py))['FRAME_STEP'][self.BID]
        got = self.read([r.format(b=self.BID) for r in self.STEP_ROWS])
        self.assertEqual(list(got), ['FRAME_STEP'])
        for base, state in ((0x3000000, 0x2ff0000), (0x8000000, 0x9000000), (0x10000, 0x4000)):   # the same words wherever the patch area and the state page are
            self.assertEqual(self.record(got['FRAME_STEP'][self.BID], base, state), self.record(want, base, state))
        self.assertEqual(self.record(want, 0x8000000, 0x9000000)[3], 1)

    def test_native_render_scale_advertises_extended_view_stub(self):
        rows = [row.format(b=self.BID) for row in self.STEP_ROWS]
        rows[-1] = f'step_native_render_scale\t{self.BID}'
        stub = self.read(rows)['FRAME_STEP'][self.BID]
        self.assertEqual(self.record(stub, 0x8000000, 0x9000000)[3], 2)
        rows[-1] = f'step_fixed_render_scale\t{self.BID}'
        stub = self.read(rows)['FRAME_STEP'][self.BID]
        self.assertEqual(self.record(stub, 0x8000000, 0x9000000)[3], 3)
    def test_step_rows_that_never_read_the_state_page_have_no_clock(self):
        """patch_nso.py reserves the state page and names it to the host only for a frame step that reads it; rows without step_adrp state, step_render_scale or
        step_reloc_site are stubs without a frame clock"""
        b = self.BID
        plain = [f'step_site\t{b}\t0x1000\tfd7bbea9', f'step_label\t{b}\tfix', f'step_word\t{b}\td503201f\tnop', f'step_b\t{b}\t0x1004\tback',
                 f'step_put\t{b}\t0x1000\tb:fix\ta fix that does not fit there']
        self.assertFalse(self.read(plain)['FRAME_STEP'][b].reads_state)
        self.assertFalse(self.read(plain[:3] + [f'step_adrp\t{b}\tx16\t0x1e93000\ta module page'] + plain[3:])['FRAME_STEP'][b].reads_state)
        for extra in (f'step_adrp\t{b}\tx16\tstate\tthe state page', f'step_render_scale\t{b}'):
            self.assertTrue(self.read(plain[:3] + [extra] + plain[3:])['FRAME_STEP'][b].reads_state, extra)
        self.assertTrue(self.read([r.format(b=b) for r in self.STEP_ROWS])['FRAME_STEP'][b].reads_state)

    def test_malformed_step_rows_are_refused(self):
        b, ok = self.BID, [r.format(b=self.BID) for r in self.STEP_ROWS]
        bad = {
            f'step_site\t{self.SDK}\t0x10\t1f2003d5': 'sdk build',
            f'step_site\t{self.NRO}\t0x10\t1f2003d5': 'frame step stubs are a main',
            f'step_site\t{b}\t0x10\t1f2003': 'whole 4-byte words',
            f'step_word\t{b}\t1f2003d51f2003d5\tnote': 'one instruction',
            f'step_word\t{b}\t1F2003D5\tnote': 'one instruction',
            f'step_word\t{b}\t1f2003d5\t ': 'no note',
            f'step_word\t{b}\t1f2003d5': 'cells',
            f'step_adrp\t{b}\tx31\tstate\tn': 'x0 to x30',
            f'step_adrp\t{b}\tw16\tstate\tn': 'x0 to x30',
            f'step_adrp\t{b}\tx16\tState\tn': 'target',
            f'step_b\t{b}\tnowhere\tn': 'not defined above',
            f'step_b\t{b}\t0x010\tn': 'leading zeros',
            f'step_label\t{b}\tFirst': 'lower case',
            f'step_put\t{b}\t0x3000\tb:nowhere\tr': 'not defined above',
            f'step_put\t{b}\t0x3000\tnop\tr': 'put word',
            f'step_put\t{b}\t0x3000\td503201f\t ': 'no reason',
            f'step_render_scale\t{b}': 'repeated',
            f'step_label\t{b}\tfirst': 'defined twice',
            f'step_site\t{b}\t0x1000\tfd7bbea9': 'repeated',
            f'step_put\t{b}\t0x1000\td503201f\tr': 'repeated',
            f'step_jump\t{b}': 'unknown row',
        }
        for row, why in bad.items():
            with self.assertRaisesRegex(nso_match.TableError, why, msg=row): self.read(ok + [row])
        with self.assertRaisesRegex(nso_match.TableError, 'put nothing'): self.read([f'step_word\t{b}\td503201f\tnop'])
        with self.assertRaisesRegex(nso_match.TableError, 'never used'): self.read(ok + [f'step_label\t{b}\tspare'])
        with self.assertRaisesRegex(nso_match.TableError, 'not defined above'):   # a label is the position at its row: a branch goes back to one above it
            self.read([f'step_put\t{b}\t0x1000\tb:later\tr', f'step_label\t{b}\tlater', f'step_word\t{b}\td503201f\tnop'])

    ROWS_FILE = '# a header\n#\n# speed x1/2\n0x10\t08102e1e\t08102c1e\n\n0x20\t0b339352\t8b999952\n# frame counts x2\n0x1469c48\t0b3393520b339352\t8b9999528b999952\n'

    def rows_files(self, rows=None, romfs=b'file\tx\n'):
        import hashlib
        (self.d / 'v').mkdir(exist_ok=True)
        (self.d / 'v/main.tsv').write_bytes((self.ROWS_FILE if rows is None else rows).encode('utf-8')); (self.d / 'v/romfs.tsv').write_bytes(romfs)
        return [hashlib.sha256((self.d / f).read_bytes()).hexdigest() for f in ('v/main.tsv', 'v/romfs.tsv')]

    def test_variant_rows_read_the_rows_file_it_pins(self):
        sm, sr = self.rows_files()
        rows = [f'variant_rows\t60\t{self.BID}\tv/main.tsv\t{sm}\tA mod (its author)', f'variant_pin\t60\tv/romfs.tsv\t{sr}']
        self.assertEqual(self.read(rows), {'VARIANT_CUTS': {'60': {self.BID: [(0x10, '08102e1e', '08102c1e', 'A mod (its author): speed x1/2'),
                                                                               (0x20, '0b339352', '8b999952', 'A mod (its author): speed x1/2'),
                                                                               (0x1469c48, '0b3393520b339352', '8b9999528b999952', 'A mod (its author): frame counts x2')]}}})
        self.assertEqual(self.read(rows[:1] + [f'variant_cut\t43\t{self.BID}\t0x40\t00000000\t11111111\t4:3'])['VARIANT_CUTS'].keys(), {'60', '43'})
        (self.d / 'v/romfs.tsv').unlink()   # a file of the variant missing (an APK without the game's folder): no variant, nothing else stops
        self.assertEqual(self.read(rows + [f'cut\t{self.BID}\t0x0\t00000000\t1f2003d5\tr']), {'CUTS': {self.BID: [(0, '00000000', '1f2003d5', 'r')]}})
        self.rows_files(romfs=b'file\ty\n')   # a file that is there but not as pinned stops the rewrite
        with self.assertRaisesRegex(nso_match.TableError, 'not the file this row pins'): self.read(rows)
        sm, sr = self.rows_files()
        bad = {
            f'variant_rows\t60\t{self.BID}\tv/main.tsv\t{sm.upper()}\tsrc': 'SHA-256',
            f'variant_rows\t60\t{self.BID}\t../main.tsv\t{sm}\tsrc': 'inside the profile folder',
            f'variant_rows\t60\t{self.BID}\t/abs/main.tsv\t{sm}\tsrc': 'inside the profile folder',
            f'variant_rows\t6:0\t{self.BID}\tv/main.tsv\t{sm}\tsrc': 'variant',
            f'variant_rows\t60\t{self.SDK}\tv/main.tsv\t{sm}\tsrc': 'sdk build',
            f'variant_rows\t60\t{self.BID}\tv/main.tsv\t{sm}\t ': 'no source',
            f'variant_rows\t60\t{self.BID}\tv/main.tsv\t{sm}': 'cells',
        }
        for row, why in bad.items():
            with self.assertRaisesRegex(nso_match.TableError, why, msg=row): self.read([row])
        with self.assertRaisesRegex(nso_match.TableError, 'without a variant_rows'): self.read([f'variant_pin\t60\tv/romfs.tsv\t{sr}'])
        with self.assertRaisesRegex(nso_match.TableError, 'repeated'): self.read(rows + rows[:1])
        with self.assertRaisesRegex(nso_match.TableError, 'one or the other'): self.read(rows + [f'variant_cut\t60\t{self.BID}\t0x40\t00000000\t11111111\tr'])

    def test_malformed_rows_files_are_refused(self):
        for text, why in (('# r\n0x10\t0810\t2c1e\n', 'whole 4-byte words'), ('# r\n16\t08102e1e\t08102c1e\n', 'offset'), ('# r\n0x10\t08102e1e\n', '3 cells'),
                          ('# r\n0x10\t08102e1e\t08102c1e08102c1e\n', 'differ in length'), ('# r\n0x10\t08102e1e\t08102c1e\r\n', 'carriage return'),
                          ('# r\n0x10\t08102e1e\t08102c1e\n0x10\t08102e1e\t08102c1e\n', 'repeated'), ('# only a comment\n', 'no rows')):
            sm, _ = self.rows_files(text)
            with self.assertRaisesRegex(nso_match.TableError, why, msg=text): self.read([f'variant_rows\t60\t{self.BID}\tv/main.tsv\t{sm}\tsrc'])
        self.assertEqual(nso_match.cut_rows('0x10\t08102e1e\t08102c1e\n', 'src'), [(0x10, '08102e1e', '08102c1e', 'src')])   # no comment above: the source alone

    # moved code (step_bl, step_reloc_*): the reference is the relocation ASTRAL CHAIN's patches.py did before these rows (a width by class, the inverted
    # condition around a b, adr as adrp + add, a site stub that runs the new word with the frame step on and the original off)
    RELOC_PY = r"""from nso_asm import ADRP, ADDI, B, STP_PRE, LDP_POST
def signed(n, bits): return n - (1 << bits) if n & (1 << (bits - 1)) else n
def width(w): return 2 if (w & 0x9f000000 == 0x10000000 or w & 0xff000010 == 0x54000000 or w & 0x7e000000 in (0x34000000, 0x36000000)) else 1
def relocate(w, old, new, targets):
    def dest(a): return targets.get(a, a)
    if w & 0x7c000000 == 0x14000000: return [B(new, dest(old + signed(w & 0x3ffffff, 26) * 4)) | (w & 0x80000000)]
    if w & 0x9f000000 in (0x10000000, 0x90000000):
        imm = signed(((w >> 5 & 0x7ffff) << 2) | (w >> 29 & 3), 21)
        if w & 0x80000000: return [ADRP(w & 31, new, (old & ~0xfff) + (imm << 12))]
        a = dest(old + imm); return [ADRP(w & 31, new, a), ADDI(w & 31, w & 31, a & 0xfff)]
    if w & 0xff000010 == 0x54000000 or w & 0x7e000000 in (0x34000000, 0x36000000):
        bits = 14 if w & 0x7e000000 == 0x36000000 else 19
        a = dest(old + signed(w >> 5 & ((1 << bits) - 1), bits) * 4)
        return [((w ^ (1 if w & 0xff000010 == 0x54000000 else 0x01000000)) & ~(((1 << bits) - 1) << 5)) | (2 << 5), B(new + 4, a)]
    return [w]
helpers = [(0x8000, 0x34000040), (0x8004, 0x140003ff), (0x8008, 0x10ffffc1), (0x800c, 0x54ffffa1), (0x8010, 0xd65f03c0), (0x8100, 0x97fffff0), (0x8104, 0x90000250), (0x8108, 0x17ffffff)]
sites = [(0x1000, '08050071', 0x94001c01, 'a hook'), (0x1100, 'c80600b4', 0xb403f808, 'a cbz hook')]
def frame_step(ctx):
    core = ctx.here(); ctx.emit(0xd503201f); ctx.emit(B(ctx.here(), 0x2000) | 0x80000000); ctx.emit(B(ctx.here(), 0x3000))
    targets = {0x9000: core}; cursor = ctx.here()
    for old, w in helpers: targets[old] = cursor; cursor += width(w) * 4
    for old, w in helpers:
        for insn in relocate(w, old, ctx.here(), targets): ctx.emit(insn)
    for site, orig, w, reason in sites:
        ctx.site(site, orig); start = ctx.here(); nw = width(w)
        for insn in (STP_PRE(16, 17, 31, -16), ADRP(16, start + 4, ctx.state), 0xb9400210, 0x34000010 | ((3 + nw) << 5), LDP_POST(16, 17, 31, 16)): ctx.emit(insn)
        for insn in relocate(w, site, ctx.here(), targets): ctx.emit(insn)
        ctx.emit(B(ctx.here(), site + 4)); ctx.emit(LDP_POST(16, 17, 31, 16))
        for insn in relocate(int.from_bytes(bytes.fromhex(orig), 'little'), site, ctx.here(), {}): ctx.emit(insn)
        ctx.emit(B(ctx.here(), site + 4))
        ctx.put(site, [B(site, start)], 'frame step (0 = original): ' + reason)
FRAME_STEP = {'%s': frame_step}
"""
    RELOC_FILE = ('# a mod\'s helpers\n0x8000\t34000040\tcbz w0,0x8008\n0x8004\t140003ff\tb 0x9000 (the alias: core)\n0x8008\t10ffffc1\tadr x1,0x8000\n'
                  '0x800c\t54ffffa1\tb.ne 0x8000\n0x8010\td65f03c0\tret\n\n# a second run, reached from the first only by branches\n'
                  '0x8100\t97fffff0\tbl 0x80c0 (not moved: stays in main)\n0x8104\t90000250\tadrp x16,0x50000\n0x8108\t17ffffff\tb 0x8104\n')
    RELOC_ROWS = ['step_label\t{b}\tcore', 'step_word\t{b}\td503201f\tnop', 'step_bl\t{b}\t0x2000\ta call', 'step_b\t{b}\t0x3000\tback',
                  'step_reloc_alias\t{b}\t0x9000\tcore', 'step_reloc_block\t{b}\th.tsv\t{sha}\tA mod (its author)',
                  'step_reloc_site\t{b}\t0x1000\t08050071\t94001c01\ta hook', 'step_reloc_site\t{b}\t0x1100\tc80600b4\tb403f808\ta cbz hook']

    def reloc_rows(self, text=None):
        import hashlib
        data = (self.RELOC_FILE if text is None else text).encode('utf-8'); (self.d / 'h.tsv').write_bytes(data)
        return [r.format(b=self.BID, sha=hashlib.sha256(data).hexdigest()) for r in self.RELOC_ROWS]

    def test_reloc_rows_give_the_frame_step_the_code_did(self):
        py = self.d / 'patches.py'; py.write_text(self.RELOC_PY % self.BID, encoding='utf-8')
        want = nso_match.load_patch_file(str(py))['FRAME_STEP'][self.BID]
        got = self.read(self.reloc_rows())['FRAME_STEP'][self.BID]
        for base, state in ((0x3000000, 0x2ff0000), (0x8000000, 0x9000000), (-0x2000000, 0xccec000), (0x10000, 0x4000)):
            w = self.record(want, base, state)
            self.assertEqual(self.record(got, base, state), w)
            self.assertEqual(len(w[0]), 3 + 11 + 10 + 12, base)   # 3 words, the block (8 words, cbz, adr and b.ne two each), the stubs (bl: 10, cbz on both paths: 12)
        self.assertEqual([p[2] for p in w[2]], ['frame step (0 = original): a hook', 'frame step (0 = original): a cbz hook'])

    def test_reloc_files_pinned_and_missing(self):
        rows = self.reloc_rows()
        (self.d / 'h.tsv').unlink()   # an APK without the game's folder: the table reads; only making the frame step stops
        fs = self.read(rows)['FRAME_STEP'][self.BID]
        with self.assertRaisesRegex(nso_match.TableError, 'h.tsv is missing'): self.record(fs, 0x3000000, 0x2ff0000)
        self.reloc_rows(self.RELOC_FILE + '# changed\n')   # there, but not the file the row pins: the table stops
        with self.assertRaisesRegex(nso_match.TableError, 'not the file this row pins'): self.read(rows)

    def test_malformed_reloc_rows_are_refused(self):
        b, ok = self.BID, self.reloc_rows()
        sha = ok[5].split('\t')[3]
        bad = {
            f'step_reloc_block\t{b}\th.tsv\t{sha}\tsrc': 'repeated',
            f'step_reloc_block\t{b}\t../h.tsv\t{sha}\tsrc': 'inside the profile folder',
            f'step_reloc_block\t{b}\tg.tsv\t{sha.upper()}\tsrc': 'SHA-256',
            f'step_reloc_block\t{b}\tg.tsv\t{sha}\t ': 'no source',
            f'step_reloc_alias\t{b}\t0x9000\tnowhere': 'not defined above',
            f'step_reloc_alias\t{b}\t9000\tcore': 'address',
            f'step_reloc_site\t{b}\t0x1000\t08050071\t94001c01\tagain': 'repeated',
            f'step_reloc_site\t{b}\t0x1200\t0805007108050071\t94001c01\tr': 'the one instruction there',
            f'step_reloc_site\t{b}\t0x1200\t08050071\t94001C01\tr': 'one instruction',
            f'step_reloc_site\t{b}\t0x1200\t08050071\t94001c01\t ': 'no reason',
            f'step_reloc_site\t{b}\t0x1200\t08050071': 'cells',
            f'step_put\t{b}\t0x1000\td503201f\tr': 'another site or put there',
            f'step_site\t{b}\t0x1100\tc80600b4': 'another site or put there',
            f'step_bl\t{b}\tnowhere\tn': 'not defined above',
            f'step_bl\t{b}\t0x2000\t ': 'no note',
            f'step_reloc_site\t{self.NRO}\t0x1200\t08050071\t94001c01\tr': 'frame step stubs are a main',
        }
        for row, why in bad.items():
            with self.assertRaisesRegex(nso_match.TableError, why, msg=row): self.read(ok + [row])
        # refused once the code is known: the moved code's map would not be exact
        for row, why in ((f'step_reloc_alias\t{b}\t0x8004\tcore', 'an address of a block'), (f'step_reloc_alias\t{b}\t0x9000\tcore', 'repeated'),
                         (f'step_reloc_site\t{b}\t0x8100\t08050071\t94001c01\tr', 'code moved from there'),
                         (f'step_reloc_site\t{b}\t0x1200\t08050071\t58000040\tr', 'literal'),
                         (f'step_reloc_site\t{b}\t0x1200\t4e000054\t94001c01\tr', 'no inverse')):
            with self.assertRaisesRegex(nso_match.TableError, why, msg=row): self.read(ok + [row])
        with self.assertRaisesRegex(nso_match.TableError, 'without a step_reloc_block'): self.read([ok[0], ok[1], ok[4], ok[6]])
        with self.assertRaisesRegex(nso_match.TableError, 'two blocks'):
            import hashlib
            (self.d / 'g.tsv').write_bytes(b'0x8010\td65f03c0\tret\n'); s2 = hashlib.sha256((self.d / 'g.tsv').read_bytes()).hexdigest()
            self.read(ok + [f'step_reloc_block\t{b}\tg.tsv\t{s2}\tsrc'])

    def test_malformed_reloc_files_are_refused(self):
        for text, why in (('0x8000\t34000040\n', '3 cells'), ('8000\td65f03c0\tret\n', 'address'), ('0x08000\td65f03c0\tret\n', 'address'),
                          ('0x8000\tD65F03C0\tret\n', 'one instruction'), ('0x8000\td65f03c0\t \n', 'no note'), ('0x8000\td65f03c0\tret\r\n', 'carriage return'),
                          ('# nothing\n', 'no rows'), ('0x8000\td503201f\tnop\n', 'fall through'), ('0x8000\td65f03c0\tret\n0x8000\td65f03c0\tret\n', 'repeated'),
                          ('0x8002\td65f03c0\tret\n', 'multiple of 4'), ('0x8000\t58000040\tldr x0,lit\n0x8004\td65f03c0\tret\n', 'literal')):
            with self.assertRaisesRegex(nso_match.TableError, why, msg=text): self.read(self.reloc_rows(text))

    def test_repository_files_read(self):
        for p in sorted((REPO / 'dm/games').glob('*/patches.tsv')):
            self.assertTrue(nso_match.read_patch_table(str(p)), p)
            self.assertTrue(p.read_bytes().endswith(b'\n') and b'\r' not in p.read_bytes(), p)


class RewriteKey(unittest.TestCase):
    def test_patch_files_of_the_games_builds(self):
        spec = importlib.util.spec_from_file_location('build_ipa_from_nsp', REPO / 'scripts/build_ipa_from_nsp.py')
        nsp = importlib.util.module_from_spec(spec); spec.loader.exec_module(nsp)
        tmp = Path(tempfile.mkdtemp()); self.addCleanup(shutil.rmtree, tmp)
        gid = '0100ECD018EBE000'   # Paper Mario: The Thousand-Year Door: a main in its own patches.tsv, an sdk build in sdk_patches.py
        for bid, m in builds_of(gid).items():
            if m in ('main', 'sdk'): (tmp / m).write_bytes(b'NSO0' + bytes(0x3c) + bytes.fromhex(bid))
        got = nsp.patch_files(REPO, tmp, ['main', 'sdk'])
        own = [REPO / 'dm/games' / gid / 'patches.tsv']   # its main's cuts and frame step stubs (data)
        self.assertEqual(got, [REPO / 'dm/tools/sdk_patches.py'] + own)
        # A nonzero unregistered ID cannot be mistaken for a cut's zero-filled padding.
        unknown = bytes.fromhex('5e' * 16)
        (tmp / 'main').write_bytes(b'NSO0' + bytes(0x3c) + unknown); (tmp / 'sdk').write_bytes(b'NSO0' + bytes(0x3c) + unknown)
        sdk_wide = REPO / 'dm/tools/sdk_patches.py'   # its SDK-wide MATCH_CUTS apply to any build, so it always counts
        self.assertEqual(nsp.patch_files(REPO, tmp, ['main', 'sdk']), [sdk_wide])   # an unregistered build: no game's patch file counts
        self.assertEqual(nsp.patch_files(REPO, tmp, ['main', 'sdk'], gid), [sdk_wide] + own)
        g = game.load(gid)
        for p in own: self.assertNotIn(p, nsp.profile_files(g))   # only the rewrite step reads them

    def test_patch_files_of_a_provisional_profile(self):
        spec = importlib.util.spec_from_file_location('build_ipa_from_nsp', REPO / 'scripts/build_ipa_from_nsp.py')
        nsp = importlib.util.module_from_spec(spec); spec.loader.exec_module(nsp)
        tmp = Path(tempfile.mkdtemp()); self.addCleanup(shutil.rmtree, tmp)
        bid = '5e' * 16   # a build that no repository profile knows
        (tmp / 'exe').mkdir(); (tmp / 'exe/main').write_bytes(b'NSO0' + bytes(0x3c) + bytes.fromhex(bid))
        mine, other = tmp / 'profiles/0100000000000000/patches.py', tmp / 'profiles/0100000000000001/patches.py'
        for f, text in ((mine, f"CUTS = {{'{bid}': []}}\n"), (other, "CUTS = {'" + '6f' * 16 + "': []}\n")):
            f.parent.mkdir(parents=True); f.write_text(text)
        sdk_wide = REPO / 'dm/tools/sdk_patches.py'
        with mock.patch.dict(os.environ, {'DM_GAMES_DIR': str(tmp / 'profiles')}):
            self.assertEqual(nsp.patch_files(REPO, tmp / 'exe', ['main']), [sdk_wide, mine])   # of the games' files, only the one that names the module's build
            self.assertEqual(nsp.patch_files(REPO, tmp / 'exe', ['main'], '0100000000000001'), [sdk_wide, mine, other])   # the selected game's file counts for any build
        with mock.patch.dict(os.environ, {'DM_GAMES_DIR': ''}):
            self.assertEqual(nsp.patch_files(REPO, tmp / 'exe', ['main']), [sdk_wide])
        with mock.patch.dict(os.environ, {'DM_GAMES_DIR': os.pathsep.join([str(tmp / 'profiles')] * 2)}):
            self.assertEqual(nsp.patch_files(REPO, tmp / 'exe', ['main']), [sdk_wide, mine])


class FrameStepStatePage(unittest.TestCase):
    """patch_nso.py emits FPS_STATE_OFF only when a build's step_* stubs read the state page (step_adrp state, step_render_scale, or step_reloc_site)."""

    def _run_frame_step(self, body):
        import tempfile
        bid = 'a' * 32
        with tempfile.TemporaryDirectory() as td:
            p = Path(td) / 'patches.tsv'
            p.write_text('format\t1\n' + body.format(b=bid), encoding='utf-8', newline='\n')
            fn = nso_match.read_patch_table(str(p), builds={bid: 'main'}, modules={'main'})['FRAME_STEP'][bid]
        emitted, puts = [], []
        class Ctx:
            here = staticmethod(lambda: 0x2000 + 4 * len(emitted))
            emit = staticmethod(emitted.append)
            site = staticmethod(lambda o, orig: None)
            put = staticmethod(lambda o, ws, why: puts.append((o, ws, why)))
            render_scale = oot_patches = limit_only = used_state = 0
            @property
            def state(self):
                self.used_state = 1
                return 0x1000
        ctx = Ctx()
        fn(ctx)
        return ctx, puts

    def test_helper_only_stubs_do_not_read_state(self):
        ctx, puts = self._run_frame_step(
            'step_site\t{b}\t0x100\t1f2003d5\n'
            'step_label\t{b}\tstub\n'
            'step_adrp\t{b}\tx9\t0x50b5000\tmodule global\n'
            'step_word\t{b}\td503201f\tnop\n'
            'step_b\t{b}\t0x104\treturn\n'
            'step_put\t{b}\t0x100\tb:stub\thelper stub\n'
        )
        self.assertEqual(ctx.used_state, 0)
        self.assertEqual(ctx.render_scale, 0)
        self.assertEqual(len(puts), 1)

    def test_state_adrp_and_render_scale_mark_state_used(self):
        ctx1, _ = self._run_frame_step(
            'step_site\t{b}\t0x100\t1f2003d5\n'
            'step_label\t{b}\tstub\n'
            'step_adrp\t{b}\tx9\tstate\tstate page\n'
            'step_b\t{b}\t0x104\treturn\n'
            'step_put\t{b}\t0x100\tb:stub\tstate stub\n'
        )
        self.assertEqual(ctx1.used_state, 1)
        ctx2, _ = self._run_frame_step(
            'step_render_scale\t{b}\n'
            'step_site\t{b}\t0x100\t1f2003d5\n'
            'step_label\t{b}\tstub\n'
            'step_word\t{b}\td503201f\tnop\n'
            'step_b\t{b}\t0x104\treturn\n'
            'step_put\t{b}\t0x100\tb:stub\tscale stub\n'
        )
        self.assertEqual(ctx2.render_scale, 1)


if __name__ == '__main__':
    unittest.main()
