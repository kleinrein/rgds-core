#!/usr/bin/env python3
"""Where the time went: bench's BENCH_SAMPLE file against the core's symbols.  profile.py SAMPLES CORE.so [NM]"""
import bisect
import collections
import subprocess
import sys

listing = subprocess.run(
    [sys.argv[3] if len(sys.argv) > 3 else "nm", "-nC", "--defined-only", sys.argv[2]],
    stdout=subprocess.PIPE,
    text=True
)
symbols = sorted(
    (int(p[0], 16), p[2]) for p in (line.split(None, 2) for line in listing.stdout.splitlines()) if len(p) == 3
)
starts = [s[0] for s in symbols]
threads = {"0": collections.Counter(), "1": collections.Counter()}
for line in open(sys.argv[1]):
    thread, library, offset = line.split()
    name = library
    if library == sys.argv[2].split("/")[-1]:
        name = symbols[max(0, bisect.bisect_right(starts, int(offset, 16)) - 1)][1]
    threads[thread][name] += 1
for thread, title in (("0", "main"), ("1", "other threads")):
    total = sum(threads[thread].values()) or 1
    print(f"{title}: {total} samples")
    for name, count in threads[thread].most_common(24):
        print(f"  {100 * count / total:5.1f}%  {name[:90]}")
