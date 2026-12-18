#!/usr/bin/env python3
"""flips.py CADENCE_LOG [SKIP_S]: what reached the panels. Per panel: flips/s, and hitches = a flip interval over
1.5 refreshes (the old picture stayed up), from DSCore's DS_CADENCE_LOG "f <panel> <seq> <completed_ns> ..." lines.
Also emulated frames not presented."""
import sys

skip = float(sys.argv[2]) if len(sys.argv) > 2 else 10.0
flips = {}
frames = notshown = 0
t0 = None
for line in open(sys.argv[1]):
    p = line.split()
    if not p or p[0] == "#":
        continue
    if p[0] == "f":
        t = int(p[3])
        if t0 is None:
            t0 = t
        if (t - t0) / 1e9 >= skip:
            flips.setdefault(p[1], []).append(t)
    elif len(p) >= 5:
        s = int(p[4])
        if t0 is None:
            t0 = s
        if (s - t0) / 1e9 >= skip:
            frames += 1
            notshown += p[3] == "0"
out = []
for panel, ts in sorted(flips.items()):
    ts = sorted(set(ts))
    gaps = [(b - a) / 1e6 for a, b in zip(ts, ts[1:])]
    # N timestamps span N - 1 refresh intervals. Counting the first flip
    # again can make a missed refresh look like a perfect 60 Hz run.
    rate = len(gaps) * 1e9 / (ts[-1] - ts[0]) if gaps else float("nan")
    hitches = sum(1 for g in gaps if g > 25)
    long_ = sum(1 for g in gaps if g > 45)
    out.append(f"panel{panel} {rate:.2f}/s hitch>25ms {hitches} >45ms {long_} max {max(gaps, default=0):.0f}ms")
print(" | ".join(out) + f" | emulated {frames} not-shown {notshown}")
