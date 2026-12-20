"""The README's features and credits (peanuts/scripts/credits.py): both READMEs and CONTRIBUTORS.md are what the script writes, everyone who brought a game is named, and a row
that the script cannot use is refused."""
import importlib.util
import re
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('credits_mod', REPO / 'peanuts/scripts/credits.py')
credits_mod = importlib.util.module_from_spec(spec)
spec.loader.exec_module(credits_mod)


class Credits(unittest.TestCase):
    def test_readmes_are_current(self):
        for name in credits_mod.READMES:
            text = (REPO / name).read_text(encoding='utf-8')
            self.assertEqual(credits_mod.readme(text), text, f'{name}: run python3 peanuts/scripts/credits.py')

    def test_contributors_md_is_whole(self):
        text = (REPO / credits_mod.LIST).read_text(encoding='utf-8')
        self.assertEqual(credits_mod.document(), text, 'run python3 peanuts/scripts/credits.py')
        self.assertNotIn('<details', text)
        for login in dict.fromkeys(r[0] for r in credits_mod.rows()):
            self.assertRegex(text, rf'### \[@?{re.escape(login)}\]\(')   # @login with a role

    def test_each_person_is_in_one_place(self):
        logins = [r[0] for r in credits_mod.rows()]
        order = list(dict.fromkeys(logins))
        self.assertEqual([x for i, x in enumerate(logins) if i == 0 or logins[i - 1] != x], order, 'a person\'s rows stand together')
        self.assertEqual(order[:4], list(credits_mod.MAIN))
        self.assertNotIn('igawa6', order, 'the project owner is no contributor')

    def test_each_contributor_is_folded(self):
        text = credits_mod.contributors()
        logins = list(dict.fromkeys(r[0] for r in credits_mod.rows()))
        shut = [x for x in logins if x not in credits_mod.OPEN]
        self.assertEqual(text.count('<details>'), len(shut), 'one folded entry per person but the ones written out')
        self.assertEqual(text.count('</details>'), len(shut))
        for login in credits_mod.OPEN:
            self.assertRegex(text, rf'#### \[@?{re.escape(login)}\]\(https://github.com/{re.escape(login)}\)', 'written out')
            self.assertNotRegex(text, rf'<summary><b>@?{re.escape(login)}</b>')
        at = [re.search(rf'#### \[@?{re.escape(login)}\]\(', text).start() for login in credits_mod.OPEN] + [re.search(rf'<summary><b>@?{re.escape(login)}</b>', text).start() for login in shut]
        self.assertEqual(at[:4], sorted(at)[:4], 'the main contributors come first')
        for login in shut:
            self.assertIn(f'[github.com/{login}](https://github.com/{login})', text)
        self.assertNotIn('Other contributors', text)
        self.assertIn('#### [', credits_mod.contributors(fold=False), 'CONTRIBUTORS.md keeps its headings')

    def test_text(self):
        for login, area, feature, text, prs in credits_mod.rows():
            if area == credits_mod.ROLE:   # a role is a name, no sentence, and the only one of its person
                self.assertTrue(text and not text.endswith('.') and not feature and not prs, login)
                self.assertEqual([r for r in credits_mod.rows() if r[0] == login and r[1] == area], [(login, area, feature, text, prs)], login)
            else:
                self.assertTrue(not text or text.endswith('.'), f'{login}: {text}')
            for bad in ('—', '–', '·', '|'):
                self.assertNotIn(bad, feature + text + prs, login)
            self.assertNotIn('http', text + prs, 'pull requests without a link')

    def test_a_role_stands_beside_the_name(self):
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            (root / 'peanuts').mkdir()
            (root / 'peanuts/games.json').write_text('{"games": []}', encoding='utf-8')
            (root / 'peanuts/contributors.tsv').write_text('other\tRole\t\tKeeper\t\nother\tApp\tThing\tDoes it.\t#1\nthird\tApp\t\tHelps.\t\n', encoding='utf-8')
            open_, folded = credits_mod.contributors(root, fold=False), credits_mod.contributors(root)
            self.assertIn('#### [@other](https://github.com/other) | Keeper', open_)
            self.assertIn('<summary><b>@other</b> | Keeper</summary>', folded)
            self.assertIn('#### [third](https://github.com/third)', open_, 'no role: the name as before')
            self.assertNotIn('Role', open_ + folded, 'a role is nothing someone made')
            self.assertNotIn('Keeper', credits_mod.features(root))

    def test_a_game_without_its_contributor_is_refused(self):
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            (root / 'peanuts').mkdir()
            (root / 'peanuts/games.json').write_text('{"games": [{"name": "A", "contributors": ["someone"]}]}', encoding='utf-8')
            (root / 'peanuts/contributors.tsv').write_text('# x\nother\tApp\tThing\tDoes it.\t#1\n', encoding='utf-8')
            with self.assertRaisesRegex(ValueError, 'someone'):
                credits_mod.contributors(root)
            self.assertIn('| Thing | Does it. | [other](https://github.com/other) | #1 |', credits_mod.features(root))
            (root / 'peanuts/contributors.tsv').write_text('other\n', encoding='utf-8')
            with self.assertRaises(ValueError):
                credits_mod.rows(root)


if __name__ == '__main__':
    unittest.main()
