"""rgds-run system against runtime/system_controls.py (docs/ARCHITECTURE.md#game-runner).

Each case builds the same fake sysfs and userdata twice, runs the Python script (patched the way
tests/test_system_controls.py patches it: the sysfs root, the suspend helper, audio.Volume, the sleep cues and the
lid grace) and `rgds-run system` (the same stand-ins through its RGDS_SYSTEM_* test variables), and compares stdout,
stderr, the exit code and every file both left behind. Times and clocks are masked; nothing touches real hardware.
"""
import fcntl
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import time
import unittest

ROOT = Path(__file__).resolve().parents[1]
RUN = ROOT / "build/host/rgds-run"

HARNESS = r'''
import os, sys, subprocess
from pathlib import Path
sys.path.insert(0, sys.argv.pop(1))
sys.platform = os.environ.get("HARNESS_PLATFORM", "linux")
import time
_state = os.environ.get("RGDS_LID_STATE")
if _state and os.path.exists(_state):
    # Python 3.9's time.monotonic on macOS counts from this process: stamp the lid file on its clock
    _fields = open(_state).read().split()
    open(_state, "w").write("%s %s\n" % (time.monotonic(), _fields[1]))
import system_controls as sc
sc.Hardware.__init__.__defaults__ = (Path(os.environ["RGDS_SYSTEM_SYSFS"]),)
helper = os.environ.get("RGDS_SYSTEM_SUSPEND_HELPER")
if helper is not None:
    sc.Hardware.suspend_helper = staticmethod(lambda: helper or None)
fake_volume = os.environ.get("RGDS_SYSTEM_FAKE_VOLUME")
if fake_volume:
    class FakeVolume:
        def __init__(self, data):
            pass
        def apply(self, percent=None):
            with open(fake_volume, "a") as f:
                f.write("apply %s\n" % percent)
            return 50
        def status(self):
            return 50
    sc.Volume = FakeVolume
cues = os.environ.get("RGDS_SYSTEM_FAKE_CUES")
if cues:
    import sleep_sounds
    def play(data, cue, assets=None):
        with open(cues, "a") as f:
            f.write(cue + "\n")
        return True
    sleep_sounds.play = play
if os.environ.get("RGDS_SYSTEM_NO_GRACE") == "1":
    sc.Hardware.wait_closed = lambda self, deadline: self.lid_closed()
sys.argv[0] = "system_controls.py"
try:
    sc.main()
except (OSError, ValueError, subprocess.SubprocessError) as error:
    print("System control: " + str(error), file=sys.stderr)
    sys.exit(1)
'''

SUSPEND = r'''#!/bin/sh
# the stand-in for pm-suspend: what it was given, then the exit code the case asks for
{
  echo "args: $*"
  echo "cwd: $(pwd)"
  echo "RGDS_CORE: ${RGDS_CORE-unset} LD_PRELOAD: ${LD_PRELOAD-unset} PATH: $PATH"
  if read line; then echo "stdin: $line"; else echo "stdin: empty"; fi
} >> "$SUSPEND_LOG"
exit ${SUSPEND_EXIT:-0}
'''


def monotonic_python():
    return time.monotonic()


def monotonic_native():
    # rgds-run reads CLOCK_MONOTONIC; on macOS Python's time.monotonic is another clock
    return time.clock_gettime(time.CLOCK_MONOTONIC)


@unittest.skipUnless(sys.platform in ("darwin", "linux"), "POSIX host")
class SystemControlParity(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        subprocess.run(
            [sys.executable, str(ROOT / "tools/build_runtime.py"), "host"], check=True, stdout=subprocess.DEVNULL
        )

    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.harness = self.root / "harness.py"
        self.harness.write_text(HARNESS)

    # ---- a fixture, built the same way in two folders ----

    def build(
        self,
        base,
        backlights=(("top", 255, 100), ("bottom", 1000, 400)),
        clocks=True,
        trips=True,
        battery=True,
        sleep=True,
        lid=0,
        wake=True
    ):
        sysfs, data = base / "sys", base / "userdata"

        def put(name, value):
            path = sysfs / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(str(value))

        for name, maximum, level in backlights:
            put(f"class/backlight/{name}/max_brightness", maximum)
            put(f"class/backlight/{name}/brightness", level)
        if clocks:
            cpu = "devices/system/cpu/cpufreq/policy0/"
            for key, value in (
                ("scaling_min_freq", "408000"), ("scaling_max_freq", "1992000"), ("scaling_governor", "schedutil"),
                ("scaling_available_frequencies", "1992000 408000 1104000 1608000 1416000 1800000"),
                ("scaling_available_governors", "schedutil performance powersave")
            ):
                put(cpu + key, value)
            gpu = "class/devfreq/fde60000.gpu/"
            for key, value in (
                ("min_freq", "200000000"), ("max_freq", "800000000"), ("governor", "simple_ondemand"),
                ("available_frequencies", "200000000 300000000 400000000 600000000 800000000"),
                ("available_governors", "simple_ondemand performance")
            ):
                put(gpu + key, value)
        if trips:
            for n, kind in ((0, "cpu-thermal"), (1, "gpu-thermal")):
                zone = f"class/thermal/thermal_zone{n}/"
                put(zone + "type", kind)
                put(zone + "trip_point_0_type", "passive")
                put(zone + "trip_point_1_type", "passive")
                put(zone + "trip_point_0_temp", "70000")
                put(zone + "trip_point_1_temp", "75000")
        if battery:
            put("class/power_supply/battery/type", "Battery")
            put("class/power_supply/battery/status", "Charging")
            put("class/power_supply/battery/capacity", "57")
            put("class/power_supply/usb/type", "USB")
            put("class/power_supply/usb/online", "1")
        if sleep:
            put("power/state", "freeze mem")
            put("power/suspend_stats/success", "4")
            put("power/suspend_stats/fail", "0")
        if wake:
            put("devices/platform/anbernic_misc/power/wakeup", "disabled")
        data.mkdir(parents=True, exist_ok=True)
        helper = base / "pm-suspend"
        helper.write_text(SUSPEND)
        helper.chmod(0o755)
        self.lid = lid
        return sysfs, data

    def run_both(self, args, setup=None, env=None, lid=0, **fixture):
        results = []
        for kind in ("python", "native"):
            base = self.root / kind
            sysfs, data = self.build(base, lid=lid, **fixture)
            if setup: setup(base, sysfs, data)
            state = base / "lid-state"
            if lid is not None:
                stamp = monotonic_python() if kind == "python" else monotonic_native()
                state.write_text(f"{stamp} {lid}\n")
            environment = {key: value for key, value in os.environ.items() if not key.startswith(("RGDS_", "SUSPEND_"))}
            environment.update(
                RGDS_SYSTEM_SYSFS=str(sysfs),
                RGDS_SYSTEM_SUSPEND_HELPER=str(base / "pm-suspend"),
                RGDS_SYSTEM_FAKE_VOLUME=str(base / "volume.log"),
                RGDS_SYSTEM_FAKE_CUES=str(base / "cues.log"),
                RGDS_SYSTEM_NO_GRACE="1",
                RGDS_LID_STATE=str(state),
                SUSPEND_LOG=str(base / "suspend.log"),
                RGDS_HELPERS_LINUX="1",
                RGDS_HELPERS_NO_PYTHON="1"
            )
            environment.update(env or {})
            environment = {k: v for k, v in environment.items() if v is not None}
            full = [arg.replace("{data}", str(data)) for arg in args]
            if kind == "python":
                command = [sys.executable, "-B", str(self.harness), str(ROOT / "runtime")] + full
            else:
                command = [str(RUN), "system"] + full
            done = subprocess.run(command, env=environment, cwd=base, capture_output=True, text=True, timeout=60)
            done.stdout, done.stderr = (text.replace(str(base), "BASE") for text in (done.stdout, done.stderr))
            results.append((done, self.snapshot(base)))
        (python, python_files), (native, native_files) = results
        self.assertEqual(self.clean(native.stdout), self.clean(python.stdout), "stdout")
        self.assertEqual(self.clean(native.stderr), self.clean(python.stderr), "stderr")
        self.assertEqual(native.returncode, python.returncode, native.stderr)
        self.assertEqual(native_files, python_files)
        return python, python_files

    @staticmethod
    def clean(text):
        return re.sub(r"\d+\.\d+", "N", SystemControlParity.command_message(text))

    @staticmethod
    def command_message(text):
        # Python 3.15 removed the extra quotes around argv in CalledProcessError.
        return re.sub(r"Command (\[.*?\]) returned non-zero", r"Command '\1' returned non-zero", text)

    def snapshot(self, base):
        files = {}
        for path in sorted(base.rglob("*")):
            relative = path.relative_to(base).as_posix()
            if not path.is_file() or relative in ("pm-suspend", "lid-state") or relative.startswith("harness"):
                continue
            text = path.read_text(errors="replace").replace(str(base), "BASE")
            name = path.name
            if name == "lid-sleep.ini":
                text = re.sub(r"(?m)^time=.*$", "time=N", text)
            elif name == "sleep-timing.ini":
                text = re.sub(r"(?m)=.*$", "=N", text)
            elif name == "sleep-journal.jsonl":
                rows = []
                for line in text.splitlines():
                    entry = json.loads(line)
                    for side in ("before", "after"):
                        for key in ("time", "monotonic", "boottime"):
                            if key in entry.get(side, {}): entry[side][key] = "N"
                    if "asleep_seconds" in entry: entry["asleep_seconds"] = "N"
                    rows.append(json.dumps(entry, sort_keys=True))
                text = "\n".join(rows)
            elif name == "suspend.log":
                text = text.replace(str(base), "BASE")
            elif name == "system-hardware.json":
                text = json.dumps(json.loads(text), sort_keys=True)
            files[relative] = self.command_message(text)
        return files

    # ---- the cases ----

    def test_status(self):
        _, _ = self.run_both(["status", "--data", "{data}"])

    def test_status_with_counters_and_unplugged(self):
        def setup(base, sysfs, data):
            (sysfs / "class/power_supply/battery/capacity").unlink()
            (sysfs / "class/power_supply/battery/charge_now").write_text("2501")
            (sysfs / "class/power_supply/battery/charge_full").write_text("5000")
            (sysfs / "class/power_supply/usb/online").write_text("0")
            (sysfs / "class/power_supply/battery/status").write_text("Discharging")

        self.run_both(["status", "--data", "{data}"], setup=setup)

    def test_status_with_nothing(self):
        self.run_both(
            ["status", "--data", "{data}"],
            backlights=(),
            clocks=False,
            trips=False,
            battery=False,
            sleep=False,
            wake=False,
            lid=None
        )

    def test_brightness_and_its_errors(self):
        self.run_both(["brightness", "80", "--data", "{data}"])
        self.run_both(["brightness", "3", "--data", "{data}"])
        self.run_both(["brightness", "--data", "{data}"])
        self.run_both(["brightness", "50", "--data", "{data}"], backlights=())

    def test_volume(self):
        self.run_both(["volume", "40", "--data", "{data}"])
        self.run_both(["volume", "--data", "{data}"])

    def test_power_modes(self):
        for mode in ("1", "2", "3", "0", "7"):
            self.run_both(["power", mode, "--data", "{data}"])
        self.run_both(["power", "2", "--data", "{data}"], clocks=False)

    def test_balanced_game_boost(self):
        # rgds-run only (the Python runner is a test oracle without it): the marker launch_impl.hpp PowerBoost writes
        # holds the GPU at its top clock and lets the CPU reach 1992 MHz in Balanced; the other modes ignore it, and
        # a new session clears a marker a crash left behind.
        base = self.root / "boost"
        sysfs, data = self.build(base)
        env = dict(
            {
                k: v
                for k, v in os.environ.items() if not k.startswith("RGDS_")
            },
            RGDS_SYSTEM_SYSFS=str(sysfs),
            RGDS_SYSTEM_FAKE_VOLUME=str(base / "volume.log"),
            RGDS_HELPERS_LINUX="1",
            RGDS_HELPERS_NO_PYTHON="1"
        )

        def power(mode):
            subprocess.run([str(RUN), "system", "power", mode, "--data", str(data)], env=env, check=True)
            cpu = sysfs / "devices/system/cpu/cpufreq/policy0"
            gpu = sysfs / "class/devfreq/fde60000.gpu"
            return tuple(
                p.read_text().strip()
                for p in (cpu / "scaling_max_freq", gpu / "min_freq", gpu / "max_freq", cpu / "scaling_governor")
            )

        marker = data / "session/power-boost"
        self.assertEqual(power("2"), ("1608000", "400000000", "800000000", "schedutil"))
        marker.parent.mkdir(parents=True, exist_ok=True)
        marker.write_text("1\n")
        self.assertEqual(power("2"), ("1992000", "800000000", "800000000", "schedutil"))
        self.assertEqual(power("1"), ("1416000", "300000000", "600000000", "schedutil"))
        self.assertEqual(power("2"), ("1992000", "800000000", "800000000", "schedutil"))
        subprocess.run(
            [str(RUN), "system", "session-start", "60", "--data",
             str(data)], env=env, check=True, capture_output=True
        )
        self.assertFalse(marker.exists())
        self.assertEqual(power("2"), ("1608000", "400000000", "800000000", "schedutil"))

    def test_restore_ignores_a_throttled_ceiling(self):
        # rgds-run only: a session that starts while the kernel throttles reads a low ceiling. Leaving must not keep it.
        base = self.root / "throttled"
        sysfs, data = self.build(base)
        cpu = sysfs / "devices/system/cpu/cpufreq/policy0/scaling_max_freq"
        gpu = sysfs / "class/devfreq/fde60000.gpu/max_freq"
        cpu.write_text("1104000")
        gpu.write_text("400000000")
        env = dict(
            {
                k: v
                for k, v in os.environ.items() if not k.startswith("RGDS_")
            },
            RGDS_SYSTEM_SYSFS=str(sysfs),
            RGDS_HELPERS_LINUX="1",
            RGDS_HELPERS_NO_PYTHON="1"
        )
        for args in (["power", "2"], ["restore"]):
            subprocess.run([str(RUN), "system", *args, "--data", str(data)], env=env, check=True)
        self.assertEqual(cpu.read_text().strip(), "1992000")
        self.assertEqual(gpu.read_text().strip(), "800000000")

    def test_performance_then_balanced_puts_the_trips_back(self):
        def setup(base, sysfs, data):
            python = base.name == "python"
            command = (
                [sys.executable, "-B", str(self.harness),
                 str(ROOT / "runtime")] if python else [str(RUN), "system"]
            ) + ["power", "3", "--data", str(data)]
            env = dict(os.environ, RGDS_SYSTEM_SYSFS=str(sysfs), RGDS_HELPERS_LINUX="1")
            subprocess.run(command, env=env, check=True, capture_output=True)

        _, files = self.run_both(["power", "2", "--data", "{data}"], setup=setup)
        self.assertEqual(files["sys/class/thermal/thermal_zone0/trip_point_0_temp"].strip(), "70000")

    def test_lid_on_and_off_and_restore(self):
        self.run_both(["lid", "1", "--data", "{data}"])
        self.run_both(["lid", "2", "--data", "{data}"])
        self.run_both(["lid", "1", "--data", "{data}"], wake=False)

        def enabled(base, sysfs, data):
            python = base.name == "python"
            for args in (["lid", "1"], ["brightness", "30"]):
                command = (
                    [sys.executable, "-B", str(self.harness),
                     str(ROOT / "runtime")] if python else [str(RUN), "system"]
                ) + args + ["--data", str(data)]
                env = dict(
                    os.environ,
                    RGDS_SYSTEM_SYSFS=str(sysfs),
                    RGDS_HELPERS_LINUX="1",
                    RGDS_SYSTEM_SUSPEND_HELPER=str(base / "pm-suspend"),
                    RGDS_LID_STATE=str(base / "lid-state")
                )
                stamp = monotonic_python() if python else monotonic_native()
                (base / "lid-state").write_text(f"{stamp} 0\n")
                subprocess.run(command, env=env, check=True, capture_output=True)

        self.run_both(["lid", "0", "--data", "{data}"], setup=enabled)
        _, files = self.run_both(["restore", "--data", "{data}"], setup=enabled)
        self.assertNotIn("userdata/session/system-hardware.json", files)

    def test_session_start(self):
        self.run_both(["session-start", "70", "--power", "2", "--lid", "1", "--data", "{data}"])
        self.run_both(["session-start", "2", "--power", "9", "--data", "{data}"])
        self.run_both(["session-start", "--data", "{data}"])

    def test_power_key_sleep(self):
        _, files = self.run_both(["sleep", "--data", "{data}"], env={"RGDS_CORE": "drastic", "LD_PRELOAD": "x.so"})
        self.assertIn("args: \n", files["suspend.log"])
        self.assertIn("RGDS_CORE: unset LD_PRELOAD: unset", files["suspend.log"])
        self.run_both(["sleep", "--menu-wake", "--menu-close", "--data", "{data}"])

    def test_failed_suspend_helper(self):
        self.run_both(["sleep", "--data", "{data}"], env={"SUSPEND_EXIT": "3"})
        self.run_both(["sleep_lid", "--data", "{data}"], lid=1, env={"SUSPEND_EXIT": "1"})

    def test_lid_sleep(self):
        python, files = self.run_both(["sleep_lid", "--data", "{data}"], lid=1)
        self.assertEqual(python.returncode, 0)
        self.assertIn("state=helper-returned", files["userdata/logs/lid-sleep.ini"])
        self.assertEqual(files["cues.log"], "lid-close\nlid-open\n")

    def test_lid_sleep_cancelled_or_lost(self):
        python, _ = self.run_both(["sleep_lid", "--data", "{data}"], lid=0)
        self.assertEqual(python.returncode, 2)
        python, _ = self.run_both(["sleep_lid", "--data", "{data}"], lid=None)
        self.assertEqual(python.returncode, 2)

    def test_lid_sleep_after_the_menu_dimmed_the_panels(self):
        # one value per side: the path names that side's own sysfs, so each gets its own variable
        results = []
        for kind in ("python", "native"):
            base = self.root / kind
            sysfs, data = self.build(base, lid=1)
            (sysfs / "class/backlight/top/brightness").write_text("3")
            state = base / "lid-state"
            stamp = monotonic_python() if kind == "python" else monotonic_native()
            state.write_text(f"{stamp} 1\n")
            env = {k: v for k, v in os.environ.items() if not k.startswith("RGDS_")}
            env.update(
                RGDS_SYSTEM_SYSFS=str(sysfs),
                RGDS_SYSTEM_SUSPEND_HELPER=str(base / "pm-suspend"),
                RGDS_SYSTEM_FAKE_VOLUME=str(base / "volume.log"),
                RGDS_SYSTEM_FAKE_CUES=str(base / "cues.log"),
                RGDS_SYSTEM_NO_GRACE="1",
                RGDS_LID_STATE=str(state),
                SUSPEND_LOG=str(base / "suspend.log"),
                RGDS_HELPERS_LINUX="1",
                RGDS_HELPERS_NO_PYTHON="1",
                RGDS_SLEEP_BRIGHTNESS=f"{sysfs}/class/backlight/top/brightness=200;/elsewhere/brightness=9;"
                f"{sysfs}/class/backlight/bottom/brightness=x"
            )
            command = (
                [sys.executable, "-B", str(self.harness),
                 str(ROOT / "runtime")] if kind == "python" else [str(RUN), "system"]
            ) + ["sleep_lid", "--data", str(data)]
            done = subprocess.run(command, env=env, cwd=base, capture_output=True, text=True, timeout=60)
            output = [self.clean(text.replace(str(base), "BASE")) for text in (done.stdout, done.stderr)]
            results.append((done.returncode, *output, self.snapshot(base)))
        self.assertEqual(results[1], results[0])
        self.assertEqual(results[0][3]["sys/class/backlight/top/brightness"].strip(), "200")

    def test_independent_without_systemd(self):
        self.run_both(["sleep", "--data", "{data}"], env={"RGDS_SESSION_PLATFORM": "independent"})

    def test_a_held_lock_makes_a_change_wait_then_fail(self):
        holders = []

        def setup(base, sysfs, data):
            lock = data / "session/system-hardware.lock"
            lock.parent.mkdir(parents=True, exist_ok=True)
            stream = lock.open("a")
            fcntl.flock(stream, fcntl.LOCK_EX)
            holders.append(stream)

        self.run_both(["brightness", "60", "--data", "{data}"], setup=setup)
        for stream in holders:
            stream.close()

    def test_rgds_os_suspend_handshake(self):
        """suspend_linux: the request token, the helper, waiting for its post-resume acknowledgement, the request
        cleared; a helper that never acknowledges and one that fails."""
        probe = self.root / "probe"
        subprocess.run(
            ["clang++", "-std=c++17", "-O1", "-Isrc/runtime", "tests/rgds_run_system_probe.cpp", "-o",
             str(probe)] + (["-ldl"] if sys.platform == "linux" else []),
            cwd=ROOT,
            check=True
        )
        helper = self.root / "power"
        helper.write_text(
            """#!/bin/sh
# RG DS OS's power script, faked: acknowledge the request's token (or not), then exit as asked
token=$(cat "$RUNTIME/suspend-request")
echo "$*" > "$RUNTIME/helper-args"
case "$MODE" in
  ack) printf 'token=%s\\nphase=pre\\n' "$token" > "$RUNTIME/suspend-state"
       printf 'token=%s\\nphase=post\\n' "$token" > "$RUNTIME/suspend-state" ;;
  fail) exit 4 ;;
  other) printf 'token=someone-else\\nphase=post\\n' > "$RUNTIME/suspend-state" ;;
esac
"""
        )
        helper.chmod(0o755)
        code = (
            "import sys; sys.path.insert(0, sys.argv[1]); from pathlib import Path; import system_controls as sc\n"
            "sc.time.sleep = lambda s: None if not hasattr(sc, '_n') else None\n"
            "clock = iter(range(0, 10**6, 1))\n"
            "try:\n"
            "    sc.suspend_linux(sys.argv[3:], runtime=Path(sys.argv[2]), clock=lambda: next(clock))\n"
            "    print('returned')\n"
            "except Exception as error:\n"
            "    print('error: ' + str(error)); sys.exit(1)\n"
        )
        for mode in ("ack", "fail", "missing-runtime"):
            outcomes = []
            for kind in ("python", "native"):
                runtime = self.root / ("run-" + mode + "-" + kind)
                if mode != "missing-runtime": runtime.mkdir()
                env = dict(os.environ, RUNTIME=str(runtime), MODE=mode)
                command = (
                    [sys.executable, "-B", "-c", code,
                     str(ROOT /
                         "runtime"), str(runtime)] if kind == "python" else [str(probe), str(runtime)]
                ) + [str(helper), "suspend"]
                done = subprocess.run(command, env=env, capture_output=True, text=True, timeout=30)
                left = sorted(p.name for p in runtime.iterdir()) if runtime.is_dir() else None
                args = (runtime / "helper-args").read_text() if (runtime / "helper-args").exists() else None
                outcomes.append((done.returncode, self.clean(done.stdout.replace(str(helper), "HELPER")), left, args))
            self.assertEqual(outcomes[1], outcomes[0], mode)
            expected = {
                "ack": ("returned", ["helper-args", "suspend-state"], "suspend\n"),
                "fail": (
                    "error: Command '['HELPER', 'suspend']' returned non-zero exit status 4.", ["helper-args"],
                    "suspend\n"
                )
            }.get(mode)
            if expected:  # the request is gone afterwards either way
                self.assertEqual((outcomes[0][1].strip(), outcomes[0][2], outcomes[0][3]), expected, mode)
        self.assertEqual(outcomes[0][1].strip(), "error: OS sleep acknowledgement is unavailable")

    def test_unknown_arguments_and_other_platforms_go_to_python(self):
        # the native side must hand these to Python (99 under RGDS_HELPERS_NO_PYTHON)
        for args in (["status"], ["nap", "--data", "x"], ["brightness", "x", "--data", "x"], ["status", "--bad"]):
            done = subprocess.run(
                [str(RUN), "system"] + args,
                env=dict(os.environ, RGDS_HELPERS_NO_PYTHON="1"),
                capture_output=True,
                text=True
            )
            self.assertEqual(done.returncode, 99, args)
        done = subprocess.run(
            [str(RUN), "system", "status", "--data", str(self.root)],
            env={
                k: v
                for k, v in os.environ.items() if k != "RGDS_HELPERS_LINUX"
            },
            capture_output=True,
            text=True
        )
        if sys.platform != "linux":
            self.assertEqual(
                (done.returncode, done.stderr.strip()), (1, "System control: Hardware controls require Linux")
            )


if __name__ == "__main__":
    unittest.main()
