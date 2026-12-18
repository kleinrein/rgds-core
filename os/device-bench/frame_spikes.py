#!/usr/bin/env python3
"""Match DS_FRAME_SERIES samples to DS_CADENCE_LOG frames by monotonic time.

Example: frame_spikes.py race.cad race.ms --start 60 --end 11320
Frame bounds are inclusive at the start and exclusive at the end. The series
can start later than the cadence log because of --stats-from.
"""
import argparse
from bisect import bisect_right
from collections import defaultdict
from statistics import mean


def report(cadence, series, start, end, limit):
    frames = []
    panels = defaultdict(list)
    for line in cadence:
        row = line.split()
        if not row or row[0].startswith('#'):
            continue
        if row[0] == 'f':
            panels[int(row[1])].append(int(row[3]))
        else:
            frames.append((int(row[0]), int(row[4]), int(row[6])))
    window = [row for row in frames if row[0] >= start and (end is None or row[0] < end)]
    if not window:
        raise ValueError('empty frame range')
    lo, hi = window[0][1], window[-1][2]
    times = [row[1] for row in window]
    samples = []
    previous = None
    for line in series:
        row = line.split()
        if not row:
            continue
        if len(row) < 7:
            raise ValueError('expected an SDL frame series with GPU, lane and JIT columns')
        blocks = int(row[6])
        delta = blocks - previous if previous is not None and previous <= blocks else None
        previous = blocks
        stamp = int(row[2])
        if lo <= stamp < hi:
            frame = window[bisect_right(times, stamp) - 1][0]
            samples.append((frame, float(row[1]), float(row[4]), float(row[5]), delta))
    if not samples:
        raise ValueError('no overlapping frame samples')
    work = sorted(row[1] for row in samples)
    print(f'{len(window)} frames, {len(samples)} timed, {len(window) * 1e9 / (hi - lo):.3f} emulated fps')
    print(f'Work mean {mean(work):.2f} ms, p99 {work[int(.99 * len(work))]:.2f} ms')
    for panel, flips in sorted(panels.items()):
        # Attribute each long interval to the first display refresh it missed.
        gaps = [(b - a) / 1e6 for a, b in zip(flips, flips[1:]) if lo <= a + 16_666_667 < hi]
        print(f'Panel {panel} gaps over 25 ms {sum(g > 25 for g in gaps)}, worst {max(gaps, default=0):.2f} ms')
    print(' frame  work_ms  gpu_wait_ms  lane_wait_ms  new_jit_blocks')
    for f, w, gpu, lane, jit in sorted(samples, key=lambda x: -x[1])[:limit]:
        print(f'{f:6} {w:8.3f} {gpu:12.3f} {lane:13.3f} {str(jit if jit is not None else "-"):>15}')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('cadence', type=argparse.FileType('r'))
    parser.add_argument('series', type=argparse.FileType('r'))
    parser.add_argument('--start', type=int, default=0)
    parser.add_argument('--end', type=int)
    parser.add_argument('--limit', type=int, default=10)
    args = parser.parse_args()
    report(args.cadence, args.series, args.start, args.end, args.limit)
