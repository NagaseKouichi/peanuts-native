#!/usr/bin/env python3
"""The docs style on what a branch adds (peanuts-docs/STYLE.md, "How a page is written"): no em dash, en dash or bullet character added under
peanuts-docs/. A hunk is held to it when it adds more of one than it removes, so a link fixed on a line that already has a dash passes, and a moved
page is compared with its old place (renames are followed across the whole tree). Pages a script writes are left out: change their source. A middle
dot is allowed, the app's own labels have it.

    python3 peanuts/scripts/docs_style.py <base ref> [<head>]     exit 1 with one line per fault

pr_checks.sh passes the merge-base; pr_ready.py calls faults()."""
import re
import subprocess
import sys

CHARS = {chr(0x2014): 'an em dash', chr(0x2013): 'an en dash', chr(0x2022): 'a bullet'}   # spelled out: this file stays clean
DOCS = 'peanuts-docs/'
GENERATED = {'peanuts-docs/agents/symptoms.md', 'peanuts-docs/agents/game-patches.md', 'peanuts-docs/project/CONTRIBUTORS.md',
             'peanuts-docs/reference/nxnative.md'}   # written by docs_symptoms.py, docs_patches.py, credits.py, docs_gallery.py
HUNK = re.compile(r'^@@ -\d+(?:,\d+)? \+(\d+)(?:,\d+)? @@')


def hunks(diff):
    """[(path, [(new line number, added text)], [removed text])] for each hunk of a unified diff with no context"""
    out, path = [], None
    for line in diff.split('\n'):
        if line.startswith('+++ '):
            path = line[6:] if line.startswith('+++ b/') else None
        elif line.startswith('diff --git'):
            path = None
        elif (m := HUNK.match(line)):
            out.append((path, [], []))
            n = int(m.group(1))
        elif out and line.startswith('+') and not line.startswith('+++'):
            out[-1][1].append((n, line[1:])); n += 1
        elif out and line.startswith('-') and not line.startswith('---'):
            out[-1][2].append(line[1:])
    return out


def faults(base, head='HEAD', cwd=None):
    """['<path>:<line>: <what> ...'] for the dashes and bullets <head> adds to peanuts-docs over <base>"""
    diff = subprocess.run(['git', 'diff', '-B', '-M', '--unified=0', '--no-color', '--no-ext-diff', '--diff-filter=AMR', f'{base}..{head}'],
                          cwd=cwd, capture_output=True, check=True).stdout.decode('utf-8', 'replace')
    found = []
    for path, added, removed in hunks(diff):
        if not path or not path.startswith(DOCS) or not path.endswith('.md') or path in GENERATED: continue
        for ch, name in CHARS.items():
            if sum(t.count(ch) for _, t in added) > sum(t.count(ch) for t in removed):
                n = next(n for n, t in added if ch in t)
                found.append(f'{path}:{n}: {name} added (use a colon, a comma or a new sentence)')
    return found


def main(argv):
    if len(argv) not in (2, 3):
        sys.exit(__doc__)
    bad = faults(*argv[1:])
    for b in bad:
        print(b)
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
