import sys
rows = []; flips = []
for line in open(sys.argv[1]):
    p = line.split()
    if not p or p[0] == "#": continue
    if p[0] == "f":
        if p[1] == "0": flips.append(int(p[3]))
    elif len(p) >= 7:
        rows.append((int(p[0]), int(p[2]), int(p[4]), int(p[5]), int(p[6])))
flips = sorted(set(flips)); t0 = rows[0][2]
for a, b in zip(flips, flips[1:]):
    if (b - a) / 1e6 > 25 and (a - t0) / 1e9 > 10:
        # the frame whose work ended just before b
        near = [r for r in rows if r[2] <= a <= r[4] or a - 40e6 < r[3] <= b]
        w = " ".join(f"#{r[0]}:{(r[3]-r[2])/1e6:.1f}ms/{r[1]}p" for r in near[:4])
        print(f"{(a - t0)/1e9:7.2f}s gap {(b-a)/1e6:5.1f}  {w}")
