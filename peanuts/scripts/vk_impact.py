#!/usr/bin/env python3
"""What a change to the shader translator does to the games you have (CONTRIBUTING.md, "The shader chain"): each game's Android shader library built at
the merge base of <base> and <head> and at <head>, and its entries compared by the entry hash a phone's delta update keeps an entry by
(dm/gfx/tools/vk_android_delta.py, peanuts-docs/development/android/SHADERS.md#delta-updates). It prints how many entries change per game and in which stage, and writes those
counts (no hashes, no game data) to <work>/reports/<merge base>..<head>.tsv, which `pr_ready.py --impact --vk-work <work>` and
`regress.py impact --vk-work <work>` show. It never refuses a change.

  vk_impact.py <base>..<head> --game <dump folder or .nup> [--game ...] --work <dir> [--every N] [-J N] [--publish]

Each revision is taken from git (git archive of what its shaders step runs: scripts, dm, peanuts/scripts) into <work>/trees/<sha12>, and builds each game as
its scripts/pack_android.py does: the split, then vk_android_build.py through vk_android_win.py with the phone's settings, the profile's selected set when
it has one. Both revisions build into <work>/games/<title ID>/, where the split's package and the build's results are shared while the tools that make them
are the same: a revision that changes no chain file reuses every result. Game files and what is made from them stay in <work>: keep it outside the repository.
  --every N    every Nth shader of the game's set and the pixel shaders paired with them: a sample, faster; the counts are the sample's
  --publish    after a full build, dm/games/<title ID>/vk_delta.tsv of this checkout from <head>'s library (vk_android_build.py --publish-delta, which wants
               <head>'s tools to be this checkout's), with a from row for the merge base's: the run that counts the changes writes the manifest too
Each revision's scripts/pack_android.py runs this file's build steps, so the merge base must have them (0.1.9 and later do).
Needs what the shaders step needs: Python 3.14 (zstd) with lz4, the .NET 10 runtime, and spirv-val (or SPIRV_VAL naming SPIRV-Tools' shared library).
"""
import argparse, collections, hashlib, json, os, re, subprocess, sys, tarfile
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
# what can change a game's library: the translator and the chain's tools (DMSH_CHAIN, DMSH_VK_CHAIN: ios_metal.py is in its files, so it moves every library's
# version), the ABI headers, and the split that makes its package. It holds every file pr_ready.py's chain guardrail counts (test_vk_impact checks it)
CHAIN = re.compile(r'^(dm/gfx/tools/(dmsh_|vk_android_|shader_split)|dm/gfx/nvn/dmsh_|dm/third_party/ryujinx/|dm/tools/(romfs|nup)\.py$|dm/ios/tools/ios_metal\.py$)')
TREE_PARTS = ('scripts', 'dm', 'peanuts/scripts')
REPORT_HEAD = '# vk_impact.py: the Android shader library entries of the games built here, merge base against head (counts only)'


def git(*a, cwd=REPO):
    r = subprocess.run(['git', *a], cwd=cwd, capture_output=True, text=True, encoding='utf-8', errors='replace')
    if r.returncode: raise RuntimeError(f'git {a[0]}: {r.stderr.strip()}')
    return r.stdout


def revs(base, head, cwd=REPO):
    """(merge base, head) as full SHA-1s, as a pull request of <head> against <base> compares them"""
    h = git('rev-parse', '--verify', f'{head}^{{commit}}', cwd=cwd).strip()
    return git('merge-base', base, h, cwd=cwd).strip(), h


def report_path(work, mb, head):
    return Path(work) / 'reports' / f'{mb[:12]}..{head[:12]}.tsv'


# ---- the build of one game at one revision, run in that revision's tree (--in-tree): its own pack_android.py, split and shaders step

def tree(work, sha):
    """<work>/trees/<sha12>: the revision's files its shaders step runs, from git"""
    d = Path(work) / 'trees' / sha[:12]
    if not (d / '.complete').is_file():
        p = subprocess.Popen(['git', 'archive', '--format=tar', sha, *TREE_PARTS], cwd=REPO, stdout=subprocess.PIPE)
        with tarfile.open(fileobj=p.stdout, mode='r|') as t: t.extractall(d, filter='data')
        if p.wait(): raise RuntimeError(f'git archive {sha}: exit code {p.returncode}')
        (d / '.complete').write_text(sha + '\n')
    return d


def package_key(sha, gid):
    """What makes a game's shader package (shader_split.py and what it imports, game.py, and the profile, whose map decides which files the split reads):
    revisions with the same share it"""
    return hashlib.sha256(git('rev-parse', f'{sha}:dm/gfx/tools', f'{sha}:dm/tools', f'{sha}:dm/games/game.py', f'{sha}:dm/games/{gid}').encode()).hexdigest()[:12]


def in_tree(t, game_path, gwork, key, every, jobs, tag):
    """One game's library at the revision of tree t, as its pack_android.py builds it (pack_shaders without copying it into a pack): writes <gwork>/<tag>.json
    {version, lib, manifest}, with a copy of the build's vk_delta.tsv (the entry hash of every shader it built) as <tag>.tsv"""
    sys.path.insert(0, str(t / 'scripts'))
    import pack_android as pa, pack_dump, game
    app, vers, dlc = pack_dump.scan(Path(game_path))
    ver = max(vers, default=0)
    g = game.load(app if isinstance(app, str) else f'{app:016X}')
    exe, romfs = pack_dump.version_part(Path(game_path), vers, ver, 'exefs'), pack_dump.version_part(Path(game_path), vers, ver, 'romfs')
    a = argparse.Namespace(shader_python=None, pack_ver=ver, dlc_count=len(dlc), program=0, J=jobs)
    pkg, cache, swork = gwork / f'pkg-{key}', gwork / f'lib-{key}', gwork / f'work-{key}'
    # the add-ons as split_shaders takes them at this revision: (index, root) pairs since indexed_aoc (#2857), the roots alone before
    aoc = pa.indexed_aoc(dlc, app if isinstance(app, int) else int(app, 16)) if hasattr(pa, 'indexed_aoc') else list(dlc.values())
    if not pkg.is_dir(): pa.split_shaders(a, g, pack_dump.version_dir(Path(game_path), vers, ver), pkg, (romfs, exe), aoc)
    keys = pa.selected_keys(g.dir)
    absent = pa.absent_optional(g, pkg, ver)
    if every > 1:   # a sample of the set the phone builds, without the keys this dump lacks
        with open(g.dir / 'shader_map.tsv', encoding='utf-8') as f:
            every_key = {c[3] for c in (l.rstrip('\n').split('\t', 4) for l in f if l.strip() and not l.startswith(('#', 'package\t'))) if len(c) > 3}
        keys = sorted(set(keys if keys is not None else every_key) - absent)[::every]
    swork.mkdir(parents=True, exist_ok=True)
    env = pa.child_env(DM_GAME=g.id, J=str(jobs), WORK=str(swork))
    env.update(pa.peanuts_env('shaders'))
    env.update(pa.windows_shader_workers(pa.shader_python(None), jobs))   # Windows: the shaders in worker processes, as pack_shaders
    args = []
    if absent: (swork / 'absent.tsv').write_text(''.join(k + '\n' for k in sorted(absent))); env['DMSH_VK_ABSENT_FILE'] = str(swork / 'absent.tsv')
    if keys is not None: (swork / f'{tag}.keys').write_text(''.join(k + '\n' for k in keys)); args = ['@' + str(swork / f'{tag}.keys')]
    r = subprocess.run([pa.shader_python(None), str(pa.VK_BUILD_WIN), '--target', 'vulkan', str(pkg), str(cache), *args], env=env)
    if r.returncode: sys.exit(f'[RED] vk_impact.py: vk_android_build.py exit code {r.returncode} for {g.id} at {t.name}')
    lib = cache / f'v-{pa.vk_chain()}'
    (gwork / f'{tag}.tsv').write_bytes((lib / 'vk_delta.tsv').read_bytes())   # the next revision may write the same v-<V> folder
    (gwork / f'{tag}.json').write_text(json.dumps({'version': pa.vk_chain(), 'lib': str(lib), 'game': g.id}))


# ---- the comparison and the report

def stages_of(map_text):
    """{key: stage} of a profile's shader_map.tsv (columns package, index, stage, key, source)"""
    return {c[3]: c[2] for c in (l.split('\t', 4) for l in map_text.splitlines() if l.strip() and not l.startswith(('#', 'package\t'))) if len(c) > 3}


def compare(old, new, stages):
    """Two builds' manifests (vk_android_delta.parse_manifest: {'hashes': {key: entry hash or '-'}}) → the counts: entries (the head's), changed (built in both,
    another entry, or built at one of the two only), new, gone, failing (built at the base, not at the head) and the changed ones by stage"""
    o, n = old['hashes'], new['hashes']
    both = o.keys() & n.keys()
    changed = sorted(k for k in both if o[k] != n[k])
    return {'entries': len(n), 'changed': len(changed), 'new': len(n.keys() - o.keys()), 'gone': len(o.keys() - n.keys()),
            'failing': sum(1 for k in both if o[k] != '-' and n[k] == '-'), 'stages': dict(sorted(collections.Counter(stages.get(k, '?') for k in changed).items()))}


def write_report(path, mb, head, versions, rows):
    """rows {title ID: (every, counts)} into the report of (mb, head), keeping the rows of other games an earlier run wrote"""
    old = read_report(path)[2] if path.is_file() else {}
    old.update(rows)
    lines = [REPORT_HEAD, f'base\t{mb}\t{versions[0]}', f'head\t{head}\t{versions[1]}']
    for g, (every, c) in sorted(old.items()):
        lines.append('\t'.join(['game', g, str(every)] + [str(c[k]) for k in ('entries', 'changed', 'new', 'gone', 'failing')] + [','.join(f'{s}={v}' for s, v in c['stages'].items())]))
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text('\n'.join(lines) + '\n', encoding='utf-8', newline='\n')


def read_report(path):
    """(base version, head version, {title ID: (every, counts)})"""
    base = head = ''
    rows = {}
    for l in Path(path).read_text(encoding='utf-8').splitlines():
        c = l.split('\t')
        if c[0] == 'base' and len(c) == 3: base = c[2]
        elif c[0] == 'head' and len(c) == 3: head = c[2]
        elif c[0] == 'game' and len(c) == 9:
            rows[c[1]] = (int(c[2]), dict(zip(('entries', 'changed', 'new', 'gone', 'failing'), map(int, c[3:8])), stages={s: int(v) for s, v in (x.split('=') for x in c[8].split(',') if x)}))
    return base, head, rows


def smoke_route(text):
    """'yes' when a smoke.tsv (its text, None without one) is a route regress.py runs, 'phone' when it has only android_ rows (a phone's, device_smoke.py;
    the Mac skips it), else 'no'"""
    keys = [l.split('\t')[0].strip() for l in (text or '').splitlines() if l.strip() and not l.startswith('#')]
    return 'yes' if any(not k.startswith('android_') for k in keys) else 'phone' if keys else 'no'


def impact_lines(work, base, head, paths, cwd=None):
    """The report's lines for pr_ready.py --impact and regress.py impact, [] when no changed path can change a library: a Markdown table of the games measured
    (release or source-built, whether it has a route, the counts), which pasted under the pull request's impact heading is its per-game impact table, then the
    games whose entries change and have a route; or how to measure them. Empty lines keep the table apart in Markdown. cwd: the checkout (None: the current
    folder, as pr_ready.py's own git)"""
    if not any(CHAIN.match(p) for p in paths): return []
    mb, h = revs(base, head, cwd)
    rp = report_path(work, mb, h) if work else None
    if not rp or not rp.is_file():
        return [f'translator entries: not measured. For each game you have: peanuts/scripts/vk_impact.py {mb[:12]}..{h[:12]} --game <dump folder or .nup> --work <dir> '
                '--every 25 (a sample; without --every, the whole library), then add --vk-work <dir> here (CONTRIBUTING.md, "The shader chain")']
    vb, vh, rows = read_report(rp)
    show = lambda p: subprocess.run(['git', 'show', f'{h}:{p}'], cwd=cwd, capture_output=True, text=True, encoding='utf-8', errors='replace')
    release = set(show('peanuts/release-titles.txt').stdout.split())
    routes = []
    changed = sum(1 for _, c in rows.values() if c['changed'] or c['failing'])
    out = [f'shader impact of the translator (vk_impact.py, library v-{vb} against v-{vh}): {changed} of {len(rows)} local game(s) change', '',
           '| game | title ID | kind | route | entries changed | stages | new | gone | no longer built | sample |', '|---|---|---|---|---|---|---|---|---|---|']
    for g, (every, c) in sorted(rows.items()):
        name = next((l.split('\t')[1] for l in show(f'dm/games/{g}/game.tsv').stdout.splitlines() if l.startswith('name\t') and '\t' in l), g)
        st = show(f'dm/games/{g}/smoke.tsv')
        kind = smoke_route(st.stdout if st.returncode == 0 else None)
        route = kind == 'yes'
        if route and (c['changed'] or c['failing']): routes.append(g)
        cells = [name.replace('|', '\\|'), g, 'release' if g in release else 'source-built', kind, f'{c["changed"]} of {c["entries"]}',
                 ', '.join(f'{s} {v}' for s, v in c['stages'].items()) or '-', c['new'], c['gone'], c['failing'], f'every {every}th' if every > 1 else 'all']
        out.append('| ' + ' | '.join(map(str, cells)) + ' |')
    if routes: out += ['', f'run their routes: {", ".join(routes)} (dm/games/<id>/smoke.tsv; scripts/regress.py check --games {",".join(routes)})']
    return out


def main(argv):
    if argv[:1] == ['--in-tree']:
        t, game_path, gwork, key, every, jobs, tag = argv[1:8]
        return in_tree(Path(t), game_path, Path(gwork), key, int(every), int(jobs), tag)
    ap = argparse.ArgumentParser(prog='vk_impact.py', description=__doc__.split('\n\n')[0])
    ap.add_argument('range', help='<base>..<head> (head default HEAD)')
    ap.add_argument('--game', action='append', required=True, help='a dump folder or .nup of a game with a profile')
    ap.add_argument('--work', required=True, help='where the trees, packages, libraries and reports go (outside the repository)')
    ap.add_argument('--every', type=int, default=1, help='build every Nth shader only (a sample)')
    ap.add_argument('-J', type=int, default=8, help='shaders translated at once')
    ap.add_argument('--publish', action='store_true', help='write each game\'s vk_delta.tsv into this checkout from the head\'s library')
    a = ap.parse_args(argv)
    if a.publish and a.every > 1: ap.error('--publish needs a full build (no --every): a manifest holds every shader the phone builds')
    work = Path(a.work).resolve()
    if work == REPO or REPO in work.parents: ap.error('--work must be outside the repository: it holds what is made from your games')
    base, _, head = a.range.partition('..')
    mb, h = revs(base, head or 'HEAD')
    sys.path.insert(0, str(REPO / 'scripts')); sys.path.insert(0, str(REPO / 'dm/gfx/tools'))
    import pack_dump, vk_android_delta as delta
    trees = {mb: tree(work, mb), h: tree(work, h)}
    rows, versions = {}, ['', '']
    for gp in a.game:
        app = pack_dump.scan(Path(gp))[0]
        gid = app if isinstance(app, str) else f'{app:016X}'
        gwork = work / 'games' / gid
        gwork.mkdir(parents=True, exist_ok=True)
        info = []
        for i, sha in enumerate((mb, h)):
            tag = f'{sha[:12]}-{a.every}'
            print(f'vk_impact: {gid} at {sha[:12]}', flush=True)
            r = subprocess.run([sys.executable, __file__, '--in-tree', str(trees[sha]), gp, str(gwork), package_key(sha, gid), str(a.every), str(a.J), tag])
            if r.returncode: return r.returncode
            info.append(json.loads((gwork / f'{tag}.json').read_text()))
            versions[i] = info[-1]['version']
        old, new = (delta.parse_manifest((gwork / f'{sha[:12]}-{a.every}.tsv').read_text()) for sha in (mb, h))
        rows[gid] = (a.every, compare(old, new, stages_of((trees[h] / 'dm/games' / gid / 'shader_map.tsv').read_text(encoding='utf-8'))))
        c = rows[gid][1]
        print(f'vk_impact: {gid}: {c["changed"]} of {c["entries"]} entries change {c["stages"]}, {c["new"]} new, {c["gone"]} gone, {c["failing"]} no longer built', flush=True)
        if a.publish:
            older = [info[0]['lib']] if info[0]['version'] != info[1]['version'] else []
            r = subprocess.run([sys.executable, str(REPO / 'dm/gfx/tools/vk_android_win.py'), '--publish-delta', info[1]['lib'], *older], env=dict(os.environ, DM_GAME=gid))   # LF on Windows too
            if r.returncode: return r.returncode
    rp = report_path(work, mb, h)
    write_report(rp, mb, h, versions, rows)
    print(f'vk_impact: {rp} (pr_ready.py --impact --vk-work {work})')
    return 0


if __name__ == '__main__':
    try: sys.exit(main(sys.argv[1:]))
    except RuntimeError as e: sys.exit(f'[RED] vk_impact.py: {e}')   # git's own message (a revision without the game's profile, say), not a traceback
