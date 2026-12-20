#!/usr/bin/env python3
"""The README's features and credits (README.md and peanuts-docs/project/README.github.md) and the whole list in peanuts-docs/project/CONTRIBUTORS.md, written from:

- peanuts/contributors.tsv: one row for each thing a contributor made (login, area, feature, text, pull requests), the people in the
  order they are listed in. A row with a feature is also a row of the features table. Pull requests only where they matter. A row whose
  area is Role gives a person's role in its text, written beside the name as "@login | role";
- peanuts/games.json (peanuts/scripts/games_catalog.py): the games each contributor brought.

    python3 peanuts/scripts/credits.py            # write the parts between the markers of both READMEs, and CONTRIBUTORS.md
    python3 peanuts/scripts/credits.py --check    # exit 1 if one of them differs from what this script writes

To add someone, or something: a row in peanuts/contributors.tsv, then run this. A game needs no row, its contributor is in peanuts/games.tsv.

Developed by @davdxpx.
"""
from pathlib import Path
import json
import sys

ROOT = Path(__file__).resolve().parents[2]
SOURCE = 'peanuts/contributors.tsv'
READMES = ('README.md', 'peanuts-docs/project/README.github.md')
LIST = 'peanuts-docs/project/CONTRIBUTORS.md'   # everyone and everything, nothing folded
MAIN = ('intermission88', 'davdxpx', 'tapionallanaire', 'g0giberry')   # shown; everyone else is in the folded part
OPEN = MAIN[:3]   # written out in the README, as on 2026-12-01; everyone else folded on their own
ROLE = 'Role'   # the area of a row that names a person's role, not something they made
FROM = 'written by peanuts/scripts/credits.py from peanuts/contributors.tsv. Edit that file, not this part -->'
PARTS = {name: (f'<!-- PEANUTS begin: the {name}, {FROM}', f'<!-- PEANUTS end: the {name} -->') for name in ('features', 'contributors')}


def rows(root=ROOT):
    """peanuts/contributors.tsv as (login, area, feature, text, pull requests), in the file's order"""
    out = []
    for n, ln in enumerate((root / SOURCE).read_text(encoding='utf-8').splitlines(), 1):
        if not ln.strip() or ln.startswith('#'):
            continue
        cells = [c.strip() for c in (ln.split('\t') + [''] * 5)[:5]]
        if not cells[0] or not cells[1]:
            raise ValueError(f'{SOURCE}:{n}: a row needs a login and an area')
        out.append(tuple(cells))
    return out


def games(root=ROOT):
    """{login: [game]}, from the catalog, by name"""
    out = {}
    for g in json.loads((root / 'peanuts/games.json').read_text(encoding='utf-8'))['games']:
        for login in g['contributors']:
            out.setdefault(login, []).append(g['name'])
    return {k: sorted(v, key=str.casefold) for k, v in out.items()}


def person(login):
    return f'[{login}](https://github.com/{login})'


def features(root=ROOT):
    lines = ['| Feature | What it is | Made by | Pull requests |', '|---|---|---|---|']
    for login, _, feature, text, prs in sorted((r for r in rows(root) if r[2]), key=lambda r: r[2].casefold()):
        lines.append(f'| {feature} | {text} | {person(login)} | {prs} |')
    return '\n'.join(lines)


def contributors(root=ROOT, fold=True):
    brought, made, role = games(root), {}, {}
    for login, area, feature, text, prs in rows(root):
        if area == ROLE:
            role[login] = text
            made.setdefault(login, [])
        else:
            made.setdefault(login, []).append((area, feature, text, prs))
    lost = sorted(set(brought) - set(made))
    if lost:
        raise ValueError(f'{SOURCE}: no row for {", ".join(lost)}, who brought a game')

    def block(login):
        folded = fold and login not in OPEN
        if folded:   # README: one folded entry per person, the name on the summary line and the link inside (a link in a summary would open on a tap)
            name = f'<b>@{login}</b> | {role[login]}' if login in role else f'<b>{login}</b>'
            lines = [f'<details>\n<summary>{name}</summary>', '', f'[github.com/{login}](https://github.com/{login})', '']
        else:
            name = f'[@{login}](https://github.com/{login}) | {role[login]}' if login in role else person(login)
            lines = [f'#### {name}', '']
        if login in brought:
            lines.append(f'- **Brought to Peanuts Native:** {", ".join(brought[login])}')
        for area, feature, text, prs in made[login]:
            if text:
                lines.append(f'- **{feature or area}:** {text}' + (f' ({prs})' if prs else ''))
        if folded:
            lines += ['', '</details>']
        return '\n'.join(lines)

    others = [p for p in made if p not in MAIN]
    parts = [block(p) for p in MAIN if p in made] + [block(p) for p in others]
    return '\n\n'.join(parts)


def readme(text, root=ROOT):
    """text with the parts between the markers written anew; ValueError when a marker is missing"""
    for name, write in (('features', features), ('contributors', contributors)):
        begin, end = PARTS[name]
        if text.count(begin) != 1 or text.count(end) != 1 or text.index(begin) > text.index(end):
            raise ValueError(f'the markers of the {name} are missing')
        text = f'{text[:text.index(begin)]}{begin}\n\n{write(root)}\n\n{text[text.index(end):]}'
    return text


def document(root=ROOT):
    """CONTRIBUTORS.md, whole"""
    return f"""# Contributors

<!-- Written by peanuts/scripts/credits.py from peanuts/contributors.tsv and the game catalog. To add someone, or something: a row in
contributors.tsv, then run the script. A game needs no row, its contributor is in peanuts/games.tsv. -->

Everyone who brought code, games and tools to Peanuts Native, with what they made. The README has the same list under
[Credits](../../README.md#credits-and-license). What they made is also listed [by feature](#features).

## People

{contributors(root, fold=False).replace('#### ', '### ')}

## Features

{features(root)}
"""


def main(argv, root=ROOT):
    stale = []
    for name in (*READMES, LIST):
        path = root / name
        now = path.read_text(encoding='utf-8')
        want = document(root) if name == LIST else readme(now, root)
        if want != now:
            stale.append(name)
            if '--check' not in argv:
                path.write_text(want, encoding='utf-8', newline='\n')
    for n in stale:
        print(f'{n} is out of date (run python3 peanuts/scripts/credits.py)' if '--check' in argv else f'{n} written')
    return 1 if stale and '--check' in argv else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
