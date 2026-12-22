"""Measure changes in sampled RGB on the top screen. Consume flip traces, not render calls."""

import argparse
import csv
import math
from pathlib import Path
import statistics
import sys


def scanouts(lines):
    pending = None
    last_time = last_tick = -1
    for number, line in enumerate(lines, 1):
        fields = line.split()
        if not fields or fields[0] in ('R', 'G'):
            continue
        if fields[0] == 'H' and len(fields) == 4 and pending is None:
            _, tick, digest, cost = fields
            if len(digest) == 16 and all(c in '0123456789abcdefABCDEF' for c in digest):
                pending = int(tick), int(digest, 16), float(cost)
                continue
        if fields[0] == 'F' and len(fields) == 4 and pending is not None:
            tick, digest, cost = pending
            time = float(fields[2])
            if (
                tick == int(fields[3]) and tick >= last_tick and time > last_time and math.isfinite(time)
                and math.isfinite(cost) and cost >= 0
            ):
                yield tick, time, digest, cost
                last_time, last_tick = time, tick
                pending = None
                continue
        raise ValueError(f"invalid or unmatched scanout record on line {number}")
    if pending is not None:
        raise ValueError("missing flip after last hash")


def match_sequence(rows, reference):
    """Find a contiguous run of identical samples, allowing a startup offset."""
    hashes = [r[2] for r in rows]
    baseline = [r[2] for r in reference]
    for index in range(len(baseline) - len(hashes) + 1):
        if baseline[index] == hashes[0] and baseline[index:index + len(hashes)] == hashes:
            return reference[index][0]
    raise ValueError("sample sequence missing from the reference trace")


def measure(lines, start, end, reference=None):
    # Use the last flip before the interval for the initial image and clock.
    # A return to a previous scene is a change but isn't a new distinct hash.
    rows = list(scanouts(lines))
    if not rows or not rows[0][0] <= start < end <= rows[-1][0]:
        raise ValueError("trace does not span the requested guest ticks")
    prev = next(r for r in reversed(rows) if r[0] <= start)
    sample = [r for r in rows if start < r[0] <= end]
    if not sample:
        raise ValueError("no flips in interval")
    changed = [b for a, b in zip([prev] + sample, sample) if a[2] != b[2]]
    duration = sample[-1][1] - prev[1]
    gaps = [(b[1] - a[1]) * 1000 for a, b in zip(changed, changed[1:])]
    distinct = len({r[2] for r in sample})
    result = dict(
        first_tick=sample[0][0],
        last_tick=sample[-1][0],
        seconds=round(duration, 3),
        flips=len(sample),
        changes=len(changed),
        distinct=distinct,
        distinct_hz=round(distinct / duration, 3),
        change_hz=round(len(changed) / duration, 3),
        repeat_pct=round(100 * (1 - len(changed) / len(sample)), 2),
        gaps_over_45_ms=sum(gap > 45 + 1e-6 for gap in gaps),
        p95_change_gap_ms=round(sorted(gaps)[math.ceil(0.95 * len(gaps)) - 1], 2) if gaps else None,
        max_change_gap_ms=round(max(gaps), 2) if gaps else None,
        mean_probe_ms=round(statistics.mean(r[3] for r in sample), 3)
    )
    if reference is not None:
        result["reference_first_tick"] = match_sequence(sample, reference)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("traces", type=Path, nargs="+")
    parser.add_argument("--frames", type=int, nargs=2, required=True, metavar=("START", "END"))
    parser.add_argument("--reference", type=Path,
                        help="require an exact contiguous hash match in this same-engine trace")
    args = parser.parse_args()
    reference = None
    if args.reference:
        try:
            with args.reference.open() as f:
                reference = list(scanouts(f))
        except (OSError, ValueError) as error:
            parser.error(f"{args.reference}: {error}")
    writer = None
    for path in args.traces:
        try:
            with path.open() as f:
                row = dict(trace=str(path), **measure(f, *args.frames, reference=reference))
        except (OSError, ValueError) as error:
            parser.error(f"{path}: {error}")
        if writer is None:
            writer = csv.DictWriter(sys.stdout, fieldnames=list(row))
            writer.writeheader()
        writer.writerow(row)


if __name__ == '__main__':
    main()
