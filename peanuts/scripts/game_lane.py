#!/usr/bin/env python3
"""The game lane (CONTRIBUTING.md, "The game lane"): a pull request that changes one game's files and nothing else is reviewed by the
game's named authors, checked per game (.github/workflows/game-lane.yml), landed with the day's other green ones and published as a kit fix.

  game_lane.py which <file>
      the title ID whose own files these are, exit 1 when they are not one game's. <file> holds one changed file per line: a path, or a JSON object as
      GitHub's pulls/<n>/files lists it (filename, previous_filename, patch).
  game_lane.py authors <kit notes file>
      the GitHub logins a game's kit notes (peanuts/kits/games/<title ID>.tsv) name, one per line.
  game_lane.py batch [--repo <owner/name>] [--tag <release tag>] [--kit-index <kits-index-<version>.tsv>]
      the open game-lane pull requests on dev, which are green, and the commands that land them and publish their kits (needs gh). It merges nothing.
      A game has a kit when the release lists it (nxGames), its kit notes have a version, or a signed game index (--kit-index) adds it.

A game's own files are dm/games/<title ID>/ and its kit notes, peanuts/kits/games/<title ID>.tsv and peanuts/kits/mods/<title ID>-<port>.tsv. A game-lane
pull request may also change the game's row in the games table (dm/games/README.md: every changed line names the title ID) and the patches index
dm/tools/docs_patches.py writes (peanuts-docs/agents/game-patches.md), and rows of a shared per-game list (GAME_LISTS: peanuts/game-ids-allowlist.tsv,
peanuts/aspect-tested.tsv) when every changed row names the game and no other. pr_ready.py's split rule uses the same definition of a game's own files.
"""
import argparse
import datetime
import json
import re
import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
LABEL = 'game-lane'
OWN = re.compile(r'^(?:dm/games/([0-9A-Fa-f]{16})/|peanuts/kits/games/([0-9A-Fa-f]{16})\.tsv$|peanuts/kits/mods/([0-9A-Fa-f]{16})-[^/]+\.tsv$)')
TABLE = 'dm/games/README.md'   # the games table: a new game adds its row
GENERATED = {'peanuts-docs/agents/game-patches.md'}   # docs_patches.py's index of every patches.py; pr_ready.py checks that it is current
GAME_LISTS = ('peanuts/game-ids-allowlist.tsv', 'peanuts/aspect-tested.tsv')   # shared lists whose rows each name one game; either may not exist yet
TITLE = re.compile(r'(?<![0-9A-Fa-f])0[0-9A-Fa-f]{15}(?![0-9A-Fa-f])')   # a title ID, not part of a longer hex string such as a build ID
LOGIN = re.compile(r'[A-Za-z0-9](?:[A-Za-z0-9-]{0,38})')
PASSED = {'SUCCESS', 'NEUTRAL', 'SKIPPED'}


def game_of(path):
    """The title ID a path is one of the own files of, or None"""
    m = OWN.match(path)
    return next(g for g in m.groups() if g).upper() if m else None


def rows_of(games, lines):
    """Whether every changed row of a shared per-game list (GAME_LISTS) names one of these games and no other title ID; a changed comment or blank line names
    none, so it is not. False with no row"""
    games = {g.upper() for g in games}
    return bool(lines) and all((ids := {t.upper() for t in TITLE.findall(l)}) and ids <= games for l in lines)


def index_games(text):
    """The title IDs of a signed game index (kits-index-<version>.tsv, kits.py read_index: '# build kit index' then one NX_PROFILES row a line, title ID
    first), among them the games it adds to the APK's; empty without one"""
    if not text or not text.startswith('# build kit index\t'):
        return set()
    return {c for c in (l.split('\t', 1)[0].strip().upper() for l in text.splitlines()[1:]) if re.fullmatch('[0-9A-F]{16}', c)}


def lane(files):
    """The title ID when every file is that one game's own, its row in the games table or the generated patches index, else None. files: (path, patch)
    pairs; a patch of None is not known (then a games table change counts as the game's row)"""
    games, table, lists = set(), [], []
    for path, patch in files:
        g = game_of(path)
        if g:
            games.add(g)
        elif path == TABLE:
            table.append(patch)
        elif path in GAME_LISTS:
            lists.append(patch)
        elif path not in GENERATED:
            return None
    if len(games) != 1:
        return None
    game = games.pop()
    changed = lambda patch: [l[1:] for l in (patch or '').splitlines() if l[:1] in '+-' and not l.startswith(('+++', '---'))]
    for patch in table:
        if patch is not None and (not changed(patch) or any(game not in l.upper() for l in changed(patch))):
            return None
    for patch in lists:
        if patch is not None and not rows_of({game}, changed(patch)):
            return None
    return game


def read_files(path):
    """(path, patch) of each changed file in <path>: a path per line, or GitHub's JSON objects; a rename counts with both of its names"""
    out = []
    for line in Path(path).read_text(encoding='utf-8').splitlines():
        if not line.strip():
            continue
        if line.lstrip().startswith('{'):
            f = json.loads(line)
            out += [(f['filename'], f.get('patch'))] + ([(f['previous_filename'], f.get('patch'))] if f.get('previous_filename') else [])
        else:
            out.append((line.strip(), None))
    return out


def authors(text):
    """The GitHub logins a kit notes file names, in the order they first appear"""
    out = []
    for line in text.splitlines():
        c = line.split('\t')
        if line.startswith('#') or c[0] == 'version' or len(c) < 3:
            continue
        out += [x for x in c[2].split(',') if LOGIN.fullmatch(x) and x not in out]
    return out


def check_state(c):
    """A check's result as one word: a check run's conclusion, or a status's state; PENDING while it runs"""
    if c.get('__typename') == 'CheckRun' or 'conclusion' in c:
        return (c.get('conclusion') or 'PENDING') if c.get('status', 'COMPLETED') == 'COMPLETED' else 'PENDING'
    return c.get('state') or 'PENDING'


def batch_text(prs, repo, tag, release, date):
    """The batch for the day: each game-lane pull request, green or what it waits for, then the commands that land the green ones and publish their kits.
    prs: gh pr list's JSON (number, title, headRefOid, baseRefName, isDraft, mergeable, reviewDecision, latestReviews, statusCheckRollup, files)"""
    green, waiting = [], []
    for p in sorted(prs, key=lambda p: p['number']):
        paths = [f['path'] for f in p.get('files') or []]
        game = lane([(x, None) for x in paths])
        why = (['draft'] if p.get('isDraft') else []) + ([f'base {p["baseRefName"]}'] if p.get('baseRefName') != 'dev' else [])
        why += [] if game else ['no longer only one game\'s files']
        why += [] if p.get('mergeable') == 'MERGEABLE' else ['conflicts with dev' if p.get('mergeable') == 'CONFLICTING' else 'mergeable not known yet']
        failed = sorted({c.get('name') or c.get('context') or '?' for c in p.get('statusCheckRollup') or [] if check_state(c) not in PASSED})
        why += [f'checks not green: {", ".join(failed)}'] if failed else []
        why += ['changes requested'] if p.get('reviewDecision') == 'CHANGES_REQUESTED' else []
        approved = sorted({r['author']['login'] for r in p.get('latestReviews') or [] if r.get('state') == 'APPROVED'})
        line = f'#{p["number"]} {p["title"]} ({game or "?"}), ' + (f'approved by {", ".join(approved)}' if approved else 'no approval yet')
        (waiting if why else green).append((p, game, paths, line + (f': {"; ".join(why)}' if why else '')))
    out = [f'game-lane pull requests on dev, {date}: {len(green)} green, {len(waiting)} waiting']
    out += [f'  green    {x[3]}' for x in green] + [f'  waiting  {x[3]}' for x in waiting]
    if not green:
        return '\n'.join(out)
    out += ['', 'Land the green ones, one after another (each merge refuses a head that moved since this list):']
    out += [f'  gh pr merge {p["number"]} --repo {repo} --rebase --match-head-commit {p["headRefOid"]}' for p, _, _, _ in green]
    kit = [(p, g) for p, g, paths, _ in green if g in release and not any(x.endswith('.py') for x in paths)]
    app = [f'#{p["number"]} ({g}): ' + ('a patches.py comes only with the APK, so it reaches players with the next app release' if g in release
                                        else 'not a release game, no kit notes and no signed index row, so it has no kit yet') for p, g, paths, _ in green if (p, g) not in kit]
    if kit:
        games = sorted({g for _, g in kit})
        only = ' '.join(f'--only {g}' for g in games)
        v = re.sub(r'^v|-\d+$', '', tag)   # v0.1.11-1: the app version 0.1.11
        out += ['', f'Then publish their kits as kit fixes for {v}, from the release\'s tree with the fixed profiles (BUILD-KITS.md, "Publishing"):',
                '  git fetch upstream --tags',
                f'  git switch -c kit-fixes-{date} {tag}',
                '  git restore --source upstream/dev --staged --worktree -- ' + ' '.join(f'dm/games/{g} peanuts/kits/games/{g}.tsv' for g in games),
                f'  git commit -m "Kit fixes: {", ".join(games)}"',
                f'  PN_PREWARM_SEEDS=<the release seeds> python3 peanuts/scripts/kits.py build --version {v} {only}',
                f'  python3 peanuts/scripts/kits.py stamp {only} && git commit -am "Kit fixes: their digests"',
                f'  PN_KITS_KEY=<the releases\' private key file> peanuts/scripts/release-kits.sh {v} {only} --dry-run   (then without --dry-run)',
                '  and bring the stamped peanuts/kits/games/ rows back to dev']
    out += ['', 'No kit fix:'] + [f'  {x}' for x in app] if app else []
    return '\n'.join(out)


def gh(*args):
    r = subprocess.run(['gh', *args], capture_output=True, text=True, encoding='utf-8')
    if r.returncode:
        raise SystemExit(f'game_lane.py: gh {" ".join(args[:2])}: {r.stderr.strip()}')
    return r.stdout


def kit_games(index=None):
    """The games with a build kit: the release's, as kits.py builds kits for them, every game whose kit notes have a version, and the games a signed game
    index adds (index: its text, or None)"""
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    import kits
    noted = {f.stem.upper() for f in (REPO / kits.GAME_NOTES).glob('*.tsv') if re.search(r'(?m)^version\t', f.read_text(encoding='utf-8'))}
    return {g.upper() for g in kits.release_games(REPO)} | noted | index_games(index)


def main(argv=None):
    ap = argparse.ArgumentParser(prog='game_lane.py', description='the game lane: one game\'s pull requests')
    sub = ap.add_subparsers(dest='cmd', required=True)
    sub.add_parser('which').add_argument('file')
    sub.add_parser('authors').add_argument('file')
    p = sub.add_parser('batch')
    p.add_argument('--repo', default='igawa6/peanuts-native')
    p.add_argument('--tag', help='the release whose kits the fixes go to, such as v0.1.11-1 (default: the latest release)')
    p.add_argument('--kit-index', help='a signed game index (kits-index-<version>.tsv): the games it adds have kits too')
    a = ap.parse_args(argv)
    sys.stdout.reconfigure(encoding='utf-8')
    if a.cmd == 'which':
        game = lane(read_files(a.file))
        if game:
            print(game)
        return 0 if game else 1
    if a.cmd == 'authors':
        print('\n'.join(authors(Path(a.file).read_text(encoding='utf-8'))))
        return 0
    fields = 'number,title,headRefOid,baseRefName,isDraft,mergeable,reviewDecision,latestReviews,statusCheckRollup,files'
    prs = json.loads(gh('pr', 'list', '--repo', a.repo, '--label', LABEL, '--state', 'open', '--limit', '200', '--json', fields))
    tag = a.tag or gh('release', 'view', '--repo', a.repo, '--json', 'tagName', '--jq', '.tagName').strip()
    index = Path(a.kit_index).read_text(encoding='utf-8') if a.kit_index else None
    print(batch_text(prs, a.repo, tag, kit_games(index), datetime.date.today().isoformat()))
    return 0


if __name__ == '__main__':
    sys.exit(main())
