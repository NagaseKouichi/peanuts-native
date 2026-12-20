"""The game lane (peanuts/scripts/game_lane.py, .github/workflows/game-lane.yml): which pull requests change one game's files only, who is asked to review
them, the day's batch, and that the job with a token that may write runs nothing of the pull request."""
import json
import os
import shutil
import subprocess
import sys
import tempfile
import textwrap
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / 'peanuts/scripts'))
import game_lane  # noqa: E402

A, B = '0100ACD0163D0000', '0100000000010000'
YML = (REPO / '.github/workflows/game-lane.yml').read_text(encoding='utf-8')
LANE = YML.split('\n  lane:\n', 1)[1]
SCRIPT = textwrap.dedent(LANE.split('        run: |\n', 1)[1])
BASH = shutil.which('bash')   # the full path: Windows would start WSL's bash for the bare name
NOTES = f'# kit notes\tformat 1\nversion\t1.0.1\t2026-12-01\t0.1.10\nfixed\tA fix.\tg0giberry,davdxpx\t521\nversion\t1.0.0\t2026-11-12\t0.1.0\nabout\tFrom Banana Native.\nnew\tBuilds 1.0.0.\tigawa6\n'
GH = '''#!/bin/sh
case "$*" in
  *pulls/7/files*) cat files ;;
  *contents/peanuts/kits/games/*ref=base) [ -f notes ] && cat notes || { echo "gh: HTTP 404" >&2; exit 1; } ;;
  *"issues/7/labels --jq"*) cat labels ;;
  "api repos/o/r/labels/game-lane") [ -f label ] || exit 1 ;;
  *) echo "$*" >> calls ;;
esac
'''


def row(path, patch=None):
    return path, patch


class Lane(unittest.TestCase):
    def test_one_game(self):
        self.assertEqual(game_lane.lane([row(f'dm/games/{A}/game.tsv'), row(f'dm/games/{A}/README.md'), row(f'peanuts/kits/games/{A}.tsv')]), A)
        self.assertEqual(game_lane.lane([row(f'peanuts/kits/mods/{A}-ctgpdx.tsv'), row(f'dm/games/{A}/mod_ports/ctgpdx.tsv')]), A)
        self.assertEqual(game_lane.lane([row(f'dm/games/{A}/patches.py'), row('peanuts-docs/agents/game-patches.md')]), A)   # the index docs_patches.py writes

    def test_not_one_game(self):
        self.assertIsNone(game_lane.lane([row(f'dm/games/{A}/game.tsv'), row(f'dm/games/{B}/game.tsv')]))
        self.assertIsNone(game_lane.lane([row(f'dm/games/{A}/game.tsv'), row('dm/host/hle_x.c')]))
        self.assertIsNone(game_lane.lane([row(f'dm/games/{A}/game.tsv'), row('peanuts-docs/reference/rendering.md')]))
        self.assertIsNone(game_lane.lane([row('dm/games/README.md')]))
        self.assertIsNone(game_lane.lane([row('dm/games/game.py')]))
        self.assertIsNone(game_lane.lane([]))

    def test_its_row_in_the_games_table(self):
        mine = f'@@ -51,0 +52 @@\n+| [Game]({A}/README.md) | `{A}` | 1.0 | 11.4.3 | Unity | NVN |'
        other = mine + f'\n-| [Other]({B}/README.md) | `{B}` | 1.0 | x | y | NVN |'
        self.assertEqual(game_lane.lane([row(f'dm/games/{A}/README.md'), row('dm/games/README.md', mine)]), A)
        self.assertIsNone(game_lane.lane([row(f'dm/games/{A}/README.md'), row('dm/games/README.md', other)]))
        self.assertIsNone(game_lane.lane([row(f'dm/games/{A}/README.md'), row('dm/games/README.md', '@@ -1 +1 @@\n-## Keys\n+## The keys')]))
        self.assertIsNone(game_lane.lane([row(f'dm/games/{A}/README.md'), row('dm/games/README.md', '')]))   # binary or too large: no patch to read

    def test_rows_of_a_shared_per_game_list(self):
        mine = f'@@ -9 +8,0 @@\n-dm/host/hle_fpslock.c\t{"a" * 32}\tbuild of {A}'
        tested = f'@@ -5,0 +6 @@\n+{A}\tGame 1.0.0: AYN Thor, Fill on the second screen'
        for path, patch in (('peanuts/game-ids-allowlist.tsv', mine), ('peanuts/aspect-tested.tsv', tested)):
            self.assertEqual(game_lane.lane([row(f'dm/games/{A}/game.tsv'), row(path, patch)]), A)
            self.assertEqual(game_lane.lane([row(f'dm/games/{A}/game.tsv'), row(path)]), A)   # no patch known: as the games table
        other = mine + f'\n-dm/host/hle_fpslock.c\t{"b" * 32}\tbuild of {B}'
        self.assertIsNone(game_lane.lane([row(f'dm/games/{A}/game.tsv'), row('peanuts/game-ids-allowlist.tsv', other)]))
        self.assertIsNone(game_lane.lane([row(f'dm/games/{A}/game.tsv'), row('peanuts/aspect-tested.tsv', '@@ -1 +1 @@\n-# title ID\n+# the title ID')]))
        self.assertIsNone(game_lane.lane([row(f'dm/games/{A}/game.tsv'), row('peanuts/other-list.tsv', tested)]))   # not a per-game list
        self.assertFalse(game_lane.rows_of({A}, []))
        self.assertFalse(game_lane.rows_of({A}, [f'path\t{"0" * 32}\ttitle']))   # a build ID is no title ID
        self.assertTrue(game_lane.rows_of({A, B}, [f'x\t{A}', f'y\t{B.lower()}']))

    def test_kit_index_games(self):
        index = f'# build kit index\tformat 1\tapp 0.1.11\n{A}\tGame\t1\n{B.lower()}\tOther\t2\n\n'
        self.assertEqual(game_lane.index_games(index), {A, B})
        self.assertEqual(game_lane.index_games(None), set())
        self.assertEqual(game_lane.index_games(f'{A}\tGame\n'), set())   # not an index
        kits = game_lane.kit_games()   # this tree: the release's games and every game with kit notes
        import kits as kit_tool
        self.assertLessEqual({g.upper() for g in kit_tool.release_games(REPO)}, kits)
        self.assertIn('0400000000000001', game_lane.kit_games('# build kit index\tformat 1\tapp 0.1.11\n0400000000000001\tAdded\n'))

    def test_read_files(self):
        with tempfile.TemporaryDirectory() as d:
            p = Path(d) / 'files'
            p.write_text(json.dumps({'filename': f'dm/games/{A}/game.tsv', 'patch': '+x'}) + '\n'
                         + json.dumps({'filename': f'dm/games/{A}/new.tsv', 'previous_filename': 'dm/host/old.tsv'}) + '\n\ndm/games/README.md\n', encoding='utf-8')
            self.assertEqual(game_lane.read_files(p), [(f'dm/games/{A}/game.tsv', '+x'), (f'dm/games/{A}/new.tsv', None), ('dm/host/old.tsv', None),
                                                       ('dm/games/README.md', None)])

    def test_authors(self):
        self.assertEqual(game_lane.authors(NOTES), ['g0giberry', 'davdxpx', 'igawa6'])
        self.assertEqual(game_lane.authors('# kit notes\tformat 1\nversion\t1.0.0\t2026-11-12\t0.1.0\nnew\tA.\tbad login!,ok-1\n'), ['ok-1'])


def pr(n, game=A, files=None, **kw):
    p = dict(number=n, title=f'Fix {n}', headRefOid=f'{n:040x}', baseRefName='dev', isDraft=False, mergeable='MERGEABLE', reviewDecision='',
             latestReviews=[], statusCheckRollup=[{'__typename': 'CheckRun', 'name': 'Game rules', 'status': 'COMPLETED', 'conclusion': 'SUCCESS'}],
             files=[{'path': f} for f in (files or [f'dm/games/{game}/shader_map.tsv', f'peanuts/kits/games/{game}.tsv'])])
    p.update(kw)
    return p


class Batch(unittest.TestCase):
    def text(self, prs, release=(A, B)):
        return game_lane.batch_text(prs, 'o/r', 'v0.1.11-2', set(release), '2026-12-05')

    def test_green_ones_land_and_publish(self):
        approved = [{'author': {'login': 'igawa6'}, 'state': 'APPROVED'}]
        out = self.text([pr(12, latestReviews=approved), pr(11, B)])
        self.assertIn('2 green, 0 waiting', out)
        self.assertIn(f'green    #12 Fix 12 ({A}), approved by igawa6', out)
        self.assertLess(out.index('gh pr merge 11 --repo o/r --rebase --match-head-commit ' + f'{11:040x}'), out.index('gh pr merge 12'))
        self.assertIn('git switch -c kit-fixes-2026-12-05 v0.1.11-2', out)   # the release's own tag, as published
        self.assertIn(f'kits.py build --version 0.1.11 --only {B} --only {A}', out)
        self.assertIn(f'release-kits.sh 0.1.11 --only {B} --only {A} --dry-run', out)
        self.assertIn(f'git restore --source upstream/dev --staged --worktree -- dm/games/{B} peanuts/kits/games/{B}.tsv dm/games/{A}', out)

    def test_what_each_waits_for(self):
        out = self.text([pr(1, isDraft=True), pr(2, mergeable='CONFLICTING'), pr(3, reviewDecision='CHANGES_REQUESTED'),
                         pr(4, statusCheckRollup=[{'__typename': 'CheckRun', 'name': 'Game rules', 'status': 'IN_PROGRESS', 'conclusion': ''},
                                                  {'context': 'protected-files', 'state': 'FAILURE'}]),
                         pr(5, files=[f'dm/games/{A}/game.tsv', 'dm/host/x.c']), pr(6, baseRefName='main')])
        self.assertIn('0 green, 6 waiting', out)
        for want in ('#1 Fix 1', ': draft', ': conflicts with dev', ': changes requested', 'checks not green: Game rules, protected-files',
                     'no longer only one game\'s files', 'base main'):
            self.assertIn(want, out)
        self.assertNotIn('gh pr merge', out)

    def test_no_kit_fix(self):
        out = self.text([pr(7, files=[f'dm/games/{A}/patches.py']), pr(8, B)], release=(A,))
        self.assertIn('#7 (' + A + '): a patches.py comes only with the APK', out)
        self.assertIn(f'#8 ({B}): not a release game', out)
        self.assertNotIn('release-kits.sh', out)

    def test_kit_added_game_gets_a_kit_fix(self):
        out = self.text([pr(8, B)], release=game_lane.index_games(f'# build kit index\tformat 1\tapp 0.1.11\n{A}\tGame\n{B}\tAdded\n') | {A})
        self.assertIn(f'release-kits.sh 0.1.11 --only {B} --dry-run', out)


@unittest.skipUnless(BASH, 'needs bash')
class Workflow(unittest.TestCase):
    def lane(self, files, labels='', author='someone', notes=NOTES, label_exists=True):
        d = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, d, ignore_errors=True)
        (d / 'peanuts/scripts').mkdir(parents=True)
        shutil.copy(REPO / 'peanuts/scripts/game_lane.py', d / 'peanuts/scripts/game_lane.py')
        shims = {'gh': GH, 'python3': f'#!/bin/sh\nexec "{Path(sys.executable).as_posix()}" "$@"\n', 'lane.sh': SCRIPT, 'calls': '', 'labels': labels,
                 'files': ''.join(json.dumps({'filename': f}) + '\n' for f in files)}
        shims.update({'notes': notes} if notes is not None else {})
        shims.update({'label': ''} if label_exists else {})
        for name, text in shims.items():
            (d / name).write_text(text, encoding='utf-8', newline='\n')
        for x in ('gh', 'python3'):
            os.chmod(d / x, 0o755)
        env = dict(os.environ, GH_TOKEN='x', REPO='o/r', PR='7', BASE='base', AUTHOR=author, FILES=str(len(files)))
        r = subprocess.run([BASH, '-c', 'export PATH="$PWD:$PATH"; . ./lane.sh'], cwd=d, env=env, capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stderr)
        return (d / 'calls').read_text(encoding='utf-8')

    def test_one_game_labeled_and_its_authors_asked(self):
        calls = self.lane([f'dm/games/{A}/game.tsv'], author='DAVDXPX')
        self.assertIn('api repos/o/r/issues/7/labels -f labels[]=game-lane', calls)
        self.assertIn(f'only the files of {A}', calls)
        self.assertIn('@g0giberry @igawa6, you are named', calls)   # the pull request's own author is not asked

    def test_asked_once(self):
        self.assertEqual(self.lane([f'dm/games/{A}/game.tsv'], labels='game-lane\n'), '')

    def test_not_one_game_loses_the_label(self):
        self.assertEqual(self.lane(['dm/host/hle_x.c', f'dm/games/{A}/game.tsv']), '')
        self.assertIn('-X DELETE repos/o/r/issues/7/labels/game-lane', self.lane(['dm/host/hle_x.c'], labels='bug\ngame-lane\n'))

    def test_new_game_and_new_label(self):
        calls = self.lane([f'dm/games/{A}/game.tsv'], notes=None, label_exists=False)
        self.assertIn('api repos/o/r/labels -f name=game-lane', calls)
        self.assertIn('labels[]=game-lane', calls)
        self.assertNotIn('comments', calls)   # no kit notes yet: the maintainer reviews it

    def test_nothing_of_the_pull_request_runs(self):
        self.assertNotIn('${{', SCRIPT, 'values reach the script as environment variables only')
        self.assertNotIn('pull_request.head', LANE, 'the job that may write checks out the default branch only')
        self.assertIn("if: github.event_name == 'pull_request_target'", LANE)
        self.assertIn('permissions: {}', YML)
        rules = YML.split('\n  rules:\n', 1)[1].split('\n  lane:\n', 1)[0]
        self.assertIn("if: github.event_name == 'pull_request'", rules)
        self.assertIn('permissions:\n      contents: read\n    steps:', rules)   # the job that runs the pull request's code reads only
        self.assertIn('pr_ready.py --base "origin/$BASE_REF" --body "$RUNNER_TEMP/body" --labels "$LABELS"', rules)   # "Depends on: #<n>", a migration
        self.assertIn("LABELS: ${{ join(github.event.pull_request.labels.*.name, ',') }}", rules)   # labels as an environment variable too
        self.assertIn('types: [opened, synchronize, reopened, edited, labeled, unlabeled]', YML.split('\n  pull_request_target:', 1)[0])   # a new label reruns it
        self.assertIn('BODY: ${{ github.event.pull_request.body }}', rules)   # the body reaches the step as an environment variable, never as script text


if __name__ == '__main__':
    unittest.main()
