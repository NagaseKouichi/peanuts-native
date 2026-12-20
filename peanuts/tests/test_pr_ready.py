"""peanuts/scripts/pr_ready.py: the mechanical rules a pull request is sent back for, checked on made-up repositories (no game data)."""
import os
import re
import shutil
import subprocess
import sys
import tempfile
import textwrap
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
SCRIPT = REPO / 'peanuts/scripts/pr_ready.py'
NOREPLY = '1+tester@users.noreply.github.com'
EM = chr(0x2014)   # spelled out: the test itself stays clean


@unittest.skipUnless(shutil.which('git'), 'needs git')
class PrReady(unittest.TestCase):
    def setUp(self):
        self.repo = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.repo, ignore_errors=True)
        self.git('init', '-q', '-b', 'main')
        self.git('config', 'core.autocrlf', 'false')   # keep the CRLF a test commits
        self.write('README.md', '# x\n\nintro\n\n<!-- TABLE_BEGIN -->\n| a |\n<!-- TABLE_END -->\n\n## Credits and license\n\nsomeone\n')
        self.write('peanuts-docs/reference/env_switches.tsv', 'name\tclass\tmeaning\nDM_OLD\tswitch\told\n')
        self.write('dm/gfx/vk_android/vka_draw.c', 'int a;\n')
        self.commit('base')
        self.git('branch', 'base')
        self.git('checkout', '-q', '-b', 'pr')

    def git(self, *a, email=NOREPLY):
        env = dict(os.environ, GIT_AUTHOR_NAME='t', GIT_COMMITTER_NAME='t', GIT_AUTHOR_EMAIL=email, GIT_COMMITTER_EMAIL=email)
        return subprocess.run(['git', *a], cwd=self.repo, check=True, capture_output=True, text=True, env=env).stdout.strip()

    def write(self, path, text, mode='w'):
        p = self.repo / path
        p.parent.mkdir(parents=True, exist_ok=True)
        with open(p, mode, encoding='utf-8', newline='\n') as f: f.write(text)

    def commit(self, msg, email=NOREPLY):
        self.git('add', '-A'); self.git('commit', '-q', '-m', msg, email=email)

    def gradle(self, skip="'vk_prewarm.bin'"):
        """build.gradle's kit rule as the head carries it (kits.rules reads the two blocks); skip: nxKits' skipped names"""
        self.write('android/app/build.gradle', textwrap.dedent(f'''\
            tasks.register('nxPackTools', Zip) {{
                from(repo) {{
                    nxGames.each {{ include nxKits == 'remote' ? "dm/games/$it/game.tsv" : "dm/games/$it/**" }}
                    include 'dm/games/*/patches.py'
                    if (nxKits != 'remote') include 'dm/games/*/patches.tsv'
                    exclude 'dm/games/*/mod_ports/**'
                    exclude '**/__pycache__/**'
                }}
            }}
            tasks.register('nxKits') {{
                def skip = {{ String rel -> rel.startsWith('mod_ports/') || rel in ['README.md', {skip}] || rel.split('/').any {{ it in ['__pycache__'] }} || rel.endsWith('.py') }}
            }}
            '''))

    def run_it(self, base='base', head='HEAD', body=None, stdin=None, extra=(), pr=None):
        args = [] if base is None else ['--base', base]
        if body is not None: args += ['--body', body]
        args += list(extra)
        args.append(head)
        env = {k: v for k, v in os.environ.items() if k != 'GITHUB_REF'}   # a GitHub Actions run of a pull request sets it: the tests give it themselves
        if pr: env['GITHUB_REF'] = f'refs/pull/{pr}/merge'
        r = subprocess.run([sys.executable, str(SCRIPT), *args], cwd=self.repo, input=stdin, capture_output=True, text=True, encoding='utf-8', env=env)
        must = r.stdout.split('must fix', 1)[1].split('warnings', 1)[0].split('impact analysis', 1)[0].split('not checked', 1)[0] if 'must fix' in r.stdout else ''
        return r.returncode, must, r.stdout

    def profile_at_base(self, gid='dm/games/0100ACD0163D0000', note=True):
        """a profile that exists at the base, so the pull request changes it rather than adds it (a new one is held to every rule)"""
        if note: self.write(f'{gid}/README.md', '# Game\n')
        self.write(f'{gid}/game.tsv', 'name\tGame\n')
        self.commit('an existing profile')
        self.git('branch', '-f', 'base')

    def test_clean_branch_passes(self):
        self.write('dm/gfx/vk_android/vka_draw.c', 'int a;\n// a comment\n')
        self.write('peanuts-docs/reference/rendering.md', 'an entry\n')
        self.commit('a clean change')
        code, must, out = self.run_it()
        self.assertEqual(code, 0, out)
        self.assertIn('nothing to fix', out)
        self.assertIn('scope:', out)   # every-game code is a warning, not a failure

    def test_base_behind_stacked_and_merges(self):
        self.write('a.txt', 'other pr\n'); self.commit('another PR')
        self.git('branch', 'other')
        self.write('b.txt', 'mine\n'); self.commit('mine')
        self.git('checkout', '-q', 'base'); self.write('c.txt', 'main moved\n'); self.commit('main moved'); self.git('checkout', '-q', 'pr')
        code, must, out = self.run_it()
        self.assertEqual(code, 1, out)
        self.assertNotIn('behind', must)
        self.assertIn('1 commits behind base (merge-base', out)   # behind without a conflict: a warning
        self.assertIn('built on other', must)
        self.git('checkout', '-q', 'base'); self.write('b.txt', 'theirs\n'); self.commit('main took b.txt'); self.git('checkout', '-q', 'pr')
        self.assertIn('2 commits behind base', self.run_it()[1])
        self.git('checkout', '-q', '-b', 'pr3', 'other'); self.git('merge', '-q', '--no-ff', '--no-edit', 'base~1')   # main merged in, not rebased
        code, must, out = self.run_it('base~1')
        self.assertNotIn('merge commit', must, 'landings are squashed and maintainers merge the base in: a merge commit is no must-fix')
        self.assertIn('1 merge commit(s) (', out)
        self.assertIn('the landing squashes them, so they need no rebase', out.split('warnings', 1)[1])

    def test_base_defaults_to_dev(self):
        self.assertEqual(self.run_it(None)[0], 2)   # no dev branch: name the base
        self.git('checkout', '-q', '-b', 'dev-0.1.10', 'base'); self.write('d.txt', 'dev\n'); self.commit('dev line', email='x@example.org')
        self.git('branch', 'dev')
        self.write('d2.txt', 'dev\n'); self.commit('the cycle line moved past dev')
        self.git('checkout', '-q', '-b', 'pr2'); self.write('e.txt', 'x\n'); self.commit('on the dev line')
        code, must, out = self.run_it(None)
        self.assertIn('against dev (', out)
        self.assertEqual(code, 0, out)   # the dev line's commits and its own authors are not this PR's
        self.assertNotIn('x@example.org', out)

    def test_size_cap(self):
        self.write('dm/games/0100ACD0163D0000/shader_map.tsv', '# kind: evidence\n' + 'k\n' * 200_000)
        self.write('dm/games/0100ACD0163D0000/README.md', 'note\n')
        self.commit('a huge table')
        self.assertIn('200,001 rows', self.run_it()[1])
        self.git('branch', '-f', 'base')   # already over the cap at the merge-base: a warning
        self.write('dm/games/0100ACD0163D0000/shader_map.tsv', '# kind: evidence\n' + 'k\n' * 200_001); self.commit('regenerated')
        code, must, out = self.run_it()
        self.assertEqual(code, 0, out)
        self.assertIn('as it was at the merge-base', out)

    def test_crlf_in_profiles(self):
        self.write('dm/games/0100ACD0163D0000/game.tsv', 'option\tx\t1\r\n')
        self.write('docs/note.txt', 'fine\r\n')
        self.commit('crlf')
        must = self.run_it()[1]
        self.assertIn('game.tsv: CRLF', must)
        self.assertNotIn('note.txt', must)

    def test_readiness_and_every_game_paths(self):
        self.write('dm/games/0100ACD0163D0000/readiness.tsv', 'status\tplays\n')
        self.write('dm/tools/patch_nso.py', 'x = 1\n')
        self.write('scripts/pack_android.py', 'x = 1\n')
        self.write('android/app/src/main/java/dev/nxnative/android/Prepare.java', 'class P {}\n')
        self.write('android/app/build.gradle', 'x\n')
        self.commit('profile with every-game code')
        _, must, out = self.run_it()
        self.assertIn('readiness.tsv: generated or maintainer-owned', must)
        self.assertIn('engine change', must)
        for p in ('dm/tools/patch_nso.py', 'scripts/pack_android.py', 'Prepare.java', 'build.gradle'):
            self.assertIn(p, out)

    def test_shader_split_reader_beside_its_profile(self):
        self.profile_at_base()
        self.write('dm/gfx/tools/shader_split.py', 'MAGIC = 1\n')
        self.write('dm/games/0100ACD0163D0000/game.tsv', 'option\tx\t1\n')
        self.write('dm/games/0100ACD0163D0000/README.md', 'note\n')
        self.commit('a reader and its profile')
        code, must, out = self.run_it()
        self.assertEqual(code, 0, out)
        self.assertIn('split: dm/gfx/tools/shader_split.py with the profile', out)

    def test_shader_reader_module_beside_its_profile(self):
        """A reader of its own (ssr_<name>.py) and its line in the registry: the same warning, not an engine change"""
        self.profile_at_base()
        self.write('dm/gfx/tools/ssr_sample.py', 'MAGICS = ((0, b"SMPL"),)\n')
        self.write('dm/gfx/tools/shader_readers.py', 'import ssr_sample\n')
        self.write('dm/games/0100ACD0163D0000/game.tsv', 'option\tx\t1\n')
        self.write('dm/games/0100ACD0163D0000/README.md', 'note\n')
        self.commit('a reader module and its profile')
        code, must, out = self.run_it()
        self.assertEqual(code, 0, out)
        self.assertIn('split: dm/gfx/tools/shader_readers.py, dm/gfx/tools/ssr_sample.py with the profile', out)

    def test_binaries_owned_files_and_text(self):
        self.write('dm/games/0100ACD0163D0000/vk_prewarm.bin', 'seed')
        (self.repo / 'blob').write_bytes(b'\0\1\2')
        self.write('peanuts/games.json', '{}\n')
        self.write('.github/ISSUE_TEMPLATE/1_game_problem.yml', 'x: 1\n')
        self.write('dm/third_party/ryujinx/New.cs', 'class N {}\n')
        self.write('README.md', '# x\n\nintro\n\n<!-- TABLE_BEGIN -->\n| a |\n| b |\n<!-- TABLE_END -->\n\n## Credits and license\n\nsomeone\n')
        self.write('dm/host/hle_x.c', f'int b; // one {EM} two\n')
        self.write('dm/host/tests/t_x.c', f'/* rejects {EM} */\n')
        self.commit('everything wrong')
        code, must, out = self.run_it()
        self.assertEqual(code, 1, out)
        for p in ('vk_prewarm.bin', 'blob', 'peanuts/games.json', 'ISSUE_TEMPLATE', 'dm/third_party/ryujinx/New.cs', 'README.md:', 'dm/host/hle_x.c:1: an em dash'):
            self.assertIn(p, must)
        self.assertNotIn('t_x.c', must)   # a test may quote what it rejects: a warning
        self.assertIn('t_x.c:1: an em dash in test', out)

    def test_vendored_library_keeps_its_upstream_text(self):
        # a library imported under dm/peanuts/third_party/ stays byte for byte as released, dashes in its comments too; our own code beside it does not
        self.write('dm/peanuts/third_party/lib/alignment.h', f'/* one byte {EM} for a variable */\n')
        self.write('dm/peanuts/pn_x.c', f'int b; // one {EM} two\n')
        self.commit('a vendored library and our code')
        code, must, out = self.run_it()
        self.assertNotIn('alignment.h:1', out)
        self.assertIn('dm/peanuts/pn_x.c:1: an em dash', must)

    def test_issue_form_written_with_its_script(self):
        # an issue form changed together with issue_forms.py, carrying the script's first line, is its output: a warning; a hand edit stays must fix
        form = '.github/ISSUE_TEMPLATE/5_core_fix_request.yml'
        self.write('peanuts/scripts/issue_forms.py', 'FORMS = 5\n')
        self.write(form, '# Written by peanuts/scripts/issue_forms.py: change that script, then run it.\nname: x\n')
        self.commit('a form and its script')
        code, must, out = self.run_it()
        self.assertNotIn('ISSUE_TEMPLATE', must)
        self.assertIn(f'owned: {form}: written by peanuts/scripts/issue_forms.py, which this PR changes', out)
        self.git('checkout', '-q', '-B', 'pr2', 'base')
        self.write(form, '# Written by peanuts/scripts/issue_forms.py: change that script, then run it.\nname: y\n')
        self.commit('the form alone')
        self.assertIn('ISSUE_TEMPLATE', self.run_it()[1])

    def test_readme_outside_the_owned_parts(self):
        self.write('README.md', 'a new first line\n' + (self.repo / 'README.md').read_text(encoding='utf-8'))
        self.commit('intro')
        self.assertEqual(self.run_it()[1], '')

    def test_switch_and_every_game_code_with_a_profile(self):
        self.write('peanuts-docs/reference/env_switches.tsv', 'name\tclass\tmeaning\nDM_NEW\tswitch\tnew\nDM_OLD\tswitch\told, reworded\n')
        self.write('dm/gfx/vk_android/vka_draw.c', 'int a;\nint b = 1;\n')
        self.write('dm/games/0100ACD0163D0000/game.tsv', 'option\tDM_NEW\tx\n')
        self.commit('switch and profile')
        code, must, out = self.run_it()
        self.assertEqual(code, 1, out)
        self.assertIn('new switch DM_NEW with the profile of 0100ACD0163D0000', must)
        self.assertNotIn('DM_OLD', must)   # a reworded row is no new switch
        self.assertIn('engine change (dm/gfx/vk_android/vka_draw.c) with the profile', must)
        self.assertNotIn('engine change (peanuts-docs/reference/env_switches.tsv', must)   # the new switch has its own finding
        self.assertIn('needs a new test', out)

    def test_author_not_noreply_is_a_warning(self):
        self.write('x.txt', 'x\n'); self.commit('x', email='someone@example.org')
        code, must, out = self.run_it()
        self.assertEqual(code, 0, out)
        self.assertIn('author t <someone@example.org> on 1 commit', out)

    def test_web_flow_committer(self):
        self.write('x.txt', 'x\n'); self.git('add', '-A')
        env = dict(os.environ, GIT_AUTHOR_NAME='t', GIT_AUTHOR_EMAIL=NOREPLY, GIT_COMMITTER_NAME='GitHub', GIT_COMMITTER_EMAIL='noreply@github.com')
        subprocess.run(['git', 'commit', '-q', '-m', 'web editor'], cwd=self.repo, check=True, env=env)
        self.assertNotIn('noreply@github.com', self.run_it()[2])

    @unittest.skipUnless(shutil.which('sh'), 'needs sh')
    def test_folds_in_check_publish(self):
        self.write('peanuts/scripts/check-publish.sh', (REPO / 'peanuts/scripts/check-publish.sh').read_text(encoding='utf-8'))
        self.commit('the gate')
        self.assertEqual(self.run_it()[0], 0)
        self.write('x.txt', 'x\n'); self.git('add', '-A')
        self.git('commit', '-q', '-m', 'x\n\nCo-Authored-By: Copilot <copilot@example.com>')
        code, must, out = self.run_it()
        self.assertEqual(code, 1, out)
        self.assertIn('check-publish.sh', must)
        self.assertIn('AI trailer', must)

    def test_check_publish_drops_lines_the_merge_base_had(self):   # as CI's pr_checks.sh does (the sample e-mail in test_docs.py)
        mail = '@' + 'gmail.com'   # spelled apart: this file stays clean for check-publish
        old, new = 'base' + mail, 'added' + mail
        self.write('peanuts/scripts/check-publish.sh', (REPO / 'peanuts/scripts/check-publish.sh').read_text(encoding='utf-8'))
        self.write('tools/t.py', f'EMAIL = "{old}"\nA = 1\n')
        self.commit('the gate and a sample address')
        self.git('branch', '-f', 'base')
        self.write('tools/t.py', f'EMAIL = "{old}"\nA = 2\n')
        self.commit('another line of that file')
        code, must, out = self.run_it()
        self.assertEqual(code, 0, out)
        self.write('tools/t.py', f'EMAIL = "{old}"\nA = 2\nB = "{new}"\n')
        self.commit('a new address')
        code, must, out = self.run_it()
        self.assertEqual(code, 1, out)
        self.assertIn(new, must)
        self.assertNotIn(old, must)

    def test_recommend_requires_note_citation(self):
        gid = 'dm/games/0100ACD0163D0000'
        self.profile_at_base()
        self.write(f'{gid}/README.md', '# Game\n')
        self.write(f'{gid}/game.tsv', '# no citation\nrecommend\tany\tupscaler=fsr1\n')
        self.commit('uncited recommend')
        code, must, out = self.run_it()
        self.assertEqual(code, 1, out)
        self.assertIn('recommend row without a comment above it citing README.md or peanuts-docs/reference', must)
        self.write(f'{gid}/game.tsv', '# Turnip measured in README.md Tested on\n# and peanuts-docs/reference/rendering.md\nrecommend\tany\tupscaler=fsr1\n')
        self.commit('cited recommend')
        code, must, out = self.run_it()
        self.assertEqual(code, 0, out)

    def test_folds_in_docs_patches(self):
        self.write('dm/tools/docs_patches.py', 'import sys\nsys.stderr.write("peanuts-docs/agents/game-patches.md is out of date\\n")\nsys.exit(1)\n')
        self.commit('stale patch index')
        code, must, out = self.run_it()
        self.assertEqual(code, 1, out)
        self.assertIn('dm/tools/docs_patches.py --check failed', must)
        self.write('dm/tools/docs_patches.py', 'import sys\nsys.exit(0)\n')
        self.commit('current patch index')
        self.assertEqual(self.run_it()[0], 0)

    def test_build_display_version(self):
        gid = 'dm/games/0100ACD0163D0000'
        self.profile_at_base()
        self.write(f'{gid}/README.md', '# Game\n')
        self.write(f'{gid}/game.tsv',
                   'build\tv0\t\tmain=aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\n'
                   'build\tv65536\t?\tmain=bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb\n'
                   'build\tv131072\tmain=cccccccccccccccccccccccccccccccc\n')
        self.commit('empty display versions')
        code, must, out = self.run_it()
        self.assertEqual(code, 1, out)
        self.assertEqual(must.count('build row has no display version'), 3, must)
        self.write(f'{gid}/game.tsv', 'build\tv0\t1.0.0\tmain=aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\n')
        self.commit('filled display version')
        self.assertEqual(self.run_it()[0], 0)

    def test_patch_table_format_row_is_its_header(self):
        # patches.tsv starts with its format row (nso_match.py), not a "#" line: that is its header; another table still needs the "#" line
        gid = 'dm/games/0100ACD0163D0000'
        self.profile_at_base()
        self.write(f'{gid}/patches.tsv', 'format\t1\n# cuts\ncut\tmain\t0123456789abcdef\t0x10\t1f2003d5\tidle\n')
        self.commit('a patch table')
        self.assertNotIn('patches.tsv: table has no', self.run_it()[2])
        self.write(f'{gid}/patches.tsv', 'cut\tmain\t0123456789abcdef\t0x10\t1f2003d5\tidle\n')
        self.commit('a patch table without its format row')
        self.assertIn('patches.tsv: table has no "#" header line', self.run_it()[1])

    def test_empty_and_headerless_tables(self):
        gid = 'dm/games/0100ACD0163D0000'
        self.profile_at_base()
        self.write(f'{gid}/README.md', '# Game\n')
        self.write(f'{gid}/shader_pairs.tsv', '')
        self.write(f'{gid}/shader_map.tsv', '0123456789abcdef\tvs\tmain\n')
        self.commit('bad tables')
        code, must, out = self.run_it()
        self.assertEqual(code, 1, out)
        self.assertIn('shader_pairs.tsv: empty (0-byte) table', must)
        self.assertIn('shader_map.tsv: table has no "#" header line', must)
        self.write(f'{gid}/shader_pairs.tsv', '# kind: evidence\n')
        self.write(f'{gid}/shader_map.tsv', '# kind: evidence\n0123456789abcdef\tvs\tmain\n')
        self.commit('good tables')
        self.assertEqual(self.run_it()[0], 0)

    def test_note_missing_and_status_open_mismatch(self):
        gid = 'dm/games/0100ACD0163D0000'
        self.profile_at_base(note=False)
        self.write(f'{gid}/game.tsv', 'name\tTest\n')
        self.commit('profile without note')
        code, must, out = self.run_it()
        self.assertEqual(code, 1, out)
        self.assertIn(f'{gid}/README.md: missing game note', must)
        self.write(f'{gid}/README.md', '# Test\n\n## Status\n\nPlays on AYN Thor at 60 fps.\n\n## Open\n\n- Device checks are still to do.\n')
        self.commit('contradictory note')
        code, must, out = self.run_it()
        self.assertEqual(code, 1, out)
        self.assertIn('Status says the game plays while Open still lists device checks', must)
        self.write(f'{gid}/README.md', '# Test\n\n## Status\n\nPlays on AYN Thor with Turnip at 60 fps.\n\n## Open\n\n- Qualcomm system driver not tested.\n')
        self.commit('consistent note')
        self.assertEqual(self.run_it()[0], 0)
        self.write(f'{gid}/README.md', '# Test\n\n## Status\n\nProvisional; not yet tested on a device.\n\n## Open\n\n- Not yet tested on a device.\n')
        self.commit('provisional note')
        self.assertEqual(self.run_it()[0], 0)

    def test_ios_only_and_unknown_game_keys(self):
        gid = 'dm/games/0100ACD0163D0000'
        self.profile_at_base()
        self.write(f'{gid}/README.md', '# Test\n')
        self.write(f'{gid}/game.tsv', 'pad_layout\tfull\npso_mtl4\ton\nzip_store\t.pak:.metallib\nshort_name\tfoo\naudio_follow\t0\naspect_plan_untested\t1\n')
        self.commit('bad keys')
        code, must, out = self.run_it()
        self.assertEqual(code, 1, out)
        self.assertIn('pad_layout is iOS/Mac-only', must)
        self.assertIn('pso_mtl4 is iOS/Mac-only', must)
        self.assertIn('zip_store lists .metallib', must)
        self.assertIn("unknown game.tsv key 'short_name'", must)
        self.assertIn("unknown game.tsv key 'audio_follow'", must)
        self.assertIn('aspect_plan_untested is a test result, not a profile key', must)   # peanuts/aspect-tested.tsv holds it
        self.write(f'{gid}/game.tsv', 'name\tTest\nzip_store\t.pak:.mp4\n')
        self.commit('android keys only')
        self.assertEqual(self.run_it()[0], 0)

    def test_stacked_depends_on_body(self):
        self.git('branch', 'dev', 'base')
        self.write('a.txt', 'dep pr\n'); self.commit('dependency PR')
        self.git('branch', 'other')
        self.write('b.txt', 'mine\n'); self.commit('stacked PR')
        body_no = str(self.repo / 'no_dep.md')
        body_yes = str(self.repo / 'with_dep.md')
        Path(body_no).write_text('## What and why\n\nJust my profile.\n', encoding='utf-8')
        Path(body_yes).write_text('## What and why\n\nDepends on: #123\n', encoding='utf-8')
        # Against dev: missing Depends on -> must fix; with Depends on -> warning
        code, must, out = self.run_it('dev', body=body_no)
        self.assertEqual(code, 1, out)
        self.assertIn('without "Depends on: #<n>" in the PR body', must)
        code, must, out = self.run_it('dev', body=body_yes)
        self.assertEqual(code, 0, out)
        self.assertIn('PR body declares Depends on: #', out)
        # Against stacked base (other, ahead of dev): missing Depends on -> must fix; with Depends on (via stdin) -> clean
        code, must, out = self.run_it('other', body=body_no)
        self.assertEqual(code, 1, out)
        self.assertIn('stacked on other (not in dev) without "Depends on: #<n>"', must)
        code, must, out = self.run_it('other', body='-', stdin='Depends on: #123\n')
        self.assertEqual(code, 0, out)
        self.assertNotIn('Depends on', out)
        # Without --body against stacked base: warning
        code, must, out = self.run_it('other')
        self.assertEqual(code, 0, out)
        self.assertIn('write "Depends on: #<n>" in the PR body', out)

    def test_impact_analysis_non_blocking_and_suggestion(self):
        # Set up two profiles (one Unreal release game, one Unity source-built game) on base
        self.git('checkout', '-q', 'base')
        self.write('peanuts/release-titles.txt', '0100ACD0163D0000\n')
        self.write('dm/games/0100ACD0163D0000/game.tsv', 'name\tUnreal Release\nshader_note\tUnreal Engine 4\n')
        self.write('dm/games/0100ACD0163D0000/README.md', '# Unreal Release\n')
        self.write('dm/games/0100000000000001/game.tsv', 'name\tUnity Source\nshader_note\tUnity 2022\n')
        self.write('dm/games/0100000000000001/README.md', '# Unity Source\n')
        self.commit('profiles')
        self.git('checkout', '-q', 'pr')
        self.git('reset', '--hard', 'base')
        # Non-shared change: no impact analysis section
        self.write('peanuts-docs/reference/rendering.md', 'note\n')
        self.commit('docs only')
        code, must, out = self.run_it()
        self.assertEqual(code, 0, out)
        self.assertNotIn('impact analysis', out)
        code, _, out = self.run_it(extra=('--impact',))
        self.assertEqual(code, 0, out)
        self.assertIn('no shared code touched', out)
        # Shared Unreal change: non-blocking impact analysis picks the Unreal release game and asks to post regression findings
        self.write('dm/gfx/tools/uepak.py', '# fix\n')
        self.commit('uepak change')
        code, must, out = self.run_it()
        self.assertEqual(code, 0, out)
        self.assertEqual(must, '')
        self.assertIn('impact analysis (non-blocking):', out)
        self.assertIn('Unreal Engine games', out)
        self.assertIn('affected profiles: 1 release, 0 source-built (1 total)', out)
        self.assertIn('suggested regression check (1 game): Unreal Release (0100ACD0163D0000)', out)
        self.assertIn('post the regression findings in the PR', out)
        # Standalone --impact mode exits 0 even if branch has a must-fix elsewhere
        self.write('peanuts/games.json', '{}\n')
        self.commit('owned file too')
        self.assertEqual(self.run_it()[0], 1)
        code, _, out = self.run_it(extra=('--impact',))
        self.assertEqual(code, 0, out)
        self.assertIn('suggested regression check (1 game): Unreal Release (0100ACD0163D0000)', out)

    def test_guard_game_ids_in_shared_code(self):
        # A title ID or a profile's build ID in shared code is a warning; comments, firmware titles and allowlisted rows are not
        self.write('dm/games/0100ABCD00010000/game.tsv', 'title_id\t0100ABCD00010000\nbuild\tv0\t1.0.0\tmain=0123456789abcdef0123456789abcdef\n')
        self.commit('a profile on the base'); self.git('branch', '-f', 'base')
        self.write('dm/host/hle_x.c', 'int a = is_game("0100ABCD00010000");\n// 0100ABCD00020000 in a comment\n'
                                      'int b = sys("0100000000000802");\nint c = build("0123456789abcdef");\n')
        self.commit('names a game')
        code, must, out = self.run_it()
        self.assertEqual(code, 0, out)   # a warning for one release
        self.assertIn('gameid: dm/host/hle_x.c:1: title 0100ABCD00010000', out)
        self.assertIn('gameid: dm/host/hle_x.c:4: build of 0100ABCD00010000', out)
        self.assertNotIn('0100ABCD00020000', out)
        self.assertNotIn('0100000000000802 in shared', out)
        self.write('peanuts/game-ids-allowlist.tsv', '# allow\ndm/host/hle_x.c\t0100ABCD00010000\ttitle\ndm/host/hle_x.c\t0123456789abcdef\tbuild\n')
        self.commit('allowlisted')
        self.assertNotIn('gameid:', self.run_it()[2])

    def test_guard_new_key_needs_user_and_ledger_row(self):
        self.write('dm/games/game.py', "def header(g):\n    a = g.get('brand_new_key', 'off')\n    b = g.get('plain_data_key')\n")
        self.commit('a key alone')
        code, _, out = self.run_it()
        self.assertEqual(code, 0, out)
        self.assertIn('key: new key brand_new_key: no profile sets it', out)
        self.assertIn('key: new key brand_new_key: no ledger row', out)
        self.assertNotIn('plain_data_key: no ledger row', out)   # a data key (no default in header) needs no ledger row
        self.write('dm/games/0100ABCD00010000/game.tsv', 'title_id\t0100ABCD00010000\nbrand_new_key\ton\nplain_data_key\tx\n')
        self.write('dm/tools/docs_patches.py', "SWITCH_BINDING = [\n    ('brand_new_key', '', {}),\n]\n")
        self.commit('with its user and its ledger row')
        self.assertNotIn('key: new key', self.run_it()[2])

    def test_guard_shared_runtime_and_chain(self):
        self.write('dm/gfx/tools/vk_android_build.py', 'BATCH = 64\n')
        self.commit('chain edit')
        code, _, out = self.run_it()
        self.assertEqual(code, 0, out)
        self.assertIn('regress: shared runtime change (dm/gfx/tools/vk_android_build.py)', out)
        self.assertIn('chain: shader chain change', out)
        body = self.repo / 'body.md'
        body.write_text('This has no impact on other games.\n', encoding='utf-8')
        self.assertIn('chain: shader chain change', self.run_it(body=str(body))[2])   # prose is not a table
        body.write_text('Per-game impact:\n\n| game | entries changed |\n|---|---|\n| SMO | 0 |\n\nTested on: SMO, HK\n', encoding='utf-8')
        out = self.run_it(body=str(body))[2]
        self.assertNotIn('chain: shader chain change', out)
        self.assertNotIn('regress:', out)   # the body lists the games it ran on
        self.git('checkout', '-q', '-B', 'pr2', 'base')
        self.write('dm/host/tests/t_x.c', 'int t;\n')
        self.commit('a host test only')
        self.assertNotIn('regress:', self.run_it()[2])
        self.write('dm/host/hle_y.c', '// only a comment\n')
        self.commit('a comment in host code')
        self.assertNotIn('regress:', self.run_it()[2])

    def test_guard_chain_counts_the_translators_vendored_source(self):
        # the translator is compiled from three vendored projects (xlate_tree.py DIRS); the chain file lists name only Ryujinx.Graphics.Shader, so an
        # edit of Spv.Generator or Ryujinx.Common got no chain warning (#2029). With the lists at the head, and without them (CHAIN_FALLBACK)
        src = 'dm/third_party/ryujinx/src/'
        for lists in (True, False):
            self.git('checkout', '-q', '-B', 'base2', 'base')
            if lists:
                self.write('dm/gfx/tools/dmsh_chain.py', "FILES = ['tools/dmsh_chain.py', 'tools/dmsh_build.py']\n"
                                                         "FILES += ['../third_party/ryujinx/src/Ryujinx.Graphics.Shader/' + f for f in ('Translation/Translator.cs',)]\n")
            for d in ('Spv.Generator/Module.cs', 'Ryujinx.Common/Utilities/BitUtils.cs', 'Ryujinx.Graphics.Shader/Translation/Translator.cs'):
                self.write(src + d, 'class A {}\n')
            self.write('dm/gfx/tools/xlate_tree.py', 'DIRS = []\n')
            self.commit('the translator on the base')
            for d in ('Spv.Generator/Module.cs', 'Ryujinx.Common/Utilities/BitUtils.cs', 'Ryujinx.Graphics.Shader/Translation/Translator.cs'):
                self.git('checkout', '-q', '-B', 'pr3', 'base2')
                self.write(src + d, 'class A { int b; }   // PEANUTS: a change\n')
                self.commit('a vendored translator edit')
                out = self.run_it(base='base2')[2]
                self.assertIn(f'chain: shader chain change ({src}{d})', out, (lists, d))
                self.assertIn(f'regress: shared runtime change ({src}{d})', out, (lists, d))
            self.git('checkout', '-q', '-B', 'pr3', 'base2')
            self.write('dm/gfx/tools/xlate_tree.py', 'DIRS = [1]\n')   # not a chain file: it changes no translation
            self.write('dm/third_party/ryujinx/README.md', '# notes\n')   # nor are the notes beside the source
            self.commit('neither is a chain file')
            self.assertNotIn('chain: shader chain change', self.run_it(base='base2')[2], lists)

    def test_guard_rewriter_comment_edit(self):
        # an edit to a rewriter file re-keys every pack: warn unless the old bytes join rewriter_equiv in the same PR, or (for a real change) the body
        # says the output changes; a comment or docstring edit cannot change it
        self.write('scripts/pack_android.py', "REWRITER = ('patch_nso.py', 'nso.py')\n")
        self.write('dm/tools/patch_nso.py', 'def f():\n    """doc"""\n    return 1\n')
        self.commit('rewriter on the base'); self.git('branch', '-f', 'base')
        self.write('dm/tools/patch_nso.py', '# a new comment\ndef f():\n    """better doc"""\n    return 1\n')
        self.commit('comment only')
        code, _, out = self.run_it()
        self.assertEqual(code, 0, out)
        self.assertIn('rewriter: dm/tools/patch_nso.py: only comments, docstrings or formatting changed', out)
        self.write('dm/tools/rewriter_equiv/patch_nso.py.0123456789ab', 'something else\n')
        self.commit('a copy with the wrong bytes')
        self.assertIn('rewriter: dm/tools/patch_nso.py', self.run_it()[2])
        self.write('dm/tools/rewriter_equiv/patch_nso.py.0123456789ab', 'def f():\n    """doc"""\n    return 1\n')
        self.commit('with its equivalent copy')
        self.assertNotIn('rewriter:', self.run_it()[2])
        self.git('checkout', '-q', '-B', 'pr3', 'base')
        self.write('dm/tools/patch_nso.py', 'def f():\n    """doc"""\n    return 2\n')
        self.commit('a real change')
        self.assertIn('rewriter: dm/tools/patch_nso.py: a rewriter file changed', self.run_it()[2])   # neither said nor kept
        body = self.repo / 'body.md'
        body.write_text('Rewrite output: changes (a new cut)\n', encoding='utf-8')
        self.assertNotIn('rewriter:', self.run_it(body=str(body))[2])
        self.write('dm/tools/rewriter_equiv/patch_nso.py.0123456789ab', 'def f():\n    """doc"""\n    return 1\n')
        self.commit('a real change with a copy')
        self.assertNotIn('rewriter:', self.run_it()[2])   # same output: the copy, which test_rewriter_equiv.py proves
        self.assertIn('the body says the rewrite output changes', self.run_it(body=str(body))[2])   # both cannot hold

    def test_guard_rewriter_stale_copy(self):
        # the body says the output changes, yet an earlier copy of the changed file stays an equivalent: packs made with it would never get the change
        self.write('scripts/pack_android.py', "REWRITER = ('patch_nso.py', 'nso.py')\n")
        self.write('dm/tools/patch_nso.py', 'def f():\n    return 1\n')
        self.write('dm/tools/rewriter_equiv/patch_nso.py.0123456789ab', 'def f():\n    return 1  \n')
        self.write('dm/tools/rewriter_equiv/nso.py.0123456789ab', 'x\n')
        self.commit('rewriter on the base'); self.git('branch', '-f', 'base')
        self.write('dm/tools/patch_nso.py', 'def f():\n    return 2\n')
        self.commit('a real change')
        body = self.repo / 'body.md'
        body.write_text('Rewrite output: changes (a new rule)\n', encoding='utf-8')
        out = self.run_it(body=str(body))[2]
        self.assertIn('rewriter: dm/tools/patch_nso.py: the body says the rewrite output changes, yet patch_nso.py.0123456789ab stays in dm/tools/rewriter_equiv', out)
        self.assertNotIn('nso.py.0123456789ab stays', out.replace('patch_nso.py.0123456789ab stays', ''))   # another file's copy is not this file's
        self.git('rm', '-q', 'dm/tools/rewriter_equiv/patch_nso.py.0123456789ab')
        self.commit('the copy deleted')
        self.assertNotIn('rewriter:', self.run_it(body=str(body))[2])

    def test_guard_rewriter_companion(self):
        # sdk_patches.tsv.<commit> is the data companion of sdk_patches.py.<commit>: added and deleted together, never one alone
        self.write('scripts/pack_android.py', "REWRITER = ('patch_nso.py', 'sdk_patches.py')\n")
        self.write('dm/tools/sdk_patches.py', 'CUTS = {}\n')
        self.write('dm/tools/rewriter_equiv/patch_nso.py.0123456789ab', 'x\n')
        self.commit('rewriter on the base'); self.git('branch', '-f', 'base')
        self.write('dm/tools/rewriter_equiv/sdk_patches.tsv.0123456789ab', 'format\t1\n')
        self.commit('a companion alone')
        self.assertIn('rewriter: dm/tools/rewriter_equiv/sdk_patches.tsv.0123456789ab: sdk_patches.py.0123456789ab is its other half', self.run_it()[2])
        self.write('dm/tools/rewriter_equiv/sdk_patches.py.0123456789ab', 'CUTS = {1: 2}\n')
        self.commit('with its code copy')
        self.assertNotIn('other half', self.run_it()[2])
        self.git('branch', '-f', 'base')
        self.git('rm', '-q', 'dm/tools/rewriter_equiv/sdk_patches.tsv.0123456789ab')
        self.commit('the companion deleted, its code copy kept')
        self.assertIn('rewriter: dm/tools/rewriter_equiv/sdk_patches.tsv.0123456789ab: sdk_patches.py.0123456789ab is its other half', self.run_it()[2])
        self.git('rm', '-q', 'dm/tools/rewriter_equiv/sdk_patches.py.0123456789ab')
        self.commit('both deleted')
        self.assertNotIn('other half', self.run_it()[2])
        self.git('rm', '-q', 'dm/tools/rewriter_equiv/patch_nso.py.0123456789ab')
        self.commit('a plain copy deleted')
        self.assertNotIn('other half', self.run_it()[2])

    def test_engine_change_beside_a_profile(self):
        self.profile_at_base()
        gid = 'dm/games/0100ACD0163D0000'
        self.write(f'{gid}/game.tsv', 'name\tGame\noption\tx\t1\n')
        self.write('peanuts-docs/reference/rendering.md', 'an entry\n')
        self.write('dm/host/tests/t_x.c', 'int t;\n')
        self.write('peanuts/kits/games/0100ACD0163D0000.tsv', '# kit notes\tformat 1\n')
        self.commit('a profile with docs, a test and its kit notes')
        self.assertNotIn('split', self.run_it()[1])   # docs, tests and the game's own files are no engine change
        for path in ('dm/tools/docs_symptoms.py', 'peanuts/scripts/kits.py', 'peanuts-docs/reference/advanced_settings.tsv', 'android/app/src/main/res/values/strings.xml'):
            self.write(path, 'x\n')
        self.commit('and engine files that are not every-game code')
        must = self.run_it()[1]
        self.assertIn('split: engine change (android/app/src/main/res/values/strings.xml, dm/tools/docs_symptoms.py, peanuts-docs/reference/advanced_settings.tsv, ...) with the'
                      ' profile of 0100ACD0163D0000', must)
        self.assertIn('stacks on it ("Depends on: #<n>")', must)

    LEDGERS = textwrap.dedent('''\
        import sys
        _AS = "host: guest regions of the Switch's sizes"
        _CUT = {'class': 'repair', 'why': 'the engine reserves more than the host gives', 'retire': _AS}
        OPTION_SETTINGS = {'pso_async': 'DM_VK_PSO_ASYNC'}
        OPTION_LEDGER = [   # (title ID, row, entry)
            ('0100ACD0163D0000', 'DM_VK_ONE_LANE', {'class': 'repair', 'what': 'one-lane subgroups',
             'why': 'grey squares on Turnip', 'retire': 'translator'}),
            ('0100BBBB00000000', 'DM_VK_NO_OCCLUSION', {'class': 'choice', 'what': 'occlusion off', 'why': 'blinking'}),
        ]
        PATCH_LEDGER = [   # (title ID, what, entry)
            ('0100ACD0163D0000', 'allocator cut', _CUT),
            ('0100BBBB00000000', 'region cut', {'class': 'repair', 'why': 'a 62 GB region', 'retire': _AS}),
        ]


        def ledger_errors():
            return []
        ''')

    def ledger_case(self, name, edit):
        """a profile change of 0100ACD0163D0000 beside an edit of docs_patches.py (edit: the base text to the head text); the must fix text"""
        self.git('checkout', '-q', '-B', name, 'base')
        self.write('dm/games/0100ACD0163D0000/game.tsv', 'name\tGame\nbuild\tv0\t1.0.0\n')
        self.write('dm/tools/docs_patches.py', edit(self.LEDGERS))
        self.commit(name)
        return self.run_it()[1]

    def test_ledger_entries_of_the_games_profile(self):
        self.write('dm/tools/docs_patches.py', self.LEDGERS)
        self.write('peanuts-docs/agents/game-patches.md', '# Game patches\n\nrow\n')
        self.profile_at_base()
        mine = lambda t: (t.replace("_CUT = {'class': 'repair', 'why': 'the engine reserves more than the host gives', 'retire': _AS}\n", '')
                           .replace("    ('0100ACD0163D0000', 'allocator cut', _CUT),\n", '')
                           .replace("    ('0100ACD0163D0000', 'DM_VK_ONE_LANE', {'class': 'repair', 'what': 'one-lane subgroups',\n"
                                    "     'why': 'grey squares on Turnip', 'retire': 'translator'}),\n", ''))
        self.assertNotEqual(mine(self.LEDGERS), self.LEDGERS)
        self.assertNotIn('split', self.ledger_case('ledger-mine', mine))   # the rows' entries and a constant only they read go with the profile
        added = lambda t: t.replace("    ('0100BBBB00000000', 'region cut'", "    ('0100ACD0163D0000', 'second cut', {'class': 'enhance', 'why': '60 fps'}),\n"
                                                                         "    ('0100BBBB00000000', 'region cut'")
        self.assertNotIn('split', self.ledger_case('ledger-added', added))
        other = lambda t: t.replace("    ('0100BBBB00000000', 'region cut', {'class': 'repair', 'why': 'a 62 GB region', 'retire': _AS}),\n", '')
        self.assertIn('split: engine change (dm/tools/docs_patches.py) with the profile of 0100ACD0163D0000', self.ledger_case('ledger-other', other))
        shared = lambda t: mine(t).replace("guest regions of the Switch's sizes", "the Switch's 64 GB alias region")
        self.assertIn('split: engine change (dm/tools/docs_patches.py)', self.ledger_case('ledger-shared', shared))   # the constant another game's entry reads
        code = lambda t: mine(t).replace('return []', 'return [1]')
        self.assertIn('split: engine change (dm/tools/docs_patches.py)', self.ledger_case('ledger-code', code))
        settings = lambda t: mine(t).replace("{'pso_async': 'DM_VK_PSO_ASYNC'}", "{'pso_async': 'DM_VK_PSO_ASYNC', 'x': 'DM_X'}")
        self.assertIn('split: engine change (dm/tools/docs_patches.py)', self.ledger_case('ledger-settings', settings))
        comment = lambda t: mine(t).replace('# (title ID, row, entry)', '# (title ID, the row, its entry)')
        self.assertNotIn('split', self.ledger_case('ledger-comment', comment))   # a comment inside a ledger is part of it
        outside = lambda t: mine(t).replace('import sys\n', 'import sys  # the check exits nonzero on a fault\n')
        self.assertIn('split: engine change (dm/tools/docs_patches.py)', self.ledger_case('ledger-outside', outside))   # a line outside them is code
        self.git('checkout', '-q', '-B', 'page-only', 'base')
        self.write('dm/games/0100ACD0163D0000/game.tsv', 'name\tGame\nbuild\tv0\t1.0.0\n')
        self.write('peanuts-docs/agents/game-patches.md', '# Game patches\n')
        self.commit('the generated page alone beside the profile')
        self.assertNotIn('split', self.run_it()[1])

    def new_game(self, gid='0100ACD0163D0000', **leave):
        """every file a new game's pull request brings, each one left out when named (README, table, game, shader_files, smoke)"""
        d = f'dm/games/{gid}'
        if 'table' not in leave:
            self.write('dm/games/README.md', f'## Games\n\n| Game | Title ID |\n|---|---|\n| [Game]({gid}/README.md) | `{gid}` | 1.0.0 |\n')
        if 'README' not in leave:
            self.write(f'{d}/README.md', '# Game\n\n## Status\n\nPlays on an AYN Thor (Android 13) with Turnip at 60 fps: 16.6 ms median.\n\n## Tested on\n\nAYN Thor.\n\n'
                                         '## Builds\n\n1.0.0.\n\n## Open\n\n- The Qualcomm system driver was not run.\n')
        if 'game' not in leave:
            self.write(f'{d}/game.tsv', 'name\tGame\nbuild\tv0\t1.0.0\tmain=aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\npackage\tv0\nshader_note\tNVN\n')
        self.write(f'{d}/shader_map.tsv', '# kind: evidence\n0123456789abcdef\tvs\tmain\n')
        if 'shader_files' not in leave:
            self.write(f'{d}/shader_files.tsv', '# files\nromfs/shaders.bin\n')
        if 'smoke' not in leave:
            self.write(f'{d}/smoke.tsv', '# Fresh save to the first course\nsave\tnew\nkeys\t12:A,20:A\nsecs\t70\nreach\t2400@60\nwindow\t45\t15\nshots\t50,58\n')

    def test_new_profile_meets_every_rule(self):
        self.new_game()
        self.commit('a new game')
        code, must, out = self.run_it()
        self.assertEqual(code, 0, out)
        self.git('reset', '-q', '--hard', 'base')
        self.new_game(README=1, table=1, shader_files=1, smoke=1)
        self.write('dm/games/0100ACD0163D0000/README.md', '# Game\n\n## Open\n\n- Everything.\n')
        self.write('dm/games/0100ACD0163D0000/game.tsv', 'name\tGame\nfps_limit\t30\n')
        self.commit('a new game with only a name')
        code, must, out = self.run_it()
        self.assertEqual(code, 1, out)
        for want in ('game.tsv: no build row', 'game.tsv: no package row', 'game.tsv: no shader_note row', 'no shader_files.tsv, so a phone',
                     'smoke.tsv: a new game needs its boot smoke route', 'README.md: no Status, Tested on, Builds', 'no row for 0100ACD0163D0000 in the games table',
                     'fps_limit in game.tsv but no frame times in the note'):
            self.assertIn(want, must)
        self.git('reset', '-q', '--hard', 'base')
        self.new_game()
        self.new_game('0100ACD0163D0001')
        self.write('dm/games/0100ACD0163D0001/shader_map.tsv', '# kind: evidence\npackage\tindex\tstage\tdm_ctl_sha16\tsource\n'
                                                              'vs.bin\t0\tvertex\t0123456789abcdef\t/glslc_capture/0123.glslc#GLSLC@0x0\n')
        (self.repo / 'dm/games/0100ACD0163D0001/shader_files.tsv').unlink()
        self.new_game('0400C3F00006E000')
        self.commit('three new games, one of them a Switch 2 game')
        must = self.run_it()[1]
        self.assertIn('0100ACD0163D0000 is a new game together with 0100ACD0163D0001, 0400C3F00006E000: a new game comes alone', must)
        self.assertIn('0400C3F00006E000 is not a Switch 1 title ID', must)
        self.assertNotIn('0100ACD0163D0001: no shader_files.tsv', must)   # every shader is captured at run time: nothing to target

    def test_run_logs(self):
        self.new_game()
        self.commit('a new game')
        logs = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, logs, ignore_errors=True)

        def log(driver, commit, minutes, build='A' * 64):
            """a made-up run log: the launcher's and the host's header lines and two long frames minutes apart"""
            vk = 'Turnip (Mesa 27.0.0-devel), driver ID 18' if driver != 'system' else 'Qualcomm Technologies Inc. Adreno Vulkan Driver (Driver Build: x'
            return ''.join([f'[nxlaunch] env DM_VK_DRIVER=/data/x/gpu_drivers/{driver}\n' if driver != 'system' else '[nxlaunch] GPU driver: system (picked in the launcher)\n',
                            f'[nxlaunch] env PN_BUILD_ID={build}\n', f'[dm] build: commit {commit}, shader chain 0, profile 0100ACD0163D0000\n', f'[dm] [vk] driver: {vk}\n',
                            '[dm] [longframe] frame 2 (1.00 s) whole frame 33.0 ms\n', f'[dm] [longframe] frame 9 ({1 + minutes * 60:.2f} s) whole frame 33.0 ms\n'])

        run = lambda: self.run_it(extra=['--logs', str(logs)])
        code, must, out = run()
        self.assertEqual(code, 1, out)
        self.assertIn('0100ACD0163D0000: a new game, and no run log of it', must)
        (logs / 'turnip.log').write_text(log('Turnip_27.0.0-R3', self.git('rev-parse', 'HEAD')[:12], 12), encoding='utf-8')
        code, must, out = run()
        self.assertIn('Turnip 27.0.0-R3 (Turnip_27.0.0-R3)', must)
        self.assertNotIn('no run log', must)
        self.assertIn('no run on a Turnip build (not 27.0.0-R3): fine for Tier A', out)   # an R3 run does not count for Tier B
        self.assertIn('0 .keys file(s) for runs on 1 driver(s)', out)
        self.assertNotIn('Tier B, the release list, needs 10 minutes', out)
        self.assertNotIn('older build', out)
        self.assertNotIn('not a build row', out)
        import zipfile
        with zipfile.ZipFile(logs / 'system.zip', 'w') as z:
            z.writestr('run/system.log', log('system', self.git('rev-parse', 'base')[:12], 2, 'B' * 64))
            z.writestr('vk_pipelines.keys', 'NXVKPW2')
        out = run()[2]
        self.assertIn('system.log: 0100ACD0163D0000, system (system)', out)
        self.assertNotIn('the longest system run', out)   # the Qualcomm system driver is a bonus: its length is not checked
        self.assertIn('no run on a Turnip build', out)
        self.assertIn('the run was on an older build', out)
        self.assertIn('the game build BBBBBBBBBBBBBBBB is not a build row', out)
        self.assertIn('1 .keys file(s) for runs on 2 driver(s)', out)
        (logs / 'r2.log').write_text(log('Turnip_27.0.0-R2', self.git('rev-parse', 'HEAD')[:12], 5), encoding='utf-8')
        out = run()[2]
        self.assertNotIn('no run on a Turnip build', out)
        self.assertIn('the longest Turnip run is 5.0 min in the frame loop; Tier B, the release list, needs 10 minutes of play', out)
        (logs / 'r2.log').write_text(log('Turnip_27.0.0-R2', self.git('rev-parse', 'HEAD')[:12], 11), encoding='utf-8')
        out = run()[2]
        self.assertNotIn('Tier B, the release list, needs', out)
        self.assertNotIn('no run on a Turnip build', out)

    def test_smoke_route(self):
        self.profile_at_base()
        route = 'dm/games/0100ACD0163D0000/smoke.tsv'
        self.write(route, '# route\nsave\tnew\nreach\t2400\nwindow\t45\nshots\t50;58\nprebuild\tyes\nspeed\t2\n')
        self.commit('a route regress.py cannot read')
        must = self.run_it()[1]
        for want in ('smoke.tsv: line 3: reach <TAB> 2400@60', 'line 4: window <TAB> 60<TAB>40', 'line 5: shots <TAB> 70,95', 'line 6: prebuild <TAB> on or off',
                     "line 7: unknown key 'speed'"):
            self.assertIn(want, must)
        self.write(route, '# route\nkeys\tf1000:A\nsecs\t90\n')
        self.commit('a route without its start and goal')
        must = self.run_it()[1]
        self.assertIn('smoke.tsv: no save row', must)
        self.assertIn('smoke.tsv: no reach row', must)
        self.write(route, '# route\nsave\tsaves/look_around\nkeys\tf1000:A,f1300:A\nsecs\t110\nquick\t75\nreach\t2400@60\nwindow\t60\t40\nshots\t70,95\nhang\t20\n'
                          'prebuild\toff\ncapture\t3000\n')
        self.commit('a good route')
        code, must, out = self.run_it()
        self.assertEqual(code, 0, out)

    def test_package_and_frame_times_of_a_changed_profile(self):
        self.profile_at_base()
        gid = 'dm/games/0100ACD0163D0000'
        self.write(f'{gid}/game.tsv', 'name\tGame\nbuild\tv0\t1.0.0\tmain=aa\nbuild\tv65536\t1.0.1\tmain=bb\npackage\tv0\nfps_target\t60\n')
        self.commit('a build added, the package left, a cap offered')
        must = self.run_it()[1]
        self.assertIn('package v0 is not the highest build v65536', must)
        self.assertIn('fps_target in game.tsv but no frame times in the note', must)
        self.write(f'{gid}/game.tsv', 'name\tGame\nbuild\tv0\t1.0.0\tmain=aa\nbuild\tv65536\t1.0.1\tmain=bb\npackage\tv65536\nfps_target\t60\n')
        self.write(f'{gid}/README.md', '# Game\n\n## Status\n\n60 fps cap: 16.7 ms median, 21 ms slowest, game speed 1.0.\n')
        self.commit('fixed')
        code, must, out = self.run_it()
        self.assertEqual(code, 0, out)
        self.assertIn('README.md: no Tested on, Builds, Open section', out)   # a changed note: a warning, not a failure

    GUESS = 'still under a "# guess" line'

    def test_guessed_rows_left_in_a_profile(self):   # the NSP script's provisional profile marks the memory rows it sizes by rule
        self.profile_at_base()
        gid = 'dm/games/0100ACD0163D0000'
        self.write(f'{gid}/game.tsv', 'name\tGame\n# guess: main sets a heap\nmem_reserve\t0x100000000\n# guess\nmem_alias\t0x10000000\n# measured on a device\nmem_stack\t0x10000000\n'
                                      '# guess\nsys_resource\t0x0\n')
        self.commit('provisional memory rows')
        code, must, out = self.run_it()
        self.assertEqual(code, 0, out)   # a warning, not must fix
        self.assertIn('game.tsv: mem_reserve, mem_alias still under a "# guess" line', out)   # not sys_resource: only the memory keys
        self.assertIn('measure it (heap check or a device run)', out)
        self.write(f'{gid}/game.tsv', 'name\tGame\n# the heap check: 2.09 GB heap\nmem_reserve\t0x100000000\nmem_alias\t0x10000000\n')
        self.commit('measured')
        self.assertNotIn(self.GUESS, self.run_it()[2])

    def test_guessed_rows_an_existing_profile_keeps(self):   # rows under a marker the pull request does not add or change: not its finding
        gid = 'dm/games/0100ACD0163D0000'
        self.write(f'{gid}/README.md', '# Game\n')
        self.write(f'{gid}/game.tsv', 'name\tGame\n# guess\nmem_reserve\t0x100000000\n# guess\nmem_alias\t0x10000000\n')
        self.commit('an existing profile with guessed rows')
        self.git('branch', '-f', 'base')
        self.write(f'{gid}/game.tsv', 'name\tGame 2\n# guess\nmem_reserve\t0x100000000\n# guess\nmem_alias\t0x10000000\n')
        self.commit('the name changed')
        self.assertNotIn(self.GUESS, self.run_it()[2])
        self.write(f'{gid}/game.tsv', 'name\tGame 2\n# guess\nmem_reserve\t0x100000000\n# guess\nmem_alias\t0x20000000\n')
        self.commit('one guessed row changed')
        self.assertIn('game.tsv: mem_alias still under a "# guess" line', self.run_it()[2])

    def test_guessed_rows_of_a_new_profile(self):
        gid = '0100ACD0163D0000'
        self.new_game(gid)
        self.write(f'dm/games/{gid}/game.tsv', 'name\tGame\nbuild\tv0\t1.0.0\tmain=aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\npackage\tv0\nshader_note\tNVN\n'
                                              '# guess: the sdk is built for the Switch 2\napp_pool\t0x240000000\n')
        self.commit('a new game with a guessed pool')
        self.assertIn('game.tsv: app_pool still under a "# guess" line', self.run_it()[2])

    def test_guess_mark_ends_at_a_blank_or_section_line(self):
        gid = 'dm/games/0100ACD0163D0000'
        self.profile_at_base()
        self.write(f'{gid}/game.tsv', 'name\tGame\n# guess\n\nmem_reserve\t0x100000000\n# guess\n# ---- Memory ----\nmem_alias\t0x10000000\n')
        self.commit('markers that stand over no row')
        self.assertNotIn(self.GUESS, self.run_it()[2])

    def test_kit_notes_of_a_release_game(self):
        gid, notes = '0100ACD0163D0000', 'peanuts/kits/games/0100ACD0163D0000.tsv'
        first = '# kit notes\tformat 1\nversion\t1.0.0\t2026-11-12\t0.1.0\nnew\tBuilds version 1.0.0.\tigawa6\n'
        self.write('android/app/gradle.properties', f'nxGames={gid}\n')
        self.write(notes, first)
        self.gradle()
        self.profile_at_base()
        self.write(f'dm/games/{gid}/README.md', '# Game\n\nA note changes no kit.\n')
        self.commit('the note only')
        code, must, out = self.run_it()
        self.assertEqual(code, 0, out)
        self.write(f'dm/games/{gid}/shader_pairs.tsv', '# kind: evidence\n')
        self.commit('a table the kit carries')
        must = self.run_it()[1]
        self.assertIn(f'{notes}: dm/games/{gid}/shader_pairs.tsv changes what its build kit carries: add its next version on top', must)
        self.assertIn(f'kits.py next --only {gid}', must)
        top = '# kit notes\tformat 1\nversion\t1.0.1\t2026-12-05\t0.1.11\nshaders\tNew shader list.'
        self.write(notes, top + '\n' + first.split('\n', 1)[1])
        self.commit('a version without who made it')
        self.assertIn('1.0.1 shaders "New shader list.": name who made it', self.run_it()[1])
        self.write(notes, top + '\ttester\n' + first.split('\n', 1)[1])
        self.commit('who made it')
        code, must, out = self.run_it()
        self.assertEqual(code, 0, out)
        self.assertIn('add the pull request\'s number to column 4 once it is open', out)
        self.assertIn('add this pull request, 77, to column 4', self.run_it(pr=77)[1])
        self.write(notes, top + '\ttester\t77\n' + first.split('\n', 1)[1])
        self.commit('and its pull request')
        code, must, out = self.run_it(pr=77)
        self.assertEqual(code, 0, out)
        self.write(notes, '# kit notes\tformat 1\nversion\t1.0.3\t2026-12-05\t0.1.11\nfixed\tA fix.\ttester\t77\n' + top.split('\n', 1)[1] + '\ttester\t77\n'
                   + first.split('\n', 1)[1])
        self.commit('two versions, one skipped')
        must = self.run_it(pr=77)[1]
        self.assertIn('2 new versions (1.0.3, 1.0.1): the commits of one pull request are one version', must)
        self.assertIn('1.0.3 should be 1.0.2', must)
        self.write(notes, 'version\t1.0.1\n')
        self.commit('notes kits.py cannot read')
        self.assertIn(f'{notes}: {gid}.tsv: the first line is not', self.run_it()[1])

    def test_kit_notes_when_a_change_only_deletes(self):
        gid = '0100ACD0163D0000'
        self.write('android/app/gradle.properties', f'nxGames={gid}\n')
        self.write(f'peanuts/kits/games/{gid}.tsv', '# kit notes\tformat 1\nversion\t1.0.0\t2026-11-12\t0.1.0\nnew\tBuilds version 1.0.0.\tigawa6\n')
        self.write(f'dm/games/{gid}/pso_manifest.tsv', '# kind: evidence\n')
        self.gradle()
        self.profile_at_base()
        self.git('rm', '-q', f'dm/games/{gid}/pso_manifest.tsv')
        self.commit('a table taken out')
        self.assertIn(f'dm/games/{gid}/pso_manifest.tsv changes what its build kit carries', self.run_it()[1])

    def test_kit_rule_from_the_head(self):
        gid = '0100ACD0163D0000'
        self.write('android/app/gradle.properties', f'nxGames={gid}\n')
        self.write(f'peanuts/kits/games/{gid}.tsv', '# kit notes\tformat 1\nversion\t1.0.0\t2026-11-12\t0.1.0\nnew\tBuilds version 1.0.0.\tigawa6\n')
        self.gradle()
        self.profile_at_base()
        self.write(f'dm/games/{gid}/notes.txt', 'x\n')
        self.commit('a file the kit carries')
        self.assertIn(f'dm/games/{gid}/notes.txt changes what its build kit carries', self.run_it()[1])
        self.gradle(skip="'vk_prewarm.bin', 'notes.txt'")
        self.commit('the head\'s nxKits skips it')
        self.assertNotIn('notes.txt changes', self.run_it()[1])   # the head's rule, not the rule of the checkout pr_ready.py runs from
        (self.repo / 'android/app/build.gradle').unlink()
        self.commit('no build.gradle at the head')
        self.assertIn('what its build kit carries is not known: no android/app/build.gradle at HEAD', self.run_it()[1])

    def test_kit_added_games(self):
        gid, other = '0100ACD0163D0000', '0100ACD0163D0001'
        self.write('android/app/gradle.properties', f'nxGames={other}\n')
        self.gradle()
        self.profile_at_base()
        self.write(f'dm/games/{gid}/shader_pairs.tsv', '# kind: evidence\n')
        self.commit('a table of a game the release does not list')
        code, must, out = self.run_it()
        self.assertEqual(code, 0, out)   # no kit: no kit notes
        index = self.repo.parent / f'{self.repo.name}-index.tsv'
        self.addCleanup(index.unlink, missing_ok=True)
        index.write_text(f'# build kit index\tformat 1\tapp 0.1.11\n{other}\tOther\n{gid}\tGame\n', encoding='utf-8')
        self.assertIn(f'{gid}/shader_pairs.tsv changes what its build kit carries', self.run_it(extra=['--kit-index', str(index)])[1])   # a signed index adds it
        index.write_text('not an index\n', encoding='utf-8')
        self.assertEqual(self.run_it(extra=['--kit-index', str(index)])[0], 0)
        self.write(f'peanuts/kits/games/{gid}.tsv', '# kit notes\tformat 1\nversion\t1.0.0\t2026-11-12\t0.1.0\nnew\tBuilds version 1.0.0.\tigawa6\n')
        self.commit('its kit notes, as a kit-added game has')
        self.git('branch', '-f', 'base', 'HEAD~1')
        self.write(f'dm/games/{gid}/shader_pairs.tsv', '# kind: evidence\n0\n')
        self.commit('and a change to it')
        self.git('branch', '-f', 'base', 'HEAD~1')
        self.assertIn(f'{gid}/shader_pairs.tsv changes what its build kit carries', self.run_it()[1])   # its kit notes have a version: a kit game

    def migration_pr(self):
        """a release game's profile change with an engine change and no kit notes version: the split rule and the kit notes' next version"""
        gid = '0100ACD0163D0000'
        self.write('android/app/gradle.properties', f'nxGames={gid}\n')
        self.write(f'peanuts/kits/games/{gid}.tsv', '# kit notes\tformat 1\nversion\t1.0.0\t2026-11-12\t0.1.0\nnew\tBuilds version 1.0.0.\tigawa6\n')
        self.gradle()
        self.profile_at_base()
        self.write(f'dm/games/{gid}/game.tsv', 'name\tGame\noption\tx\t1\n')
        self.write('dm/host/hle_x.c', 'int x;\n')
        self.write('peanuts-docs/reference/env_switches.tsv', 'name\tclass\tmeaning\nDM_OLD\tswitch\told\nDM_NEW\tswitch\tnew\n')
        self.commit('a game\'s special case moved into its profile')
        body = self.repo.parent / f'{self.repo.name}-body.md'
        self.addCleanup(body.unlink, missing_ok=True)
        return gid, body

    def test_migration_label_and_identical_output(self):
        gid, body = self.migration_pr()
        body.write_text('Moves the case.\n\nIdentical output: profile.bin and the pack of every game compared byte for byte.\n', encoding='utf-8')
        code, must, out = self.run_it(body=str(body))
        self.assertEqual(code, 1, out)   # no label: unchanged
        for want in ('split: new switch DM_NEW', 'split: engine change (dm/host/hle_x.c', f'{gid}.tsv: dm/games/{gid}/game.tsv changes what its build kit carries'):
            self.assertIn(want, must)
        code, must, out = self.run_it(body=str(body), extra=['--labels', 'bug,migration'])
        self.assertEqual(code, 0, out)
        notes = out.split('migration notes (3)', 1)[1].split('not checked', 1)[0]
        self.assertIn('split: new switch DM_NEW', notes)
        self.assertIn('split: engine change (dm/host/hle_x.c', notes)
        self.assertIn(f'kit notes: peanuts/kits/games/{gid}.tsv: dm/games/{gid}/game.tsv changes what its build kit carries: no version in a migration; at'
                      ' release, kits.py next writes one combined version per game', notes)
        code, must, out = self.run_it(extra=['--labels', 'migration', '--body-file', str(body)])
        self.assertEqual(code, 0, out)   # --body-file is --body

    def test_migration_without_its_proof(self):
        gid, body = self.migration_pr()
        body.write_text('Moves the case. The output is identical.\n', encoding='utf-8')
        code, must, out = self.run_it(body=str(body), extra=['--labels', 'migration'])
        self.assertEqual(code, 1, out)
        self.assertIn('split: engine change (dm/host/hle_x.c', must)
        self.assertIn('changes what its build kit carries: add its next version on top', must)
        self.assertIn('migration: labeled migration, but the body has no "Identical output: <how the output was compared>" line', out)
        self.assertNotIn('migration notes', out)
        self.assertEqual(self.run_it(extra=['--labels', 'migration'])[0], 1)   # no body at all
        self.write(f'dm/games/{gid}/game.tsv', 'name\tGame\noption\tx\t1\nfoo\t1\n')
        self.commit('and an unknown key')
        body.write_text('Identical output: compared.\n', encoding='utf-8')
        code, must, out = self.run_it(body=str(body), extra=['--labels', 'migration'])
        self.assertEqual(code, 1, out)   # every other rule stays must fix
        self.assertIn("unknown game.tsv key 'foo'", must)
        self.assertNotIn('split:', must)

    def test_shared_per_game_list_rows(self):
        gid, other = '0100ACD0163D0000', '0100ACD0163D0001'
        allow, tested = 'peanuts/game-ids-allowlist.tsv', 'peanuts/aspect-tested.tsv'
        self.write(allow, f'# Game IDs that shared code names today. path\tid\tkind\ndm/host/hle_fpslock.c\t{"a" * 32}\tbuild of {gid}\n'
                          f'dm/host/hle_fpslock.c\t{"b" * 32}\tbuild of {other}\n')
        self.write(tested, '# title ID\twhat the device run showed\n')
        self.profile_at_base()
        self.write(f'dm/games/{gid}/game.tsv', 'name\tGame\noption\tx\t1\n')
        self.write(allow, f'# Game IDs that shared code names today. path\tid\tkind\ndm/host/hle_fpslock.c\t{"b" * 32}\tbuild of {other}\n')
        self.write(tested, f'# title ID\twhat the device run showed\n{gid}\tGame 1.0.0: AYN Thor, Fill\n')
        self.commit('its row out of one list, into another')
        self.assertNotIn('split', self.run_it()[1])   # rows naming only this pull request's game are its own
        self.write(allow, '# Game IDs that shared code names today.\n')
        self.commit('and another game\'s row')
        self.assertIn(f'split: engine change ({allow}) with the profile of {gid}', self.run_it()[1])
        self.git('reset', '-q', '--hard', 'HEAD~1')
        self.write(tested, f'# title ID\twhat the device run showed (rewritten)\n{gid}\tGame 1.0.0: AYN Thor, Fill\n')
        self.commit('a header line changed')
        self.assertIn(f'split: engine change ({tested}) with the profile of {gid}', self.run_it()[1])

    def test_route_keys_are_the_harness_keys(self):
        sys.path.insert(0, str(SCRIPT.parent))
        import pr_ready
        src = (REPO / 'scripts/regress.py').read_text(encoding='utf-8')
        read_route = src.split('def read_route(', 1)[1].split('\ndef ', 1)[0]
        mac = set(re.findall(r"'(\w+)':", read_route.split('}', 1)[0]))
        self.assertEqual(mac, {k for k in pr_ready.ROUTE_KEYS if not k.startswith('android_')})
        self.assertEqual({k for k in pr_ready.ROUTE_KEYS if k.startswith('android_')}, {f'android_{k}' for k in pr_ready.ANDROID_ROUTE})
        self.assertLessEqual(set(pr_ready.ANDROID_ROUTE), mac)
        self.assertIn("if k.startswith('android_'): continue", read_route)   # the Mac harness reads a route with phone rows as it read it before,
        self.assertIn('return r if mac else None', read_route)              # and a phone-only route as no route (the game is skipped)
        for route in sorted((REPO / 'dm/games').glob('*/smoke.tsv')):
            self.assertEqual(pr_ready.route_problems(route.read_text(encoding='utf-8')), [], route)

    def test_route_android_rows(self):
        sys.path.insert(0, str(SCRIPT.parent))
        import pr_ready
        mac = 'save\tsaves/title\nkeys\tf1000:A\nreach\t2400@60\n'
        self.assertEqual(pr_ready.route_problems(mac + 'android_keys\tf1500:A,f1900:A\nandroid_reach\t2400@90\nandroid_save\tmenu\n'), [])
        bad = pr_ready.route_problems(mac + 'android_reach\t90\nandroid_capture\t3000\n')
        self.assertEqual(len(bad), 2, bad)
        self.assertIn('android_reach <TAB> 2400@60', bad[0])
        self.assertIn("unknown key 'android_capture'", bad[1])   # only the rows a phone run plays
        self.assertIn('no reach row', pr_ready.route_problems('save\tnew\nandroid_reach\t100@30\n')[0])   # a route with Mac rows needs the Mac's save and reach
        self.assertEqual(pr_ready.route_problems('# phone only\nandroid_save\tnew\nandroid_keys\tf900:A\nandroid_reach\t1200@60\n'), [])
        self.assertEqual(pr_ready.route_problems('android_save\tnew\n'), ['no android_reach row (android_reach <TAB> 2400@60, the frame the game must have presented by that second)'])
        self.assertEqual(len(pr_ready.route_problems('# nothing\n')), 2)   # an empty route still asks for the Mac's two rows


if __name__ == '__main__':
    unittest.main()
