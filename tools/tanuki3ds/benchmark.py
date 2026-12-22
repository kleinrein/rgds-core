"""Compare Tanuki3DS and Peel logs on RG DS and RG DS Plus, one CSV row per run."""

import argparse
import csv
import re
import sys
from collections import namedtuple
from pathlib import Path

TITLE = re.compile(r"Tanuki3DS .*? \| (.*?) \| ([\d.]+) FPS,")
WORKER = re.compile(
    r"worker: busy ([\d.]+) .*?drawn (\d+)/(\d+) .*?guest (\d+) "
    r".*?empty (\d+) .*?progwait (\d+) .*?pt (\d+)/(\d+)/(\d+) "
    r"gap (\d+) flips (\d+)/(\d+)/(\d+)"
)

Window = namedtuple("Window", "game fps busy drawn frames guest empty wait presented drops holds gap one two longer")


def windows(lines):
    pending = None
    for number, line in enumerate(lines, 1):
        title = TITLE.search(line)
        if title:
            if pending:
                raise ValueError(f"missing worker stats before line {number}")
            pending = title.groups()
        elif "worker: busy" in line:
            worker = WORKER.search(line)
            if not pending or not worker:
                raise ValueError(f"unpaired or unsupported worker stats at line {number}")
            game, fps = pending
            yield Window(game, float(fps), float(worker[1]), *map(int, worker.groups()[1:]))
            pending = None
    if pending:
        raise ValueError("incomplete final stats window")


def select(rows, skip, count, bounds):
    # Use whole windows nearest the requested guest ticks. Counters cannot
    # be split accurately across a window containing a long stall.
    edges = [0]
    for row in rows:
        edges.append(edges[-1] + row.frames)
    if bounds:
        start, end = bounds
        if skip or count is not None or not 0 <= start < end <= edges[-1]:
            raise ValueError("frame interval must fit the run and replace --skip/--count")
        skip, stop = (min(range(len(edges)), key=lambda i: abs(edges[i] - tick)) for tick in bounds)
        count = stop - skip
    sample = rows[skip:] if count is None else rows[skip:skip + count]
    if not sample or (count is not None and len(sample) != count):
        raise ValueError("insufficient complete stats windows")
    if any(not row.fps or not row.frames for row in sample):
        raise ValueError("zero-rate window, cannot reconstruct elapsed time")
    return sample, edges[skip], edges[skip + len(sample)]


PeelWindow = namedtuple("PeelWindow", "frames fps shown dropped flips")
PEEL = re.compile(
    r"seg +([0-9]+) +emu +([\d.]+) fps +shown +(\d+) drop +(\d+) "
    r".*?flips +(\d+) +run .*?over +\d+/(\d+)"
)


PANEL_MODELS = {"640x480": "RG DS", "1024x768": "RG DS Plus"}


def peel_summary(log, skip, count, bounds, assume_plus=False):
    games = re.findall(r"Peel v1: .*? game=(.+?) save=", log)
    geometry = re.search(r"geometry (\d+)x(\d+) max", log)
    # Later DSI lines describe source and destination rectangles. Only
    # the connector headers identify the physical panel modes.
    panels = set(re.findall(r"DSI-([12]):[^\n(]*?\b(\d+x\d+)\b", log))
    size = next((s for s in PANEL_MODELS if panels == {("1", s), ("2", s)}), None)
    if len(games) != 1 or not geometry or not size or (assume_plus and size != "1024x768"):
        raise ValueError("expected matching RG DS or Plus panels with Peel geometry")
    width, height = map(int, geometry.groups())
    if width * 480 != height * 400 or width not in range(300, 801, 100):
        raise ValueError("expected a fixed-scale 400×480 dual-screen layout")
    rows = []
    previous = 0
    for match in PEEL.finditer(log):
        tick, fps, shown, dropped, flips, frames = match.groups()
        if int(tick) - previous != int(frames):
            raise ValueError("missing or repeated Peel segment")
        rows.append(PeelWindow(int(frames), float(fps), int(shown), int(dropped), int(flips)))
        previous = int(tick)
    sample, start, end = select(rows, skip, count, bounds)
    seconds = sum(r.frames / r.fps for r in sample)
    return dict(
        engine="Peel",
        device=PANEL_MODELS[size],
        game=Path(games[0]).stem,
        scale=f"{width / 400:g}",
        start=start,
        end=end,
        windows=len(sample),
        seconds=round(seconds, 3),
        emu_hz=round((end - start) / seconds, 2),
        flip_hz=round(sum(r.flips for r in sample) / seconds, 2),
        queued=sum(r.shown for r in sample),
        dropped=sum(r.dropped for r in sample),
    )


CORE = re.compile(
    r"^CORE_BENCH warm=(\d+) ticks=(\d+) seconds=([\d.]+) hz=([\d.]+) scale=([1-4]|[12]\.(?:25|5|75)) "
    r"output=(\d+x\d+) drawn=(\d+) busy_ms=([\d.]+) wait_ms=([\d.]+) "
    r"(?:layout=(single|stacked|copy|inline|exchange|shared-copy|shared-exchange) )?game=(.+)$", re.M
)


def tick_windows(log, warm, ticks, seconds, tail=0.0):
    cadence = {}
    if "CORE_WINDOW" in log:
        samples = re.findall(r"^CORE_WINDOW tick=(\d+) seconds=(\d+\.\d+)$", log, re.M)
        times = [float(duration) for _, duration in samples]
        rounding = (len(times) + 1) * 1e-6
        if (
            len(samples) != log.count("CORE_WINDOW") or ticks % 60
            or [int(end) for end, _ in samples] != list(range(warm + 60, warm + ticks + 1, 60)) or min(times) <= 0
            or not -rounding <= seconds - sum(times) <= rounding + tail
        ):
            raise ValueError("expected consecutive 60-tick windows")
        cadence = dict(
            windows=len(times), windows_at_60=sum(t <= 1 for t in times), slowest_window_hz=round(60 / max(times), 3)
        )
    return cadence


def core_summary(log, half_rate=False):
    match = CORE.search(log)
    if (
        not match or log.count("CORE_BENCH") != 1 or "Peel v1:" in log or "MESA: error:" in log or "CORE_CAPTURE" in log
        or "PANEL_HASH" in log or "worker: busy" in log or "spike live scale" in log
    ):
        raise ValueError("expected a single offscreen throughput result")
    warm, ticks, seconds, hz, scale, output, drawn, busy, wait, layout, game = match.groups()
    layout = layout or "single"  # Older offscreen builds only drew one combined window.
    panels = re.findall(r"rgds bridge: panels (\S+)", log)
    if panels and (layout in ("single", "stacked") or panels != [output]):
        raise ValueError("panel metadata conflicts with offscreen layout")
    if half_rate and layout != "stacked":
        raise ValueError("half-rate comparison requires the stacked probe")
    if layout == "stacked":
        expected = "600" if half_rate else "1200"
        if (not 2 <= float(scale) <= 3 or (warm, ticks, output, drawn) != ("3600", "1200", "800x960", expected)):
            raise ValueError("expected a 2x to 3x stacked run from tick 3600 to 4800")
    elif layout != "single" and output != "1024x768":
        raise ValueError("expected Plus dimensions for dual offscreen replay")
    warm, ticks, drawn, seconds = int(warm), int(ticks), int(drawn), float(seconds)
    if (
        (layout != "stacked" and warm != 120) or not 0 < drawn <= ticks or seconds <= 0
        or abs(ticks - seconds * float(hz)) > 0.001 * (seconds + float(hz) / 1000)
    ):
        raise ValueError("inconsistent offscreen timing or frame counts")
    if "CORE_WINDOW" in log and layout != "stacked" and drawn != ticks:
        raise ValueError("expected fully rendered windows")
    cadence = tick_windows(log, warm, ticks, seconds)
    return dict(
        engine="Tanuki offscreen",
        game=game,
        scale=scale,
        output=output,
        start=warm,
        end=warm + ticks,
        seconds=seconds,
        emu_hz=float(hz),
        drawn=drawn,
        busy_ms=float(busy),
        wait_ms=float(wait),
        layout=layout,
        **cadence
    )


def summarize(log, skip=0, count=None, assume_plus=False, bounds=None, half_rate=False):
    if "LIBRETRO_OFFSCREEN" in log:
        if skip or count is not None or bounds or assume_plus:
            raise ValueError("libretro probe has a fixed interval and no panels")
        probe = re.search(r"^LIBRETRO_OFFSCREEN ticks=1200 frames=1200 seconds=([\d.]+) hz=([\d.]+)$", log, re.M)
        if (
            not probe or log.count("LIBRETRO_OFFSCREEN") != 1 or "CORE_BENCH" in log or "Peel v1:" in log
            or "MESA: error:" in log
        ):
            raise ValueError("expected one complete fixed-scale libretro probe")
        seconds, hz = map(float, probe.groups())
        if seconds <= 0 or abs(seconds * hz - 1200) > 0.001 * (seconds + hz / 1000):
            raise ValueError("inconsistent libretro probe timing")
        # Older probes also drained GL after printing the last window.
        return dict(
            engine="Peel libretro offscreen",
            scale="2",
            output="800x960",
            start=3600,
            end=4800,
            seconds=seconds,
            emu_hz=hz,
            drawn=1200,
            layout="stacked",
            **tick_windows(log, 3600, 1200, seconds, tail=0.001)
        )
    if "CORE_BENCH" in log:
        if skip or count is not None or bounds or assume_plus:
            raise ValueError("offscreen results have a fixed interval and no panels")
        return core_summary(log, half_rate)
    if "Peel v1:" in log:
        return peel_summary(log, skip, count, bounds, assume_plus)
    panels = re.findall(r"rgds bridge: panels (\d+x\d+)", log)
    scale = re.findall(r"spike internal scale ([1-4]|[12]\.(?:25|5|75))(?=\s|$)", log)
    if not panels and assume_plus:
        panels = ["1024x768"]
    if (len(panels) != 1 or panels[0] not in PANEL_MODELS or (assume_plus and panels != ["1024x768"])
            or len(scale) != 1 or "spike live scale" in log):
        raise ValueError("expected one RG DS or Plus run with panel and scale metadata")
    rows = list(windows(log.splitlines()))
    sample, start, end = select(rows, skip, count, bounds)
    if len({row.game for row in rows}) != 1:
        raise ValueError("mixed game titles")
    seconds = sum(row.frames / row.fps for row in sample)
    frames = sum(row.frames for row in sample)
    presented = sum(row.presented for row in sample)
    # Count wall time, since slow windows can contain fewer guest ticks.
    # A repeat can still count as a presentation. Keep guest and draw rates
    # alongside this figure when evaluating 30 Hz titles.
    durations = [row.frames / row.fps for row in sample]
    under_30 = sum(dt for row, dt in zip(sample, durations) if row.presented < 30 * dt)
    return dict(
        engine="Tanuki",
        device=PANEL_MODELS[panels[0]],
        game=sample[0].game,
        scale=scale[0],
        start=start,
        end=end,
        windows=len(sample),
        seconds=round(seconds, 3),
        emu_hz=round(frames / seconds, 2),
        flip_hz=round(sum(r.one + r.two + r.longer for r in sample) / seconds, 2),
        guest_hz=round(sum(r.guest for r in sample) / seconds, 2),
        draw_hz=round(sum(r.drawn for r in sample) / seconds, 2),
        time_in_windows_below_30_present_pct=round(100 * under_30 / seconds, 2),
        drawn_pct=round(100 * sum(r.drawn for r in sample) / frames, 2),
        present_hz=round(presented / seconds, 2),
        presented=presented,
        dropped=sum(r.drops for r in sample),
        held=sum(r.holds for r in sample),
        max_gap_ms=max(r.gap for r in sample),
        flips_1=sum(r.one for r in sample),
        flips_2=sum(r.two for r in sample),
        flips_3plus=sum(r.longer for r in sample),
        busy_ms=round(sum(r.busy * r.frames for r in sample) / frames, 2),
        shader_wait_ms=sum(r.wait for r in sample),
        audio_empty=sum(r.empty for r in sample),
    )


def panel_hashes(log):
    """Require both images in order for every tick of a full-rate replay."""
    captures = re.findall(r"^CORE_CAPTURE ticks=(\d+) drawn=(\d+)$", log, re.M)
    if (len(captures) != 1 or "CORE_BENCH" in log or "spike clean exit" not in log or "MESA: error:" in log):
        raise ValueError("expected one completed capture run")
    ticks, drawn = map(int, captures[0])
    if ticks != drawn or not ticks:
        raise ValueError("hash comparison requires a full-rate run")
    rows = re.findall(r"^PANEL_HASH (\d+)([tb]) ([0-9a-f]{16})$", log, re.M)
    if len(rows) != 2 * (120 + ticks) or log.count("PANEL_HASH") != len(rows):
        raise ValueError("expected two hashes per tick including warm-up")
    for i, (tick, panel, _) in enumerate(rows):
        if int(tick) != 1 + i // 2 or panel != "tb"[i % 2]:
            raise ValueError(f"unexpected panel sequence at {tick}{panel}")
    return rows


def compare_hashes(left, right):
    a, b = panel_hashes(left), panel_hashes(right)
    if len(a) != len(b):
        raise ValueError("different capture lengths")
    differences = {"t": 0, "b": 0}
    first = None
    for (tick, panel, expected), (_, _, actual) in zip(a, b):
        if expected != actual:
            first = first or f"{tick}{panel}"
            differences[panel] += 1
    if first:
        raise ValueError(
            f"first differing image at {first}, "
            f"{differences['t']} top and {differences['b']} bottom differences "
            f"across {len(a) // 2} ticks"
        )
    return len(a)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("logs", type=Path, nargs="+")
    parser.add_argument(
        "--half-rate",
        action="store_true",
        help="expect exactly 600 Tanuki draws per 1200 stacked ticks, as in Ultra Sun"
    )
    parser.add_argument(
        "--compare-hashes",
        action="store_true",
        help="compare two full-rate offscreen PANEL_HASH logs, including warm-up"
    )
    parser.add_argument("--skip", type=int, default=0, help="initial stats windows to omit")
    parser.add_argument("--count", type=int, help="exact number of subsequent windows")
    parser.add_argument(
        "--assume-plus", action="store_true", help="accept logs from a known Plus missing the stderr panel line"
    )
    parser.add_argument(
        "--frames",
        type=int,
        nargs=2,
        metavar=("START", "END"),
        help="round guest tick boundaries to the nearest whole windows"
    )
    args = parser.parse_args()
    if args.compare_hashes:
        if len(args.logs) != 2 or args.skip or args.count is not None or args.frames or args.assume_plus:
            parser.error("--compare-hashes needs two complete logs without timing options")
        try:
            n = compare_hashes(*(path.read_text(errors="replace") for path in args.logs))
        except (ValueError, OSError) as error:
            parser.error(str(error))
        print(f"Matched {n} panel hashes across {n // 2} ticks including warm-up")
        return
    if args.skip < 0 or (args.count is not None and args.count < 1):
        parser.error("skip must be nonnegative and count positive")
    results = []
    for path in args.logs:
        try:
            result = summarize(
                path.read_text(errors="replace"), args.skip, args.count, args.assume_plus, args.frames, args.half_rate
            )
        except (ValueError, OSError) as error:
            parser.error(f"{path}: {error}")
        results.append(dict(log=path.name, **result))
    writer = csv.DictWriter(sys.stdout, fieldnames=dict.fromkeys(k for row in results for k in row))
    writer.writeheader()
    writer.writerows(results)


if __name__ == "__main__":
    main()
