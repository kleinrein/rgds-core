"""Compare muted PS2 checkpoint runs. Each argument is a capture directory.

Require a successful state load, complete timing and GS logs, peak RAM samples
and matching SHA-256 captures. Runs with different workloads are not comparable.
"""
import argparse
from pathlib import Path


def read_run(folder):
    times = {}
    draws = {}
    log = (folder / "front.log").read_text().splitlines()
    if log.count("State success 1") != 1 or "State success 0" in log:
        raise ValueError(f"{folder}: checkpoint load failed or missing")
    for line in log:
        fields = line.split()
        if not fields or fields[0] not in ("vb", "gs"):
            continue
        frame = int(fields[1])
        series = times if fields[0] == "vb" else draws
        if frame in series:
            raise ValueError(f"{folder}: duplicate {fields[0]} at {frame}")
        series[frame] = int(fields[2]) if series is times else (int(fields[2]), int(fields[3]))
    for frame in range(60, 601, 30):
        if frame not in times or frame not in draws or (frame > 60 and times[frame] <= times[frame - 30]):
            raise ValueError(f"{folder}: incomplete sample at {frame}")
    hashes = {}
    for line in (folder / "frames.txt").read_text().splitlines():
        digest, name = line.split()
        if len(digest) != 64 or len(bytes.fromhex(digest)) != 32 or name in hashes:
            raise ValueError(f"{folder}: invalid screenshot manifest")
        hashes[name] = digest
    if set(hashes) != {f"shots/{frame}.bmp" for frame in range(120, 601, 120)}:
        raise ValueError(f"{folder}: expected five screen captures")
    ram = [line.split() for line in (folder / "ram.log").read_text().splitlines()]
    peak = max(int(row[2]) for row in ram if len(row) == 3)
    return times, draws, hashes, peak


def compare(folders):
    reference = None
    for folder in folders:
        times, draws, hashes, peak = read_run(folder)
        if reference is None:
            reference = (draws, hashes)
        if (draws, hashes) != reference:
            raise ValueError(f"{folder}: different draw counts or screenshots")
        print(f"{folder.name}  peak RSS {peak / 1024:.1f} MiB")
        for start, end in [(60, 360), (360, 600), (60, 600)]:
            elapsed = (times[end] - times[start]) / 1000
            active = sum(draws[i][0] for i in range(start + 30, end + 1, 30))
            speed = (end - start) / elapsed
            print(f"  {start:3}-{end}  {elapsed:.3f} s  {speed:.2f} refreshes/s  "
                  f"{active / elapsed:.2f} active/s  {speed / 59.94:.1%} NTSC")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("captures", nargs="+", type=Path)
    args = parser.parse_args()
    try:
        compare(args.captures)
    except (OSError, ValueError, IndexError) as exc:
        parser.error(str(exc))
