"""rgds-run launch against tests/reference/game_runner.py (the Python runner it replaced), end to end on the same
fixtures (docs/ARCHITECTURE.md#game-runner).

Each case builds a fake engine and a data folder, runs `python3 tests/reference/game_runner.py launch` on it, puts the fixture
back exactly as it was, runs `build/host/rgds-run launch` with the same arguments, and compares what each left behind:
exit codes, engine logs, playtime, save history (the owner's saves), last frames, quick resume and the engine's
environment. rgds-run runs with RGDS_RUN_NO_FALLBACK=1, so a launch it would hand to Python exits 3 and the case is
skipped instead of comparing Python with itself.
"""
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import threading
import time
import unittest

ROOT = Path(__file__).resolve().parents[1]
RUNNER = ROOT / "build/host/rgds-run"
NOT_PORTED = 3


def build_runner():
    subprocess.run(
        [sys.executable, str(ROOT / "tools/build_runtime.py"), "host"], check=True, stdout=subprocess.DEVNULL
    )


def ds_rom(path, code=b"ABCD"):
    path.write_bytes(b"\0" * 12 + code + bytes(496))
    return path


def ds_state(rom, size_extra=0, pixels=b"\x1f\x00"):
    """A DSCore checkpoint for rom that emulators.dsperate_resume_state accepts, with a HEAD thumbnail."""
    header = rom.read_bytes()[:0x160]
    identity = 1469598103934665603
    for byte in header:
        identity = ((identity ^ byte) * 1099511628211) & 0xffffffffffffffff
    identity ^= rom.stat().st_size
    head_size = 52 + 128 * 96 * 2
    state = bytearray(16 + head_size + size_extra)
    state[0:4] = b"DSST"
    state[4:8] = (4).to_bytes(4, "little")
    state[8:12] = b"HEAD"
    state[12:16] = head_size.to_bytes(4, "little")
    state[16:20] = header[12:16]
    state[20:28] = identity.to_bytes(8, "little")
    state[56:60] = (128).to_bytes(4, "little")
    state[60:64] = (96).to_bytes(4, "little")
    state[64:64 + 128 * 96 * 2] = pixels * (128 * 96)
    return bytes(state)


class Fixture:
    def __init__(self, root):
        self.root = root
        self.app = root / "app"
        self.data = root / "data"
        self.bin = root / "bin"
        for folder in (self.app, self.data, self.bin):
            folder.mkdir(parents=True, exist_ok=True)
        # The runner's mixer (audio.Volume): one playback control at 78%.
        amixer = self.bin / "amixer"
        amixer.write_text(
            '#!/bin/sh\ncase "$*" in *sget*) echo "  Front Left: Playback 200 [78%] [on]";; esac\nexit 0\n'
        )
        amixer.chmod(0o755)
        (self.app / "runtime").symlink_to(ROOT / "runtime")
        # The runtime finds the shader catalog beside itself: Python through its resolved path, rgds-run under --app.
        (self.app / "assets").mkdir()
        (self.app / "assets/shaders").symlink_to(ROOT / "assets/shaders")

    def engine(self, script, core="rgds-experimental"):
        path = self.app / "emulators" / core / core
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text("#!/bin/sh\n" + script)
        path.chmod(0o755)
        return path


def snapshot(folder):
    """Every file under folder, with what changes from run to run made comparable."""
    found = {}
    history = {}
    for path in sorted(p for p in folder.rglob("*") if p.is_file() or p.is_symlink()):
        name = path.relative_to(folder).as_posix()
        if name.endswith((".lock",)): continue
        # save-history/<key>/<time_ns>/...: the generations in order, not their times
        parts = name.split("/")
        for at, part in enumerate(parts):
            if parts[0] == "save-history" and part.isdigit() and len(part) > 12:
                key = "/".join(parts[:at])
                order = history.setdefault(key, {})
                order.setdefault(part, len(order))
                parts[at] = "#%d" % order[part]
        name = "/".join(parts)
        content = path.read_bytes() if path.is_file() else b"-> " + os.readlink(path).encode()
        if name.endswith("stats.ini"):
            content = re.sub(rb"last_played=.*\n", b"last_played=*\n", content)
        if name.endswith("sessions.tsv"):
            # one row per session start second: two quick sessions may share one
            content = b"rows" if content.count(b"\n") else b"empty"
        if name.endswith(("direct-display.json", "volume-hud.ini", "emulator.control.resume")):
            content = b"*"
        found[name] = content
    return found


@unittest.skipUnless(sys.platform in ("darwin", "linux"), "POSIX only")
class RgdsRunLaunchTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        build_runner()

    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.base = Path(self.temporary.name).resolve()
        self.f = Fixture(self.base / "fixture")
        self.pristine = self.base / "pristine"

    def env(self, **extra):
        env = dict(os.environ)
        env["PATH"] = str(self.f.bin) + os.pathsep + env.get("PATH", "")
        env["RGDS_RUN_NO_FALLBACK"] = "1"
        for key in ("RGDS_FORCE_AUTOLOAD", "RGDS_START_FRESH", "RGDS_SESSION_PLATFORM"):
            env.pop(key, None)
        env.update(extra)
        return env

    def command(self, which, rom, core="rgds-experimental", extra=()):
        program = [sys.executable, str(ROOT / "tests/reference/game_runner.py")] if which == "python" else [str(RUNNER)]
        return program + [
            "launch", "--app",
            str(self.f.app), "--data",
            str(self.f.data), "--core", core, "--rom",
            str(rom), *extra
        ]

    def freeze(self):
        shutil.copytree(self.f.root, self.pristine, symlinks=True)

    def thaw(self):
        shutil.rmtree(self.f.root)
        shutil.copytree(self.pristine, self.f.root, symlinks=True)

    def run_one(self, which, rom, core="rgds-experimental", env=None, during=None, extra=(), pass_fds=()):
        process = subprocess.Popen(
            self.command(which, rom, core, extra),
            env=env or self.env(),
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            pass_fds=pass_fds
        )
        if during: during(process)
        out, err = process.communicate(timeout=60)
        return process.returncode, out, err

    def both(self, rom, core="rgds-experimental", env=None, during=None, compare=True):
        """(python result, rgds-run result), each (code, stdout, stderr, snapshot)."""
        self.freeze()
        results = {}
        for which in ("python", "rgds-run"):
            self.thaw()
            code, out, err = self.run_one(which, rom, core, env, during)
            results[which] = (code, out, err, snapshot(self.f.data))
        if results["rgds-run"][0] == NOT_PORTED and "unsupported" in results["rgds-run"][2]:
            self.skipTest("rgds-run hands this launch to Python: " + results["rgds-run"][2].strip())
        if compare: self.assertSame(results)
        return results["python"], results["rgds-run"]

    def assertSame(self, results):
        py, cpp = results["python"], results["rgds-run"]
        self.assertEqual(py[0], cpp[0], "exit codes\npython: %s\nrgds-run: %s" % (py[2], cpp[2]))
        self.assertEqual(sorted(py[3]), sorted(cpp[3]), "files left behind")
        for name in py[3]:
            self.assertEqual(py[3][name], cpp[3][name], name)

    # ---- cases ---------------------------------------------------------------------------------------------------

    def test_failed_play_link_skips_twin_search_in_both_profiles(self):
        rom = ds_rom(self.f.root / "game.nds")
        self.f.engine('test -z "$DS_TWIN_WAITING_FILE" && test -z "$RGDS_PLAY_LINK"\n')
        session = self.f.data / "session"
        session.mkdir()
        (session / "play-together.ini").write_text(f"rom={rom}\nat={time.time()}\nfriend={'ab' * 32}\n")
        root = self.f.data / "emulators/rgds-experimental"
        game = root / "home/.config/dsperate/games/ABCD.ini"
        game.parent.mkdir(parents=True)
        game.write_text("[net]\nmode = twin\n")
        # A helper that refuses the link, without touching the host radio.
        (self.f.app / "runtime").unlink()
        (self.f.app / "runtime").mkdir()
        (self.f.app / "runtime/play_link.py"
         ).write_text("import sys, pathlib\npathlib.Path(sys.argv[-1]).write_text('no busy\\n')\nsys.exit(1)\n")
        code, out, err = self.run_one("rgds-run", rom)
        self.assertEqual(code, 0, err)
        self.assertIn("Play link: no busy", out)
        for path in (root / "config.ini", game):
            self.assertIn("mode = off", path.read_text())
            self.assertNotIn("mode = twin", path.read_text())

    def test_plain_launch_leaves_the_same_files(self):
        self.f.engine('echo "engine ran $*"\nexit 0\n')
        rom = ds_rom(self.f.root / "game.nds")
        py, cpp = self.both(rom)
        self.assertEqual(py[0], 0)
        self.assertNotIn("session/core.json", cpp[3])
        self.assertIn("Launching rgds-experimental: " + str(rom), cpp[1])

    def test_engine_failure_keeps_its_output_and_a_crash_copy(self):
        self.f.engine('printf "missing runtime dependency\\n" >&2\nexit 17\n')
        rom = ds_rom(self.f.root / "game.nds")
        py, cpp = self.both(rom)
        self.assertEqual(cpp[0], 17)
        self.assertIn(b"missing runtime dependency", cpp[3]["logs/rgds-experimental-crash.log"])
        self.assertIn("rgds-experimental exited with code 17", cpp[2])

    def test_engine_killed_by_a_signal(self):
        self.f.engine('kill -9 $$\n')
        rom = ds_rom(self.f.root / "game.nds")
        py, cpp = self.both(rom)
        self.assertEqual(cpp[0], 137)

    def test_engine_environment_matches(self):
        self.f.engine(
            'env | sort | grep -v "^RGDS_OVERLAY_FILE=\\|^RGDS_FRAME_STATS=\\|^_=\\|^SHLVL=\\|^PWD=\\|^OLDPWD=" > "$HOME/env.txt"\nexit 0\n'
        )
        theme = self.f.app / "themes/default"
        theme.mkdir(parents=True)
        for mode in ("light", "dark"):
            (theme / (mode + ".ini")
             ).write_text("panel=f0f0f0\nink=101010\nmuted=808080\naccent=3060c0\nline=c0c0c0\nbackground=ffffff\n")
        (self.f.app / "assets/locales").mkdir(parents=True)
        (self.f.app / "assets/locales/de-DE.tsv").write_text("Volume\tLautstärke\nMuted\tStumm\nFast\t\n")
        (self.f.data / "preferences.ini").write_text("language=de-DE\nmode=dark\n")
        (self.f.data / "ui.ini").write_text("accent=12\n")
        rom = ds_rom(self.f.root / "game.nds")
        py, cpp = self.both(rom)
        environment = cpp[3]["emulators/rgds-experimental/home/env.txt"].decode()
        self.assertIn("RGDS_HUD_VOLUME=Lautstärke", environment)
        self.assertIn("RGDS_HUD_THEME=", environment)

    def test_world_hud_uses_its_own_accent(self):
        self.f.engine('printenv RGDS_HUD_THEME > "$HOME/theme.txt"\nexit 0\n')
        pack = Path("themes/worlds/tactile")
        for name in ("palette.ini", "world.ini", "scene.bmp"):
            (self.f.app / pack).mkdir(parents=True, exist_ok=True)
            shutil.copyfile(ROOT / pack / name, self.f.app / pack / name)
        (self.f.data / "ui.ini").write_text("schema=1\nworld=tactile\naccent=12\nhigh_contrast=1\n")
        _, cpp = self.both(ds_rom(self.f.root / "game.nds"))
        hud = cpp[3]["emulators/rgds-experimental/home/theme.txt"].decode()
        colours = dict(
            line.split("=", 1) for line in (ROOT / pack / "palette.ini").read_text().splitlines() if "=" in line
        )
        self.assertEqual(hud.split(",")[3], colours["accent"])

    def test_save_history_is_the_same_and_shared_between_runners(self):
        self.f.engine('exit 0\n')
        rom = ds_rom(self.f.root / "game.nds")
        saves = self.f.data / "emulators/rgds-experimental/saves"
        saves.mkdir(parents=True)
        (saves / "game.sav").write_bytes(b"\x01\x02" * 4096)
        library = self.f.data / "library" / self.key(rom)
        library.mkdir(parents=True)
        (library / "auto-rgds-experimental.dss").write_bytes(ds_state(rom))
        py, cpp = self.both(rom)
        self.assertTrue(any(n.startswith("save-history/") and n.endswith("game.sav") for n in cpp[3]))
        self.assertTrue(any("/resume/" in n for n in cpp[3]))
        # One runner's copy is the other's: no second generation for the same save.
        code, _, err = self.run_one("python", rom)
        self.assertEqual(code, 0, err)
        before = snapshot(self.f.data)
        code, _, err = self.run_one("rgds-run", rom)
        self.assertEqual(code, 0, err)
        after = snapshot(self.f.data)
        self.assertEqual(
            sorted(n for n in before if n.startswith("save-history/")),
            sorted(n for n in after if n.startswith("save-history/"))
        )

    def test_an_earlier_emulators_save_is_imported_once(self):
        self.f.engine('exit 0\n')
        rom = ds_rom(self.f.root / "game.nds")
        old = self.f.data / "emulators/drastic/backup"
        old.mkdir(parents=True)
        (old / "game.dsv").write_bytes(b"\x05" * 100 + b"\x06" * 100 + bytes(122 - 16) + b"|-DESMUME SAVE-|")
        py, cpp = self.both(rom)
        self.assertEqual(len(cpp[3]["emulators/rgds-experimental/saves/game.sav"]), 200)

    def test_resume_point_refused_restarts_fresh(self):
        # DSCore refuses the checkpoint: the runner starts the game again without it (77).
        self.f.engine(
            'echo "run $*" >> "$HOME/runs.txt"\n'
            'case "$*" in *--load-state*) echo "state: cannot load"; exit 1;; esac\nexit 0\n'
        )
        rom = ds_rom(self.f.root / "game.nds")
        (self.f.data / "preferences.ini").write_text("autoload=1\n")
        library = self.f.data / "library" / self.key(rom)
        library.mkdir(parents=True)
        (library / "auto-rgds-experimental.dss").write_bytes(ds_state(rom))
        py, cpp = self.both(rom, env=self.env(RGDS_FORCE_AUTOLOAD="1"))
        runs = cpp[3]["emulators/rgds-experimental/home/runs.txt"].decode().splitlines()
        self.assertEqual(len(runs), 2)
        self.assertIn("--load-state", runs[0])
        self.assertNotIn("--load-state", runs[1])

    def test_last_frame_from_the_menu_capture_and_from_a_checkpoint(self):
        rom = ds_rom(self.f.root / "game.nds")
        key = self.key(rom)
        state = ds_state(rom, pixels=b"\xe0\x07")
        state_path = self.f.data / "library" / key / "auto-rgds-experimental.dss"
        (self.f.root / "state.bin").write_bytes(state)
        self.f.engine('sleep 1\ncp "%s" "%s"\nexit 0\n' % (self.f.root / "state.bin", state_path))
        (self.f.data / "library" / key).mkdir(parents=True)
        (self.f.data / "experience.ini").write_text("quick_resume=1\n")
        py, cpp = self.both(rom)
        self.assertIn("library/%s/last-frame.bmp" % key, cpp[3])
        self.assertIn("resume/candidate.json", cpp[3])
        # the shared menu's capture wins over the checkpoint's picture
        self.thaw()
        self.f.engine(
            'sleep 1\nmkdir -p "%s"\nprintf BMcapture > "%s"\nexit 0\n' %
            (self.f.data / "session", self.f.data / "session/menu-background.bmp")
        )
        self.freeze_again()
        py, cpp = self.both(rom)
        self.assertEqual(cpp[3]["library/%s/last-frame.bmp" % key], b"BMcapture")

    def test_sigterm_ends_the_engine_and_returns_143(self):
        self.f.engine('trap "" TERM\necho started > "$HOME/started"\nwhile :; do sleep 0.1; done\n')
        rom = ds_rom(self.f.root / "game.nds")
        started = self.f.data / "emulators/rgds-experimental/home/started"

        def during(process):
            deadline = time.monotonic() + 20
            while not started.exists() and time.monotonic() < deadline:
                time.sleep(.05)
            time.sleep(.3)
            process.send_signal(signal.SIGTERM)

        py, cpp = self.both(rom, during=during, compare=False)
        self.assertEqual(py[0], 143)
        self.assertEqual(cpp[0], 143)
        self.assertNotIn("session/core.json", cpp[3])
        self.assertIn(b"Exit code: -9", cpp[3]["logs/rgds-experimental.log"])

    def test_display_handoff_waits_for_the_launcher(self):
        self.f.engine('date +%s.%N > "$HOME/began"\nexit 0\n')
        rom = ds_rom(self.f.root / "game.nds")
        self.freeze()
        for which in ("python", "rgds-run"):
            self.thaw()
            ours, theirs = socket.socketpair()
            answered = []

            def launcher():
                ours.settimeout(20)
                self.assertEqual(ours.recv(1), b"R")
                time.sleep(.3)
                answered.append(time.time())
                ours.sendall(b"C")

            thread = threading.Thread(target=launcher)
            thread.start()
            code, out, err = self.run_one(
                which, rom, extra=("--display-handoff-fd", str(theirs.fileno())), pass_fds=(theirs.fileno(),)
            )
            theirs.close()
            thread.join()
            ours.close()
            if which == "rgds-run" and code == NOT_PORTED: self.skipTest(err.strip())
            self.assertEqual(code, 0, err)
            self.assertTrue(answered)

    def test_missing_engine_is_refused_alike(self):
        rom = ds_rom(self.f.root / "game.nds")
        # no engine installed: the same refusal from both
        py, cpp = self.both(rom, compare=False)
        self.assertEqual(py[0], cpp[0])
        self.assertEqual(py[2].strip().splitlines()[-1], cpp[2].strip().splitlines()[-1])

    def test_ports_are_refused_alike_without_portmaster(self):
        # Ports run in rgds-run since phase 2 (tests/test_rgds_run_ports.py); a port with no PortMaster installed is
        # refused the same way by both, before anything starts.
        rom = self.f.root / "port.sh"
        rom.write_text("#!/bin/sh\nexit 0\n")
        env = self.env(RGDS_PORTMASTER_ROOT=str(self.f.root / "portmaster"))
        py, cpp = self.both(rom, core="portmaster", env=env, compare=False)
        self.assertEqual(py[0], cpp[0])
        self.assertEqual(py[2].strip().splitlines()[-1], cpp[2].strip().splitlines()[-1])

    # ---- helpers -------------------------------------------------------------------------------------------------

    def key(self, rom):
        value = 14695981039346656037
        for byte in str(Path(rom).resolve()).encode():
            value = ((value ^ byte) * 1099511628211) & 0xffffffffffffffff
        return "%016x" % value

    def freeze_again(self):
        shutil.rmtree(self.pristine)


if __name__ == "__main__":
    unittest.main()


@unittest.skipUnless(sys.platform in ("darwin", "linux"), "POSIX only")
class UnreadableZipTests(unittest.TestCase):
    """A zip the C++ reader cannot open (bzip2 here) once went to Python; now the player is told what to do."""
    @classmethod
    def setUpClass(cls):
        build_runner()

    def test_a_bzip2_zip_leaves_a_readable_refusal(self):
        import zipfile
        with tempfile.TemporaryDirectory() as temp:
            data = Path(temp) / "data"
            rom = data / "roms/nds/game.zip"
            rom.parent.mkdir(parents=True)
            with zipfile.ZipFile(rom, "w", zipfile.ZIP_BZIP2) as archive:
                archive.writestr("game.nds", b"\0" * 4096)
            result = subprocess.run(
                [str(RUNNER), "launch", "--app",
                 str(ROOT), "--data", str(data), "--rom",
                 str(rom)],
                capture_output=True,
                text=True,
                timeout=60,
                env=dict(os.environ, RGDS_RUN_NO_FALLBACK="1")
            )
            self.assertEqual(result.returncode, 1, result.stderr)
            message = data / "emulators/rgds-play/launch-message.txt"
            self.assertEqual(
                message.read_text().strip(),
                "This zip file cannot be read: unzip the game and copy it to the card again"
            )
