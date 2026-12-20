#!/usr/bin/env python3
"""The non-blocking impact analysis of a pull request (pr_ready.py --impact prints it, and its full report): which shared code it touches, how many game
profiles that reaches and how many of those have a smoke route, one game to regression-check, a shortlist of up to 4 games to run, and the translator entries
of the games peanuts/scripts/vk_impact.py measured (or how to measure them). It never refuses a change.

  pr_impact.py [--base <ref>] [--vk-work <dir>] [--json] [<head>]

--base     the branch the PR targets (default: upstream/dev, else origin/dev, else dev)
--vk-work  the --work folder of vk_impact.py: its translator entries go into the report
--json     the same analysis as JSON, for a script
A smoke route is a dm/games/<id>/smoke.tsv that scripts/regress.py runs: one with only android_ rows is a phone's (device_smoke.py), not a route (vk_impact.py).
Exit 0, or 2 on a usage or git error.
"""
import argparse
import json
import os
import re
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import pr_ready as pr   # noqa: E402  its git helpers and path rules (pr_ready.py registers itself under this name before it imports this file)
import vk_impact   # noqa: E402

SHORTLIST = 4
# Shared-code subsystem matchers for non-blocking impact analysis: (path pattern, area label, profile predicate on (keys, text_lower))
IMPACT_RULES = [
    (re.compile(r'(uepak|ue_cvar|ue_region|hle_uemalloc|hle_uecvar)'), 'Unreal Engine games',
     lambda k, t: 'unreal' in t or '.pak' in t or 'ue_fps_cvar' in k or 'ue_texture_pool' in k),
    (re.compile(r'unityfs'), 'Unity games',
     lambda k, t: 'unity' in t or '.assets' in t or '.bundle' in t),
    (re.compile(r'(hle_movie|movie_avc|hle_codec|hle_audio)'), 'games with video/audio playback',
     lambda k, t: bool(k & {'avc_low_latency'}) or any(w in t for w in ('movie', '.mp4', '.webm', '.usm'))),
    (re.compile(r'(hle_fpslock|fpslocker)'), 'games with frame-rate controls',
     lambda k, t: bool(k & {'fps_limit', 'fps_target', 'fps_modes', 'fpslocker', 'fps_plan', 'fps_memory', 'fps_decouple', 'fps_steps'})),
    (re.compile(r'(dm/gfx/gl/|hle_gl|egl)'), 'OpenGL / EGL games',
     lambda k, t: 'opengl' in t or 'glsl' in t),
    (re.compile(r'dm/gfx/vk/'), 'Vulkan guest-layer games',
     lambda k, t: 'vulkan' in t or 'no nvn' in t),
    (re.compile(r'hle_cheats'), 'games with cheats', lambda k, t: 'cheats' in k),
    (re.compile(r'aspect_plan'), 'games with aspect_plan', lambda k, t: 'aspect_plan' in k),
    (re.compile(r'vka_soft'), 'games with soft textures', lambda k, t: 'tex_soft' in k),
    (re.compile(r'vka_dlss'), 'games with DLSS stand-in', lambda k, t: 'dlss_standin' in k),
    (re.compile(r'dm/peanuts/import'), 'every game import (base + update)', lambda k, t: t.count('\nbuild\t') >= 2),
    (re.compile(r'(shader_split|dmsh_|vk_android_|dm/third_party/)'), 'every NVN game shader split/translation',
     lambda k, t: 'no nvn' not in t),
    (re.compile(r'(dm/gfx/vk_android/|dm/gfx/nvn/)'), 'every NVN game on the Vulkan replay',
     lambda k, t: 'no nvn' not in t),
]


def blobs(rev, paths):
    """{path: text, None when <rev> has no such file} in one git cat-file --batch"""
    raw = subprocess.run(['git', 'cat-file', '--batch'], input=''.join(f'{rev}:{p}\n' for p in paths).encode(), capture_output=True).stdout
    out, pos = {}, 0
    for p in paths:
        nl = raw.find(b'\n', pos)
        if nl < 0: break
        hdr = raw[pos:nl].decode('utf-8', 'replace').split()
        pos = nl + 1
        if len(hdr) < 3 or hdr[1] != 'blob': out[p] = None; continue
        sz = int(hdr[2])
        out[p] = raw[pos:pos + sz].decode('utf-8', 'replace')
        pos += sz + 1
    return out


def load_profiles(rev):
    """[(tid, name, keys, text_lower, is_release, route)] of every dm/games/<id>/game.tsv at <rev>, release titles first; route is vk_impact.smoke_route of
    its smoke.tsv (yes, phone or no)"""
    rel = []
    if pr.blob_exists(rev, 'peanuts/release-titles.txt'):
        rel = [l.strip() for l in pr.git('show', f'{rev}:peanuts/release-titles.txt').splitlines() if l.strip() and not l.startswith('#')]
    rank = {tid: i for i, tid in enumerate(rel)}
    if not pr.blob_exists(rev, 'dm/games'): return []
    names = pr.git('ls-tree', '--name-only', rev, 'dm/games/').splitlines()
    tids = sorted(p.split('/')[-1] for p in names if re.fullmatch(r'dm/games/[0-9A-Fa-f]{16}', p))
    if not tids: return []
    texts = blobs(rev, [f'dm/games/{t}/{f}' for t in tids for f in ('game.tsv', 'smoke.tsv')])
    out = []
    for tid in tids:
        text = texts.get(f'dm/games/{tid}/game.tsv')
        if text is None: continue
        keys, gname = set(), tid
        for l in text.splitlines():
            if not l.strip() or l.lstrip().startswith('#'): continue
            cols = l.split('\t')
            k = cols[0].strip()
            keys.add(k)
            if k == 'name' and len(cols) > 1 and cols[1].strip(): gname = cols[1].strip()
        out.append((tid, gname, keys, '\n' + text.lower(), tid in rank, vk_impact.smoke_route(texts.get(f'dm/games/{tid}/smoke.tsv')), rank.get(tid, 10**9)))
    out.sort(key=lambda r: (r[6], r[0]))
    return [r[:6] for r in out]


def analyze(base, head, vk_work=None):
    """The impact analysis as a dict (pr_impact.py --json): the shared code touched and its areas, the chain files (vk_impact.CHAIN), the affected profiles
    counted (release, source-built, with a smoke route), 1 game to regression-check, a shortlist of up to SHORTLIST games, and vk_impact.py's lines"""
    status = dict(reversed(l.split('\t', 1)) for l in pr.git('diff', '--no-renames', '--name-status', f'{base}...{head}').splitlines())
    paths = [p for p, st in status.items() if st != 'D']
    data = {'base': base, 'head': head, 'shared': [], 'areas': [], 'chain': [p for p in paths if vk_impact.CHAIN.match(p)], 'profiles': None,
            'suggested': None, 'shortlist': [],
            # every changed path: the split's dm/tools/romfs.py or ios_metal.py is not every-game code
            'shader_impact': vk_impact.impact_lines(vk_work, base, head, paths)}
    shared = sorted(p for p in paths if pr.EVERY_GAME.match(p) and not pr.TESTS.search(p))
    if not shared: return data
    own = {pr.PROFILE.match(p).group(1) for p in paths if pr.PROFILE.match(p)}
    all_profs = load_profiles(head)
    areas, affected, narrowest = [], {}, None
    for p in shared:
        rule = next((r for r in IMPACT_RULES if r[0].search(p)), None)
        label = rule[1] if rule else 'every game'
        if label not in areas: areas.append(label)
        if all_profs:
            matched = [prof for prof in all_profs if rule[2](prof[2], prof[3])] if rule else list(all_profs)
            if not matched: matched = list(all_profs)
            for prof in matched: affected[prof[0]] = prof
            if narrowest is None or len(matched) < len(narrowest): narrowest = matched
    data.update(shared=shared, areas=areas)
    if not all_profs: return data
    rel_n = sum(1 for prof in affected.values() if prof[4])
    data['profiles'] = {'release': rel_n, 'source_built': len(affected) - rel_n, 'total': len(affected),
                        'with_route': sum(1 for prof in affected.values() if prof[5] == 'yes')}
    pool = narrowest or list(affected.values())
    cand = (next((prof for prof in pool if prof[4] and prof[0] not in own), None)
            or next((prof for prof in pool if prof[0] not in own), None)
            or next((prof for prof in pool if prof[4]), None)
            or pool[0])
    game = lambda prof: {'tid': prof[0], 'name': prof[1], 'kind': 'release' if prof[4] else 'source-built', 'route': prof[5]}
    data['suggested'] = game(cand)
    # the suggested game first, then: not the PR's own game, a smoke route, a release game, one the narrowest rule reaches (affected keeps release order)
    near = {prof[0] for prof in pool}
    rest = sorted((prof for prof in affected.values() if prof[0] != cand[0]),
                  key=lambda prof: (prof[0] in own, prof[5] != 'yes', not prof[4], prof[0] not in near))
    data['shortlist'] = [game(prof) for prof in [cand, *rest][:SHORTLIST]]
    return data


def lines(data):
    """The report's lines, [] when no shared code and no chain file is touched"""
    shared, vk = data['shared'], data['shader_impact']
    if not shared: return vk
    out = [f'touched shared code ({len(shared)} file(s)): {", ".join(shared[:5])}{", ..." if len(shared) > 5 else ""} ({"; ".join(data["areas"])})']
    n = data['profiles']
    if n:
        out.append(f'affected profiles: {n["release"]} release, {n["source_built"]} source-built ({n["total"]} total), {n["with_route"]} with a smoke route')
        s = data['suggested']
        out.append(f'suggested regression check (1 game): {s["name"]} ({s["tid"]})')
        route = {'yes': 'smoke route', 'phone': 'phone route only', 'no': 'no smoke route'}
        out.append(f'smoke shortlist ({len(data["shortlist"])} of up to {SHORTLIST}): '
                   + ', '.join(f'{g["name"]} ({g["tid"]}, {g["kind"]}, {route[g["route"]]})' for g in data['shortlist']))
    else:
        out.append('suggested regression check (1 game): pick 1 unaffected release game that exercises the changed path')
    out.append('follow your changes through that game (or another affected release game you have on hand) and post the regression findings in the PR'
               ' (code path exercised, what you ran, and whether anything changed)')
    return out + vk


def impact_lines(base, head, vk_work=None):
    """pr_ready.py's impact section"""
    return lines(analyze(base, head, vk_work))


def main(argv):
    ap = argparse.ArgumentParser(prog='pr_impact.py', description=__doc__.split('\n\n')[0])
    ap.add_argument('--base', help='the branch the PR targets (default: upstream/dev, else origin/dev, else dev)')
    ap.add_argument('--vk-work', help='the --work folder of peanuts/scripts/vk_impact.py: its translator entries go into the report')
    ap.add_argument('--json', action='store_true', help='print the analysis as JSON')
    ap.add_argument('head', nargs='?', default='HEAD')
    try: args = ap.parse_args(argv)
    except SystemExit as e: return 2 if e.code else 0
    try:
        base = args.base or pr.default_base()
        data = analyze(base, args.head, args.vk_work)
    except RuntimeError as e:
        print(f'pr_impact: {e}', file=sys.stderr); return 2
    if args.json:
        print(json.dumps(data, indent=2)); return 0
    out = lines(data)
    if not out: print(f'impact analysis: no shared code touched ({args.head} against {base})')
    else:
        print('impact analysis (non-blocking):')
        for l in out: print('  ' + l)
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
