#!/usr/bin/env python3
"""How deep each game reaches into shared code (peanuts-docs/project/ARCHITECTURE.md). Prints a summary; --tsv prints one row per game.

Levels (the deepest one a game hits):
  L0  data only: identity, memory, build data, enhancements, the rewriter's patch tables as data (dm/games/<id>/patches.tsv)
  L1  a core-gap key (docs_patches.py ledger: now 'game', goal 'host') or a DM_* option row that is not a player choice (OPTION_LEDGER: repair, or no entry)
  L2  code in the profile (dm/games/<id>/patches.py)
  L3  named in shared decision code (peanuts/scripts/check_game_ids.py)
The numbers only move one way as the modular work lands; CI prints them on every pull request (non-blocking).
It also counts the repair rows (docs_patches.py OPTION_LEDGER, PATCH_LEDGER: target 0, not enforced yet), and apart from them the compat rows (patches of the
game's own defects, which no host work retires), and exits 1 when a row is not classified (peanuts/tests/test_game_ids.py fails then too).
"""
import argparse
import sys
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'peanuts/scripts'))
sys.path.insert(0, str(ROOT / 'dm/tools'))
import check_game_ids  # noqa: E402


def core_gap_keys():
    import docs_patches
    return sorted(k for k, _, b in docs_patches.SWITCH_BINDING if b.get('goal') == 'host' and b.get('now') == 'game')


# Each profile row that sets a DM_ switch, and each entry of a profile code's BINDING, is classified in docs_patches.py's ledgers (OPTION_LEDGER, PATCH_LEDGER): choice or enhancement,
# or repair, which works around a core problem and is to become host, translator or rewriter work, or (a patch only) compat, which works around the game's own defect and no core work
# retires (peanuts-docs/project/ARCHITECTURE.md, P2 and "Profile code")
def ledger(root=ROOT):
    """{'options': {title ID: [classes]}, 'patches': {title ID: [classes]}, 'unclassified': [errors]}, None for a row without an entry"""
    import docs_patches
    os_, ps = docs_patches.ledger_rows(root)
    out = {'options': {}, 'patches': {}, 'unclassified': docs_patches.ledger_errors(root)}
    for k, rows in (('options', os_), ('patches', ps)):
        for t, _, e in rows: out[k].setdefault(t.upper(), []).append(e['class'] if e else None)
    return out


def profile(root, tid):
    keys, options = set(), []
    for l in (root / 'dm/games' / tid / 'game.tsv').read_text(encoding='utf-8', errors='replace').splitlines():
        if not l.strip() or l.startswith('#'): continue
        p = l.split('\t')
        keys.add(p[0])
        if p[0] == 'option' and len(p) > 1 and p[1].startswith('DM_'): options.append(p[1])
    return keys, options


def levels(root=ROOT):
    gap = set(core_gap_keys())
    named = {}
    for p, _, ident, kind, _ in check_game_ids.findings(root):
        tid = ident if kind == 'title' else kind.split()[-1]
        named.setdefault(tid.upper(), set()).add(p)
    release = {l.strip() for l in (root / 'peanuts/release-titles.txt').read_text(encoding='utf-8').splitlines()
               if len(l.strip()) == 16 and not l.startswith('#')}
    led = ledger(root)
    rows = []
    for d in sorted((root / 'dm/games').glob('*/game.tsv')):
        tid = d.parent.name.upper()
        keys, options = profile(root, d.parent.name)
        gaps = sorted(keys & gap)
        code, data = (d.parent / 'patches.py').is_file(), (d.parent / 'patches.tsv').is_file()   # profile code; the patch tables as data
        pc, oc = led['patches'].get(tid, []), led['options'].get(tid, [])
        lvl = 3 if tid in named else 2 if code else 1 if gaps or oc.count('repair') or oc.count(None) else 0   # a choice option row is an enhancement (P2): L0
        rows.append({'tid': tid, 'release': tid in release, 'level': lvl, 'core_gap': gaps, 'options': options,
                     'patches': code, 'patch_data': data, 'repair_rows': pc.count('repair'), 'enhance_rows': pc.count('enhance'), 'compat_rows': pc.count('compat'),
                     'option_repairs': oc.count('repair'), 'option_choices': oc.count('choice'), 'unclassified': pc.count(None) + oc.count(None), 'named_in': sorted(named.get(tid, ()))})
    return rows, led['unclassified']


def main(argv):
    ap = argparse.ArgumentParser(prog='game_levels.py', description=__doc__.split('\n')[0])
    ap.add_argument('--tsv', action='store_true', help='one row per game')
    a = ap.parse_args(argv[1:])
    rows, unclassified = levels()
    if a.tsv:
        print('title_id\trelease\tlevel\tcore_gap_keys\toptions\tpatches_py\tpatches_tsv\trepair_rows\tnamed_in\toption_repairs')
        for r in rows:
            print('\t'.join([r['tid'], 'yes' if r['release'] else '', f"L{r['level']}", ','.join(r['core_gap']), ','.join(r['options']),
                             'yes' if r['patches'] else '', 'yes' if r['patch_data'] else '', str(r['repair_rows']), ','.join(r['named_in']), str(r['option_repairs'])]))
        return 1 if unclassified else 0
    for label, sel in (('release list', [r for r in rows if r['release']]), ('all profiles', rows)):
        c = Counter(r['level'] for r in sel)
        print(f'{label}: {len(sel)} games, L0 {c[0]}, L1 {c[1]}, L2 {c[2]}, L3 {c[3]}')
    used = Counter(k for r in rows for k in r['core_gap'])
    print(f'core-gap keys in use: {len(used)} ({", ".join(f"{k} {n}" for k, n in used.most_common())})')
    print(f'game IDs in shared code: {sum(1 for r in rows if r["named_in"])} games')
    for label, sel in (('profile code (patches.py)', [r for r in rows if r['patches']]), ('patch data only (patches.tsv)', [r for r in rows if r['patch_data'] and not r['patches']])):
        print(f'{label}: {len(sel)} games ({sum(1 for r in sel if r["release"])} on the release list), {sum(r["repair_rows"] for r in sel)} repair rows in '
              f'{sum(1 for r in sel if r["repair_rows"])} games, {sum(r["enhance_rows"] for r in sel)} enhancement rows, {sum(r["compat_rows"] for r in sel)} compat rows (repairs are to become rewriter or host work)')
    print(f'option rows: {sum(r["option_repairs"] for r in rows)} repair rows in {sum(1 for r in rows if r["option_repairs"])} games, '
          f'{sum(r["option_choices"] for r in rows)} player choice rows (repairs are to become host or translator work)')
    print(f'repair rows in profiles: {sum(r["repair_rows"] + r["option_repairs"] for r in rows)} (target 0; counted, not enforced yet)')
    print(f'compat rows in profiles: {sum(r["compat_rows"] for r in rows)} in {sum(1 for r in rows if r["compat_rows"])} games (the game\'s own defects: no core work retires them; not counted as repairs)')
    for e in unclassified: print(f'unclassified: {e}')
    print(f'unclassified rows: {len(unclassified)} (dm/tools/docs_patches.py OPTION_LEDGER and PATCH_LEDGER; each row must be choice/enhance, compat (a patch) or repair)')
    return 1 if unclassified else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
