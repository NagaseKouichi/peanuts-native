"""Summarize Windows host and DXGI timing windows or event-aligned guest intervals."""

import argparse
from pathlib import Path
import re
from statistics import mean, median


HOST = re.compile(r'Host present intervals: P50 [\d.]+ ms, P95 ([\d.]+) ms, mean ([\d.]+) ms')
DISPLAY = re.compile(r'DXGI display at host frame (\d+): (\d+) observed frame changes over (\d+) '
                     r'refreshes, (\d+) extra refreshes between consecutive present IDs, '
                     r'(\d+) unobserved present IDs, (\d+) failed polls')
CAPTURE = re.compile(r'Captured guest NVN frame (\d+)')
GUEST = re.compile(r'Guest frame (\d+) interval ([\d.]+) ms')
WINDOW = 120


def summarize(lines, first, last, *, host_only=False):
    """Use inclusive frame numbers. Screenshots affect the next guest interval."""
    if first < 1 or last < first or (first - 1) % WINDOW or last % WINDOW:
        raise ValueError('Choose whole windows, for example --first 1921 --last 5880')
    windows = {}
    captures = set()
    slow = {}
    pending = None
    for line in lines:
        if match := HOST.search(line):
            if pending is not None:
                raise ValueError('Host interval without a matching frame report')
            pending = tuple(map(float, match.groups()))
        elif match := (PRESENT if host_only else DISPLAY).search(line):
            end, *counts = map(int, match.groups())
            if first <= end <= last:
                if pending is None or end in windows or end % WINDOW:
                    raise ValueError(f'Unpaired or duplicate frame report at {end}')
                windows[end] = (*pending, *counts)
            pending = None
        elif match := CAPTURE.search(line):
            captures.add(int(match[1]) + 1)
        elif match := GUEST.search(line):
            frame, interval = int(match[1]), float(match[2])
            if first <= frame <= last and interval >= 24:
                slow[frame] = interval

    if host_only:
        # A readback stalls the next interval. Window means cannot separate
        # that cost, so never silently discard a slow window or report it as clean.
        affected = sorted(f for f in captures if first <= f <= last)
        if affected:
            raise ValueError(f'Frame {affected[0]} follows a screenshot. Repeat without captures.')
    samples = []
    longest = run = 0
    for end in range(first + WINDOW - 1, last + 1, WINDOW):
        if end not in windows:
            raise ValueError(f'Missing window ending at {end}')
        sample = windows[end]
        samples.append(sample)
        # Aggregate display counts say nothing about the pixels themselves.
        clean = sample[2:] == (WINDOW, WINDOW, 0, 0, 0)
        run = run + WINDOW if clean else 0
        longest = max(longest, run)
    p95, means, *counts = zip(*samples)
    if min(means) <= 0:
        raise ValueError('Invalid host interval')
    return (1000 / mean(means), median(p95), tuple(map(sum, counts)), longest,
            {f: t for f, t in slow.items() if f not in captures}, len(captures.intersection(slow)))


HITCH = re.compile(r'Frame (\d+) hitch [\d.]+ ms, .*?texture uploads (\d+) .*?, (\d+) draws,')
PRESENT = re.compile(r'Guest presents (\d+)')


def event_intervals(lines, first, last, draws, uploads, length):
    """Find a unique logged hitch in the search range and align guest intervals to it."""
    if first < 1 or last < first or length < 1 or draws < 0 or uploads < 0:
        raise ValueError('Expected an ordered frame range, nonnegative counts and a positive length')
    anchors = []
    captures = set()
    slow = {}
    through = 0
    reported = set()
    for line in lines:
        if match := HITCH.search(line):
            frame, n, d = map(int, match.groups())
            if first <= frame <= last and (d, n) == (draws, uploads):
                anchors.append(frame)
        elif match := CAPTURE.search(line):
            captures.add(int(match[1]) + 1)
        elif match := GUEST.search(line):
            frame, interval = int(match[1]), float(match[2])
            if interval >= 24:
                slow[frame] = interval
        elif match := PRESENT.search(line):
            end = int(match[1])
            if end <= through:
                raise ValueError('Repeated presentation range, expected a single run')
            through = end
            reported.add(end)
    if len(anchors) != 1:
        raise ValueError(f'Expected one matching hitch in the search range, found {len(anchors)}')
    start = anchors[0]
    first_report = ((first - 1) // WINDOW + 1) * WINDOW
    last_report = ((max(last, start + length - 1) - 1) // WINDOW + 1) * WINDOW
    if any(end not in reported for end in range(first_report, last_report + 1, WINDOW)):
        raise ValueError('Incomplete event search or interval window')
    selected = {f: t for f, t in slow.items() if start <= f < start + length}
    if start not in selected:
        raise ValueError('Missing guest interval for matching hitch')
    return start, {f: t for f, t in selected.items() if f not in captures}, len(captures.intersection(selected))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log', type=Path)
    parser.add_argument('--first', type=int, required=True)
    parser.add_argument('--last', type=int, required=True)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--host-only', action='store_true',
                      help='Pair DM_D3D12_FRAME_INTERVALS with DM_HORIZON_FRAME_TRACE and reject screenshot stalls')
    mode.add_argument('--event', type=int, nargs=3, metavar=('DRAWS', 'UPLOADS', 'LENGTH'),
                        help='Search first to last for one matching hitch, then count long guest intervals from it')
    args = parser.parse_args()
    try:
        with args.log.open(encoding='utf-8', errors='replace') as lines:
            if args.event:
                start, slow, excluded = event_intervals(lines, args.first, args.last, *args.event)
                print(f'Event at {start}, guest intervals through {start + args.event[2] - 1}')
                print_slow(slow, excluded)
                return
            fps, p95, counts, longest, slow, excluded = summarize(lines, args.first, args.last, host_only=args.host_only)
    except (OSError, ValueError) as error:
        parser.error(str(error))
    print(f'{args.first}-{args.last}: {fps:.2f} host FPS, median window P95 {p95:.3f} ms')
    if args.host_only:
        return
    changes, refreshes, extra, gaps, errors = counts
    print(f'DXGI {changes}/{refreshes} changes/refreshes, {extra} extra refreshes, '
          f'{gaps} unobserved IDs, {errors} failed polls')
    print(f'Longest consecutive run of complete 120/120 windows: {longest} frames')
    print_slow(slow, excluded)


def print_slow(slow, excluded):
    print(f'{len(slow)} recorded guest intervals >=24 ms, {excluded} excluded after captures')
    for frame in sorted(slow, key=slow.get, reverse=True)[:5]:
        print(f'  frame {frame}: {slow[frame]:.2f} ms')


if __name__ == '__main__':
    main()
