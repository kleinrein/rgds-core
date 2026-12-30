#!/usr/bin/env python3
"""The first differences between two RAM files of one make_fuzz.py ROM.  fuzz_compare.py A B [CASES]"""
import struct
import sys

OUT, WORDS = 0x80000, 21
NAMES = ["case"] + [f"r{i}" for i in range(15)] + ["mach", "macl", "pr", "gbr", "sr"]
a, b = (struct.unpack("<524288H", open(p, "rb").read()) for p in sys.argv[1:3])
cases = int(sys.argv[3]) if len(sys.argv) > 3 else 900


def word(ram, at):
    return ram[at // 2] << 16 | ram[at // 2 + 1]


done = [word(ram, 0x3024) for ram in (a, b)]
bad = []
for case in range(cases):
    top = OUT + (cases - 1 - case) * WORDS * 4
    row = [(name, word(a, top + i * 4), word(b, top + i * 4)) for i, name in enumerate(NAMES)]
    off = [f"{n} {x:08x}/{y:08x}" for n, x, y in row if x != y]
    if off:
        bad.append((case, off))
data = sum(x != y for x, y in zip(a[0x70000:0x70200], b[0x70000:0x70200]))
print(f"finished {done[0]}/{done[1]}, {len(bad)} of {cases} cases differ, {data} data words differ")
for case, off in bad[:6]:
    print(f"  case {case}: " + ", ".join(off[:8]))
sys.exit(bool(bad) or data or done != [1, 1])
