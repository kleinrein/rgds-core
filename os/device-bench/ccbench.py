#!/usr/bin/env python3
"""ccbench.py LABEL=LAUNCHER[,VAR=VALUE...] ... : the Control Center's frame pacing on the handheld, one launcher at a time.

Each binary runs with RGDS_FRAME_LOG while Select brings the shade down and B puts it away, eight times; then one
line per binary: frames, how many of them came within 18 ms of the last (a 60 Hz frame), and where frame time went.
VAR=VALUE after a binary goes into its environment. A build that writes RGDS_CC_TRACE leaves one line per frame in
/run/ccbench-LABEL.trace.

Needs the panels: run `session_hold.sh on` first (it saves the launcher's environment), and `session_hold.sh off`
after. The launcher's command line must be saved beforehand, while it still runs:
    tr '\\0' '\\n' < /proc/$(pidof rgds-launcher)/cmdline > /run/rgds/dsab/launcher.args
Uses the launcher's own data, as the earlier menu benches did: opening and closing the shade changes nothing there.
"""
import glob
import os
import struct
import subprocess
import sys
import time

BTN = dict(select=0x13a, b=0x130, a=0x131)


def joypad():
    for d in glob.glob("/sys/class/input/event*"):
        if open(d + "/device/name").read().strip() == "retrogame_joypad":
            return "/dev/input/" + os.path.basename(d)
    raise SystemExit("no retrogame_joypad")


def press(fd, key, hold=0.06):
    for value in (1, 0):
        os.write(fd, struct.pack("llHHi", 0, 0, 1, BTN[key], value) + struct.pack("llHHi", 0, 0, 0, 0, 0))
        time.sleep(hold if value else 0.0)


def run(label, binary, cycles=8):
    env = dict(line.split("=", 1) for line in open("/run/rgds/dsab/launcher.env").read().splitlines() if "=" in line)
    binary, *extra = binary.split(",")
    env.update(item.split("=", 1) for item in extra)
    log = f"/run/ccbench-{label}.log"
    env["RGDS_FRAME_LOG"] = log
    env["RGDS_CC_TRACE"] = f"/run/ccbench-{label}.trace"  # per-frame lines, where a build writes them
    try:
        os.unlink(log)
    except OSError:
        pass
    args = [a for a in open("/run/rgds/dsab/launcher.args").read().split("\n") if a][1:]
    p = subprocess.Popen([binary] + args, env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(8)
    fd = os.open(joypad(), os.O_WRONLY)
    for _ in range(cycles):
        press(fd, "select")
        time.sleep(1.2)
        press(fd, "b")
        time.sleep(1.2)
    os.close(fd)
    time.sleep(1)
    p.terminate()
    p.wait(10)


def summary(label):
    rows = []
    for line in open(f"/run/ccbench-{label}.log"):
        f = dict(kv.split("=", 1) for kv in line.split() if "=" in kv)
        if int(f["frames"]) >= 5: rows.append(f)
    n = sum(int(r["frames"]) for r in rows)

    def mean(key):
        return sum(float(r[key].split("/")[0]) * int(r["frames"]) for r in rows) / max(1, n)

    def peak(key):
        return max((float(r[key].split("/")[1]) for r in rows), default=0)

    gaps = [sum(int(r["gaps"].split(",")[i]) for r in rows) for i in range(5)]
    print(
        f"{label:6s} frames {n:4d}  <=18ms {gaps[0]:4d} ({100 * gaps[0] / max(1, sum(gaps[:3])):3.0f}% of moving)  "
        f"gaps<=18,34,50,100,more {gaps}  top {mean('top'):4.1f}/{peak('top'):5.1f} "
        f"top_present {mean('top_present'):4.1f}  bottom {mean('bottom'):4.1f}/{peak('bottom'):5.1f} "
        f"bottom_present {mean('bottom_present'):4.1f}  copies {rows[0]['copies'] if rows else '-'} "
        f"fills {rows[0]['fills'] if rows else '-'}"
    )


if __name__ == "__main__":
    pairs = [a.split("=", 1) for a in sys.argv[1:]]
    if not pairs: raise SystemExit(__doc__)
    for label, binary in pairs:
        run(label, binary)
    for label, _ in pairs:
        summary(label)
