#!/usr/bin/env python3
"""Shared code must not name a game (peanuts-docs/project/ARCHITECTURE.md, rule P5).

Finds game title IDs (16 hex digits, 0100... or 0400..., system titles left out) and game build IDs (the main= build of
any dm/games/<title ID>/game.tsv) in shared decision code: dm/host, dm/gfx, dm/tools, dm/peanuts, scripts,
peanuts/scripts and the app's main sources. Tests, vendored code, comments and docs are not shared decision code.
Lines already present on dev are listed in peanuts/game-ids-allowlist.tsv; the list only shrinks.

  check_game_ids.py              every finding in the tree, allowlisted ones marked
  check_game_ids.py --new        only findings not in the allowlist (exit 1 when there is one)
  check_game_ids.py --paths A B  only these files (pr_ready passes the files a pull request changes)
  check_game_ids.py --write-allowlist   rewrite the allowlist from the tree (maintainer only)
"""
import argparse
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
ALLOWLIST = 'peanuts/game-ids-allowlist.tsv'
SHARED = re.compile(r'^(dm/(host|gfx|tools|peanuts)/|scripts/|peanuts/scripts/|android/app/src/main/)')
NOT_SHARED = re.compile(r'(^|/)(tests?|fuzz|third_party|rewriter_equiv)/|(^|/)test_[^/]*$|Test\.(java|kt)$|_test\.(c|cc|cpp)$'
                        r'|^dm/games/|^dm/(ios|mac)/|\.(m|mm|metal)$'
                        r'|^dm/tools/docs_patches\.py$')   # docs_patches.py: the ledger's prose cites builds it documents
CODE = re.compile(r'\.(c|h|cc|cpp|hpp|py|java|kt|sh|gradle|cmake)$|(^|/)CMakeLists\.txt$')
TITLE = re.compile(r'(?<![0-9A-Fa-f])0[14]00[0-9A-Fa-f]{12}(?![0-9A-Fa-f])')
SYSTEM = re.compile(r'(?i)^01000000000[0-9a-f]{5}$')   # firmware and system titles: not games
BUILD_ROW = re.compile(r'\bmain=([0-9a-f]{32})\b')
HASH_TOKEN = re.compile(r'(?<![0-9a-f])[0-9a-f]{16,32}(?![0-9a-f])')


HASH_LANGS = ('.py', '.sh', '.cmake', 'CMakeLists.txt')   # '#' starts a comment; everything else here is C-like (// and /* */)


class Stripper:
    """Removes comments from one file's lines, keeping string contents (game IDs usually sit in strings). Tracks block comments and
    Python triple-quoted docstrings across lines; for the added lines of a diff (not contiguous) it is approximate"""
    def __init__(self, path):
        self.hash = path.endswith(HASH_LANGS)
        self.block = None   # '*/' inside a C block comment, or the triple quote inside a Python docstring

    def code(self, line):
        out, i, n, quote = [], 0, len(line), None
        while i < n:
            if self.block:
                j = line.find(self.block, i)
                if j < 0: return ''.join(out)
                i, self.block = j + len(self.block), None
                continue
            c = line[i]
            if quote:
                out.append(c)
                if c == '\\' and i + 1 < n: out.append(line[i + 1]); i += 2; continue
                if c == quote: quote = None
                i += 1; continue
            if self.hash:
                if line.startswith(('"""', "'''"), i):
                    t = line[i:i + 3]; j = line.find(t, i + 3)
                    if j < 0: self.block = t; return ''.join(out)
                    i = j + 3; continue   # a one-line docstring or triple-quoted string: treated as a comment
                if c == '#': break
            else:
                if line.startswith('//', i): break
                if line.startswith('/*', i): self.block = '*/'; i += 2; continue
            if c in '"\'': quote = c
            out.append(c); i += 1
        return ''.join(out)


def strip_comment(path, line):
    """The code part of one line on its own (no block state)"""
    return Stripper(path).code(line)


def build_ids(root):
    ids = {}
    for f in sorted((root / 'dm/games').glob('*/game.tsv')):
        tid = f.parent.name.upper()
        for l in f.read_text(encoding='utf-8', errors='replace').splitlines():
            if l.startswith('build\t'):
                for b in BUILD_ROW.findall(l): ids[b] = tid
    return ids


def shared_files(root, paths=None):
    if paths is None:
        import subprocess
        paths = subprocess.run(['git', 'ls-files'], cwd=root, capture_output=True, text=True, check=True).stdout.splitlines()
    return [p for p in paths if is_shared(p) and (root / p).is_file()]


def is_shared(p):
    return bool(SHARED.match(p) and not NOT_SHARED.search(p) and CODE.search(p))


def ids_in(p, numbered, builds):
    """(path, line, id, kind, code) for each game ID in the code part of the given (line number, text) pairs of shared file p"""
    out, strip = [], Stripper(p)
    for n, line in numbered:
        code = strip.code(line)
        if not code.strip(): continue
        for t in TITLE.findall(code):
            if not SYSTEM.match(t): out.append((p, n, t.upper(), 'title', code.strip()))
        for h in HASH_TOKEN.findall(code.lower()):
            tid = builds.get(h) or next((v for b, v in builds.items() if len(h) >= 16 and b.startswith(h)), None)
            if tid: out.append((p, n, h, f'build of {tid}', code.strip()))
    return out


def findings(root, paths=None):
    builds = build_ids(root)
    out = []
    for p in shared_files(root, paths):
        out += ids_in(p, enumerate((root / p).read_text(encoding='utf-8', errors='replace').splitlines(), 1), builds)
    return out


def load_allowlist(root):
    f = root / ALLOWLIST
    if not f.is_file(): return set()
    keep = set()
    for l in f.read_text(encoding='utf-8').splitlines():
        if l.startswith('#') or not l.strip(): continue
        p, ident = l.split('\t')[:2]
        keep.add((p, ident))
    return keep


def write_allowlist(root, found):
    rows = sorted({(p, i, k) for p, _, i, k, _ in found})
    head = ('# Game IDs that shared code names today (peanuts/scripts/check_game_ids.py). This list only shrinks: each row is a game\n'
            '# that a profile key or a profile row should describe instead (peanuts-docs/project/ARCHITECTURE.md). path\tid\tkind\n')
    (root / ALLOWLIST).write_text(head + ''.join(f'{p}\t{i}\t{k}\n' for p, i, k in rows), encoding='utf-8')
    return len(rows)


def main(argv):
    ap = argparse.ArgumentParser(prog='check_game_ids.py', description='game title and build IDs in shared code')
    ap.add_argument('--new', action='store_true', help='only findings not in the allowlist; exit 1 if any')
    ap.add_argument('--paths', nargs='*', help='only these repo-relative files')
    ap.add_argument('--warn', action='store_true', help='CI: print GitHub annotations for new IDs and stale rows, exit 0')
    ap.add_argument('--write-allowlist', action='store_true', help='rewrite the allowlist from the tree (maintainer only)')
    a = ap.parse_args(argv[1:])
    sys.stdout.reconfigure(encoding='utf-8', errors='replace')
    found = findings(ROOT, a.paths)
    if a.write_allowlist:
        print(f'{write_allowlist(ROOT, found)} rows written to {ALLOWLIST}'); return 0
    keep = load_allowlist(ROOT)
    new = [f for f in found if (f[0], f[2]) not in keep]
    for p, n, i, k, code in ([] if a.warn else new if a.new else found):
        mark = '' if (p, i) not in keep else ' (allowlisted)'
        print(f'{p}:{n}: {k} {i}{mark}: {code[:120]}')
    stale = sorted(keep - {(f[0], f[2]) for f in found}) if not a.paths else []
    if not a.warn:
        for p, i in stale: print(f'{ALLOWLIST}: {p} {i} is gone from the code: delete the row (the list only shrinks)')
    if a.warn:   # CI: annotations, never a failure (a crash still exits non-zero)
        for p, n, i, k, _ in new: print(f'::warning file={p},line={n}::{k} {i} in shared code: put it in the game\'s profile as a key or row')
        if stale: print(f'::notice::{len(stale)} allowlist row(s) can be deleted from {ALLOWLIST}')
        return 0
    if a.new and new:
        print(f'{len(new)} new game ID(s) in shared code: describe the game in its profile (a key or a row) instead', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
