"""peanuts/scripts/vk_impact.py: the translator entries of the games a contributor has, base against head, and their lines in pr_ready.py --impact. Runs on
made-up manifests and a made-up repository (no game data, no translator); the builds themselves need a game and are run by hand."""
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / 'peanuts/scripts'))
sys.path.insert(0, str(REPO / 'dm/gfx/tools'))
import vk_android_delta as delta  # noqa: E402
import vk_impact  # noqa: E402
import pr_ready  # noqa: E402

G, H = '0100000000000A00', '0100000000000B00'
NOREPLY = '1+tester@users.noreply.github.com'


def manifest(hashes, version='0123456789ab', game=G):
    return delta.parse_manifest(delta.format_manifest(version, game, '456789abcdef', hashes))


class Compare(unittest.TestCase):
    def test_counts(self):
        k = [f'{i:016x}' for i in range(6)]
        old = manifest({k[0]: 'a' * 16, k[1]: 'b' * 16, k[2]: 'c' * 16, k[3]: '-', k[4]: 'e' * 16})
        new = manifest({k[0]: 'a' * 16, k[1]: 'f' * 16, k[2]: '-', k[3]: 'd' * 16, k[5]: '1' * 16})
        c = vk_impact.compare(old, new, {k[1]: 'pixel'})
        self.assertEqual(c, {'entries': 5, 'changed': 3, 'new': 1, 'gone': 1, 'failing': 1, 'stages': {'?': 2, 'pixel': 1}})   # k[2] no longer built, k[3] built now

    def test_stages_of_the_map(self):
        text = '# a comment\npackage\tindex\tstage\tdm_ctl_sha16\tsource\nps.bin\t0\tpixel\t00000000000000aa\t/a#b\nvs.bin\t1\tvertex\t00000000000000bb\t/c\n'
        self.assertEqual(vk_impact.stages_of(text), {'00000000000000aa': 'pixel', '00000000000000bb': 'vertex'})

    def test_report_keeps_other_games(self):
        with tempfile.TemporaryDirectory() as d:
            p = Path(d) / 'r.tsv'
            one = {'entries': 10, 'changed': 2, 'new': 0, 'gone': 0, 'failing': 0, 'stages': {'pixel': 2}}
            vk_impact.write_report(p, 'a' * 40, 'b' * 40, ('111111111111', '222222222222'), {G: (1, one)})
            vk_impact.write_report(p, 'a' * 40, 'b' * 40, ('111111111111', '222222222222'), {H: (25, {**one, 'stages': {}})})
            self.assertEqual(vk_impact.read_report(p), ('111111111111', '222222222222', {G: (1, one), H: (25, {**one, 'stages': {}})}))
            self.assertNotRegex(p.read_text(), '[0-9a-f]{16}\t[0-9a-f]{16}', 'counts only, no hashes')


@unittest.skipUnless(shutil.which('git'), 'needs git')
class ImpactLines(unittest.TestCase):
    """pr_ready.py --impact on a made-up repository whose change touches the translator"""

    def setUp(self):
        self.repo = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.repo, ignore_errors=True)
        self.git('init', '-q', '-b', 'main')
        self.write('peanuts/release-titles.txt', G + '\n')
        for g, name in ((G, 'Release Game'), (H, 'Source Game')): self.write(f'dm/games/{g}/game.tsv', f'name\t{name}\n')
        self.write(f'dm/games/{G}/smoke.tsv', 'reach\t100@30\n')
        self.write('dm/gfx/tools/vk_android_spv.py', '# a pass\n')
        self.commit('base')
        self.git('branch', 'base')
        self.git('checkout', '-q', '-b', 'pr')

    def git(self, *a):
        env = dict(os.environ, GIT_AUTHOR_NAME='t', GIT_COMMITTER_NAME='t', GIT_AUTHOR_EMAIL=NOREPLY, GIT_COMMITTER_EMAIL=NOREPLY)
        return subprocess.run(['git', *a], cwd=self.repo, check=True, capture_output=True, text=True, env=env).stdout.strip()

    def write(self, path, text):
        p = self.repo / path
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text(text, encoding='utf-8', newline='\n')

    def commit(self, msg):
        self.git('add', '-A'); self.git('commit', '-q', '-m', msg)

    def pr_ready(self, *args):
        r = subprocess.run([sys.executable, str(REPO / 'peanuts/scripts/pr_ready.py'), '--base', 'base', *args, 'HEAD'], cwd=self.repo,
                           capture_output=True, text=True, encoding='utf-8')
        self.assertIn(r.returncode, (0, 1), r.stdout + r.stderr)
        return r.stdout

    def impact(self, *extra):
        return self.pr_ready('--impact', *extra)

    def measured(self, work):
        """a report of two games in <work> for base..HEAD, as vk_impact.py writes it"""
        mb, head = vk_impact.revs('base', 'HEAD', self.repo)
        c = {'entries': 100, 'changed': 7, 'new': 0, 'gone': 0, 'failing': 1, 'stages': {'pixel': 5, 'vertex': 2}}
        vk_impact.write_report(vk_impact.report_path(work, mb, head), mb, head, ('111111111111', '222222222222'),
                               {G: (1, c), H: (25, {**c, 'changed': 0, 'failing': 0, 'stages': {}})})

    def test_not_measured_then_measured(self):
        self.write('dm/host/hle_x.c', 'int a;\n')
        self.commit('host only')
        self.assertNotIn('translator entries', self.impact(), 'a change no library depends on')
        self.write('dm/gfx/tools/vk_android_spv.py', '# a pass, changed\n')
        self.commit('a translator pass')
        mb, head = vk_impact.revs('base', 'HEAD', self.repo)
        self.assertIn(f'translator entries: not measured. For each game you have: peanuts/scripts/vk_impact.py {mb[:12]}..{head[:12]}', self.impact())
        with tempfile.TemporaryDirectory() as work:
            self.measured(work)
            out = self.impact('--vk-work', work)
        self.assertIn('shader impact of the translator (vk_impact.py, library v-111111111111 against v-222222222222): 1 of 2 local game(s) change', out)
        self.assertIn('| game | title ID | kind | route | entries changed | stages | new | gone | no longer built | sample |', out)
        self.assertIn(f'| Release Game | {G} | release | yes | 7 of 100 | pixel 5, vertex 2 | 0 | 0 | 1 | all |', out)
        self.assertIn(f'| Source Game | {H} | source-built | no | 0 of 100 | - | 0 | 0 | 0 | every 25th |', out)
        self.assertIn(f'run their routes: {G}', out)
        self.assertRegex(out, r'\n\s*\n\s*\| game \|', 'an empty line before the table, so Markdown sees a table')

    def test_phone_route_is_no_mac_route(self):
        # a route of only android_ rows is a phone's (device_smoke.py): the table says so, and the Mac's regress.py is not offered for it
        self.write(f'dm/games/{G}/smoke.tsv', '# phone only\nandroid_save\tnew\nandroid_reach\t100@30\n')
        self.write('dm/gfx/tools/vk_android_spv.py', '# a pass, changed\n')
        self.commit('a translator pass, a phone route')
        with tempfile.TemporaryDirectory() as work:
            self.measured(work)
            out = self.impact('--vk-work', work)
        self.assertIn(f'| Release Game | {G} | release | phone | 7 of 100 |', out)
        self.assertNotIn('run their routes', out)

    def test_pasted_table_answers_the_chain_guardrail(self):
        # one path: the chain guardrail names the tool, and what pr_ready.py --impact --vk-work prints, pasted as the body, is the table it asks for
        self.write('dm/gfx/tools/vk_android_spv.py', '# a pass, changed\n')
        self.commit('a translator pass')
        out = self.pr_ready()
        self.assertIn('chain: shader chain change (dm/gfx/tools/vk_android_spv.py)', out)
        self.assertIn('peanuts/scripts/vk_impact.py counts them', out)
        self.assertIn('translator entries: not measured. For each game you have: peanuts/scripts/vk_impact.py', out)
        with tempfile.TemporaryDirectory() as work:
            self.measured(work)
            table = self.impact('--vk-work', work)
        self.assertRegex(table, pr_ready.IMPACT_TABLE)
        body = self.repo.parent / f'{self.repo.name}-body.md'
        self.addCleanup(lambda: body.unlink(missing_ok=True))
        body.write_text('What and why: a translator pass.\n\n' + table, encoding='utf-8')
        self.assertNotIn('chain: shader chain change', self.pr_ready('--body', str(body)))

    def test_split_tools_reach_the_report(self):
        # the split's romfs.py is not every-game code, yet it makes every package: the impact analysis still says how to measure it
        self.write('dm/tools/romfs.py', '# a reader\n')
        self.commit('the split')
        self.assertIn('translator entries: not measured', self.impact())


@unittest.skipUnless(shutil.which('git') and (REPO / '.git').exists(), 'needs git and this checkout')
class GuardrailFiles(unittest.TestCase):
    def test_chain_holds_every_file_the_guardrail_counts(self):
        # a change pr_ready.py's chain guardrail asks a table for is one vk_impact.py measures and pr_ready.py --impact reports
        cwd = os.getcwd()
        os.chdir(REPO)   # pr_ready.py's git runs in the current folder
        self.addCleanup(os.chdir, cwd)
        is_chain = pr_ready.chain_test('HEAD')
        files = subprocess.run(['git', 'ls-files', '-z'], capture_output=True, text=True, encoding='utf-8', check=True).stdout.split('\0')
        counted = [p for p in files if is_chain(p)]
        self.assertGreater(len(counted), 20)
        self.assertEqual([p for p in counted if not vk_impact.CHAIN.match(p)], [])
        # the translator's whole vendored source is counted, not only the project the file lists name (#2029); the names are xlate_tree.py's
        sys.path.insert(0, str(REPO / 'dm/gfx/tools'))
        import xlate_tree
        vendored = [p for p in xlate_tree.files() if p.startswith('dm/third_party/')]
        self.assertGreater(len(vendored), 100)
        self.assertEqual([p for p in vendored if not is_chain(p)], [])


if __name__ == '__main__':
    unittest.main()
