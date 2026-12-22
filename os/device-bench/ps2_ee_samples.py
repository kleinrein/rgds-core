"""Summarize ARM64 EE code-cache samples from rgds_prof with RGDS_PROF_ARM_EE.

The preceding instruction is adjacent in memory. A branch can arrive from
elsewhere, and the timer interrupt can skid. Counts are not cycle costs.
"""
import argparse
from collections import Counter
from pathlib import Path
import subprocess


def decode(words, llvm_mc):
    ordered = sorted(set(words) - {0})
    data = "".join(" ".join(hex(b) for b in w.to_bytes(4, "little")) + "\n" for w in ordered)
    result = subprocess.run([llvm_mc, "--disassemble", "--triple=aarch64", "--mattr=+v8.2a"],
                            input=data, text=True, capture_output=True, check=True)
    lines = [" ".join(line.split()) for line in result.stdout.splitlines()
             if line.strip() and line.strip() != ".text"]
    if len(lines) != len(ordered) or result.stderr:
        raise ValueError("cannot align decoded instructions: " + result.stderr[:300])
    return {0: "unknown", **dict(zip(ordered, lines))}


def read_samples(prefix, start, end):
    def read(suffix):
        return prefix.with_suffix(suffix).read_text().splitlines()

    if not any(line.startswith("111d00000-117d00000 rwxp ") for line in read(".maps")):
        raise ValueError("unexpected EE mapping")
    threads = dict(line.split(maxsplit=1) for line in read(".threads") if len(line.split()) >= 2)
    rows = [(int(pc, 16), int(prev, 16), int(op, 16)) for ms, tid, pc, prev, op in
            (line.split() for line in read(".ee"))
            if threads.get(tid) == "CPU Thread" and start <= int(ms) / 1000 < end]
    if not rows:
        raise ValueError("no EE samples in window")
    return rows


def event_intervals(prefix, start, end):
    """Scheduled EE cycles at sampled PCs, weighted by execution time."""
    threads = {line.split()[0] for line in prefix.with_suffix(".threads").read_text().splitlines()
               if line.split()[1:] == ["CPU", "Thread"]}
    gaps = Counter()
    for line in prefix.with_suffix(".events").read_text().splitlines():
        ms, tid, last, due = line.split()
        if tid in threads and start <= int(ms) / 1000 < end:
            gaps[int(due) - int(last)] += 1
    return gaps


def dispatch_addresses(prefix, start, end):
    tids = {line.split()[0] for line in prefix.with_suffix(".threads").read_text().splitlines()
            if line.split()[1:] == ["CPU", "Thread"]}
    for line in prefix.with_suffix(".dispatch").read_text().splitlines():
        ms, tid, pc = line.split()
        if tid in tids and start <= int(ms) / 1000 < end:
            yield int(pc, 16)


def summarize(prefix, start, end, llvm_mc, region=None, event_gap=3072):
    records = read_samples(prefix, start, end)
    rows = [(prev, op) for _, prev, op in records]
    decoded = decode((w for pair in rows for w in pair), llvm_mc)
    print(f"{len(rows)} EE JIT samples")
    if prefix.with_suffix(".dispatch").exists():
        pcs = list(dispatch_addresses(prefix, start, end))
        low = sum(pc < 0x02000000 for pc in pcs)
        print(f"Dispatcher final branch: {low}/{len(pcs)} guest PCs in low RAM")
    if prefix.with_suffix(".events").exists():
        gaps = event_intervals(prefix, start, end)
        n = sum(gaps.values())
        if not n:
            raise ValueError("no scheduled EE events in window")
        shorter = sum(count for gap, count in gaps.items() if 0 < gap < event_gap)
        print(f"{n} sampled deadlines: {gaps[event_gap]} at {event_gap} cycles, {shorter} earlier, "
              f"{n - gaps[event_gap] - shorter} outside (0,{event_gap}]")
        print("Frequent scheduled gaps (cycles, samples)", gaps.most_common(8))
    if region:
        lo, hi = region
        hits = sum(lo <= pc < hi for pc, _, _ in records)
        print(f"[{lo:#x}, {hi:#x}) {hits} samples ({hits / len(rows):.1%})")
    for column, label in [(1, "sampled"), (0, "preceding")]:
        counts = Counter(decoded[pair[column]].split()[0] for pair in rows)
        print(label, ", ".join(f"{op} {n / len(rows):.1%}" for op, n in counts.most_common(12)))
    for (prev, op), n in Counter(rows).most_common(10):
        print(f"{n:4}  {decoded[prev]} | {decoded[op]}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("prefix", type=Path)
    parser.add_argument("--start", type=float, required=True)
    parser.add_argument("--end", type=float, required=True)
    parser.add_argument("--llvm-mc", default="llvm-mc")
    parser.add_argument("--event-gap", type=int, choices=(3072, 3840), default=3072)
    parser.add_argument("--region", type=lambda n: int(n, 0), nargs=2, metavar=("BEGIN", "END"),
                        help="count PCs in a verified host address range, end exclusive")
    args = parser.parse_args()
    if args.region and args.region[0] >= args.region[1]:
        parser.error("region end must follow begin")
    summarize(args.prefix, args.start, args.end, args.llvm_mc, args.region, args.event_gap)
