"""`rgds-run media` (src/runtime/media.hpp) against runtime/media.py.

The plan JSON, and a whole launch with a fake rgds-media: the display handoff ('R' then 'C'), the command line and
environment it is given, its log, the slider requests it writes (volume through a fake amixer on PATH, brightness on a
handheld without backlights), the levels file, volume.ini, system.ini and its exit code, and SIGTERM ending it. Python
runs on one copy of the fixture and rgds-run on another at the same path; what they leave must match.
"""
import os
from pathlib import Path
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import time
import unittest

ROOT = Path(__file__).resolve().parents[1]

DRIVER = r'''
#include "media.hpp"
int main(int argc, char** argv) { return rgds::run::media::dispatch(argc, argv); }
'''

# Fake amixer: the DAC's percentage in $MIXER_STATE; every call logged.
AMIXER = r'''#!/bin/sh
echo "$*" >> "$MIXER_STATE.calls"
case "$*" in
  *"sget DAC"*) p=$(cat "$MIXER_STATE" 2>/dev/null || echo 65); echo "  Front Left: Playback 120 [$p%] [-10.00dB]"; echo "  Front Right: Playback 120 [$p%] [-10.00dB]";;
  *"sget"*) exit 1;;
  *"sset DAC playback"*) for a in "$@"; do case "$a" in *%) echo "${a%\%}" > "$MIXER_STATE.$$"; mv "$MIXER_STATE.$$" "$MIXER_STATE";; esac; done;;
  *"cget"*) echo "  : values=off";;
esac
exit 0
'''

# Fake rgds-media: records what it was given, asks for levels like the sliders do, then exits with $FAKE_EXIT.
FAKE = r'''#!/bin/sh
out="$RGDS_FAKE_OUT"
printf '%s\n' "$@" > "$out/argv.txt"
for k in SDL_VIDEODRIVER RGDS_MEDIA_VOLUME_HUD RGDS_MEDIA_CONTROL RGDS_MEDIA_LEVELS RGDS_MEDIA_STATE RGDS_TOUCH_DEV; do
  eval "v=\${$k-unset}"; echo "$k=$v" >> "$out/env.txt"
done
cp "$RGDS_MEDIA_LEVELS" "$out/levels-start.ini" 2>/dev/null
echo "media running"
if [ -n "$FAKE_HANG" ]; then touch "$out/hanging"; trap '' TERM; while :; do sleep 0.05; done; fi
printf 'volume=40\nbrightness=70\n' > "$RGDS_MEDIA_CONTROL"
i=0; while [ -f "$RGDS_MEDIA_CONTROL" ] && [ $i -lt 100 ]; do sleep 0.02; i=$((i+1)); done
sleep 0.9
exit ${FAKE_EXIT:-0}
'''


def build_driver(folder):
    source = Path(folder) / "driver.cpp"
    source.write_text(DRIVER)
    binary = Path(folder) / "rgds-run"
    flags = ["-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror", "-I" + str(ROOT / "src/runtime")]
    if sys.platform != "darwin": flags.append("-ldl")
    subprocess.run([os.environ.get("CXX", "clang++"), *flags, str(source), "-o", str(binary)], check=True)
    return binary


def tree(folder):
    return {
        str(p.relative_to(folder)): p.read_bytes()
        for p in sorted(Path(folder).rglob("*")) if p.is_file() and not p.name.endswith(".calls")
    }


class MediaTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.build = tempfile.TemporaryDirectory(prefix="rgmd-build")
        cls.binary = build_driver(cls.build.name)

    @classmethod
    def tearDownClass(cls):
        cls.build.cleanup()

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(prefix="rgmd")
        self.addCleanup(self.tmp.cleanup)
        self.base = Path(self.tmp.name)
        self.work = self.base / "work"
        self.bin = self.base / "bin"
        self.bin.mkdir()
        (self.bin / "amixer").write_text(AMIXER)
        (self.bin / "amixer").chmod(0o755)

    def fixture(self, with_system_ini=True):
        w = self.work
        app, data = w / "app", w / "data"
        binary = app / "emulators/rgds-media/rgds-media"
        binary.parent.mkdir(parents=True)
        binary.write_text(FAKE)
        binary.chmod(0o755)
        for folder in ("logs", "session", "out"):
            (data / folder).mkdir(parents=True)
        (data / "volume.ini").write_text("schema=1\nvolume=25\n")
        if with_system_ini: (data / "system.ini").write_text("timezone=Europe/Oslo\nbrightness=50\npower=2\n")
        return app, data

    def env(self, **extra):
        return dict(
            os.environ,
            PATH=str(self.bin) + os.pathsep + os.environ["PATH"],
            MIXER_STATE=str(self.work / "mixer"),
            RGDS_FAKE_OUT=str(self.work / "data/out"),
            RGDS_HELPERS_NO_PYTHON="1",
            RGDS_MEDIA_STATE=str(self.work / "data/profiles/p1/media"),
            RGDS_MEDIA_PREFERENCES=str(self.work / "data/profiles/p1/preferences.ini"),
            **extra
        )

    def command(self, runner, app, data, *args):
        head = ["python3", str(ROOT / "runtime/media.py")] if runner == "python" else [str(self.binary), "media"]
        return head + [*args[:1], "--app", str(app), "--data", str(data), *args[1:]]

    def run_both(self, launch, **fixture):
        results = []
        for runner in ("python", "cc"):
            if self.work.exists(): shutil.rmtree(self.work)
            self.work.mkdir()
            app, data = self.fixture(**fixture)
            code, out, err = launch(runner, app, data)
            results.append((code, out, err, tree(self.work)))
            shutil.rmtree(self.base / runner, ignore_errors=True)
            shutil.move(str(self.work), str(self.base / runner))
        (pc, po, pe, pt), (cc, co, ce, ct) = results
        self.assertNotIn("would run Python", ce)
        self.assertEqual(pc, cc, (pe, ce))
        self.assertEqual(po, co)
        self.assertEqual(sorted(pe.splitlines()), sorted(ce.splitlines()))
        self.assertEqual(sorted(pt), sorted(ct))
        for name in pt:
            self.assertEqual(pt[name], ct[name], name)
        return pt

    def test_plan(self):
        def launch(runner, app, data):
            r = subprocess.run(
                self.command(runner, app, data, "plan", "--open", "/data/videos/film.mkv"),
                capture_output=True,
                text=True,
                env=self.env(RGDS_MEDIA_MUSIC_TAB="1")
            )
            return r.returncode, r.stdout, r.stderr

        self.run_both(launch)

    def test_not_installed(self):
        def launch(runner, app, data):
            shutil.rmtree(app / "emulators")
            r = subprocess.run(
                self.command(runner, app, data, "launch"), capture_output=True, text=True, env=self.env()
            )
            return r.returncode, r.stdout, r.stderr

        self.run_both(launch)

    def handoff_launch(self, runner, app, data, extra_env=None, open_file=None):
        ours, theirs = socket.socketpair()
        args = ["launch", "--display-handoff-fd", str(theirs.fileno())]
        if open_file: args += ["--open", open_file]
        process = subprocess.Popen(
            self.command(runner, app, data, *args),
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            env=self.env(**(extra_env or {})),
            pass_fds=(theirs.fileno(),)
        )
        theirs.close()
        ours.settimeout(20)
        self.assertEqual(ours.recv(1), b"R")
        self.assertFalse((data / "out/argv.txt").exists(), "the player started before the launcher let go")
        ours.sendall(b"C")
        out, err = process.communicate(timeout=30)
        ours.close()
        return process.returncode, out, err

    def test_launch_with_sliders(self):
        files = self.run_both(lambda r, a, d: self.handoff_launch(r, a, d, open_file="/data/books/x.epub"))
        self.assertIn("data/session/media-levels.ini", files)
        self.assertEqual(files["data/volume.ini"], b"schema=1\nvolume=40\n")
        self.assertEqual(files["data/system.ini"], b"timezone=Europe/Oslo\nbrightness=70\npower=2\n")

    def test_launch_exit_code_and_no_system_ini(self):
        self.run_both(lambda r, a, d: self.handoff_launch(r, a, d, {"FAKE_EXIT": "3"}), with_system_ini=False)

    def test_sigterm_ends_the_player(self):
        def launch(runner, app, data):
            process = subprocess.Popen(
                self.command(runner, app, data, "launch"),
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                text=True,
                env=self.env(FAKE_HANG="1")
            )
            for _ in range(400):
                if (data / "out/hanging").exists(): break
                time.sleep(.025)
            time.sleep(.2)
            process.send_signal(signal.SIGTERM)
            out, err = process.communicate(timeout=30)
            return process.returncode, out, err

        self.run_both(launch)

    def test_unknown_arguments_go_to_python(self):
        r = subprocess.run(
            [str(self.binary), "media", "launch", "--app", "x", "--data", "y", "--frob"],
            capture_output=True,
            text=True,
            env=self.env()
        )
        self.assertEqual(r.returncode, 99)


if __name__ == "__main__":
    unittest.main()
