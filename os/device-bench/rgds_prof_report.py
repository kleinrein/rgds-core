#!/usr/bin/env python3
"""Functions and libraries by share of CPU samples, per thread, from rgds_prof.so's output.

    rgds_prof_report.py PREFIX [--from S] [--to S] [--lib NAME=UNSTRIPPED.so ...] [--top N] [--callers TEXT]

PREFIX.samples / .maps / .threads come from the handheld. A library is named from the unstripped copy given with
--lib (its file name as the handheld maps it = the local path), otherwise from the mapped file itself if it is here,
otherwise by its offset. --callers TEXT adds, for every function whose name holds TEXT, who called it (the sampled
return address: right for leaf functions such as libc's system call stubs). Symbols come from `nm` (any ELF-aware nm: Apple's is llvm-nm), so .bss blocks such as a JIT's
code buffer get a name too.
"""
import argparse
import bisect
import collections
import itertools
import struct
import subprocess
from decimal import Decimal
from pathlib import Path


def read_maps(path):
    maps = []
    for line in Path(path).read_text().splitlines():
        parts = line.split(None, 5)
        if len(parts) < 5: continue
        start, end = (int(x, 16) for x in parts[0].split('-'))
        maps.append((start, end, int(parts[2], 16), parts[5] if len(parts) > 5 else '[anon]'))
    maps.sort()
    return maps


def load_segments(path):
    """Map file offsets to ELF virtual addresses, including non-PIE executables."""
    with Path(path).open('rb') as f:
        ident = f.read(16)
        if len(ident) < 16 or ident[:4] != b'\x7fELF' or ident[4] not in (1, 2):
            return []
        endian = '<' if ident[5] == 1 else '>'
        wide = ident[4] == 2
        header = struct.Struct(endian + ('HHIQQQIHHHHHH' if wide else 'HHIIIIIHHHHHH'))
        phdr = struct.Struct(endian + ('IIQQQQQQ' if wide else 'IIIIIIII'))
        fields = header.unpack(f.read(header.size))
        table, stride, count = fields[4], fields[8], fields[9]
        segments = []
        for i in range(count):
            f.seek(table + i * stride)
            entry = phdr.unpack(f.read(phdr.size))
            if entry[0] != 1:  # PT_LOAD
                continue
            if wide:
                _, flags, offset, vaddr, _, size, _, _ = entry
            else:
                _, offset, vaddr, _, size, _, flags, _ = entry
            segments.append((offset, offset + size, vaddr, flags))
        return segments


def symbol_address(segments, file_offset):
    for start, stop, base, flags in segments:
        if flags & 1 and start <= file_offset < stop:  # PF_X
            return base + file_offset - start
    return file_offset


class TimedBlocks:
    """Time-indexed JIT names. The same code address can be reused after a reset."""
    def __init__(self, prefix):
        origin = Decimal(Path(prefix + '.origin').read_text().strip())
        self.pages = collections.defaultdict(list)
        last = None
        with Path(prefix + '.jit').open() as lines:
            for line in lines:
                stamp, addr, length, name = line.split(maxsplit=3)
                stamp = Decimal(stamp)
                if last is not None and stamp < last:
                    raise ValueError('out-of-order JIT map')
                last = stamp
                ms = int((stamp - origin) * 1000)
                start, size = int(addr, 16), int(length, 16)
                if size > 128 * 1024 * 1024:
                    raise ValueError('oversized JIT block')
                if not size:
                    continue
                entry = (ms, start, start + size, name.strip())
                for page in range(start >> 12, ((start + size - 1) >> 12) + 1):
                    self.pages[page].append(entry)

    def lookup(self, pc, ms):
        records = self.pages.get(pc >> 12, ())
        # Samples are truncated to milliseconds. Discard ambiguous matches
        # rather than assigning the new block to a sample from the old one.
        i = bisect.bisect_left(records, (ms + 1,))
        for index in range(i - 1, -1, -1):
            when, start, end, name = records[index]
            if start <= pc < end:
                return name if when < ms else None
        return None


def symbols(path):
    try:
        out = subprocess.run(['nm', '-C', '--defined-only', str(path)], capture_output=True, text=True).stdout
    except OSError:
        return [], []
    found = []
    for line in out.splitlines():
        parts = line.split(' ', 2)
        if len(parts) == 3 and parts[1] in 'tTwWbBdD':
            found.append((int(parts[0], 16), parts[2]))
    found.sort()
    return [a for a, _ in found], [n for _, n in found]


def route_window(origin, log):
    start = Decimal(Path(origin).read_text().strip())
    marks = {}
    for line in Path(log).read_text().splitlines():
        words = line.split()
        if len(words) >= 3 and words[0] == 'armtime' and words[1] in ('420', '1080'):
            if words[1] in marks:
                raise ValueError('duplicate gameplay marker')
            marks[words[1]] = Decimal(words[2]) - start
    if set(marks) != {'420', '1080'} or not 0 <= marks['420'] < marks['1080']:
        raise ValueError('missing or invalid gameplay markers')
    return float(marks['420']), float(marks['1080'])


def jit_groups(functions):
    """Count sampled guest PCs separately from dispatch and entry helpers."""
    groups = collections.defaultdict(collections.Counter)
    for label, count in functions.items():
        if not label.startswith('[jit]: '):
            continue
        name = label[7:]
        engine, _, pc = name.partition('_')
        if engine not in ('EE', 'IOP', 'VU0', 'VU1', 'VIF') or len(pc) != 8 or any(
                c not in '0123456789abcdefABCDEF' for c in pc):
            continue
        groups[engine][int(pc, 16)] += count
    return groups


PHASES = ('outside event test', 'entry and IOP coordination', 'CPU interrupt checks',
          'IOP slice', 'timers and counters', 'DMA and interrupt service',
          'vector synchronization', 'scheduling')


def event_counts(prefix, threads, start, stop):
    counts = collections.Counter()
    with open(prefix + '.phases') as phases, open(prefix + '.samples') as samples:
        for mark, sample in itertools.zip_longest(phases, samples, fillvalue=''):
            ms, tid, phase = mark.split()
            if sample.split()[:2] != [ms, tid]:
                raise ValueError('phase and sample files disagree')
            if threads.get(tid) != 'CPU Thread' or not start <= int(ms) / 1000 < stop:
                continue
            if not 0 <= int(phase) < len(PHASES):
                raise ValueError('unknown event phase')
            counts[int(phase)] += 1
    if not any(counts[i] for i in range(1, len(PHASES))):
        raise ValueError('no EE event markers sampled')
    return counts


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('prefix')
    parser.add_argument('--from', dest='start', type=float, default=0)
    parser.add_argument('--to', type=float, default=1e9)
    parser.add_argument('--lib', action='append', default=[])
    parser.add_argument('--threads', help='a live TID and name list from the same run')
    parser.add_argument('--jit', action='store_true', help='use PREFIX.jit and PREFIX.origin from the source profiler')
    parser.add_argument('--phases', action='store_true', help='report EE event phases from source-phase')
    parser.add_argument('--route', help='align the sample window to ARMSX2 callbacks 420 through 1080 in this front.log')
    parser.add_argument('--top', type=int, default=25)
    parser.add_argument('--callers', action='append', default=[])
    parser.add_argument('--stacks', type=int, default=0, help='PREFIX.stacks: the N most common call chains')
    parser.add_argument('--depth', type=int, default=9)
    parser.add_argument(
        '--maps',
        help='a /proc/PID/maps copied while the libraries were loaded (default PREFIX.maps, '
        'written at exit: a core already unloaded is missing from it)'
    )
    args = parser.parse_args()
    if args.route:
        if args.start or args.to != 1e9:
            parser.error('--route replaces --from and --to')
        args.start, args.to = route_window(args.prefix + '.origin', args.route)
    maps = read_maps(args.maps or args.prefix + '.maps')
    starts = [m[0] for m in maps]
    threads = dict(
        line.split(' ', 1) for line in Path(args.threads or args.prefix + '.threads').read_text().splitlines() if ' ' in line
    )
    if args.phases:
        counts = event_counts(args.prefix, threads, args.start, args.to)
        total = sum(counts.values())
        print(f'EE phases over {total} CPU Thread samples')
        for index, label in enumerate(PHASES):
            print(f'  {counts[index]:5d} {100 * counts[index] / total:5.1f}% {label}')
    local = dict(item.split('=', 1) for item in args.lib)
    tables = {}
    blocks = TimedBlocks(args.prefix) if args.jit else None

    def where(pc, ms):
        i = bisect.bisect_right(starts, pc) - 1
        if i < 0 or pc >= maps[i][1]: return '[unmapped]', '?'
        start, _, offset, name = maps[i]
        short = name.rsplit('/', 1)[-1]
        if name.startswith('/'):
            if short not in tables:
                source = local.get(short) or (name if Path(name).is_file() else None)
                tables[short] = (*symbols(source), load_segments(source)) if source else ([], [], [])
            addresses, names, segments = tables[short]
            vaddr = symbol_address(segments, pc - start + offset)
            j = bisect.bisect_right(addresses, vaddr) - 1
            if j >= 0: return short, names[j]
            return short, f'+{vaddr:#x}'
        if blocks:
            symbol = blocks.lookup(pc, ms)
            if symbol:
                return '[jit]', symbol
        return name, '?'

    if args.stacks:
        chains, spans = collections.Counter(), set()
        for line in Path(args.prefix + '.stacks').read_text().splitlines():
            ms, tid, *pcs = line.split()
            if not args.start <= int(ms) / 1000 < args.to: continue
            spans.add(int(ms) // 1000)
            chains[' <- '.join(where(int(pc, 16), int(ms))[1].split('(')[0] for pc in pcs[1:args.depth + 1])] += 1
        total = sum(chains.values())
        print(f'{total} calls over {len(spans)} s ({total / max(1, len(spans)):.0f} a second)')
        for chain, n in chains.most_common(args.stacks):
            print(f'  {n:6d} ({n / max(1, len(spans)):6.1f}/s)  {chain}')
        return
    per_thread = collections.defaultdict(collections.Counter)
    per_lib = collections.defaultdict(collections.Counter)
    totals = collections.Counter()
    callers = collections.defaultdict(collections.Counter)
    for line in Path(args.prefix + '.samples').read_text().splitlines():
        ms, tid, pc, lr = line.split()
        if not args.start <= int(ms) / 1000 < args.to: continue
        name = threads.get(tid, tid)
        lib, function = where(int(pc, 16), int(ms))
        per_thread[name][f'{lib}: {function}'] += 1
        per_lib[name][lib] += 1
        totals[name] += 1
        if any(text in function for text in args.callers):
            callers[f'{name}: {function}']['{}: {}'.format(*where(int(lr, 16), int(ms)))] += 1
    every = sum(totals.values())
    print(f'{every} samples from {args.start:g} s to {min(args.to, 1e8):g} s')
    for name, count in totals.most_common():
        print(f'\n== {name}: {count} samples ({100 * count / every:.0f}%)')
        print('  by library:', ', '.join(f'{lib} {100 * n / count:.0f}%' for lib, n in per_lib[name].most_common(8)))
        if args.jit:
            for engine, pcs in sorted(jit_groups(per_thread[name]).items()):
                hits = sum(pcs.values())
                top = sum(n for _, n in pcs.most_common(10))
                print(f'  {engine}: {hits} samples ({100 * hits / count:.1f}% of thread), '
                      f'{len(pcs)} guest PCs, top {min(10, len(pcs))} account for {100 * top / hits:.1f}% of {engine}')
        for function, n in per_thread[name].most_common(args.top):
            print(f'  {100 * n / count:5.1f}%  {function}')
    for function, counts in callers.items():
        print(f'\n== callers of {function} ({sum(counts.values())} samples)')
        for caller, n in counts.most_common(args.top):
            print(f'  {n:6d}  {caller}')


if __name__ == '__main__':
    main()
