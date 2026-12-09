"""rgds-run's PortMaster ports and apps (docs/CPP_RUNTIME_PLAN.md, phase 2) against the Python.

Plans: src/runtime/plan_ports.hpp against runtime/portmaster.py / apps.py, fixture by fixture, on identical copies of
the same tree (the harness of tests/test_rgds_run_plan.py): the plan and every file left under the tree must match.

The runner side (port_runner.PortMenu, drm_lease, held games) needs Linux and root for real: cgroup2, a private mount
namespace, DRM leases. Those run here through rgds-run's test seams (RGDS_RUN_TEST_CGROUPS: a plain folder plays the
cgroup and nothing is mounted or unshared) and are checked against what the Python does, read from its source; the
kernel paths themselves are only exercised on the handheld.
"""
import hashlib
import json
import os
from pathlib import Path
import shutil
import signal
import struct
import subprocess
import sys
import tempfile
import time
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from tests import test_rgds_run_plan as base  # noqa: E402

RUNNER = ROOT / "build/host/rgds-run"


def elf64_needing(name=b"libGL.so.1", size=2048):
    data = bytearray(size)
    data[0:4] = b"\x7fELF"
    data[4], data[5], data[6] = 2, 1, 1
    struct.pack_into("<H", data, 18, 183)
    struct.pack_into("<Q", data, 32, 64)  # e_phoff
    struct.pack_into("<HH", data, 54, 56, 2)  # e_phentsize, e_phnum
    struct.pack_into("<IIQQQQQQ", data, 64, 1, 5, 0, 0, 0, size, size, 0x1000)  # PT_LOAD over the file
    struct.pack_into("<IIQQQQQQ", data, 120, 2, 6, 300, 300, 300, 48, 48, 8)  # PT_DYNAMIC
    struct.pack_into("<qQqQqQ", data, 300, 1, 1, 5, 400, 0, 0)  # DT_NEEDED, DT_STRTAB, DT_NULL
    data[400:400 + len(name) + 2] = b"\0" + name + b"\0"
    return bytes(data)


def elf32_armhf(size=2048):
    data = bytearray(size)
    data[0:4] = b"\x7fELF"
    data[4], data[5], data[6] = 1, 1, 1
    struct.pack_into("<H", data, 18, 40)
    struct.pack_into("<I", data, 28, 52)
    struct.pack_into("<HH", data, 42, 32, 1)
    struct.pack_into("<IIIII", data, 52, 3, 100, 100, 100, 32)
    interp = b"/lib/ld-linux-armhf.so.3"
    data[100:100 + len(interp)] = interp
    return bytes(data)


@unittest.skipUnless(shutil.which("clang++") or shutil.which("c++"), "no C++ compiler")
class RgdsRunPortPlanTests(unittest.TestCase):
    maxDiff = None
    setUpClass = classmethod(base.RgdsRunPlanTests.setUpClass.__func__)
    t = base.RgdsRunPlanTests.t
    fields = base.RgdsRunPlanTests.fields
    run_both = base.RgdsRunPlanTests.run_both

    def setUp(self):
        base.RgdsRunPlanTests.setUp(self)
        app = self.template / "rgds/releases/test-build"
        shutil.copytree(ROOT / "runtime/portmaster_files", app / "runtime/portmaster_files")
        self.pm = self.work / "portmaster"
        self.env["RGDS_PORTMASTER_ROOT"] = str(self.pm)
        self.env["RGDS_APPS_ROOT"] = str(self.work / "apps")

    # ---- fixtures ----

    def compat_hash(self, rgds_os=False):
        files = ROOT / "runtime/portmaster_files"
        names = ("compat-rgds-os.json",
                 "compat-rgds-os-armhf.json") if rgds_os else ("compat.json", "compat-armhf.json")
        digest = hashlib.sha256()
        for name in names:
            if (files / name).is_file(): digest.update((files / name).read_bytes())
        return digest.hexdigest()[:16]

    def install_portmaster(self, compat=True, rgds_os=False, upstream_control=None):
        self.t("portmaster/PortMaster/harbourmaster").write_text("#!/bin/sh\n")
        self.t("portmaster/PortMaster/version").write_text("9.1.2\n")
        if upstream_control is not None: self.t("portmaster/PortMaster/control.txt").write_text(upstream_control)
        if compat:
            self.fields("portmaster/rgds/compat.ini", manifest=self.compat_hash(rgds_os))
            self.t("portmaster/rgds/bin/sed").write_text("#!/bin/sh\n")
            self.t("portmaster/rgds/lib/libx.so").write_text("x")

    def port(self, name="game", attr=None, files=None):
        script = self.t(f"portmaster/ports/{name.title()}.sh")
        script.write_text(f"#!/bin/bash\n# PORTMASTER: {name}.zip, {name.title()}.sh\necho hi\n")
        self.t(f"portmaster/ports/{name}/port.json").write_text(json.dumps({"attr": attr or {}}))
        for relative, content in (files or {}).items():
            path = self.t(f"portmaster/ports/{name}/{relative}")
            path.write_bytes(content) if isinstance(content, bytes) else path.write_text(content)
        return self.work / f"portmaster/ports/{name.title()}.sh"

    def same(self, rom, prepare=True, env=None, error=None):
        (py, py_files,
         py_err), (cc, cc_files, cc_err
                   ) = self.run_both("plan", "portmaster", self.data, rom, "1" if prepare else "0", "", "0", env=env)
        for result in (py, cc):
            if result.get("error") == "crash": self.fail("crash: " + result["message"] + "\n" + py_err + cc_err)
            result.get("env", {}).pop("__CF_USER_TEXT_ENCODING", None)
            result.pop("port", None)  # the shelf name: nothing reads it from a plan
            command = result.get("command") or []
            if command and command[0].endswith(("python3", "python")) or "python3" in (command[:1] or [""])[0]:
                command[0] = "python3"
        if py.get("error") == "OSError" and cc.get("error") == "OSError":
            py.pop("message"), cc.pop("message")
        self.assertEqual(py, cc)

        def normal(files):
            out = {}
            for name, value in files.items():
                if name.endswith("portmaster/rgds.ini") and value[0] == "file":
                    value = ("file", b"".join(l for l in value[1].splitlines(True) if not l.startswith(b"applied=")))
                out[name] = value
            return out

        py_files, cc_files = normal(py_files), normal(cc_files)
        self.assertEqual(py_files.keys(), cc_files.keys())
        for name in py_files:
            self.assertEqual(py_files[name], cc_files[name], name)
        if error is not None:
            self.assertEqual(py.get("error"), "ValueError")
            self.assertIn(error, py["message"])
        return py

    # ---- ports ----

    def test_a_port_writes_our_files_and_runs_its_script(self):
        self.install_portmaster(upstream_control="upstream control\n")
        rom = self.port()
        plan = self.same(rom)
        self.assertEqual(plan["command"], ["bash", str(rom)])
        self.assertEqual(plan["env"]["HOME"], str(self.pm / "home"))
        self.assertIn(str(self.pm / "rgds/bin"), plan["env"]["PATH"])
        self.same(rom, prepare=False)

    def test_our_files_are_left_alone_when_current_and_the_record_follows_the_version(self):
        self.install_portmaster()
        rom = self.port()
        # Prepared once in Python, as the template both runs start from.
        env = dict(self.env)
        subprocess.run(
            [
                sys.executable, "-c", base.PY_DRIVER,
                str(self.template / "rgds/releases/test-build"), "plan", "portmaster",
                str(self.template / "rgds/userdata"),
                str(self.template / "portmaster/ports/Game.sh"), "1", "", "0"
            ],
            env=dict(env, RGDS_PORTMASTER_ROOT=str(self.template / "portmaster")),
            check=True,
            capture_output=True
        )
        # control.txt names the template's folder; both runs rewrite it the same way at the work path.
        self.same(rom)
        self.t("portmaster/PortMaster/version").write_text("9.2.0\n")
        self.same(rom)

    def test_rg_ds_os_ports_draw_on_kms_with_their_pad(self):
        self.install_portmaster(rgds_os=True)
        rom = self.port()
        plan = self.same(rom, env={"PROBE_RGDS_OS": "1", "WAYLAND_DISPLAY": "wayland-1", "SDL_KMSDRM_FIRST": "1"})
        self.assertEqual(plan["env"]["SDL_VIDEODRIVER"], "kmsdrm")
        self.assertNotIn("WAYLAND_DISPLAY", plan["env"])

    def test_the_portmaster_entry_opens_portmaster(self):
        rom = self.work / "rgds/releases/test-build/runtime/portmaster_files/entry/PortMaster.sh"
        plan = self.same(rom)
        self.assertEqual(plan["command"][1:4], ["-B", str(self.app / "runtime/portmaster.py"), "open"])
        self.install_portmaster()
        self.same(rom)

    def test_a_port_needs_portmaster_installed_and_a_script(self):
        rom = self.port()
        self.same(rom, error="PortMaster is not installed")
        self.install_portmaster()
        other = self.t("portmaster/ports/readme.txt")
        other.write_text("x")
        self.same(self.work / "portmaster/ports/readme.txt", error="A port is started from its .sh script")

    def test_a_pocket_native_kit_launcher_needs_no_portmaster(self):
        # the kit's output copied into ports as it is: <Game>.sh beside pocket-native/ with the game's build
        title = "0004000000030700"
        self.t("portmaster/ports/Mario Kart 7.sh"
               ).write_text(f'#!/bin/bash\nexec "$(dirname "$0")/pocket-native/run.sh" {title}\n')
        self.t("portmaster/ports/pocket-native/run.sh").write_text("#!/bin/bash\n")
        build = self.t(f"portmaster/ports/pocket-native/games/{title}/title.so")
        build.write_bytes(b"\x7fELF")
        rom = self.work / "portmaster/ports/Mario Kart 7.sh"
        plan = self.same(rom)
        self.assertEqual(plan["command"], ["bash", str(rom)])
        # without its build it is any other port again
        build.unlink()
        self.same(rom, error="PortMaster is not installed")

    def test_armhf_ports_get_the_loader_and_their_programs_patched(self):
        self.install_portmaster()
        self.t("portmaster/rgds/armhf/ld-linux-armhf.so.3").write_bytes(b"loader" * 300)
        self.t("portmaster/rgds/armhf/dri/panfrost_dri.so").write_text("dri")
        self.t("portmaster/rgds/armhf/lib/libc.so").write_text("c")
        rom = self.port(attr={"arch": ["armhf"]}, files={"game.armhf": elf32_armhf(), "small": b"tiny"})
        plan = self.same(rom)
        self.assertIn("LIBGL_DRIVERS_PATH", plan["env"])
        patched = (self.work / "portmaster/ports/game/game.armhf").read_bytes()
        self.assertIn(b"/tmp/rgds-ld-armhf.so.3\0", patched)
        # An aarch64 port is left alone.
        rom = self.port("other", attr={"arch": ["armhf", "aarch64"]}, files={"game.armhf": elf32_armhf()})
        self.same(rom)

    def test_gl_ports_get_gl4es(self):
        self.install_portmaster()
        self.t("portmaster/rgds/gl4es/libGL.so.1").write_text("gl4es")
        self.t("portmaster/rgds/gl4es/librgds-gl-attrs.so").write_text("attrs")
        rom = self.port(
            files={
                "bugdom": elf64_needing(),
                "libfoo.so.1.2": elf64_needing(b"libc.so.6"),
                "data.pak": b"x" * 4000
            }
        )
        plan = self.same(rom, env={"LD_PRELOAD": "/x.so"})
        self.assertIn("gl4es", plan["env"]["LD_LIBRARY_PATH"])
        self.assertEqual(plan["env"]["LIBGL_ES"], "2")
        # Weston's runtime brings its own GL; a port with its own libGL too; Ren'Py always needs ours.
        self.same(self.port("weston", attr={"runtime": ["weston_pkg_0.2"]}, files={"bugdom": elf64_needing()}))
        self.same(self.port("own", files={"bugdom": elf64_needing(), "libs/libGL.so.1": b"own"}))
        self.same(self.port("renpy", attr={"runtime": ["renpy_8.1"]}))
        self.same(self.port("plain", files={"game": elf64_needing(b"libSDL2.so"), "x.so": b"\x7fELF"}))

    def test_missing_compat_files_are_installed_and_the_port_starts_anyway(self):
        # offline here: the install (runtime/portmaster.py compat, a child) fails, as it may for a player
        self.install_portmaster(compat=False)
        rom = self.port()
        shutil.rmtree(self.work, ignore_errors=True)
        shutil.copytree(self.template, self.work, symlinks=True)
        tools = self.work / "tools"
        tools.mkdir()
        asked = self.work / "asked.txt"
        (tools / "python3").write_text(f'#!/bin/sh\necho "$@" >> "{asked}"\nexit 1\n')
        (tools / "python3").chmod(0o755)
        done = subprocess.run(
            [str(base.PROBE), "plan", "portmaster",
             str(self.app),
             str(self.data),
             str(rom), "1", "", "0"],
            env=dict(self.env, PATH=f"{tools}{os.pathsep}{self.env['PATH']}"),
            capture_output=True,
            text=True
        )
        result = json.loads([l for l in done.stdout.splitlines() if l.startswith("@@")][-1][2:])
        self.assertNotIn("error", result)
        self.assertIn(f"runtime/portmaster.py compat --app {self.app}", asked.read_text())

    # ---- apps ----

    def make_app(self, name="tool", ini=None, files=None):
        folder = f"apps/{name}"
        self.t(f"{folder}/app.ini").write_text(ini if ini is not None else "name=Tool\nexec=run.sh\n")
        for relative, content in (files if files is not None else {"run.sh": "#!/bin/sh\n"}).items():
            path = self.t(f"{folder}/{relative}")
            path.write_bytes(content) if isinstance(content, bytes) else path.write_text(content)
        return self.work / folder / "app.ini"

    def test_an_app_runs_in_its_folder_with_its_own_data(self):
        rom = self.make_app(
            ini="﻿ name = Tool \nexec=run.sh\nargs=--mode 'two words' \"q\\\"x\" a\\ b\nscreens=both\n",
            files={
                "run.sh": "#!/bin/sh\n",
                "bin/tool": "x",
                "lib/libx.so": "x"
            }
        )
        plan = self.same(rom, env={"WAYLAND_DISPLAY": "wayland-1"})
        self.assertEqual(plan["command"][:2], ["bash", str(self.work / "apps/tool/run.sh")])
        self.assertEqual(plan["command"][2:], ["--mode", "two words", 'q"x', "a b"])
        self.same(rom, prepare=False)
        plan = self.same(rom, env={"PROBE_RGDS_OS": "1"})
        self.assertEqual(plan["env"]["RGDS_SCREENS"], "both")

    def test_app_data_is_the_profiles_own_and_shared_data_is_split_once(self):
        rom = self.make_app()
        self.t("rgds/userdata/apps/tool/notes/n1.txt").write_text("written before profiles kept their own")
        self.t("rgds/userdata/apps/tool/cache/big.bin").write_text("a cache")
        self.t("rgds/userdata/profiles/p2/ds.ini").write_text("name=Kid\n")
        self.t("rgds/userdata/profiles/p3/apps/tool/mine.txt").write_text("already its own")
        self.t("rgds/userdata/profiles/p4/profile.ini").write_text("name=Kid\nrestricted=1\n")
        self.t("rgds/userdata/profiles/index.ini").write_text("[p2]\nname=Kid\n[p3]\nname=Other\n[p4]\nname=Kid\n")
        self.t("rgds/userdata/profiles/active").write_text("p2\n")
        plan = self.same(rom)
        self.assertFalse(self.t("rgds/userdata/profiles/p4/apps/tool").exists())  # a Kid gets none of the owner's
        self.assertEqual(plan["env"]["RGDS_APP_DATA"], str(self.data / "profiles/p2/apps/tool"))
        self.assertEqual(plan["env"]["RGDS_PLAYER_DATA"], str(self.data / "profiles/p2"))
        self.assertEqual(plan["env"]["RGDS_DATA"], str(self.data))
        self.t("rgds/userdata/apps/.per-profile").write_text("split already\n")
        self.same(rom)  # once split, nothing is copied again
        self.t("rgds/userdata/profiles/active").unlink()
        self.same(rom, error="No profile is selected")

    def test_an_app_program_and_its_blockers(self):
        binary = self.make_app("bin", ini="exec=tool\n", files={"tool": "#!/bin/sh\n"})
        (self.template / "apps/bin/tool").chmod(0o755)
        self.same(binary)
        self.same(self.make_app("noexec", ini="exec=tool\n", files={"tool": "x"}), error="is not executable")
        self.same(self.make_app("missing", ini="name=x\n", files={}), error="exec= is missing")
        self.same(self.make_app("outside", ini="exec=../x.sh\n", files={}), error="must be a path inside")
        self.same(self.make_app("gone", ini="exec=nope.sh\n", files={}), error="is not in the folder")
        self.same(self.make_app("arch", ini="exec=run.sh\narch=x86\n"), error="arch= must be")
        self.same(self.make_app("gl", ini="exec=run.sh\ngl=vulkan\n"), error="gl= must be")
        self.same(self.make_app("quote", ini="exec=run.sh\nargs='open\n"), error="args= has an unclosed quote")
        self.same(self.make_app("schema", ini="exec=run.sh\nschema=2\n"), error="schema=2 is not known")
        self.same(self.make_app("newer", ini="exec=run.sh\nmin_core=2.0\n"), error="Needs RG DS Core 2.0")
        self.same(self.make_app("older", ini="exec=run.sh\nmin_core=1.2\n"))

    def test_an_armhf_or_gl4es_app_needs_the_portmaster_libraries(self):
        rom = self.make_app(
            "old", ini="exec=run.sh\narch=armhf\ngl=gl4es\n", files={
                "run.sh": "x",
                "game": elf32_armhf()
            }
        )
        self.same(rom, error="needs the PortMaster libraries")
        self.install_portmaster()
        self.t("portmaster/rgds/armhf/ld-linux-armhf.so.3").write_bytes(b"loader" * 300)
        self.t("portmaster/rgds/armhf/dri/panfrost_dri.so").write_text("dri")
        self.t("portmaster/rgds/gl4es/libGL.so.1").write_text("gl4es")
        plan = self.same(rom)
        self.assertEqual(plan["env"]["LIBGL_GL"], "21")


if __name__ == "__main__":
    unittest.main()

# ---- the runner: port sessions and games held behind Home -------------------------------------------------------

from tests.test_rgds_run_launch import Fixture, build_runner, ds_rom  # noqa: E402

COMPANION = """#!/bin/sh
# The menu helper (rgds-launcher --port-menu) as the runner sees it: ready at once, until it is told to stop.
echo $$ > "$RGDS_MENU_READY_FILE"
echo "$@" > "$(dirname "$RGDS_MENU_READY_FILE")/companion-args"
trap 'exit 0' TERM
while :; do sleep 0.05; done
"""

HELD = r"""
import os, sys, time
control, mode, marker = sys.argv[1:4]
deadline = time.time() + 30
while time.time() < deadline:
    try:
        words = open(control).read().split()
    except OSError:
        words = []
    if len(words) >= 2 and words[1].startswith('unpark'):
        open(marker, 'w').write(words[1])
        if mode == 'answer':
            token, fifo = words[0], words[1].partition(':')[2]
            with open(control + '.result.tmp', 'w') as stream:
                stream.write('token=%s\nstate=unparked\n' % token)
            os.replace(control + '.result.tmp', control + '.result')
            if fifo:
                with open(fifo, 'w') as stream:
                    stream.write('held says hi\n')
            time.sleep(1.0)
            sys.exit(0)
    time.sleep(0.02)
"""


@unittest.skipUnless(sys.platform in ("darwin", "linux"), "POSIX only")
class RgdsRunPortRunnerTests(unittest.TestCase):
    """PortMenu and attach_held through rgds-run launch, with the cgroup and identity seams (see the module doc)."""
    @classmethod
    def setUpClass(cls):
        build_runner()

    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.base = Path(temporary.name).resolve()
        self.f = Fixture(self.base / "fixture")
        companion = self.f.app / "bin/rgds-launcher"
        companion.parent.mkdir(parents=True)
        companion.write_text(COMPANION)
        companion.chmod(0o755)
        self.pm = self.base / "portmaster"
        self.cgroups = self.base / "cgroup"
        (self.pm / "PortMaster").mkdir(parents=True)
        (self.pm / "PortMaster/harbourmaster").write_text("#!/bin/sh\n")
        (self.pm / "PortMaster/version").write_text("9.1.2\n")
        digest = hashlib.sha256()
        for name in ("compat.json", "compat-armhf.json"):
            path = ROOT / "runtime/portmaster_files" / name
            if path.is_file(): digest.update(path.read_bytes())
        (self.pm / "rgds/bin").mkdir(parents=True)
        (self.pm / "rgds/compat.ini").write_text("manifest=%s\n" % digest.hexdigest()[:16])
        self.marker = self.base / "marker"

    def env(self, **extra):
        env = dict(os.environ)
        env["PATH"] = str(self.f.bin) + os.pathsep + env.get("PATH", "")
        for key in ("RGDS_FORCE_AUTOLOAD", "RGDS_START_FRESH", "RGDS_SESSION_PLATFORM"):
            env.pop(key, None)
        env.update(
            RGDS_RUN_NO_FALLBACK="1",
            RGDS_PORTMASTER_ROOT=str(self.pm),
            RGDS_RUN_TEST_CGROUPS=str(self.cgroups),
            RGDS_RUN_TEST_IDENTITY="kill",
            RGDS_HELD_FIFO_DIR=str(self.base / "run")
        )
        env.update(extra)
        return env

    def port(self, body):
        script = self.pm / "ports/Game.sh"
        script.parent.mkdir(parents=True, exist_ok=True)
        script.write_text("#!/bin/bash\n# PORTMASTER: game.zip, Game.sh\n" + body)
        (self.pm / "ports/game").mkdir(exist_ok=True)
        return script

    def launch(self, rom, core="portmaster", during=None, env=None):
        process = subprocess.Popen(
            [
                str(RUNNER), "launch", "--app",
                str(self.f.app), "--data",
                str(self.f.data), "--core", core, "--rom",
                str(rom)
            ],
            env=env or self.env(),
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True
        )
        if during: during(process)
        out, err = process.communicate(timeout=60)
        return process.returncode, out, err

    def wait_for(self, check, seconds=10):
        deadline = time.monotonic() + seconds
        while time.monotonic() < deadline:
            value = check()
            if value: return value
            time.sleep(.02)
        self.fail("timed out waiting")

    def session(self, name):
        return self.f.data / "session" / name

    def alive(self, pid):
        try:
            os.kill(pid, 0)
            return True
        except ProcessLookupError:
            return False

    def ready_pid(self):
        try:
            text = self.session("game-menu.ready").read_text().strip()
            return int(text) if text else None
        except (OSError, ValueError):
            return None

    def finished_cleanly(self):
        self.assertFalse((self.cgroups / "rgds-port").exists(), "the leaf stays")
        for name in ("port-menu.state", "port-status.ini", "game-menu.ready", "core.json"):
            self.assertFalse(self.session(name).exists(), name)

    def test_a_port_runs_in_our_folders_and_its_exit_is_kept(self):
        rom = self.port(f'echo "$HOME|$HM_PORTS_DIR|$RGDS_PORT_STATUS" > "{self.marker}"\nexit 5\n')
        code, out, err = self.launch(rom)
        self.assertEqual(code, 5, err)
        self.assertEqual(
            self.marker.read_text().strip(),
            "%s|%s|%s" % (self.pm / "home", self.pm / "ports", self.session("port-status.ini"))
        )
        # ensure() wrote our files; prepare_binds made the bind target inside our folder.
        self.assertIn("# RG DS Core", (self.pm / "PortMaster/control.txt").read_text())
        self.assertTrue((self.pm / "home/.local/share/PortMaster").is_dir())
        args = self.session("companion-args").read_text().split()
        self.assertEqual(args[:2], ["--port-menu", "--app"])
        self.assertIn("--game-core", args)
        self.finished_cleanly()
        # A port is a game: its playtime is counted.
        key = self.key(rom)
        self.assertIn("sessions=1", (self.f.data / "library" / key / "stats.ini").read_text())

    def test_home_closes_the_port_and_comes_home_normally(self):
        rom = self.port("exec sleep 30\n")
        seen = {}

        def during(process):
            seen["companion"] = self.wait_for(self.ready_pid)
            self.wait_for(
                lambda: (self.cgroups / "rgds-port/cgroup.procs").is_file() and
                (self.cgroups / "rgds-port/cgroup.procs").read_text().strip()
            )
            seen["port"] = int((self.cgroups / "rgds-port/cgroup.procs").read_text().split()[0])
            self.session("emulator.control.home").write_text("")

        code, out, err = self.launch(rom, during=during)
        self.assertEqual(code, 0, err)
        self.assertFalse(self.alive(seen["port"]))
        self.assertFalse(self.alive(seen["companion"]))
        self.finished_cleanly()

    def test_the_menu_opens_freezes_the_port_and_quits_it(self):
        rom = self.port("exec sleep 30\n")
        seen = {}

        def during(process):
            self.wait_for(self.ready_pid)
            self.wait_for(
                lambda: (self.cgroups / "rgds-port/cgroup.procs").is_file() and
                (self.cgroups / "rgds-port/cgroup.procs").read_text().strip()
            )
            self.session("emulator.control.game-menu").write_text("")
            seen["state"] = self.wait_for(
                lambda: "state=menu" in
                (self.session("port-menu.state").read_text()
                 if self.session("port-menu.state").exists() else "") and "menu"
            )
            self.assertIn("state=paused", self.session("game-menu.status").read_text())
            self.session("game-menu.request").write_text("token=t1\naction=quit\n")

        code, out, err = self.launch(rom, during=during)
        self.assertEqual(code, 0, err)
        self.assertIn("RGDS port menu: t1 quit", out)
        self.finished_cleanly()

    def test_a_pocket_native_kit_game_keeps_menu_and_back_for_its_own_menu(self):
        # its engine opens its own menu on Menu and Back: only the home shortcut closes it (RG DS OS, no helper)
        title = "0004000000030700"
        kit = self.pm / "ports/pocket-native"
        (kit / f"games/{title}").mkdir(parents=True)
        (kit / f"games/{title}/title.so").write_bytes(b"\x7fELF")
        (kit / "run.sh").write_text("#!/bin/bash\nexec sleep 30\n")
        (kit / "run.sh").chmod(0o755)
        rom = self.pm / "ports/Game.sh"
        rom.write_text(f'#!/bin/bash\nexec "$(dirname "$0")/pocket-native/run.sh" {title}\n')
        seen = {}

        def during(process):
            procs = self.cgroups / "rgds-port/cgroup.procs"
            self.wait_for(lambda: procs.is_file() and procs.read_text().strip())
            seen["port"] = int(procs.read_text().split()[0])
            for name in ("game-menu", "menu"):
                self.session("emulator.control." + name).write_text("")
                self.wait_for(lambda: not self.session("emulator.control." + name).exists())
                time.sleep(.4)
                self.assertTrue(self.alive(seen["port"]), name)
            self.session("emulator.control.home").write_text("")

        code, out, err = self.launch(rom, during=during, env=self.env(RGDS_RUN_TEST_TWO_SCREENS="1"))
        self.assertEqual(code, 0, err)
        self.assertFalse(self.alive(seen["port"]))
        self.assertFalse(self.session("companion-args").exists(), "a kit game has no helper")
        self.finished_cleanly()

    def test_an_unknown_request_is_answered_and_resume_thaws(self):
        rom = self.port("exec sleep 30\n")

        def during(process):
            self.wait_for(self.ready_pid)
            self.wait_for(
                lambda: (self.cgroups / "rgds-port/cgroup.procs").is_file() and
                (self.cgroups / "rgds-port/cgroup.procs").read_text().strip()
            )
            self.session("emulator.control.game-menu").write_text("")
            self.wait_for(
                lambda: self.session("port-menu.state").exists() and "state=menu" in self.session("port-menu.state").
                read_text()
            )
            self.session("game-menu.request").write_text("token=t1\naction=save\n")
            self.wait_for(lambda: "This is not available for ports." in self.session("game-menu.status").read_text())
            self.session("game-menu.request").write_text("token=t2\naction=resume\n")
            self.wait_for(lambda: "state=idle" in self.session("port-menu.state").read_text())
            self.session("emulator.control.home").write_text("")

        code, out, err = self.launch(rom, during=during)
        self.assertEqual(code, 0, err)

    def test_the_portmaster_entry_counts_no_playtime(self):
        entry = self.f.app / "runtime/portmaster_files/entry/PortMaster.sh"
        # The entry's plan runs portmaster.py open: a stand-in python3 on PATH plays it.
        python = self.f.bin / "python3"
        python.write_text(
            f'#!/bin/sh\ncase "$*" in *portmaster.py*) echo "$*" > "{self.marker}"; exit 0;; esac\n'
            f'exec {sys.executable} "$@"\n'
        )
        python.chmod(0o755)
        code, out, err = self.launch(entry)
        self.assertEqual(code, 0, err)
        self.assertIn("open --app", self.marker.read_text())
        self.assertFalse((self.f.data / "library" / self.key(entry) / "stats.ini").exists())

    # ---- held games ----

    def held(self, rom, mode, core="rgds-experimental"):
        script = self.base / "held.py"
        script.write_text(HELD)
        control = self.session("emulator.control")
        control.parent.mkdir(parents=True, exist_ok=True)
        # Orphaned (sh -c '... &'), as a held game is no child of the next runner.
        launched = subprocess.run(
            [
                "/bin/sh", "-c",
                f'"{sys.executable}" "{script}" "{control}" {mode} "{self.marker}" >/dev/null 2>&1 & echo $!'
            ],
            capture_output=True,
            text=True,
            check=True
        )
        pid = int(launched.stdout.strip())
        self.addCleanup(lambda: self.alive(pid) and os.kill(pid, signal.SIGKILL))
        record = dict(
            pid=pid,
            start="alive",
            core=core,
            rom=str(rom.resolve()),
            started="2026-12-01T08:00:00+00:00",
            env={"RGDS_OVERLAY_FILE": str(self.base / "held-overlay")}
        )
        self.session("held.json").write_text(json.dumps(record))
        return pid

    def test_the_held_game_comes_back_with_its_log(self):
        rom = ds_rom(self.f.root / "game.nds")
        self.f.engine(f'echo started > "{self.base / "engine-started"}"\nexit 0\n')
        pid = self.held(rom, "answer")
        code, out, err = self.launch(rom, core="rgds-experimental")
        self.assertEqual(code, 0, err)
        self.assertIn("Back to the game held behind Home", out)
        self.assertFalse((self.base / "engine-started").exists(), "a fresh engine started")
        self.assertTrue(self.marker.read_text().startswith("unpark:" + str(self.base / "run")))
        self.assertFalse(self.session("held.json").exists())
        self.assertFalse(self.alive(pid))
        logs = "".join(p.read_text(errors="replace") for p in (self.f.data / "logs").rglob("*") if p.is_file())
        self.assertIn("held says hi", logs)

    def test_a_held_game_that_does_not_answer_is_ended_and_the_game_starts(self):
        rom = ds_rom(self.f.root / "game.nds")
        self.f.engine(f'echo started > "{self.base / "engine-started"}"\nexit 0\n')
        pid = self.held(rom, "silent")
        code, out, err = self.launch(rom, core="rgds-experimental")
        self.assertEqual(code, 0, err)
        self.assertIn("did not come back; starting it again", err)
        self.assertTrue((self.base / "engine-started").exists())
        self.wait_for(lambda: not self.alive(pid), 5)

    def test_another_game_ends_the_held_one_first(self):
        rom = ds_rom(self.f.root / "game.nds")
        other = ds_rom(self.f.root / "other.nds", code=b"WXYZ")
        self.f.engine(f'echo started > "{self.base / "engine-started"}"\nexit 0\n')
        pid = self.held(other, "silent")
        code, out, err = self.launch(rom, core="rgds-experimental")
        self.assertEqual(code, 0, err)
        self.assertIn("Ended the game held behind Home: " + str(other.resolve()), out)
        self.assertTrue((self.base / "engine-started").exists())
        self.assertFalse(self.marker.exists())
        self.wait_for(lambda: not self.alive(pid), 5)

    def key(self, rom):
        value = 14695981039346656037
        for byte in str(Path(rom).resolve()).encode():
            value = ((value ^ byte) * 1099511628211) & 0xffffffffffffffff
        return "%016x" % value
