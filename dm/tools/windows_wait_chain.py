"""Measure nested Windows guest waits in a DM_HORIZON_WAIT_CHAIN timing log."""
import argparse
from bisect import bisect_left
from collections import Counter, defaultdict
from dataclasses import dataclass
import math
from pathlib import Path
import re


GRAPHICS = re.compile(r'Graphics wait thread (\d+) start (\d+) end (\d+) Hz (\d+)'
                      r'(?: grant (\d+) owner (\S+) caller (\S+))?')
RECORD = re.compile(r'Wait chain (address|yield|yield-hint|sleep|service-lock|svc-[0-9a-f]{2}) thread (\d+) frame (\d+) '
                    r'start (\d+) signal (\d+) end (\d+) producer (\d+) Hz (\d+)'
                    r'(?: requested (-?\d+) ns)?')


@dataclass(frozen=True)
class Event:
    kind: str
    thread: int
    frame: int
    start: int
    signal: int
    end: int
    producer: int
    hz: int
    requested_ns: int = 0
    owner: str = ''
    caller: str = ''


def read_log(lines):
    events = defaultdict(list)
    frequency = None
    for line in lines:
        match = RECORD.search(line)
        if match:
            event = Event(match[1], *map(int, match.groups("0")[1:]))
        elif graphics := GRAPHICS.search(line):
            tid, start, end, hz = map(int, graphics.groups()[:4])
            grant, owner, caller = graphics.groups()[4:]
            event = Event('graphics-lock', tid, 0, start, int(grant or 0), end, 0, hz,
                          owner=owner or '', caller=caller or '')
        else:
            # Work gaps include graphics waits. Keep them out of the sum.
            continue
        if not event.hz or event.end < event.start or (event.signal and not event.start <= event.signal <= event.end):
            raise ValueError('Invalid wait timestamps')
        if frequency is not None and event.hz != frequency:
            raise ValueError('Inconsistent performance counter frequencies')
        frequency = event.hz
        events[event.thread].append(event)
    if not events:
        raise ValueError('No wait chain records found')
    for rows in events.values():
        rows.sort(key=lambda e: e.start)
        if any(a.end > b.start for a, b in zip(rows, rows[1:])):
            raise ValueError('Overlapping waits on one thread, expected a single run')
    return events


def summarize(events, first, last, minimum_ms):
    """Partition each selected wait into non-overlapping leaf intervals."""
    ends = {tid: [e.end for e in rows] for tid, rows in events.items()}
    totals = Counter()
    count = 0

    def visit(e, start, end, path):
        if e.kind == 'graphics-lock' and e.owner:
            grant = min(end, max(start, e.signal))
            if start < grant:
                totals[path + (f'graphics queue {e.caller} behind {e.owner}',)] += grant - start
            if grant < end:
                totals[path + (f'graphics grant to return {e.caller}',)] += end - grant
            return
        if e.kind == 'sleep' and e.requested_ns:
            # The caller may have started waiting partway through this sleep.
            deadline = e.start + (e.requested_ns * e.hz + 999_999_999) // 1_000_000_000
            split = max(start, min(end, deadline))
            if start < split:
                totals[path + ('requested sleep',)] += split - start
            if split < end:
                totals[path + ('sleep overrun',)] += end - split
            return
        if e.kind != 'address' or not e.signal or not e.producer:
            label = e.kind if e.kind != 'address' else 'unattributed wait'
            totals[path + (label,)] += end - start
            return
        stop = min(end, max(start, e.signal))
        if end > stop:
            totals[path + ('wake to return',)] += end - stop
        if start == stop:
            return
        owner = e.producer
        branch = path + (hex(owner),)
        remaining = stop - start
        if owner in events and len(branch) <= 8:
            rows = events[owner]
            for i in range(bisect_left(ends[owner], start), len(rows)):
                nested = rows[i]
                if nested.start >= stop:
                    break
                lo, hi = max(start, nested.start), min(stop, nested.end)
                if hi > lo:
                    remaining -= hi - lo
                    visit(nested, lo, hi, branch)
        if remaining:
            totals[branch + ('unclassified',)] += remaining

    for rows in events.values():
        for e in rows:
            if e.kind != 'address' or not e.frame or not first <= e.frame + 1 <= last:
                continue
            if (e.end - e.start) * 1000 >= e.hz * minimum_ms:
                count += 1
                visit(e, e.start, e.end, (hex(e.thread),))
    return count, totals


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log', type=Path)
    parser.add_argument('--first', type=int, default=1)
    parser.add_argument('--last', type=int, default=2**63 - 1)
    parser.add_argument('--minimum-ms', type=float, default=4)
    args = parser.parse_args()
    if args.first < 1 or args.last < args.first or not math.isfinite(args.minimum_ms) or args.minimum_ms < 1:
        parser.error('Expected an ordered frame range and a threshold of at least 1 ms')
    try:
        with args.log.open(encoding='utf-8', errors='replace') as lines:
            events = read_log(lines)
    except (OSError, ValueError) as error:
        parser.error(str(error))
    count, totals = summarize(events, args.first, args.last, args.minimum_ms)
    ms = 1000 / next(iter(events.values()))[0].hz
    print(f'{count} presenter address waits totaling {sum(totals.values()) * ms:.2f} ms')
    for chain, ticks in totals.most_common():
        print(f'{ticks * ms:10.2f} ms  {" -> ".join(chain)}')


if __name__ == '__main__':
    main()
