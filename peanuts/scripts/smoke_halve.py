#!/usr/bin/env python3
# A smoke route (dm/games/<id>/smoke.tsv) written or recorded (DM_REC) on a phone before GitHub issue #2462 was fixed, put into the frame count the route runs in now.
# Until then a phone counted every presented frame twice for DM_KEYS `f<frame>` steps and DM_REC (vka_present.c ticked dm_guest_frame_tick again for each shown
# frame), while a route's `reach` row reads the log's `[nvn] frame <n>` count, which counted once. A route written against the doubled count presses at twice the
# time now: this halves its frame steps so it presses at the same moments as in the phone runs it was checked with.
#
# Usage: python3 peanuts/scripts/smoke_halve.py dm/games/<id>/smoke.tsv [...]          (the halved route on stdout, one file)
#        python3 peanuts/scripts/smoke_halve.py --write dm/games/<id>/smoke.tsv [...]  (each file rewritten in place)
#
# Only the `keys` and `android_keys` rows change, and in them only what counts frames:
#   - a step at f<frame> starts at frame // 2;
#   - a hold of ~f<n> frames ends at its old end // 2 (so back-to-back recorded states stay back to back); one that would shrink to nothing is kept as ~f1
#     (a single-frame tap), unless the next step took over from it in the same frame (a recorded stick sweep): that state is dropped;
#   - a repeat interval (*<count>/<interval>) of an f<frame> step is halved;
#   - a step in seconds keeps its time and its repeat interval; a ~f<n> hold on it is halved (at least one frame).
# `reach`, `window`, `shots`, `secs` and every other row stay as they are, and so do the `#` comments: one that names frames of the keys needs a hand edit.
# The tool adds a comment line (MARK) and refuses a route that has it, so a route is never halved twice. A route written after the fix needs no halving: run this only
# on one whose frame steps were written or recorded on a phone with a build from before the fix (a pull request opened before it, for one).
# Exit status: 0 halved, 1 a route was refused (already halved, @file keys, or a route pr_ready.py refuses), 2 bad arguments.
import argparse
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import pr_ready   # noqa: E402  the route rules a pull request is checked with (route_problems)

MARK = '# Frame steps halved by peanuts/scripts/smoke_halve.py: written on a phone against the doubled frame count before GitHub issue #2462 was fixed.'
KEY_ROWS = ('keys', 'android_keys')
STEP = re.compile(r'(?P<f>f?)(?P<at>\d+(?:\.\d+)?|\.\d+):(?P<what>[^~*]+)(?:~(?P<hf>f?)(?P<hold>\d+(?:\.\d+)?|\.\d+))?(?:\*(?P<n>\d+)/(?P<every>\d+(?:\.\d+)?|\.\d+))?')
SEP = re.compile(r'([,\s]+)')


class Refused(Exception):
    """The route cannot be halved: the text says why"""


def _step(tok):
    m = STEP.fullmatch(tok)
    if not m: raise Refused(f'cannot read the step {tok!r}')
    return m


def halve_keys(value, notes=None):
    """A DM_KEYS value with its frame steps halved (the rules at the top of this file); separators kept as written"""
    if value.startswith('@'): raise Refused(f'keys read from a file ({value}): halve that file\'s steps instead')
    parts = SEP.split(value)   # step, separator, step, ...: the separators stay as written
    steps = [(i, _step(p)) for i, p in enumerate(parts) if i % 2 == 0 and p]
    out = list(parts)
    for k, (i, m) in enumerate(steps):
        frames, rep = m['f'] == 'f', m['n'] is not None
        at = int(m['at']) // 2 if frames else None
        hold = m['hold']
        if m['hf'] == 'f':
            n = int(hold)
            if frames:
                d = (int(m['at']) + n) // 2 - at
                if d == 0 and not rep:
                    nxt = steps[k + 1][1] if k + 1 < len(steps) else None
                    if nxt and nxt['f'] == 'f' and int(nxt['at']) == int(m['at']) + n and int(nxt['at']) // 2 == at:
                        out[i] = None   # a recorded state under one frame now, taken over in the same frame by the next
                        if notes is not None: notes.append(f'dropped {m.group(0)}')
                        continue
                hold = str(max(1, d))
            else:
                hold = str(max(1, n // 2))
        every = m['every']
        if frames and rep:
            if '.' in every or int(every) % 2:
                if notes is not None: notes.append(f'odd repeat interval in {m.group(0)}: halved down')
            every = str(max(1, int(float(every)) // 2))
        out[i] = ((f'f{at}' if frames else m['at']) + ':' + m['what'] + (f'~{m["hf"]}{hold}' if hold is not None else '')
                  + (f'*{m["n"]}/{every}' if rep else ''))
    # a dropped step takes the separator after it along (the one before it when it was the last)
    keep = []
    j = 0
    while j < len(out):
        if out[j] is None:
            if j + 1 < len(out): j += 2; continue
            if keep: keep.pop()
            j += 1; continue
        keep.append(out[j]); j += 1
    return ''.join(keep)


def halve_route(text, notes=None):
    """A smoke route's text with the frame steps of its keys rows halved and MARK before its first row; Refused when it cannot be"""
    if any(ln.rstrip() == MARK for ln in text.splitlines()): raise Refused('already halved (its comment says so)')
    bad = pr_ready.route_problems(text)
    if bad: raise Refused('; '.join(bad))
    lines = text.splitlines(keepends=True)
    out, marked = [], False
    for ln in lines:
        body = ln.rstrip('\r\n')
        if not marked and body.strip() and not body.startswith('#'):
            out.append(MARK + '\n'); marked = True
        c = body.split('\t')
        if not body.startswith('#') and c[0].strip() in KEY_ROWS and len(c) >= 2:
            c[1] = halve_keys(c[1], notes)
            ln = '\t'.join(c) + ln[len(body):]
        out.append(ln)
    if not marked: out.append(MARK + '\n')
    new = ''.join(out)
    bad = pr_ready.route_problems(new)
    if bad: raise Refused('the halved route would be refused: ' + '; '.join(bad))
    return new


def main(argv=None):
    ap = argparse.ArgumentParser(description='Halve the frame steps of a smoke route written on a phone before GitHub issue #2462 was fixed.')
    ap.add_argument('routes', nargs='+', type=Path, help='smoke.tsv files')
    ap.add_argument('--write', action='store_true', help='rewrite each file in place (without it: one file, the result on stdout)')
    a = ap.parse_args(argv)
    if not a.write and len(a.routes) > 1: ap.error('several routes need --write')
    rc = 0
    for f in a.routes:
        notes = []
        try:
            new = halve_route(f.read_text(encoding='utf-8'), notes)
        except (Refused, OSError) as e:
            print(f'{f}: {e}', file=sys.stderr); rc = 1; continue
        for n in notes: print(f'{f}: {n}', file=sys.stderr)
        if a.write:
            f.write_text(new, encoding='utf-8')
            print(f'{f}: halved; check its # comments for frame numbers of the keys', file=sys.stderr)
        else:
            sys.stdout.write(new)
    return rc


if __name__ == '__main__':
    sys.exit(main())
