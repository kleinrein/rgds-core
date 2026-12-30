#!/usr/bin/env python3
"""Do two cores draw the same quads?

  BENCH_PICTURES=3 ./bench CORE.so ... 2> A.txt        (and B.txt with the other core)
  python3 quads_compare.py A.txt B.txt

BENCH_PICTURES=1 adds up all that is drawn, which is quick but can't tell a hair of rounding from a wrong picture. This
looks at each quad: quads without an area aren't there, and corners may be a 50th of a texel elsewhere in the picture.
"""
import sys


def quads(path):
    for line in open(path, errors="replace"):
        if not line.startswith("quad"):
            continue
        words = line.split()
        corners = [tuple(float(n) for part in w.split(":") for n in part.split(",")) for w in words[5:11]]
        corners = [c if c[5] else c[:2] + (0, 0) + c[4:] for c in corners]  # q 0: its texel counts for nothing
        area = 0.0
        for a, b, c in (corners[:3], corners[3:]):
            area += abs((b[0] - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (b[1] - a[1]))
        if area > 0:
            yield words[1], words[3], corners, words[-1], line


a, b = (list(quads(path)) for path in sys.argv[1:3])
different = 0 if len(a) == len(b) else 1
if len(a) != len(b):
    print(f"{len(a)} quads and {len(b)}")
for x, y in zip(a, b):
    near = all(
        abs(m - n) <= (0.02 if i in (2, 3) else 1e-3 * max(1, abs(m))) for p, q in zip(x[2], y[2])
        for i, (m, n) in enumerate(zip(p, q))
    )
    if x[1] != y[1] or x[3] != y[3] or not near:
        different += 1
        if different < 4:
            print("<", x[4][:400], ">", y[4][:400], sep=" ")
print(f"{len(a)} quads, {different} differ")
