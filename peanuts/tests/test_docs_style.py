"""peanuts/scripts/docs_style.py: a dash or bullet added under peanuts-docs/ is a fault; a link fixed on a line that already has one, a moved page,
a page a script writes and a middle dot are not. Each case is a commit in a scratch repository of its own."""
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'peanuts/scripts'))
import docs_style  # noqa: E402

EM, EN, BULLET, DOT = chr(0x2014), chr(0x2013), chr(0x2022), chr(0xB7)
BODY = ''.join(f'Line {i} of the page, which stays as it is.\n' for i in range(20))   # enough for git to pair a moved page with its old place


class DocsStyle(unittest.TestCase):
    def setUp(self):
        self.t = tempfile.TemporaryDirectory()
        self.root = Path(self.t.name)
        self.git('init', '-q')
        self.write('docs/page.md', f'# Page\n\nA line {EM} as it was, with a [link](old.md).\n{BODY}')
        self.write('peanuts-docs/players/FAQ.md', '# FAQ\n\nPlain.\n')
        self.base = self.commit('base')

    def tearDown(self):
        self.t.cleanup()

    def git(self, *a):   # a GIT_DIR or GIT_WORK_TREE of the caller's must not send this to the real repository
        env = {k: v for k, v in os.environ.items() if not k.startswith('GIT_')}
        env.update(GIT_AUTHOR_NAME='t', GIT_AUTHOR_EMAIL='t@example.com', GIT_COMMITTER_NAME='t', GIT_COMMITTER_EMAIL='t@example.com')
        return subprocess.run(['git', '-c', 'core.hooksPath=/dev/null', '-c', 'commit.gpgsign=false', *a], cwd=self.root, env=env,
                              capture_output=True, text=True, check=True).stdout.strip()

    def write(self, rel, text):
        p = self.root / rel
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text(text, encoding='utf-8', newline='\n')

    def commit(self, msg):
        self.git('add', '-A')
        self.git('commit', '-q', '-m', msg)
        return self.git('rev-parse', 'HEAD')

    def faults(self):
        return docs_style.faults(self.base, 'HEAD', cwd=self.root)

    def test_an_added_dash_is_a_fault(self):
        self.write('peanuts-docs/players/FAQ.md', f'# FAQ\n\nPlain {EN} now.\n\n- {BULLET} a bullet\n')
        self.commit('dashes')
        found = self.faults()
        self.assertEqual(len(found), 2, found)
        self.assertTrue(found[0].startswith('peanuts-docs/players/FAQ.md:3: an en dash'), found)

    def test_a_moved_page_with_a_fixed_link_passes(self):
        self.git('mv', 'docs/page.md', 'peanuts-docs/players/page.md')
        self.write('peanuts-docs/players/page.md', f'# Page\n\nA line {EM} as it was, with a [link](../../old.md).\n{BODY}')
        self.commit('move')
        self.assertEqual(self.faults(), [])

    def test_a_page_moved_from_a_path_that_stays_passes(self):   # the old path keeps a one-line page: git pairs the rename only with -B
        (self.root / 'peanuts-docs/players/page.md').write_text((self.root / 'docs/page.md').read_text(encoding='utf-8'), encoding='utf-8')
        self.write('docs/page.md', 'This page moved to [peanuts-docs/players/page.md](../peanuts-docs/players/page.md).\n')
        self.commit('stub')
        self.assertEqual(self.faults(), [])

    def test_generated_pages_and_middle_dots_pass(self):
        self.write('peanuts-docs/agents/symptoms.md', f'# Symptoms\n\n- A {EM} B\n')
        self.write('peanuts-docs/players/FAQ.md', f'# FAQ\n\nPlain. **Shader update {DOT} Optional** is a label.\n')
        self.commit('generated and a label')
        self.assertEqual(self.faults(), [])

    def test_outside_peanuts_docs_passes(self):
        self.write('dm/games/README.md', f'# Games {EM} notes\n')
        self.commit('a game note')
        self.assertEqual(self.faults(), [])


if __name__ == '__main__':
    unittest.main()
