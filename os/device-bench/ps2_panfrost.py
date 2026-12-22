"""Summarize complete GPU intervals from ps2_panfrost.sh, using device uptime."""
import argparse
from pathlib import Path


def samples(path):
    current = None
    for line in path.read_text().splitlines():
        parts = line.split()
        if not parts:
            continue
        if len(parts) == 2 and "." in parts[0] and not parts[0].startswith("drm-"):
            if current is not None:
                yield current
            current = {"time": float(parts[0])}
        elif current is not None and parts[0] in (
            "drm-client-id:", "drm-engine-fragment:", "drm-engine-vertex-tiler:"
        ):
            current[parts[0]] = int(parts[1])
    if current is not None:
        yield current


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("log", type=Path)
    p.add_argument("--start", type=float, default=0)
    p.add_argument("--end", type=float, default=float("inf"))
    args = p.parse_args()
    rows = [r for r in samples(args.log) if len(r) == 4 and args.start <= r["time"] <= args.end]
    if len(rows) < 2 or len({r["drm-client-id:"] for r in rows}) != 1:
        p.error("need at least two complete samples from a single client")
    for prev, cur in zip(rows, rows[1:]):
        if cur["time"] <= prev["time"] or any(cur[k] < prev[k] for k in cur):
            p.error("time or counter reset")
    seconds = rows[-1]["time"] - rows[0]["time"]
    print(f'{rows[0]["time"]:.2f} to {rows[-1]["time"]:.2f} ({seconds:.2f} s)')
    for key in ("drm-engine-fragment:", "drm-engine-vertex-tiler:"):
        busy = (rows[-1][key] - rows[0][key]) / 1e9
        print(f"{key} {busy:.3f} s ({busy / seconds:.1%})")


if __name__ == "__main__":
    main()
