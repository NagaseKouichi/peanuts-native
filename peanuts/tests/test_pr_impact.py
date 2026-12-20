"""peanuts/scripts/pr_impact.py: the impact analysis pr_ready.py --impact prints (smoke route count, the shortlist, --json), on a made-up repository with
dev's peanuts-docs/reference/env_switches.tsv layout (no game data)."""
import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
IMPACT = REPO / 'peanuts/scripts/pr_impact.py'
PR_READY = REPO / 'peanuts/scripts/pr_ready.py'
sys.path.insert(0, str(REPO / 'peanuts/scripts'))
import vk_impact  # noqa: E402

NOREPLY = '1+tester@users.noreply.github.com'
SMO, XC3, BAT, SRC, OWN = '0100000000010000', '010074F013262000', '0100ACD0163D0000', '0100000000000001', '0100000000000002'


class SmokeRoute(unittest.TestCase):
    def test_route_rule(self):
        # regress.py's route: a row that is not android_; one of only android_ rows is a phone's (device_smoke.py)
        self.assertEqual(vk_impact.smoke_route('# r\nsave\tnew\nreach\t100@30\n'), 'yes')
        self.assertEqual(vk_impact.smoke_route('android_save\tnew\nreach\t100@30\n'), 'yes')
        self.assertEqual(vk_impact.smoke_route('# phone\nandroid_save\tnew\nandroid_reach\t100@30\n'), 'phone')
        self.assertEqual(vk_impact.smoke_route('# only a comment\n'), 'no')
        self.assertEqual(vk_impact.smoke_route(None), 'no')


@unittest.skipUnless(shutil.which('git'), 'needs git')
class PrImpactTest(unittest.TestCase):
    def setUp(self):
        self.repo = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.repo, ignore_errors=True)
        self.git('init', '-q', '-b', 'main')
        self.write('peanuts/release-titles.txt', f'{SMO}\n{XC3}\n{BAT}\n')
        self.write('peanuts-docs/reference/env_switches.tsv', 'name\tclass\tmeaning\tepoch\told_default\tretire_by\n'
                                            'DM_VK_IMG_DECL\tswitch\tdeclared image formats (default 1)\t1\t0\t2027-01-01\n'
                                            'DM_VK_PLAIN\tswitch\ta plain switch\n')
        games = {SMO: ('Super Mario Odyssey', 'save\tnew\nreach\t100@30\n'), XC3: ('Xenoblade 3', 'android_save\tnew\nandroid_reach\t100@30\n'),
                 BAT: ('Batman', None), SRC: ('Source Game', 'reach\t100@30\n'), OWN: ('Own Game', 'reach\t100@30\n')}
        for tid, (name, smoke) in games.items():
            self.write(f'dm/games/{tid}/game.tsv', f'name\t{name}\nbaseline\t1\n')
            self.write(f'dm/games/{tid}/README.md', f'# {name}\n')
            if smoke: self.write(f'dm/games/{tid}/smoke.tsv', smoke)
        self.write('dm/gfx/vk_android/vka_draw.c', 'int x;\n')
        self.write('dm/gfx/tools/vk_android_spv.py', 'x = 1\n')
        self.write('peanuts-docs/reference/rendering.md', 'note\n')
        self.commit('base')
        self.git('branch', 'base')
        self.git('checkout', '-q', '-b', 'pr')

    def git(self, *a):
        env = dict(os.environ, GIT_AUTHOR_NAME='t', GIT_COMMITTER_NAME='t', GIT_AUTHOR_EMAIL=NOREPLY, GIT_COMMITTER_EMAIL=NOREPLY)
        return subprocess.run(['git', *a], cwd=self.repo, check=True, capture_output=True, text=True, env=env).stdout.strip()

    def write(self, rel, text):
        p = self.repo / rel
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text(text, encoding='utf-8', newline='\n')

    def commit(self, msg):
        self.git('add', '-A')
        self.git('commit', '-q', '-m', msg)

    def run_py(self, script, *a):
        r = subprocess.run([sys.executable, str(script), '--base', 'base', *a], cwd=self.repo, capture_output=True, text=True, encoding='utf-8')
        return r.returncode, r.stdout, r.stderr

    def test_json_counts_routes_and_shortlist(self):
        self.write('dm/gfx/vk_android/vka_draw.c', 'int x = 1;\n')
        self.commit('replay change')
        code, out, err = self.run_py(IMPACT, '--json')
        self.assertEqual(code, 0, err)
        data = json.loads(out)
        self.assertEqual(data['shared'], ['dm/gfx/vk_android/vka_draw.c'])
        self.assertEqual(data['areas'], ['every NVN game on the Vulkan replay'])
        self.assertEqual(data['chain'], [])
        self.assertEqual(data['shader_impact'], [])
        # SMO and the two source-built games have a route; Xenoblade's smoke.tsv is a phone's only, Batman has none
        self.assertEqual(data['profiles'], {'release': 3, 'source_built': 2, 'total': 5, 'with_route': 3})
        self.assertEqual(data['suggested'], {'tid': SMO, 'name': 'Super Mario Odyssey', 'kind': 'release', 'route': 'yes'})
        self.assertEqual([g['tid'] for g in data['shortlist']], [SMO, SRC, OWN, XC3])   # a route first, then release games
        self.assertEqual({g['tid']: g['route'] for g in data['shortlist']}[XC3], 'phone')

    def test_shortlist_puts_own_game_last(self):
        self.write('dm/gfx/vk_android/vka_draw.c', 'int x = 1;\n')
        self.write(f'dm/games/{SRC}/README.md', '# Source Game, again\n')
        self.commit('replay change beside a profile')
        data = json.loads(self.run_py(IMPACT, '--json')[1])
        self.assertEqual([g['tid'] for g in data['shortlist']], [SMO, OWN, XC3, BAT])
        self.assertNotIn(SRC, [g['tid'] for g in data['shortlist']])

    def test_no_shared_code(self):
        self.write('peanuts-docs/reference/rendering.md', 'more\n')
        self.commit('docs only')
        code, out, _ = self.run_py(IMPACT)
        self.assertEqual(code, 0)
        self.assertIn('no shared code touched', out)
        data = json.loads(self.run_py(IMPACT, '--json')[1])
        self.assertEqual((data['shared'], data['profiles'], data['shortlist']), ([], None, []))

    def test_pr_ready_prints_one_shader_hint(self):
        self.write('dm/gfx/tools/vk_android_spv.py', 'x = 2\n')
        self.commit('a translator pass')
        code, out, err = self.run_py(PR_READY, '--impact')
        self.assertEqual(code, 0, out + err)
        self.assertIn('impact analysis (non-blocking):', out)
        self.assertIn('affected profiles: 3 release, 2 source-built (5 total), 3 with a smoke route', out)
        self.assertIn('smoke shortlist (4 of up to 4): Super Mario Odyssey (0100000000010000, release, smoke route)', out)
        self.assertEqual(out.count('translator entries: not measured'), 1, out)
        self.assertEqual(out.count('vk_impact.py'), 1, out)
        self.assertNotIn('digest', out)
        self.assertNotIn('gate', out)
        data = json.loads(self.run_py(IMPACT, '--json')[1])
        self.assertEqual(data['chain'], ['dm/gfx/tools/vk_android_spv.py'])


    def warnings(self):
        code, out, err = self.run_py(PR_READY)
        self.assertEqual(code, 0, out + err)   # warnings only
        return out.split('warnings', 1)[1] if 'warnings' in out else ''

    def test_switch_default_changes_without_epoch(self):
        table = 'name\tclass\tmeaning\tepoch\told_default\tretire_by\n'
        self.write('peanuts-docs/reference/env_switches.tsv', table + 'DM_VK_IMG_DECL\tswitch\tdeclared image formats (default 1)\t1\t0\t2027-01-01\n'
                                                   'DM_VK_PLAIN\tswitch\ta plain switch (default 1)\n')
        self.commit('DM_VK_PLAIN defaults to 1')
        w = self.warnings()
        self.assertIn('DM_VK_PLAIN: its meaning or default changes and it has no epoch: a default gate, or a proven core fix? Name the games and the A/B runs', w)
        self.assertNotIn('DM_VK_IMG_DECL', w)

    def test_switch_edit_that_is_no_default(self):
        # a gate's own row, and a meaning edit that says nothing of a default, are no finding
        self.write('peanuts-docs/reference/env_switches.tsv', 'name\tclass\tmeaning\tepoch\told_default\tretire_by\n'
                                            'DM_VK_IMG_DECL\tswitch\tdeclared image formats (default 1, now also depth)\t1\t0\t2027-01-01\n'
                                            'DM_VK_PLAIN\tswitch\ta plain switch, reworded\n')
        self.commit('reword two rows')
        self.assertNotIn('a default gate, or a proven core fix', self.warnings())

    def test_profile_without_baseline_while_gates_exist(self):
        self.write(f'dm/games/{BAT}/game.tsv', 'name\tBatman\n')
        self.write(f'dm/games/{SMO}/game.tsv', 'name\tSuper Mario Odyssey\nbaseline\t1\n# a comment\n')
        self.commit('two profiles change')
        w = self.warnings()
        self.assertIn(f'dm/games/{BAT}/game.tsv: no baseline row while the newest default-gate epoch is 1', w)
        self.assertNotIn(f'dm/games/{SMO}/game.tsv: no baseline row', w)

    def test_profile_without_baseline_and_no_gates(self):
        self.write('peanuts-docs/reference/env_switches.tsv', 'name\tclass\tmeaning\tepoch\told_default\tretire_by\nDM_VK_PLAIN\tswitch\ta plain switch\n')
        self.commit('no default gates'); self.git('branch', '-f', 'base')
        self.write(f'dm/games/{BAT}/game.tsv', 'name\tBatman\n')
        self.commit('a profile without baseline')
        self.assertNotIn('no baseline row', self.warnings())


if __name__ == '__main__':
    unittest.main()
