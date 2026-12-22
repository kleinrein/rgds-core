"""Time an ARMSX2 replay using its 48 kHz stereo output as a clock.

This measures emulated audio progress, not game FPS. Confirm normal audio
timing, the HUD clock and movement in the corresponding display captures.
"""
import argparse
import math
import sys
from collections import Counter
from pathlib import Path


DEFAULT_DISC = ("SLUS-20552", "248E6126")


def measure(folder, *, display_menu=False, require_iop=False, disc=DEFAULT_DISC):
    log = (folder / "front.log").read_text().splitlines()
    serial, crc = disc
    if len(crc) != 8 or not all(c in "0123456789ABCDEF" for c in crc) or crc == "00000000":
        raise ValueError("expected an eight-digit nonzero uppercase game CRC")
    if not any(f"serial {serial}, CRC {crc})" in line for line in log):
        raise ValueError(f"{folder}: expected disc {serial}, CRC {crc}")
    if "rgds-play: quit: RGDS_PLAY_QUIT_AT" not in log:
        raise ValueError(f"{folder}: missing planned exit")
    session = folder / "session.log"
    if session.exists() and "exit=0" not in session.read_text().splitlines():
        raise ValueError(f"{folder}: missing normal shutdown")
    if [line for line in log if line.startswith("armstate ")] != ["armstate load 360 ok"]:
        raise ValueError(f"{folder}: missing or unsuccessful load")
    if require_iop:
        active = False
        for line in log:
            if "IOP thread: started in Threaded mode." in line:
                active = True
            elif "IOP thread: stopped." in line:
                active = False
            elif line.startswith("armtime ") and int(line.split()[1]) >= 360 and not active:
                raise ValueError(f"{folder}: IOP worker inactive at {line}")
    if not any("game 48000 Hz" in line for line in log):
        raise ValueError(f"{folder}: expected 48 kHz game audio")
    markers = {}
    for line in log:
        if not line.startswith("armtime "):
            continue
        _, frame, time, samples = line.split()
        frame = int(frame)
        if frame in markers:
            raise ValueError(f"{folder}: repeated marker {frame}")
        if not math.isfinite(float(time)) or int(samples) < 0:
            raise ValueError(f"{folder}: invalid counter at {frame}")
        markers[frame] = float(time), int(samples)
    # The display-menu trial resumes at 900. Give it 60 callbacks to settle
    # and exclude the menu and transitions from both clocks.
    offset = 540 if display_menu else 0
    for frame in range(360 + offset, 1081 + offset, 60):
        if frame not in markers:
            raise ValueError(f"{folder}: missing marker {frame}")
        if frame > 360 + offset and any(a <= b for a, b in zip(markers[frame], markers[frame - 60])):
            raise ValueError(f"{folder}: stalled clock at {frame}")
    intervals = {}
    for start, end in ((420, 720), (720, 1080), (420, 1080)):
        start += offset
        end += offset
        elapsed = markers[end][0] - markers[start][0]
        audio = (markers[end][1] - markers[start][1]) / 48000
        intervals[start, end] = elapsed, audio
    return intervals


def marker_times(folder):
    return {int(frame): float(t) for _, frame, t, _ in
            (line.split() for line in (folder / "front.log").read_text().splitlines()
             if line.startswith("armtime "))}


def memory_samples(folder, start, end):
    """Available, resident, proportional, anonymous and huge anonymous KiB."""
    path = folder / "memory.log"
    if not path.exists():
        return []
    times = marker_times(folder)
    rows = []
    for line in path.read_text().splitlines():
        fields = line.split()
        if len(fields) != 6 or not all(v.isdigit() for v in fields[1:]):
            continue
        if times[start] <= float(fields[0]) <= times[end]:
            rows.append(tuple(map(int, fields[1:])))
    return rows


def cpu_samples(folder, start, end):
    """Match the uptime, CPU kHz and thermal readings from ps2_panfrost.sh."""
    path = folder / "counters.log"
    if not path.exists():
        return []
    times = marker_times(folder)
    lines = path.read_text().splitlines()
    rows = []
    for stamp, freq, temp in zip(lines, lines[1:], lines[2:]):
        fields = stamp.split()
        if (len(fields) == 2 and "." in fields[0] and fields[0][0].isdigit()
                and freq.isdigit() and temp.isdigit()
                and times[start] <= float(fields[0]) <= times[end]):
            rows.append((int(freq), int(temp)))
    return rows


def scheduling(folder, start, end):
    """CPU masks, migrations and involuntary context switches per worker."""
    workers = {}
    for line in (folder / "front.log").read_text().splitlines():
        if not line.startswith("armsched "):
            continue
        _, marker, tid, mask, moves, switches, name = line.split(maxsplit=6)
        frame = int(marker)
        if start <= frame <= end:
            rows = workers.setdefault(name, [])
            row = (frame, int(tid), int(mask), int(moves), int(switches))
            if rows and (frame <= rows[-1][0] or row[1] != rows[-1][1] or
                         row[3] < rows[-1][3] or row[4] < rows[-1][4]):
                raise ValueError(f"{folder}: inconsistent scheduling counters for {name}")
            rows.append(row)
    result = {}
    for name, rows in workers.items():
        if [r[0] for r in rows] != list(range(start, end + 1, 60)):
            raise ValueError(f"{folder}: incomplete scheduling measurements for {name}")
        result[name] = ({r[2] for r in rows}, rows[-1][3] - rows[0][3], rows[-1][4] - rows[0][4])
    return result


def thread_seconds(folder, start, end):
    """CPU time for persistent emulator threads, including any spin waits."""
    hz = None
    ticks = {}
    for line in (folder / "front.log").read_text().splitlines():
        if line.startswith("armhz "):
            hz = int(line.split()[1])
        elif line.startswith("armcpu "):
            _, frame, tid, total, name = line.split(maxsplit=4)
            if name in ("CPU Thread", "MTVU", "GS", "IOP") and int(frame) in (start, end):
                ticks.setdefault((name, tid), {})[int(frame)] = int(total)
    if not ticks:
        return {}
    if not hz or hz <= 0:
        raise ValueError(f"{folder}: invalid CPU tick frequency")
    result = {}
    for (name, tid), readings in ticks.items():
        if start not in readings or end not in readings or name in result:
            raise ValueError(f"{folder}: cannot match {name} tid {tid} across {start}-{end}")
        delta = readings[end] - readings[start]
        if delta < 0:
            raise ValueError(f"{folder}: {name} CPU ticks went backwards")
        result[name] = delta / hz
    return result


def iop_delta(folder, start, end, *, fast_forward=False):
    """Pinned ARMSX2 worker counters. Idle time can overlap EE execution."""
    prefix, width = ("armff ", 3) if fast_forward else ("armiop ", 6)
    points = {}
    for line in (folder / "front.log").read_text().splitlines():
        if not line.startswith(prefix):
            continue
        if line.startswith("armiop unavailable"):
            raise ValueError("IOP counters unavailable for this build")
        frame, *values = map(int, line.split()[1:])
        if len(values) != width or frame in points or min(values) < 0:
            raise ValueError(f"invalid IOP counters at {frame}")
        points[frame] = values
    if not points:
        return None
    if start not in points or end not in points:
        raise ValueError("missing IOP counters")
    last = points[start]
    for frame in sorted(k for k in points if start < k <= end):
        if any(b < a for a, b in zip(last, points[frame])):
            raise ValueError(f"IOP counters reset at {frame}")
        last = points[frame]
    return tuple(b - a for a, b in zip(points[start], last))


def presents(folder, start, end, *, video_gaps=None):
    """SDL submissions and non-null libretro callbacks per display.

    The frame number and cumulative callback count refer to the last step
    before the present. Multiple callbacks can refer to the same game image.
    """
    panels = {}
    for line in (folder / "front.log").read_text().splitlines():
        if not line.startswith(("armpresent ", "armrepeat ")):
            continue
        event, index, frame, count, before, after = line.split()
        frame, count = int(frame), int(count)
        before, after = float(before), float(after)
        if not math.isfinite(before) or not math.isfinite(after) or after < before:
            raise ValueError("invalid SDL timestamp")
        points = panels.setdefault(int(index), [])
        if points and (points[-1][0] > frame or points[-1][1] > count or points[-1][3] > before):
            raise ValueError("presentation counters went backwards")
        if event == "armrepeat":
            if not points or points[-1][1] != count:
                raise ValueError(f"display {index} skipped unpresented video at step {frame}")
            continue
        points.append((frame, count, before, after))
    for index, points in sorted(panels.items()):
        # Use complete gaps. A batch crossing an endpoint cannot be divided.
        rows = [p for p in points if start <= p[0] <= end]
        if len(rows) < 2:
            raise ValueError(f"incomplete presentation log for display {index}")
        seconds = rows[-1][3] - rows[0][3]
        if seconds <= 0:
            raise ValueError("no elapsed presentation time")
        batches = [b[1] - a[1] for a, b in zip(rows, rows[1:])]
        if video_gaps is not None:
            # Use the preceding submission to distinguish a fresh first row
            # from a repeat. Only count gaps with both ends in the window.
            fresh = [b for a, b in zip(points, points[1:])
                     if start <= b[0] <= end and b[1] > a[1]]
            video_gaps[index] = [(a[0], b[0], (b[3] - a[3]) * 1000)
                                 for a, b in zip(fresh, fresh[1:])]
        yield index, rows[0][0], rows[-1][0], seconds, len(batches), sum(batches), sum(n > 0 for n in batches)


def analyze(folder, *, display_menu=False, require_iop=False, disc=DEFAULT_DISC, field_rate=59.94):
    intervals = measure(folder, display_menu=display_menu, require_iop=require_iop, disc=disc)
    for (start, end), (elapsed, audio) in intervals.items():
        # A frontend timeout can advance the input script without a game vblank.
        expected = (end - start) / field_rate
        if abs(audio - expected) > 0.1:
            print(f"Warning: {folder.name} {start}-{end} expected about {expected:.2f}s "
                  f"of audio, got {audio:.2f}s. Check HUD and route before comparing.",
                  file=sys.stderr)
        print(f"{folder.name} {start}-{end}  {elapsed:.3f}s wall  "
              f"{audio:.3f}s audio  {audio / elapsed:.1%} real time")
        cpu = thread_seconds(folder, start, end)
        worker = iop_delta(folder, start, end)
        if worker:
            slices, idle, events, lag, hold, near = worker
            print(f"  IOP {slices:,} slices, {idle / 1e9:.3f}s idle, {events:,} EE event tests, "
                  f"EE waits (s) lag {lag / 1e9:.3f}, hold {hold / 1e9:.3f}, near {near / 1e9:.3f}")
            skips = iop_delta(folder, start, end, fast_forward=True)
            if skips:
                wait, timeout, interpreter = skips
                if max(skips) > events:
                    raise ValueError("more fast-forward entries than EE event tests")
                print(f"  EE event entries via wait loop {wait:,}, timeout {timeout:,}, "
                      f"interpreter {interpreter:,}")
        if cpu:
            print("  CPU time per thread (100% = one core, includes waits): " +
                  ", ".join(f"{name} {duration / elapsed:.1%}" for name, duration in cpu.items()))
    offset = 540 if display_menu else 0
    gaps = {}
    for index, lo, hi, seconds, calls, pictures, fresh in presents(
            folder, 420 + offset, 1080 + offset, video_gaps=gaps):
        print(f"  display {index} {lo}-{hi}: {calls / seconds:.2f} presents/s, "
              f"{fresh / seconds:.2f} with video/s, {pictures - fresh}/{pictures} callbacks batched")
    if gaps.get(0):
        durations = sorted(ms for _, _, ms in gaps[0])
        print(f"  upper video gaps: p95 {durations[math.ceil(.95 * len(durations)) - 1]:.1f} ms, "
              f"max {durations[-1]:.1f} ms, {sum(ms > 100 for ms in durations)}/{len(durations)} over 100 ms")
    memory = memory_samples(folder, 420 + offset, 1080 + offset)
    for name, (masks, moves, switches) in scheduling(folder, 420 + offset, 1080 + offset).items():
        print(f"  {name} CPU masks {','.join(map(hex, sorted(masks)))}, "
              f"{moves} migrations, {switches} involuntary switches")
    if memory:
        free, rss, pss, anon, huge = zip(*memory)
        print(f"{folder.name} memory ({len(memory)} samples, MiB): min available {min(free)/1024:.1f}, "
              f"max RSS {max(rss)/1024:.1f}, PSS {max(pss)/1024:.1f}, "
              f"anonymous {max(anon)/1024:.1f}, anonymous huge {max(huge)/1024:.1f}")
    rows = cpu_samples(folder, 420 + offset, 1080 + offset)
    if rows:
        counts = Counter(freq for freq, _ in rows)
        clocks = ", ".join(f"{n} at {freq / 1000:g} MHz" for freq, n in sorted(counts.items()))
        print(f"{folder.name} CPU samples: {clocks}, peak {max(t for _, t in rows) / 1000:.1f} °C")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--disc", nargs=2, metavar=("SERIAL", "CRC"), default=DEFAULT_DISC,
                        help="expected game identity from the core log (default Vice City US v4.00)")
    parser.add_argument("--field-rate", type=float, choices=(50, 59.94, 60), default=59.94,
                        help="emulated fields per second for the audio duration check")
    parser.add_argument("--display-menu", action="store_true",
                        help="use callbacks 960–1620 after verifying the Trails setting on screen")
    parser.add_argument("folders", type=Path, nargs="+")
    parser.add_argument("--require-iop", action="store_true",
                        help="reject trials without a running threaded IOP at replay markers")
    args = parser.parse_args()
    for folder in args.folders:
        analyze(folder, display_menu=args.display_menu, require_iop=args.require_iop,
                disc=args.disc, field_rate=args.field_rate)
