"""rgds-run's launch plans (src/runtime/plan*.hpp) against runtime/emulators.py's, fixture by fixture.

Each case builds a release, a userdata folder and games in a temporary directory, then runs the same call twice on
identical copies at the same path (game keys hash the path): once in Python, once in C++. The plan (command, cwd,
every environment variable, the display hand-over) and every file the call left under the tree must be the same.
docs/ARCHITECTURE.md#game-runner says why; a difference is a bug in the C++ unless the Python is plainly wrong.
"""
import hashlib
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import unittest
import unittest.mock
import zipfile

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / "runtime"), str(ROOT / "tests")]

import ctr_content
from ctr_fixture import MK7, cartridge, cia, extra_of, mod, state, update_of
import profiles

PROBE = ROOT / "build/host/rgds-run-plan-probe"
RUNNER = ROOT / "build/host/rgds-run"

PY_DRIVER = r'''
import json, sys, traceback
from pathlib import Path
app, mode = Path(sys.argv[1]), sys.argv[2]
sys.path.insert(0, str(app / "runtime"))
import os
if os.environ.get("PROBE_RGDS_OS") == "1":
    import linux_platform
    linux_platform.rgds_os = lambda *args: True
try:
    import emulators
    if mode == "plan":
        core, data, rom, prepare, identity, fresh = sys.argv[3:9]
        plan = emulators.launch_plan(core, app, Path(data), Path(rom), prepare=prepare == "1",
                                     identity=Path(identity) if identity else None, fresh_start=fresh == "1")
        plan.pop("engine_3ds", None)
        out = plan
    elif mode == "resolve":
        rom, data, core = sys.argv[3:6]
        out = {"path": str(emulators.resolve_rom(Path(rom), Path(data), core))}
    else:
        from play_options import system_of, engine_for
        out = {"system": system_of(Path(sys.argv[3])), "engine": engine_for(Path(sys.argv[3]))}
except (ValueError, __import__("zipfile").BadZipFile) as error:  # emulators.main reports both as a refusal
    out = {"error": "ValueError", "message": str(error)}
except OSError as error:
    out = {"error": "OSError", "message": str(error)}
except Exception as error:
    out = {"error": "crash", "message": traceback.format_exc()}
print("@@" + json.dumps(out))
'''

BIOS = {"bios9.bin": 4096, "bios7.bin": 16384, "dsi_bios9.bin": 65536, "dsi_bios7.bin": 65536}


def ds_rom(code=b"ABCE", dsi=False, size=0x2000):
    data = bytearray(size)
    data[0:12] = b"TESTGAME\0\0\0\0"
    data[12:16] = code
    for i in range(0x160, size):
        data[i] = i & 0xff
    if dsi:
        data[0x12] = 3
        data[0x234:0x238] = struct.pack("<I", 0x00030004)
    return bytes(data)


def ds_state(rom_bytes):
    header = rom_bytes[:0x160]
    identity = 1469598103934665603
    for byte in header:
        identity = ((identity ^ byte) * 1099511628211) & 0xffffffffffffffff
    identity ^= len(rom_bytes)
    head_size = 52 + 128 * 96 * 2
    state = bytearray(16 + head_size + 64)
    state[0:4] = b"DSST"
    state[4:8] = struct.pack("<I", 4)
    state[8:12] = b"HEAD"
    state[12:16] = struct.pack("<I", head_size)
    state[16:20] = header[12:16]
    state[20:28] = struct.pack("<Q", identity)
    state[56:60] = struct.pack("<I", 128)
    state[60:64] = struct.pack("<I", 96)
    return bytes(state)


def key(path):
    value = 14695981039346656037
    for byte in str(Path(path).resolve()).encode():
        value = ((value ^ byte) * 1099511628211) & 0xffffffffffffffff
    return "%016x" % value


def snapshot(root):
    """Every file (bytes), directory and link under root; the verified-release memo without its file stamps."""
    found = {}
    for path in sorted(root.rglob("*")):
        rel = path.relative_to(root).as_posix()
        if "__pycache__" in rel: continue
        if path.is_symlink(): found[rel] = ("link", os.readlink(path))
        elif path.is_dir(): found[rel] = ("dir", None)
        elif "cache/verified/" in rel:
            record = json.loads(path.read_text())
            record["files"] = {k: v[1] for k, v in record["files"].items()}
            found[rel] = ("memo", record)
        else:
            found[rel] = ("file", path.read_bytes())
    return found


@unittest.skipUnless(shutil.which("clang++") or shutil.which("c++"), "no C++ compiler")
class RgdsRunPlanTests(unittest.TestCase):
    maxDiff = None

    @classmethod
    def setUpClass(cls):
        compiler = shutil.which("clang++") or shutil.which("c++")
        PROBE.parent.mkdir(parents=True, exist_ok=True)
        subprocess.run(
            [
                compiler, "-std=c++17", "-O0", "-Wall", "-Wextra", "-Werror", "-Isrc/runtime",
                "tests/rgds_run_plan_probe.cpp", "-o",
                str(PROBE)
            ] + ([] if sys.platform == "darwin" else ["-ldl"]),
            cwd=ROOT,
            check=True
        )
        built = subprocess.run([sys.executable, "tools/build_runtime.py", "host"], cwd=ROOT, capture_output=True)
        cls.runner = built.returncode == 0

    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.base = Path(temporary.name).resolve()
        self.template = self.base / "t"
        self.work = self.base / "w"
        t = self.template
        self.app = self.work / "rgds/releases/test-build"
        self.data = self.work / "rgds/userdata"
        app = t / "rgds/releases/test-build"
        (app / "runtime").mkdir(parents=True)
        for source in (ROOT / "runtime").iterdir():
            if source.is_file(): shutil.copy2(source, app / "runtime" / source.name)
        (app / "assets/shaders").mkdir(parents=True)
        shutil.copy2(ROOT / "assets/shaders/catalog.tsv", app / "assets/shaders/catalog.tsv")
        (app / "assets/emulator-profiles").mkdir(parents=True)
        (app / "assets/emulator-profiles/dsperate.ini").write_text("[emu]\nfoo = bar\n\n[video]\nsink=auto\n")
        (app / "assets/fonts").mkdir(parents=True)
        for engine in ("rgds-experimental", "rgds-play"):
            folder = app / "emulators" / engine
            folder.mkdir(parents=True)
            (folder / engine).write_text("#!/bin/sh\n")
            (folder / engine).chmod(0o755)
        (app / "emulators/rgds-experimental/rgds-experimental-vulkan").write_text("#!/bin/sh\n")
        (app / "emulators/rgds-experimental/rgds-experimental-vulkan").chmod(0o755)
        (app / "emulators/rgds-experimental/lib").mkdir()
        (app / "emulators/rgds-experimental/lib/libvulkan_panfrost.so").write_bytes(b"driver")
        (app / "emulators/hooks").mkdir(parents=True)
        (app / "emulators/hooks/librgdsbridge.so").write_bytes(b"bridge")
        (app / "emulators/cheats").mkdir(parents=True)
        (app / "emulators/cheats/usrcheat.dat").write_bytes(b"cheats")
        (app / "VERSION").write_text("1.2.3\n")
        (t / "rgds/userdata/session").mkdir(parents=True)
        (t / "roms/nds").mkdir(parents=True)
        self.rom_bytes = ds_rom()
        (t / "roms/nds/Game.nds").write_bytes(self.rom_bytes)
        self.rom = self.work / "roms/nds/Game.nds"
        self.env = {
            "PATH": os.environ.get("PATH", "/usr/bin:/bin"),
            "HOME": str(self.base),
            "LANG": "C.UTF-8",
            "PYTHONDONTWRITEBYTECODE": "1",
            "RGDS_BIOS_DIR": str(self.work / "bios")
        }

    # ---- helpers ----

    def t(self, relative):
        """A path in the template (what both runs start from)."""
        path = self.template / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        return path

    def fields(self, relative, **values):
        self.t(relative).write_text("".join(f"{k}={v}\n" for k, v in values.items()))

    def run_both(self, mode, *args, env=None):
        environment = dict(self.env, **(env or {}))
        results = []
        for implementation in ("python", "c++"):
            if self.work.exists(): shutil.rmtree(self.work)
            shutil.copytree(self.template, self.work, symlinks=True)
            if implementation == "python":
                command = [sys.executable, "-c", PY_DRIVER, str(self.app), mode, *map(str, args)]
            else:
                order = {
                    "plan": lambda core, data, rom, prepare, identity, fresh:
                    [core, self.app, data, rom, prepare, identity, fresh]
                }
                cargs = order[mode](*args) if mode == "plan" else args
                command = [str(PROBE), mode, *map(str, cargs)]
            done = subprocess.run(command, env=environment, capture_output=True, text=True, cwd=self.base)
            lines = [line for line in done.stdout.splitlines() if line.startswith("@@")]
            self.assertTrue(lines, implementation + " printed nothing:\n" + done.stdout + done.stderr)
            results.append((json.loads(lines[-1][2:]), snapshot(self.work), done.stderr))
        return results

    def same(self, mode, *args, env=None, expect_error=None):
        (py, py_files, py_err), (cc, cc_files, cc_err) = self.run_both(mode, *args, env=env)
        for result in (py, cc):
            if result.get("error") == "crash": self.fail("crash: " + result["message"] + "\n" + py_err + cc_err)
        # sys.executable cannot be the same string from two programs; both must name a python3.
        for result in (py, cc):
            # macOS's CoreFoundation adds this to every Python process's environment; the handheld has none.
            result.get("env", {}).pop("__CF_USER_TEXT_ENCODING", None)
            ra = result.get("env", {}).pop("RGDS_RA_PYTHON", None)
            if ra is not None: self.assertIn("python3", ra)
        if py.get("error") == "OSError" and cc.get("error") == "OSError":
            py.pop("message"), cc.pop("message")
        self.assertEqual(py, cc)
        self.assertEqual(py_files.keys(), cc_files.keys())
        for name in py_files:
            self.assertEqual(py_files[name], cc_files[name], name)
        if expect_error is not None:
            self.assertEqual(py.get("error"), "ValueError")
            self.assertIn(expect_error, py["message"])
        return py

    def plan(self, core="rgds-experimental", rom=None, prepare=True, identity="", fresh=False, env=None, error=None):
        return self.same(
            "plan",
            core,
            self.data,
            rom or self.rom,
            "1" if prepare else "0",
            identity,
            "1" if fresh else "0",
            env=env,
            expect_error=error
        )

    # ---- PlayStation 2 ----

    def test_ps2_uses_the_optional_engine(self):
        # rgds-run only: the Python original knows no ARMSX2 engine (src/runtime/ps2_engine.hpp).
        engine, run = self.base / "armsx2", self.base / "run/ps2"
        for folder in ("bios", "resources", "cheats"):
            (engine / "system" / folder).mkdir(parents=True)
        for name in ("core.so", "armsx2_libretro.so", "system/armsx2-libretro.ini"):
            (engine / name).write_text("fresh")
        shutil.copytree(self.template, self.work, symlinks=True)

        def plan(name, disc=b"disc"):
            rom = self.work / "roms/ps2" / name
            rom.parent.mkdir(parents=True, exist_ok=True)
            rom.write_bytes(disc)
            done = subprocess.run(
                [str(PROBE), "plan", "rgds-play",
                 str(self.app), str(self.data),
                 str(rom), "1", "", "0"],
                env=dict(self.env, RGDS_PS2_ENGINE=str(engine), RGDS_PS2_RUN=str(run)),
                capture_output=True,
                text=True,
                cwd=self.base
            )
            return json.loads([line for line in done.stdout.splitlines() if line.startswith("@@")][-1][2:])

        for _ in range(2):  # again over the folder the last game left
            result = plan("Game.iso")
            command = result["command"]
            self.assertEqual(command[command.index("--core") + 1], str(engine / "core.so"))
            self.assertEqual(command[command.index("--system-dir") + 1], str(run))
            self.assertEqual(result["env"]["MESA_EXTENSION_OVERRIDE"], "-GL_EXT_copy_image")
            self.assertEqual(result["env"]["RGDS_PLAY_FRAME_LIMIT"], "2")
            self.assertEqual(result["env"]["RGDS_PLAY_STRETCH"], "1")
            # Save, Load and autosave as other systems have them; no rewind, whose moments would each take seconds
            self.assertNotIn("RGDS_NO_CHECKPOINTS", result["env"])
            self.assertEqual(result["env"]["RGDS_AUTOSAVE"], "1")
            self.assertEqual(result["env"]["RGDS_PLAY_REWIND"], "0")
            self.assertEqual(result["env"]["LD_LIBRARY_PATH"].split(":")[0], str(engine))
            cards = self.data / "emulators/rgds-play/armsx2/memcards"
            self.assertEqual((run / "pcsx2/memcards").resolve(), cards.resolve())
            self.assertEqual((run / "pcsx2/bios").resolve(), (engine / "system/bios").resolve())
            ini = run / "pcsx2/inis/armsx2-libretro.ini"
            self.assertEqual(ini.read_text(), "fresh")
            ini.write_text("changed by the core")
            (cards / "Mcd001.ps2").write_text("the owner's save")
        self.assertEqual((engine / "system/armsx2-libretro.ini").read_text(), "fresh")
        self.assertEqual((cards / "Mcd001.ps2").read_text(), "the owner's save")
        # Vice City's detail distance: the player's choice, in this disc's patch file only
        patch = engine / "system/cheats/SLUS-20552_248E6126.pnach"
        text = "patch=1,EE,20248800,extended,3C033ECD\npatch=1,EE,20248804,extended,44830800\n"
        patch.write_text(text)
        used = run / "pcsx2/cheats/SLUS-20552_248E6126.pnach"
        for disc, chosen, expected in (
            (b"SLUS_205.52;1", "80", text.replace("3ECD", "3F4D")), (b"SLUS_205.52;1", "7", text),
            (b"disc", "80", text), (b"SLUS_205.52;1", None, text)
        ):
            with self.subTest(disc=disc, chosen=chosen):
                rom = self.work / "roms/ps2/Vice.iso"
                rom.write_bytes(disc)
                settings = self.data / "library" / key(rom) / "vice-city.ini"
                settings.parent.mkdir(parents=True, exist_ok=True)
                settings.unlink(missing_ok=True)
                if chosen:
                    settings.write_text(f"distance={chosen}\n")
                plan("Vice.iso", disc)
                self.assertEqual(used.read_text(), expected)
        self.assertEqual(patch.read_text(), text)
        self.assertIn("No emulator for ps2", plan("Game.isz")["message"])  # not a format it reads: Play!, not here

    # ---- DS ----

    def test_ds_plain_dry_and_prepared(self):
        self.plan(prepare=False)
        plan = self.plan()
        self.assertIn("--no-autoload", plan["command"])

    def test_ds_existing_config_and_per_game_ini_are_merged(self):
        self.t("rgds/userdata/emulators/rgds-experimental/config.ini").write_text(
            "# comment\n[emu]\nkeep : this\nautoload = maybe\n  continued\n\n[custom]\nx=1\n[DEFAULT]\nd = 2\n"
        )
        home = "rgds/userdata/emulators/rgds-experimental/home/.config/dsperate/games/"
        self.t(home + "Game.ini").write_text("[pad]\na = b\n")
        self.t(home + "ABCE.ini").write_text("[keys]\nup = w\n")
        self.plan()

    def test_ds_resume_state_and_battery(self):
        state = ds_state(self.rom_bytes)
        auto = self.t(f"rgds/userdata/library/{key(self.rom)}/auto-rgds-experimental.dss")
        auto.write_bytes(state)
        native = self.t("rgds/userdata/emulators/rgds-experimental/states/ABCE.auto.dss")
        native.write_bytes(state)
        os.utime(native, (time.time() - 100, time.time() - 100))
        plan = self.plan()
        self.assertIn("--load-state", plan["command"])
        self.plan(fresh=True)
        self.fields("rgds/userdata/preferences.ini", auto_load=0)
        self.plan()
        self.plan(env={"RGDS_FORCE_AUTOLOAD": "1"})
        battery = self.t("rgds/userdata/emulators/rgds-experimental/saves/Game.sav")
        battery.write_bytes(b"save")
        os.utime(battery, (time.time() + 50, time.time() + 50))
        self.plan(env={"RGDS_FORCE_AUTOLOAD": "1"})

    def test_ds_resume_state_that_does_not_match(self):
        state = bytearray(ds_state(self.rom_bytes))
        state[4] = 3  # an older format
        self.t(f"rgds/userdata/library/{key(self.rom)}/auto-rgds-experimental.dss").write_bytes(bytes(state))
        self.plan()

    def test_ds_bad_game_code(self):
        self.t("roms/nds/Bad.nds").write_bytes(ds_rom(code=b"A/\x01E"))
        self.plan(rom=self.work / "roms/nds/Bad.nds", error="no valid game code")

    def test_ds_high_resolution(self):
        self.fields(
            f"rgds/userdata/library/{key(self.rom)}/game.ini",
            rgds_scale=2,
            rgds_2d=1,
            rgds_adaptive=0,
            integer_scale=1,
            frameskip=2
        )
        self.plan()
        self.plan(env={"RGDS_VK_SCALE": "3", "DS_ADAPTIVE": "1"})
        self.plan(env={"RGDS_VK_SCALE": "x"})
        self.plan(env={"RGDS_VK_SCALE": "9"})
        self.fields(f"rgds/userdata/library/{key(self.rom)}/game.ini", rgds_scale=25)
        self.plan()
        (self.template / "rgds/releases/test-build/emulators/rgds-experimental/rgds-experimental-vulkan").unlink()
        self.fields(f"rgds/userdata/library/{key(self.rom)}/game.ini", rgds_scale=4)
        self.plan(error="high-resolution renderer is missing")

    def test_ds_automatic_resolution(self):
        library = f"rgds/userdata/library/{key(self.rom)}/"
        file = str(self.work / library / "scale.auto")

        def scale():
            env = self.plan()["env"]
            self.assertEqual(env["RGDS_ACTIVE_SCALE"], env.get("RGDS_VK_SCALE", "1"))
            return env["RGDS_ACTIVE_SCALE"], env.get("RGDS_DS_AUTO"), env.get("RGDS_DS_AUTO_FILE")

        self.fields(library + "game.ini", rgds_scale=0)
        self.assertEqual(scale(), ("2", "1", file))
        for halves, expect in ((5, "25"), (6, "3"), (8, "4"), (4, "2"), (10, "2"), ("x", "2")):
            self.fields(library + "scale.auto", schema=1, halves=halves)
            self.assertEqual(scale(), (expect, "1", file))
        self.fields(library + "game.ini", rgds_scale=3)
        self.assertEqual(scale(), ("3", None, file))  # its own choice, and it may change to Automatic while it runs
        self.fields(library + "game.ini", rgds_scale=0)
        (self.template / "rgds/releases/test-build/emulators/rgds-experimental/rgds-experimental-vulkan").unlink()
        self.assertEqual(scale(), ("1", None, None))

    def test_ds_profile_language_nickname_birthday_accent_and_limits(self):
        self.fields("rgds/userdata/profiles/index.ini", p1="Kid")
        (self.template / "rgds/userdata/profiles/active").write_text("p1\n")
        self.fields("rgds/userdata/profiles/p1/ds.ini", nickname="Åsa\tAnna-Lena Svensson", birthday="2-29")
        (self.template /
         "rgds/userdata/profiles/p1/ui.ini").write_text("accent=3\nlanguage=de-DE\naccent=12\nrumble_strength=5\n")
        self.fields("rgds/userdata/profiles/p1/profile.ini", restricted=1)
        self.fields(f"rgds/userdata/profiles/p1/library/{key(self.rom)}/ds-input.ini", online=1, microphone=0)
        self.plan()
        self.fields("rgds/userdata/profiles/p1/ds.ini", language=3, birthday="13-1", nickname="😀😀😀😀😀😀")
        self.fields(f"rgds/userdata/profiles/p1/library/{key(self.rom)}/ds-input.ini", language=9)
        self.plan()
        (self.template / "rgds/userdata/profiles/active").write_text("p9\n")
        self.plan(error="active profile is missing")

    def test_ds_local_wireless_and_play_together(self):
        self.fields(f"rgds/userdata/library/{key(self.rom)}/game.ini", rgds_scale=2)
        self.fields("rgds/userdata/session/play-together.ini", at=time.time(), rom=self.rom, friend="ab" * 32)
        self.plan(prepare=False)
        self.plan()
        self.fields("rgds/userdata/session/play-together.ini", at=time.time() - 500, rom=self.rom)
        self.plan()
        self.fields(f"rgds/userdata/library/{key(self.rom)}/ds-input.ini", wireless=2, online=2)
        self.plan()
        self.t("rgds/userdata/session/twin-waiting").write_text("")
        self.fields(f"rgds/userdata/library/{key(self.rom)}/ds-input.ini", wireless=1)
        self.plan()

    def test_ds_achievements_and_controls(self):
        self.fields("rgds/userdata/ui.ini", achievements=1)
        self.t("rgds/userdata/private/retroachievements.json").write_text('{"user": "a", "token": "b"}')
        self.fields("rgds/userdata/controls.ini", stick_right_up="a")
        self.plan()
        self.fields(f"rgds/userdata/library/{key(self.rom)}/controls.ini", stick_right_up="none", inherit=0)
        self.plan()

    def test_ds_timezones(self):
        for zone, dst in (
            ("Europe/Oslo", 1), ("Europe/Oslo", 2), ("America/New_York", 1), ("Asia/Kolkata", 2),
            ("Australia/Adelaide", 1), ("UTC", 1), ("Nowhere/City", 1), ("Europe/Oslo", 0)
        ):
            self.fields("rgds/userdata/system.ini", timezone=zone, dst=dst)
            self.plan(prepare=False)

    def test_ds_filters_hooks_and_wayland(self):
        self.fields("rgds/userdata/preferences.ini", filter=4, rgds_direct=1)
        self.plan(env={"WAYLAND_DISPLAY": "wayland-1", "RGDS_TOP_DISPLAY": "DSI-1"})
        self.fields("rgds/userdata/preferences.ini", filter=99)
        self.plan(env={"RGDS_DISABLE_HOOKS": "1"})
        self.plan(
            env={
                "RGDS_SESSION_PLATFORM": "independent",
                "RGDS_TOP_DISPLAY": "1",
                "RGDS_BOTTOM_DISPLAY": "2",
                "LD_PRELOAD": "x",
                "DSFLIP_A": "1",
                "RGDS_CORE": "old",
                "RGDS_FPS": "1"
            }
        )
        self.fields("rgds/userdata/performance.ini", fps=1)
        self.plan(prepare=False)

    def test_ds_cheats_beside_the_game(self):
        self.t("roms/nds/usrcheat.dat").write_bytes(b"own")
        self.plan()

    def test_dsiware(self):
        self.t("roms/nds/Shop.dsi").write_bytes(ds_rom(code=b"KXYZ", dsi=True))
        rom = self.work / "roms/nds/Shop.dsi"
        self.plan(rom=rom, error="BIOS files")
        for name, size in BIOS.items():
            self.t("bios/" + name).write_bytes(b"\0" * size)
        self.plan(rom=rom)
        self.t("roms/nds/Broken.cia").write_bytes(b"\x20\x20\0\0" + b"\0" * 0x3000)
        self.plan(rom=self.work / "roms/nds/Broken.cia", error="not a DSiWare file")

    def test_engine_missing_retired_and_ports(self):
        self.plan(core="melonds", error="retired")
        # ports are planned by rgds-run since phase 2 (tests/test_rgds_run_ports.py)
        self.plan(core="portmaster", prepare=False, error="A port is started from its .sh script")
        shutil.rmtree(self.template / "rgds/releases/test-build/emulators/rgds-experimental")
        self.plan(error="rgds-experimental is missing")

    def test_verified_release(self):
        app = self.template / "rgds/releases/test-build"
        header = bytearray(20)
        header[:6] = b"\x7fELF\x02\x01"
        header[18:20] = b"\xb7\x00"
        self.t("rgds/releases/test-build/bin/rgds-launcher").write_bytes(bytes(header))
        files = {
            path.relative_to(app).as_posix(): hashlib.sha256(path.read_bytes()).hexdigest()
            for path in app.rglob("*") if path.is_file()
        }
        manifest = dict(schema=1, project="rgds", target="aarch64-linux-gnu", build="test-build", files=files)
        (app / "manifest.json").write_text(json.dumps(manifest))
        self.plan()
        (app / "emulators/rgds-experimental/rgds-experimental").write_text("#!/bin/sh\n# changed\n")
        self.plan(error="failed SHA-256")
        (app / "extra.txt").write_text("x")
        self.plan(error="Unlisted files")

    def test_rgds_os_display_paths(self):
        rgds = {"PROBE_RGDS_OS": "1", "RGDS_TOUCH_DEV": "/dev/input/event3"}
        self.plan(env=rgds)
        self.plan(env=dict(rgds, WAYLAND_DISPLAY="wayland-0", SDL_KMSDRM_FIRST="1", DS_PACE="free"))
        self.fields("rgds/userdata/preferences.ini", filter=4)
        self.plan(env=rgds)
        self.fields("rgds/userdata/preferences.ini", filter=0)
        self.fields(f"rgds/userdata/library/{key(self.rom)}/game.ini", rgds_2d=4, rgds_scale=3)
        self.plan(env=rgds)
        self.plan(env=dict(rgds, DS_RGDS_SINK="direct"))
        self.plan(env=dict(rgds, RGDS_DISABLE_HOOKS="1"))
        for relative in ("roms/gba/Zelda.gba", "roms/gbc/Pokemon.gbc"):
            rom = self.play_rom(relative)
            self.plan(core="rgds-play", rom=rom, env=rgds)
            self.plan(core="rgds-play", rom=rom, env=dict(rgds, RGDS_PLAY_CPU="2", WAYLAND_DISPLAY="w"))

    # ---- RG DS Play ----

    def play_rom(self, relative, content=b"game"):
        self.t(relative).write_bytes(content)
        return self.work / relative

    def test_play_handhelds(self):
        for relative in ("roms/gba/Zelda.gba", "roms/gb/Tetris.gb", "roms/gbc/Pokemon.gbc"):
            rom = self.play_rom(relative)
            self.plan(core="rgds-play", rom=rom, prepare=False)
            self.plan(core="rgds-play", rom=rom)

    def test_rewind_is_opt_in(self):
        # Settings > Library > Rewind: off unless ui.ini says rewind=1; an explicit DS_REWIND (benchmarks) wins
        gba = self.play_rom("roms/gba/Zelda.gba")
        plan = self.plan()
        self.assertEqual(plan["env"]["DS_REWIND"], "0")
        self.assertEqual(self.plan(core="rgds-play", rom=gba)["env"]["RGDS_PLAY_REWIND"], "0")
        self.assertEqual(self.plan(env={"DS_REWIND": "1"})["env"]["DS_REWIND"], "1")
        self.t("rgds/userdata/ui.ini").write_text("rewind=1\n")
        self.assertNotIn("DS_REWIND", self.plan()["env"])
        self.assertNotIn("RGDS_PLAY_REWIND", self.plan(core="rgds-play", rom=gba)["env"])

    def test_play_views_filters_and_defaults(self):
        rom = self.play_rom("roms/gba/Zelda.gba")
        self.fields(
            "rgds/userdata/system-defaults/gba.ini",
            fit="smooth",
            second="info",
            frame="indigo",
            filter=0,
            palette="pocket"
        )
        self.plan(core="rgds-play", rom=rom)
        self.fields(
            f"rgds/userdata/library/{key(rom)}/play.ini",
            fit="integer",
            second="swap",
            frame="mine",
            palette="light",
            colour="vivid",
            scale=2
        )
        self.t("rgds/userdata/frames/gba/mine.png").write_bytes(b"png")
        for preset in (33, 35, 36):
            self.fields(f"rgds/userdata/library/{key(rom)}/game.ini", filter=preset)
            self.plan(core="rgds-play", rom=rom)
        self.fields(f"rgds/userdata/library/{key(rom)}/game.ini", filter=4)
        self.fields("rgds/userdata/preferences.ini", filter=6)
        self.plan(core="rgds-play", rom=rom)
        self.fields("rgds/userdata/system-defaults/gba.ini", filter=31, frame="ctr-dark")
        self.plan(core="rgds-play", rom=rom)

    def test_play_auto_state_into_the_slot(self):
        rom = self.play_rom("roms/gba/Zelda.gba")
        self.t(f"rgds/userdata/library/{key(rom)}/auto-rgds-play.dss").write_bytes(b"auto state")
        self.plan(core="rgds-play", rom=rom)
        self.t("rgds/userdata/emulators/rgds-play/states/Zelda_8.dss").write_bytes(b"manual state")
        self.plan(core="rgds-play", rom=rom)

    def test_play_profile_achievements_and_identity(self):
        rom = self.play_rom("roms/gb/Tetris.gb")
        self.fields("rgds/userdata/profiles/index.ini", p2="Me")
        (self.template / "rgds/userdata/profiles/active").write_text("p2")
        self.fields("rgds/userdata/profiles/p2/ui.ini", achievements=1)
        self.t("rgds/userdata/private/retroachievements.json").write_text('{"user": "a", "token": "b"}')
        self.t("rgds/userdata/profiles/p2/README").write_text("")
        self.plan(core="rgds-play", rom=rom)
        other = self.play_rom("roms/gb/Tetris (copy).gb")
        self.plan(core="rgds-play", rom=other, identity=rom)

    def test_play_other_systems_need_their_cores(self):
        for relative in (
            "roms/zxnext/Game.nex", "roms/nes/Mario.nes", "roms/md/Sonic.bin", "roms/psx/Game.cue", "roms/ps2/Game.iso",
            "roms/n64/Mario.z64", "roms/dos/Doom.zip", "roms/3ds/x/Game.swf", "roms/easyrpg/Yume Nikki/RPG_RT.ldb",
            "roms/rpgmaker/Ib.zip"
        ):
            self.plan(core="rgds-play", rom=self.play_rom(relative), prepare=False)

    def test_switch(self):
        rom = self.play_rom("roms/switch/Kart/switch/stk.nro")
        self.plan(core="rgds-play", rom=rom, error="No emulator for Switch games")
        self.t("eden/run.sh").write_text("#!/bin/bash\n")
        engine = {"RGDS_SWITCH_ENGINE": str(self.work / "eden")}
        env = self.plan(core="rgds-play", rom=rom, env=engine)["env"]
        self.assertEqual(env["RGDS_SWITCH_CARD"], str(self.work / "roms/switch/Kart"))
        self.assertEqual((env["RGDS_SWITCH_SIZE"], env["RGDS_NO_CHECKPOINTS"], env["RGDS_MENU_LIVE"]), ("1", "1", "1"))
        self.assertTrue(env["HOME"].startswith(str(self.data)))
        for name, card in (("roms/switch/loose.nro", "roms/switch"), ("roms/switch/switch/a.nro", "roms/switch")):
            env = self.plan(core="rgds-play", rom=self.play_rom(name), env=engine)["env"]
            self.assertEqual(env["RGDS_SWITCH_CARD"], str(self.work / card))
        self.fields(f"rgds/userdata/library/{key(rom)}/switch.ini", size="1280x720")
        self.fields("rgds/userdata/performance.ini", fps=1)
        env = self.plan(core="rgds-play", rom=rom, env=engine)["env"]
        self.assertEqual((env["RGDS_SWITCH_SIZE"], env["RGDS_FPS"]), ("3", "1"))
        own = self.play_rom("roms/switch/Own.xci")
        self.plan(core="rgds-play", rom=own, env=engine, error="keys from your own Switch")
        self.t("rgds/userdata/emulators/rgds-play/switch/share/eden/keys/prod.keys").write_text("x")
        env = self.plan(core="rgds-play", rom=own, env=engine)["env"]
        self.assertEqual(env["RGDS_SWITCH_CARD"], env["HOME"] + "/sdmc")

    def test_three_ds(self):
        rom = self.play_rom(
            "roms/3ds/Mario.3ds", b"\0" * 0x100 + b"NCSD" + b"\0" * 4 + b"\x00\x07\x03\0\0\0\x04\0" + b"\0" * 0xf0
        )
        self.plan(core="rgds-play", rom=rom)
        # a copy to the card that was cut short: nothing starts (Tanuki3DS would show a game list of its own)
        whole = rom.read_bytes()[:0x120] + struct.pack("<II", 1, 2) + bytes(0xd8)
        broken = "damaged or incomplete"
        for name, content, error in (
            ("Empty.cci", b"", broken), ("Short.cci", whole + bytes(0x3ff), broken),
            ("Trimmed.cci", whole + bytes(0x400), "No emulator"), ("Other.3ds", bytes(0x400), broken),
            ("Short.cxi", bytes(0x100) + b"NCCH" + struct.pack("<I", 2) + bytes(0xf8),
             broken), ("Home.3dsx", b"3DSX" + bytes(0x40), "No emulator"), ("Home2.3dsx", b"", broken)
        ):
            self.plan(core="rgds-play", rom=self.play_rom("roms/3ds/" + name, content), error=error)
        self.fields(f"rgds/userdata/library/{key(rom)}/game.ini", engine_3ds=1)
        self.plan(core="rgds-play", rom=rom, error="no Pocket Native build")
        for folder in ("", "Pocket Native/games", "pocket-native/games"):
            library = self.t(f"roms/3ds/{folder}/0004000000030700/title.so")
            library.write_bytes(b"so")
            self.plan(core="rgds-play", rom=rom, error="Pocket Native is not installed")
            if folder == "Pocket Native/games":
                paired = self.play_rom("roms/3ds/Pocket Native/roms/0004000000030700.3ds", rom.read_bytes())
                self.fields(f"rgds/userdata/library/{key(paired)}/game.ini", engine_3ds=1)
                self.plan(core="rgds-play", rom=paired, error="Pocket Native is not installed")
            library.unlink()

    def ds3_fixture(self, features="content 1\ncheats 1\nauto-scale 1\nwireless-any 1\n", title=MK7):
        """A 3DS game with local play and an engine that can do what features says; both runs see them."""
        engine = self.t("engine/run.sh").parent
        for name, content in (("run.sh", "#!/bin/sh\n"), ("ctremu.ini", "Volume = 90"), ("features", features)):
            (engine / name).write_text(content)
        self.env.update(RGDS_3DS_ENGINE=str(self.work / "engine"), RGDS_3DS_CONTENT_ROOT=str(self.work / "none"))
        rom = self.play_rom("roms/3ds/Mario.3ds", cartridge(title, services=("nwm::UDS",)))
        self.addons = f"rgds/userdata/library/{key(rom)}/addons.ini"
        self.point = self.t(f"rgds/userdata/library/{key(rom)}/auto-rgds-play.dss")
        return rom

    def content(self, rom, **choices):
        """The content text of a set, as a start on self.work would write it."""
        if self.work.exists(): shutil.rmtree(self.work)
        shutil.copytree(self.template, self.work, symlinks=True)
        with unittest.mock.patch.dict(os.environ, RGDS_3DS_CONTENT_ROOT=str(self.work / "none")):
            chosen = ctr_content.choose(ctr_content.find(rom), ctr_content.Choices(**choices))
        return ctr_content.text(chosen, ctr_content.game_title(rom))

    def left(self):
        """What the last start (the C++ one) wrote for the engine, or None."""
        path = self.data / "session/ctr-content.tsv"
        return path.read_bytes() if path.exists() else None

    def test_three_ds_plain_game(self):
        rom = self.ds3_fixture()
        self.point.write_bytes(b"the machine")
        env = self.plan(core="rgds-play", rom=rom)["env"]
        self.assertEqual(env["RGDS_NATIVE_AUTOLOAD"], "1")
        self.assertEqual((env["RGDS_3DS_SCALE"], env["RGDS_3DS_AUTO"]), ("2", "1"))
        self.assertEqual(env["RGDS_CHEAT_DIR"], str(self.data / "emulators/rgds-play/cheats/3ds"))
        for name in ("RGDS_CTR_CONTENT", "RGDS_CHEATS", "RGDS_CHEAT_DB", "RGDS_CHEAT_SHARED"):
            self.assertNotIn(name, env)
        # an engine from before this: the plan it always had
        cheats = {name: env.pop(name) for name in ("RGDS_CHEAT_DIR", "RGDS_3DS_AUTO", "RGDS_3DS_AUTO_FILE")}
        env["RGDS_3DS_SCALE"] = "1"
        (self.template / "engine/features").unlink()
        self.assertEqual(self.plan(core="rgds-play", rom=rom)["env"], env, cheats)
        mod(self.template / "roms/3ds", {"updates/u.cia": cia(update_of(MK7), 1040), "Game.cia": cia(MK7)})
        self.assertEqual(self.plan(core="rgds-play", rom=rom)["env"], env)
        self.assertIsNone(self.left())
        self.plan(core="rgds-play", rom=self.work / "roms/3ds/Game.cia", error="No emulator")

    def test_three_ds_content(self):
        rom = self.ds3_fixture()
        mod(
            self.template / "roms/3ds", {
                "updates/u.cia": cia(update_of(MK7), 1040),
                "dlc.cia": cia(extra_of(MK7), 1),
                "mods/0004000000030700/HD/romfs/a": b"1"
            }
        )
        self.t("rgds/userdata/session/ctr-content.tsv").write_text("an old one")
        everything = self.content(rom, mods_on={"HD"})
        plain_files = self.content(rom)  # the update and extra content, on as they arrive

        def start(content, loads, **options):
            env = self.plan(core="rgds-play", rom=rom, **options)["env"]
            self.assertEqual(self.left(), content)
            self.assertEqual(env.get("RGDS_CTR_CONTENT"), content and str(self.data / "session/ctr-content.tsv"))
            self.assertEqual("RGDS_NATIVE_AUTOLOAD" in env, loads)
            return env

        start(plain_files, False)
        self.fields(self.addons, schema=1, mod_on_0="HD")
        start(everything, False)
        state(self.point, everything)
        start(everything, True)

        # made with other files: it goes on with those, or starts fresh with the new ones
        self.fields(self.addons, schema=1)
        start(everything, True)
        start(plain_files, False, fresh=True)
        self.fields("rgds/userdata/preferences.ini", auto_load=0)  # From the start: nothing is loaded
        start(plain_files, False)
        start(everything, True, env={"RGDS_FORCE_AUTOLOAD": "1"})
        (self.template / "rgds/userdata/preferences.ini").unlink()
        start(None, False, env={"RGDS_CTR_PLAIN": "1"})

        # a point from before the update goes on without it, with the extra content
        state(self.point)
        start(self.content(rom, update=False), True)
        start(None, True, env={"RGDS_CTR_PLAIN": "1"})

        # what the point was made with is gone
        state(self.point, plain_files)
        self.plan(core="rgds-play", rom=rom, prepare=False)
        (self.template / "roms/3ds/dlc.cia").unlink()
        self.plan(core="rgds-play", rom=rom, error="update or mods are missing")
        self.assertEqual((self.work / self.point.relative_to(self.template)).read_bytes(), self.point.read_bytes())
        start(self.content(rom), False, fresh=True)
        state(self.point, b"rgds-content\t2\n")
        self.plan(core="rgds-play", rom=rom, error="update or mods are missing")

    def test_three_ds_wireless(self):
        rom = self.ds3_fixture(title=0x0004000000055d00)
        mod(
            self.template / "roms/3ds", {
                "u.cia": cia(update_of(0x55d00), 5232),
                "mods/0004000000055D00/HD/romfs/a": b"1"
            }
        )
        self.fields(self.addons, mod_on_0="HD")
        self.fields("rgds/userdata/ds.ini", nickname="Kari Nordmann")
        state(self.point)

        def invite():
            self.fields("rgds/userdata/session/play-together.ini", rom=rom, at=time.time(), friend="ab" * 32)
            return self.plan(core="rgds-play", rom=rom)["env"]

        env = invite()
        self.assertEqual(env["RGDS_CTR_WIRELESS"], "CTR00055D00-1470")
        self.assertEqual(env["RGDS_PLAYER_NAME"], "Kari Nordm")
        self.assertEqual((env["RGDS_CHEATS"], env["RGDS_AUTOSAVE"]), ("0", "0"))
        self.assertNotIn("RGDS_NATIVE_AUTOLOAD", env)
        self.assertEqual(self.left(), self.content(rom))  # no mods
        self.fields(self.addons, update=0)
        self.assertEqual(invite()["RGDS_CTR_WIRELESS"], "CTR00055D00")
        self.t("engine/features").write_text("content 1\n")
        self.assertNotIn("RGDS_CTR_WIRELESS", invite())  # this engine knows the tested games only
        self.t("roms/3ds/Mario.3ds").write_bytes(cartridge(MK7))
        self.assertEqual(invite()["RGDS_CTR_WIRELESS"], "CTR00030700")

    def test_three_ds_automatic_resolution(self):
        rom = self.ds3_fixture()
        library = f"rgds/userdata/library/{key(rom)}/"

        def scale():
            env = self.plan(core="rgds-play", rom=rom)["env"]
            return env["RGDS_3DS_SCALE"], env.get("RGDS_3DS_AUTO"), env.get("RGDS_3DS_AUTO_FILE")

        file = str(self.work / library / "scale.auto")
        self.assertEqual(scale(), ("2", "1", file))  # nobody chose
        self.fields(library + "play.ini", scale="2.5")
        self.assertEqual(scale(), ("2.5", None, None))
        self.fields(library + "play.ini", scale="auto")
        self.assertEqual(scale(), ("2", "1", file))
        for quarters, expect in ((6, "1.5"), (4, "1"), (10, "2.5"), (3, "2"), (13, "2"), ("x", "2")):
            self.fields(library + "scale.auto", schema=1, quarters=quarters)
            self.assertEqual(scale(), (expect, "1", file))
        self.t("engine/features").write_text("content 1\n")
        self.assertEqual(scale(), ("1", None, None))

    def test_three_ds_profiles_and_cheats(self):
        rom = self.ds3_fixture()
        self.t("engine/cheats.db").write_bytes(b"RGC1")
        self.fields("rgds/userdata/profiles/index.ini", p2="Me")
        self.t("rgds/userdata/profiles/active").write_text("p2")
        self.fields("rgds/userdata/profiles/p2/profile.ini", restricted=1)
        mine = self.data / "profiles/p2/emulators/rgds-play/cheats/3ds"
        env = self.plan(core="rgds-play", rom=rom)["env"]
        self.assertEqual(env["RGDS_CHEAT_DIR"], str(mine))
        self.assertEqual(env["RGDS_CHEAT_SHARED"], str(self.data / "emulators/rgds-play/cheats/3ds"))
        self.assertEqual(env["RGDS_CHEAT_DB"], str(self.work / "engine/cheats.db"))
        self.assertEqual(env["RGDS_CHEATS"], "0")
        profiles.check_plan({"command": ["x"], "env": env}, self.data, self.data / "profiles/p2", "rgds-play")
        self.fields("rgds/userdata/profiles/p2/profile.ini", restricted=1, cheats=1)
        self.assertNotIn("RGDS_CHEATS", self.plan(core="rgds-play", rom=rom)["env"])

    def test_three_ds_cia_games(self):
        self.ds3_fixture()
        for name, content, error in (
            ("Game.cia", cia(MK7), None), ("Short.cia", cia(MK7)[:-1], "damaged or incomplete"),
            ("Update.cia", cia(update_of(MK7)), "damaged or incomplete"),
            ("Locked.cia", cia(MK7, contents=[(0, b"\xa5" * 0x800)], encrypted=True), "Copy the decrypted file")
        ):
            self.plan(core="rgds-play", rom=self.play_rom("roms/3ds/Racing/" + name, content), error=error)

    # ---- resolve_rom and system_of ----

    def test_resolve_zipped_and_plain_games(self):
        with zipfile.ZipFile(self.t("roms/nds/Zipped.zip"), "w", zipfile.ZIP_DEFLATED) as archive:
            archive.writestr("readme.txt", "hi")
            archive.writestr("folder/Game (E).nds", self.rom_bytes * 4)
        with zipfile.ZipFile(self.t("roms/nds/Two.zip"), "w") as archive:
            archive.writestr("a.nds", b"a")
            archive.writestr("b.nds", b"b")
        with zipfile.ZipFile(self.t("roms/nds/Evil.zip"), "w") as archive:
            archive.writestr("../x.nds", b"a")
        self.t("roms/nds/Bad.zip").write_bytes(b"not a zip")
        for name in ("Zipped.zip", "Two.zip", "Evil.zip", "Bad.zip", "Game.nds", "Missing.nds"):
            self.same("resolve", self.work / "roms/nds" / name, self.data, "rgds-experimental")
        self.same("resolve", self.rom, self.data, "rgds-play")
        self.t("roms/gba/x.txt").write_text("")
        self.same("resolve", self.work / "roms/gba/x.txt", self.data, "rgds-experimental")

    def test_resolve_c64_disks(self):
        with zipfile.ZipFile(self.t("roms/c64/Game.zip"), "w", zipfile.ZIP_DEFLATED) as archive:
            archive.writestr("Game [Side B_ESI].d64", b"b" * 1000)
            archive.writestr("Game [Side A_REM].d64", b"a2" * 500)
            archive.writestr("Game [Side A_ESI].d64", b"a" * 1000)
            archive.writestr("Game Boot.d64", b"boot")
        self.same("resolve", self.work / "roms/c64/Game.zip", self.data, "rgds-play")

    def test_system_of(self):
        with zipfile.ZipFile(self.t("roms/zips/Thing.zip"), "w") as archive:
            archive.writestr("x/track01.bin", b"")
            archive.writestr("x/disc.cue", b"")
        with zipfile.ZipFile(self.t("roms/md/Disc.zip"), "w") as archive:
            archive.writestr("track.bin", b"")
            archive.writestr("disc.cue", b"")
        with zipfile.ZipFile(self.t("roms/gba/App.zip"), "w") as archive:
            archive.writestr("app.ini", b"")
        names = [
            "roms/ps2/Game.iso", "roms/ps2/Game.chd", "roms/ps2/Test.elf", "roms/gba/A.GBA", "roms/zips/Thing.zip",
            "roms/md/Disc.zip", "roms/gba/App.zip", "roms/x/y.7z", "roms/n64/y.7z", "Roms/PICO/cart.png",
            "roms/pico/game.bin", "roms/scummvm/monkey/MONKEY.000", "roms/ports/thing.sh", "roms/apps/x/app.ini",
            "roms/Mega Drive/Sonic.bin", "roms/pce/Disc.cue", "roms/psx/Game.m3u", "roms/arcade/punchout.zip",
            "roms/nds/Game.nds", "roms/x/unknown.xyz", "roms/a/.gba", "roms/c64/game.tap", "roms/dos/x.zip",
            "roms/easyrpg/Yume Nikki/RPG_RT.ldb", "roms/RPG Maker/Ib.zip", "roms/x/Game.easyrpg",
            "roms/x/Folder/RPG_RT.LDB", "roms/3ds/Game.cia", "roms/3DS/x/Game.CIA", "roms/nds/Ware.cia", "roms/Ware.cia"
        ]
        for name in names:
            self.same("system", self.work / name)

    def test_runner_cli_matches_probe(self):
        if not self.runner: self.skipTest("rgds-run does not build right now (another part is mid-edit)")
        if self.work.exists(): shutil.rmtree(self.work)
        shutil.copytree(self.template, self.work, symlinks=True)
        command = ["plan", "--json", "--app", str(self.app), "--data", str(self.data), "--rom", str(self.rom)]
        cli = subprocess.run([str(RUNNER), *command], env=self.env, capture_output=True, text=True, check=True)
        probe = subprocess.run(
            [str(PROBE), "plan", "rgds-experimental",
             str(self.app),
             str(self.data),
             str(self.rom), "0", "", "0"],
            env=self.env,
            capture_output=True,
            text=True,
            check=True
        )
        self.assertEqual(json.loads(cli.stdout), json.loads(probe.stdout.strip()[2:]))


if __name__ == "__main__":
    unittest.main()
