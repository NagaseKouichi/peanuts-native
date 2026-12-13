"""Write a copy of a Windows pipeline history with repeated foreground hits first."""
import argparse
from pathlib import Path
import re


# GraphicsPipelineCache::Recipe::fields serializes two 16-byte names, a
# little-endian signature and the guest key with no compiler padding.
RECORD = 323
LIMIT = 2048
CLAIM = re.compile(r'D3D12 history ([0-9a-f]{16}) foreground ')
DRAW = re.compile(r'Frame (\d+) pipeline ([0-9a-f]{16}) hit,')


def foreground_frames(log):
    claimed = set(CLAIM.findall(log))
    first = {}
    for frame, signature in DRAW.findall(log):
        if signature in claimed:
            first.setdefault(int(signature, 16), int(frame))
    return first


def signature(record):
    return int.from_bytes(record[32:40], 'little')


def prioritize(cache, logs, *, keep_first=0):
    if not cache or len(cache) % RECORD or len(cache) > LIMIT * RECORD:
        raise ValueError('Expected an intact warm-v1 history')
    rows = [cache[i:i + RECORD] for i in range(0, len(cache), RECORD)]
    if not 0 <= keep_first <= len(rows):
        raise ValueError('Protected prefix is outside the history')
    if len(set(map(signature, rows))) != len(rows):
        raise ValueError('Duplicate pipeline signature')
    traces = [foreground_frames(log) for log in logs]
    if len(traces) < 2:
        raise ValueError('At least two traces required')
    common = set.intersection(*(set(trace) for trace in traces))
    order = {key: min(trace[key] for trace in traces) for key in common}
    # The first byte of the pixel shader name is zero for compute records.
    # Preserve compute positions and the relative order of all unranked draws.
    # Startup pipelines already on the critical path must not move later
    # when promoting states first encountered in a subsequent scene.
    prefix, tail = rows[:keep_first], rows[keep_first:]
    graphics = iter(sorted((row for row in tail if row[16]),
                           key=lambda row: order.get(signature(row), float('inf'))))
    return b''.join(prefix) + b''.join(next(graphics) if row[16] else row for row in tail)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('history', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('logs', nargs='+', type=Path)
    parser.add_argument('--keep-first', type=int, default=0, metavar='N',
                        help='leave the first N history records in place, including compute records')
    args = parser.parse_args()
    if len({p.resolve() for p in args.logs}) < 2:
        parser.error('Supply at least two distinct timing logs')
    try:
        data = prioritize(args.history.read_bytes(), (p.read_text(errors='replace') for p in args.logs),
                          keep_first=args.keep_first)
    except ValueError as error:
        parser.error(str(error))
    with args.output.open('xb') as stream:
        stream.write(data)


if __name__ == '__main__':
    main()
