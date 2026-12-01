"""rgds-run's helpers (src/runtime/helpers*.hpp) against the Python scripts they replace, on identical fixtures.

Each case runs the Python script and `rgds-run <helper>` on two copies of the same fixture and compares what they leave:
status files, written files, exit codes, output. System files live under a test root (RGDS_HELPERS_SYSROOT for the
C++; the Python modules' constants patched to the same root), and system commands are fakes on PATH.
"""
import os
from pathlib import Path
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import textwrap
import threading
import time
import unittest

ROOT = Path(__file__).resolve().parents[1]
RUNTIME = ROOT / "runtime"

DRIVER = r'''
#include "helpers.hpp"
int main(int argc, char** argv) {
    auto result = rgds::run::helpers::main(argc, argv);
    if (!result) { std::cerr << "not a helper" << std::endl; return 2; }
    return *result;
}
'''

# Runs a runtime script with its system paths moved under a root (argv: root script args...).
HARNESS = r'''
import os, sys, runpy
from pathlib import Path, PosixPath
root, script = Path(sys.argv[1]), sys.argv[2]
sys.argv = [script] + sys.argv[3:]
runtime = os.environ["RGDS_TEST_RUNTIME"]
sys.path.insert(0, runtime)
SYSTEM = ("/etc/", "/run/", "/sys/", "/boot", "/usr/libexec/", "/data/rgds/", "/proc/sys/")
def moved(value):
    text = str(value)
    return root / text.lstrip("/") if text.startswith(SYSTEM) else Path(value)
import linux_platform, wpa_wifi, bluetooth, file_sharing, audio, os_update
linux_platform.rgds_os.__defaults__ = (moved("/etc/os-release"),)
wpa_wifi.HELPER, wpa_wifi.SOCKETS, wpa_wifi.OFF = moved(wpa_wifi.HELPER), moved(wpa_wifi.SOCKETS), moved(wpa_wifi.OFF)
wpa_wifi.WpaWifi.__init__.__defaults__ = (wpa_wifi.SOCKETS, wpa_wifi.OFF, wpa_wifi.Control)
wpa_wifi.Control.__init__.__defaults__ = (wpa_wifi.SOCKETS, moved("/run/rgds"))
bluetooth.BT, bluetooth.HCI = moved(bluetooth.BT), moved(bluetooth.HCI)
file_sharing.USB_HELPER, file_sharing.USB_OFF = moved(file_sharing.USB_HELPER), moved(file_sharing.USB_OFF)
file_sharing.USB_INTERFACE = moved(file_sharing.USB_INTERFACE)
file_sharing.boot_id = lambda: moved("/proc/sys/kernel/random/boot_id").read_text().strip()
audio.CAPTURE_CONF = moved(audio.CAPTURE_CONF)
audio.capture_device.__defaults__ = (audio.CAPTURE_CONF,)
audio.microphone_levels.__defaults__ = (audio.CAPTURE_CONF, audio.microphone_levels.__defaults__[1])
os_update.BOOT, os_update.RUN = moved(os_update.BOOT), moved(os_update.RUN)
os_update.OsUpdater.__init__.__defaults__ = (False, None, os_update.BOOT, os_update.RUN, os_update.TRIAL)
import device_services
device_services.Path = lambda *parts: moved(Path(*parts)) if len(parts) == 1 else Path(*parts)
if script == "device_services.py": sys.exit(device_services.main())
runpy.run_path(os.path.join(runtime, script), run_name="__main__")
'''

# A wpa_supplicant control socket that answers like a connected station (argv: socket path, ready file).
WPA_SERVER = r'''
import socket, sys
path, ready = sys.argv[1], sys.argv[2]
sock = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
sock.bind(path)
open(ready, "w").close()
answers = {
    b"STATUS": b"bssid=aa:bb:cc:dd:ee:ff\nssid=Caf\\xc3\\xa9 \\\"Net\\\"\nwpa_state=COMPLETED\nip_address=192.168.1.7\n",
    b"SIGNAL_POLL": b"RSSI=-61\nLINKSPEED=72\n",
    b"LIST_NETWORKS": b"network id / ssid / bssid / flags\n0\tCafe\tany\t[CURRENT]\n",
}
while True:
    data, peer = sock.recvfrom(4096)
    sock.sendto(b"<3>CTRL-EVENT-SCAN-STARTED", peer)
    sock.sendto(answers.get(data, b"UNKNOWN COMMAND\n"), peer)
'''


def tree(folder):
    """{relative path: bytes, or 'dir'/'link'} for a whole folder."""
    out = {}
    for path in sorted(Path(folder).rglob("*")):
        key = path.relative_to(folder).as_posix()
        if path.is_symlink(): out[key] = "link"
        elif path.is_dir(): out[key] = "dir"
        else: out[key] = path.read_bytes()
    return out


def fake(folder, name, body):
    path = Path(folder) / name
    path.write_text("#!/bin/sh\n" + textwrap.dedent(body))
    path.chmod(0o755)
    return path


class HelpersTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.build = Path(tempfile.mkdtemp(prefix="rgds-helpers-build-"))
        (cls.build / "driver.cpp").write_text(DRIVER)
        (cls.build / "harness.py").write_text(HARNESS)
        (cls.build / "wpa_server.py").write_text(WPA_SERVER)
        cls.binary = cls.build / "bin" / "rgds-run"
        cls.binary.parent.mkdir()
        # rgds-run finds the scripts it hands work to beside itself (<app>/bin/rgds-run) when no --app is given
        (cls.build / "runtime").symlink_to(RUNTIME)
        subprocess.run(
            [
                os.environ.get("CXX", "clang++"), "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror",
                "-I" + str(ROOT / "src/runtime"),
                str(cls.build / "driver.cpp"), "-o",
                str(cls.binary)
            ] + (["-ldl"] if sys.platform != "darwin" else []),
            check=True
        )

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.build, ignore_errors=True)

    def setUp(self):
        # short: AF_UNIX paths are limited to 104 bytes on macOS
        self.work = Path(tempfile.mkdtemp(prefix="rh-", dir="/tmp"))
        self.addCleanup(shutil.rmtree, self.work, ignore_errors=True)
        self.bin = self.work / "fakebin"
        self.bin.mkdir()
        # the release: a manifest, and runtime/ for the scripts rgds-run hands work to
        self.app = self.work / "app"
        (self.app / "runtime").mkdir(parents=True)
        for script in RUNTIME.glob("*.py"):
            (self.app / "runtime" / script.name).symlink_to(script)
        (self.app / "manifest.json").write_text('{"build": "0.9.9-test", "project": "rgds"}')
        self.env = dict(os.environ)
        for key in [k for k in self.env if k.startswith("RGDS_")]:
            self.env.pop(key)
        self.env["PATH"] = str(self.bin) + ":/usr/bin:/bin:/usr/sbin:/sbin"
        self.env["RGDS_TEST_RUNTIME"] = str(RUNTIME)

    # -- running both --
    def python(self, script, args, sysroot=None, cwd=None, **kw):
        if sysroot is None:
            command = [sys.executable, "-B", str(RUNTIME / script), *args]
        else:
            command = [sys.executable, "-B", str(self.build / "harness.py"), str(sysroot), script, *args]
        return subprocess.run(command, env=self.env, capture_output=True, cwd=cwd, timeout=60, **kw)

    def native(self, helper, args, sysroot=None, cwd=None, python=False, **kw):
        env = dict(self.env)
        if not python: env["RGDS_HELPERS_NO_PYTHON"] = "1"  # a hand-over to Python fails the case
        if sysroot is not None: env["RGDS_HELPERS_SYSROOT"] = str(sysroot)
        return subprocess.run(
            [str(self.binary), helper, *args], env=env, capture_output=True, cwd=cwd, timeout=60, **kw
        )

    def twins(self, build):
        """Two identical fixtures: build(folder) makes one."""
        a, b = self.work / "py", self.work / "cc"
        a.mkdir()
        b.mkdir()
        build(a)
        build(b)
        return a, b

    def status(self, folder):
        path = folder / "data/device/status.ini"
        return path.read_text() if path.exists() else None

    # -- device --
    def device_pair(
        self, action, build=None, preview=False, sysroot=lambda folder: None, keep_status=None, python=False
    ):
        def make(folder):
            (folder / "data/device").mkdir(parents=True)
            if keep_status: (folder / "data/device/status.ini").write_text(keep_status)
            if build: build(folder)

        a, b = self.twins(make)
        tail = ["--preview"] if preview else []
        py = self.python(
            "device_services.py",
            [action, "--app", str(self.app), "--data", str(a / "data"), *tail], sysroot(a)
        )
        cc = self.native(
            "device",
            [action, "--app", str(self.app), "--data", str(b / "data"), *tail], sysroot(b), python=python
        )
        self.assertEqual(py.returncode, cc.returncode, (py.stderr, cc.stderr))
        return a, b, py, cc

    def assertSameStatus(self, a, b, replace=()):
        left, right = self.status(a), self.status(b)
        for old, new in replace:
            right = right.replace(old, new) if right else right
        self.assertEqual(left, right)

    def test_device_preview_info_and_simple_operations(self):
        previous = "wifi=1\nconnection=Home\nsharing=1\nwifi_connected=1\nip=10.0.0.2\nusb=0\nbt_9_name=stale\n"
        for action in ("info", "startup-info", "usb-on", "usb-off", "bt-on", "bt-off"):
            with self.subTest(action=action):
                a, b, _, _ = self.device_pair(action, preview=True, keep_status=previous)
                self.assertSameStatus(a, b, replace=[(str(b), str(a))])
                shutil.rmtree(a)
                shutil.rmtree(b)

    def test_device_startup_info_on_the_handheld(self):
        def build(folder):
            (folder / "data/boot.ini").write_text("schema=1\nmode=rgds\nwarning=1\n")

        a, b, _, _ = self.device_pair("startup-info", build, sysroot=lambda f: self.handheld(f, wifi=False))
        self.assertSameStatus(a, b)

    def test_device_clear_cache(self):
        def build(folder):
            (folder / "data/cache/roms/abc").mkdir(parents=True)
            (folder / "data/cache/roms/abc/game.nds").write_bytes(b"x" * 100)
            (folder / "data/library").mkdir()

        a, b, _, _ = self.device_pair("clear-cache", build, preview=True)
        self.assertSameStatus(a, b)
        self.assertEqual(tree(a), tree(b))
        self.assertFalse((b / "data/cache").exists())

        def linked(folder):
            (folder / "elsewhere").mkdir()
            (folder / "data/cache").symlink_to(folder / "elsewhere")

        shutil.rmtree(a)
        shutil.rmtree(b)
        a, b, py, cc = self.device_pair("clear-cache", linked, preview=True)
        self.assertEqual(cc.returncode, 1)
        self.assertSameStatus(a, b)
        self.assertIn("Cache location is invalid.", self.status(b))

    def test_device_storage_preview_totals(self):
        def build(folder):
            data = folder / "data"
            for name, size in (
                ("library/k/cover.png", 5000), ("save-history/g/a.sav", 9000), ("cache/x", 70000), ("ui.ini", 10),
                ("states/s.dss", 3)
            ):
                (data / name).parent.mkdir(parents=True, exist_ok=True)
                (data / name).write_bytes(b"\1" * size)
            for name, size in (("roms/nds/game.nds", 123456), ("music/song.mp3", 4000), ("loose.txt", 77)):
                (folder / name).parent.mkdir(parents=True, exist_ok=True)
                (folder / name).write_bytes(b"\2" * size)
            (folder / "roms/link").symlink_to(folder / "music")

        a, b, _, _ = self.device_pair("storage", build, preview=True)
        self.assertSameStatus(a, b)
        self.assertIn("storage_state=done", self.status(b))

    # -- the handheld's files under a root --
    def handheld(self, folder, wifi=True, bt=True, usb=True, slot=True):
        root = folder / "sys"
        (root / "etc").mkdir(parents=True, exist_ok=True)
        (root / "etc/os-release").write_text('NAME="RG DS OS"\nID=rgds\nPRETTY_NAME="RG DS OS 0.9.9"\n')
        (root / "run/rgds").mkdir(parents=True, exist_ok=True)
        (root / "usr/libexec/rgds").mkdir(parents=True, exist_ok=True)
        (root / "data/rgds").mkdir(parents=True, exist_ok=True)
        if wifi:
            (root / "usr/libexec/rgds/net").write_text("#!/bin/sh\n")
            (root / "run/wpa_supplicant").mkdir(parents=True, exist_ok=True)
        if bt:
            fake(root / "usr/libexec/rgds", "bt", "exit 0\n")
            (root / "sys/class/bluetooth/hci0").mkdir(parents=True, exist_ok=True)
        if usb:
            fake(root / "usr/libexec/rgds", "usb", "echo \"$1\" >> \"$(dirname \"$0\")/usb.calls\"\n")
            (root / "sys/class/udc/fe800000.usb").mkdir(parents=True, exist_ok=True)
            (root / "sys/class/udc/fe800000.usb/state").write_text("configured\n")
            (root / "sys/class/net/usb0").mkdir(parents=True, exist_ok=True)
        if slot:
            (root / "run/rgds/slot").write_text("a\n")
            (root / "run/rgds/disk").write_text("/dev/mmcblk1\n")
            (root / "boot/extlinux").mkdir(parents=True, exist_ok=True)
            (root / "boot/extlinux/extlinux.conf"
             ).write_text("LABEL a\n  KERNEL /a/Image.lz4\nLABEL b\n  KERNEL /b/Image.lz4\n")
            (root / "boot/b").mkdir(parents=True, exist_ok=True)
            (root / "boot/b/Image.lz4").write_bytes(b"kernel")
        return root

    def fake_commands(self):
        fake(self.bin, "pidof", "exit 0\n")
        fake(
            self.bin, "bluetoothctl", """
            case "$*" in
              "devices") printf 'Device 8C:0A:11:22:33:44 Pro Controller\\nDevice AC:C1:22:33:44:55 speaker\\nDevice 5E:09:12:34:F3:6C 5E-09-12-34-F3-6C\\nDevice aa:bb:cc:dd:ee:ff Älg Pad\\n' ;;
              "devices Paired") printf 'Device AC:C1:22:33:44:55 speaker\\n' ;;
              "devices Connected") printf 'Device AC:C1:22:33:44:55 speaker\\n' ;;
            esac
            """
        )
        fake(
            self.bin, "bluealsactl", """
            case "$1" in
              list-pcms) echo /org/bluealsa/hci0/dev_AC_C1_22_33_44_55/a2dpsrc/sink ;;
              info) printf 'Device: x\\nSelected codec: aptX-HD:4\\n' ;;
            esac
            """
        )
        # the other slot "mounted": its release and version appear in the mount point
        fake(
            self.bin, "mount", """
            for last; do :; done
            mkdir -p "$last/usr/share/rgds" "$last/usr/lib"
            echo 0.9.1-older > "$last/usr/share/rgds/active"
            printf 'NAME=x\\nVERSION="0.9.1"\\n' > "$last/usr/lib/os-release"
            """
        )
        fake(self.bin, "umount", 'rm -rf "$1/usr"\n')

    def start_wpa(self, root):
        sockets = root / "run/wpa_supplicant"
        ready = root / "wpa.ready"
        server = subprocess.Popen(
            [sys.executable, str(self.build / "wpa_server.py"),
             str(sockets / "wlan0"),
             str(ready)]
        )
        self.addCleanup(server.wait)
        self.addCleanup(server.kill)
        for _ in range(200):
            if ready.exists(): break
            time.sleep(.01)

    def test_device_info_on_the_handheld(self):
        self.fake_commands()
        (self.app / "os").mkdir()
        shutil.copy(ROOT / "packaging/update_guard.py", self.app / "os/update_guard.py")
        roots = {}

        def sysroot(folder):
            roots[folder.name] = root = self.handheld(folder)
            self.start_wpa(root)
            return root

        a, b, py, cc = self.device_pair("info", sysroot=sysroot)
        self.assertEqual(py.returncode, 0, py.stderr)
        self.assertSameStatus(a, b)
        status = self.status(b)
        for line in (
            "firmware=RG DS OS 0.9.9", "connection=Café \"Net\"", "wifi_signal=78", "ip=192.168.1.7",
            "previous=0.9.1-older", "previous_version=0.9.1", "bt_0_codec=aptX HD", "usb_connected=1", "bt_count=3"
        ):
            self.assertIn(line + "\n", status)
        self.assertFalse(list((roots["cc"] / "run/rgds").glob("wpa-*")))  # the client socket is gone again

    def test_device_info_without_wifi_service_or_slot(self):
        self.fake_commands()
        (self.bin / "pidof").write_text("#!/bin/sh\nexit 1\n")
        for case in ({"wifi": False, "slot": False}, {"wifi": True, "slot": True, "usb": False, "bt": False}):
            with self.subTest(case=case):
                a, b, _, _ = self.device_pair("info", sysroot=lambda f: self.handheld(f, **case))
                self.assertSameStatus(a, b)
                shutil.rmtree(a)
                shutil.rmtree(b)

    def test_device_usb_and_bluetooth_on_the_handheld(self):
        self.fake_commands()
        for action in ("usb-on", "usb-off", "bt-on", "bt-off"):
            with self.subTest(action=action):
                a, b, _, _ = self.device_pair(action, sysroot=lambda f: self.handheld(f))
                self.assertSameStatus(a, b)
                self.assertEqual(tree(a / "sys"), tree(b / "sys"))
                shutil.rmtree(a)
                shutil.rmtree(b)
        # a failing Bluetooth radio
        fake(self.work, "bt-broken", "exit 3\n")

        def broken(folder):
            root = self.handheld(folder)
            fake(root / "usr/libexec/rgds", "bt", "exit 3\n")
            return root

        a, b, py, cc = self.device_pair("bt-on", sysroot=broken)
        self.assertEqual(cc.returncode, 1)
        self.assertSameStatus(a, b)
        self.assertIn("Bluetooth could not start", self.status(b))

    def test_device_operations_not_ported_run_python(self):
        a, b, py, cc = self.device_pair("diagnostics", preview=True, python=True)
        self.assertEqual(cc.returncode, 0, cc.stderr)
        self.assertIn("Device report saved", self.status(b))
        self.assertTrue(list((b / "data/support").glob("report-*.tar.gz")))

    # -- files --
    def files_fixture(self, folder):
        data = folder / "data"
        (data / "library").mkdir(parents=True)
        (data / "library/x.sav").write_bytes(b"save")
        games = folder / "games"
        (games / "gba").mkdir(parents=True)
        (games / "gba/zelda.gba").write_bytes(b"z" * 3000)
        (games / "gba/zelda.sav").write_bytes(b"s" * 10)
        (games / "nds").mkdir()
        (games / "nds/a b.nds").write_bytes(b"n" * 5)
        (games / "nds/sub").mkdir()
        (games / "nds/sub/inner.txt").write_text("inner")
        (games / "readme.txt").write_text("line one\r\nline two\x0bthree\n" + "é" * 200 + "\n")
        (games / "binary.ini").write_bytes(b"a\0b")
        (games / "empty").mkdir()
        trash = data / "trash/20200101-000000"
        trash.mkdir(parents=True)
        (trash / "old.txt").write_text("old")
        os.utime(trash, (0, 0))

    def files_pair(self, command, args, confirmed=False):
        a, b = self.work / "py", self.work / "cc"
        for folder in (a, b):
            if folder.exists(): shutil.rmtree(folder)
            folder.mkdir()
            self.files_fixture(folder)
        results = []
        for folder, run in ((a, self.python), (b, self.native)):
            head = ["--data", str(folder / "data"), "--status", str(folder / "status.ini")]
            if confirmed: head.append("--confirmed")
            tail = [arg.replace("@", str(folder)) for arg in args]
            if run == self.python: results.append(run("files.py", head + [command] + tail))
            else: results.append(run("files", head + [command] + tail))
        py, cc = results
        self.assertEqual(py.returncode, cc.returncode, (command, args, py.stderr, cc.stderr))
        return a, b, py, cc

    def normalised(self, folder, other):
        out = {}
        for key, value in tree(folder).items():
            # the trash batch is named after the second it ran in
            parts = key.split("/")
            if len(parts) >= 3 and parts[:2] == ["data", "trash"] and parts[2] != "20200101-000000": parts[2] = "BATCH"
            if isinstance(value, bytes): value = value.replace(str(folder).encode(), b"@")
            out["/".join(parts)] = value
        return out

    def assertSameFiles(self, a, b):
        self.assertEqual(self.normalised(a, b), self.normalised(b, a))
        left, right = (f / "status.ini" for f in (a, b))
        if left.exists() or right.exists():
            self.assertEqual(left.read_text().replace(str(a), "@"), right.read_text().replace(str(b), "@"))

    def test_files_commands(self):
        cases = [
            ("copy", ["@/games/gba/zelda.gba", "@/games/nds", "--to", "@/games/empty"]),
            ("copy", ["@/games/gba/zelda.gba", "--to", "@/games/gba"]),  # beside itself: "zelda (2).gba"
            ("copy", ["@/games/nds", "--to", "@/games/nds/sub"]),  # into itself
            ("copy", ["@/games/missing", "--to", "@/games/empty"]),
            ("copy", ["@/games/gba/zelda.gba", "--to", "@/games/nowhere"]),
            ("move", ["@/games/nds/a b.nds", "--to", "@/games/empty"]),
            ("move", ["@/games/gba", "--to", "@/games/empty"]),  # has a save: asks first
            ("move", ["@/games/nds/a b.nds", "--to", "@/games/nds"]),  # already there
            ("delete", ["@/games/nds/a b.nds", "@/games/readme.txt"]),
            ("delete", ["@/games/gba/zelda.sav"]),
            ("delete", ["@/data/library/x.sav"]),
            ("delete", ["@/data/trash/20200101-000000/old.txt"]),
            ("delete", ["@/games/nothing"]),
            ("rename", ["@/games/gba/zelda.gba", "Zelda.gba"]),
            ("rename", ["@/games/gba/zelda.gba", "zelda.sav"]),
            ("rename", ["@/games/gba/zelda.gba", "bad:name?"]),
            ("rename", ["@/games/gba/zelda.gba", "ends."]),
            ("rename", ["@/games/gba/zelda.gba", "tab\tname"]),
            ("rename", ["@/games/gba/zelda.gba", "   "]),
            ("rename", ["@/games/gba/zelda.gba", "x" * 256]),
            ("rename", ["@/games/gba/zelda.gba", "new name.gba"]),
            ("mkdir", ["@/games", "New folder"]),
            ("mkdir", ["@/games", "gba"]),
            ("mkdir", ["@/games/none/deeper", "x"]),
            ("empty-trash", []),
        ]
        for command, args in cases:
            with self.subTest(command=command, args=args):
                a, b, _, _ = self.files_pair(command, args)
                self.assertSameFiles(a, b)
        for command, args in (
            ("move", ["@/games/gba", "--to", "@/games/empty"]), ("delete", ["@/games/gba/zelda.sav"])
        ):
            with self.subTest(command=command, confirmed=True):
                a, b, _, _ = self.files_pair(command, args, confirmed=True)
                self.assertSameFiles(a, b)

    def test_files_peek(self):
        import zipfile
        cases = ["readme.txt", "binary.ini", "missing.txt", "game.zip", "broken.zip", "other.bin", "named.zip"]
        a, b = self.work / "py", self.work / "cc"
        for folder in (a, b):
            folder.mkdir()
            self.files_fixture(folder)
            with zipfile.ZipFile(folder / "games/game.zip", "w") as z:
                z.writestr("dir/", b"")
                z.writestr("__MACOSX/._x", b"junk")
                for n in range(14):
                    z.writestr(f"dir/file{n}.bin", b"q" * (n * 700))
            (folder / "games/broken.zip").write_bytes(b"PK not really")
            (folder / "games/other.bin").write_bytes(b"x")
            with zipfile.ZipFile(folder / "games/named.zip", "w") as z:
                info = zipfile.ZipInfo("café/å.txt")
                z.writestr(info, b"x" * 2000000)
                raw = zipfile.ZipInfo("plain.txt")
                z.writestr(raw, b"")
            # a cp437 name (no UTF-8 flag)
            content = (folder / "games/named.zip").read_bytes().replace(b"plain.txt", b"pl\x84in.txt")
            (folder / "games/named.zip").write_bytes(content)
        for name in cases:
            with self.subTest(name=name):
                py = self.python(
                    "files.py",
                    ["--data", str(a / "data"), "peek",
                     str(a / "games" / name), "--out",
                     str(a / "peek/out")]
                )
                cc = self.native(
                    "files",
                    ["--data", str(b / "data"), "peek",
                     str(b / "games" / name), "--out",
                     str(b / "peek/out")]
                )
                self.assertEqual(py.returncode, cc.returncode, (py.stderr, cc.stderr))
                self.assertEqual(
                    (a / "peek/out.txt").read_text().replace(str(a), "@"),
                    (b / "peek/out.txt").read_text().replace(str(b), "@")
                )

    def test_files_extract_and_pictures_run_python(self):
        import zipfile
        a, b = self.work / "py", self.work / "cc"
        for folder in (a, b):
            folder.mkdir()
            self.files_fixture(folder)
            with zipfile.ZipFile(folder / "games/pack.zip", "w", zipfile.ZIP_DEFLATED) as z:
                z.writestr("inside/one.txt", b"hello" * 100)
        py = self.python(
            "files.py",
            ["--data",
             str(a / "data"), "--status",
             str(a / "status.ini"), "extract",
             str(a / "games/pack.zip")]
        )
        cc = self.native(
            "files",
            ["--data",
             str(b / "data"), "--status",
             str(b / "status.ini"), "extract",
             str(b / "games/pack.zip")],
            python=True
        )
        self.assertEqual(py.returncode, cc.returncode)
        self.assertSameFiles(a, b)
        self.assertEqual((b / "games/pack/inside/one.txt").read_bytes(), b"hello" * 100)

    # -- microphone --
    def microphone_pair(self, args, samples):
        (self.work / "pcm.raw").write_bytes(samples)
        fake(self.bin, "arecord", f'cat "{self.work}/pcm.raw"\n')
        fake(self.bin, "amixer", f'echo "$*" >> "{self.work}/amixer.calls"\n')
        data = self.work / "data"
        (data / "session").mkdir(parents=True, exist_ok=True)
        py = self.python("microphone_test.py", ["--data", str(data), *args], sysroot=self.mic_root)
        py_calls = (self.work / "amixer.calls").read_text() if (self.work / "amixer.calls").exists() else ""
        (self.work / "amixer.calls").unlink(missing_ok=True)
        cc = self.native("microphone", ["--data", str(data), *args], sysroot=self.mic_root)
        cc_calls = (self.work / "amixer.calls").read_text() if (self.work / "amixer.calls").exists() else ""
        (self.work / "amixer.calls").unlink(missing_ok=True)
        self.assertEqual(py_calls, cc_calls)
        return py, cc

    def test_microphone_levels_and_record(self):
        import math
        import struct
        samples = b"".join(
            struct.pack("<h",
                        int(9000 * math.sin(n / 7.0)) + 300 + (n % 13) * (n // 1600)) for n in range(16000 * 2)
        )
        self.mic_root = self.work / "microot"
        (self.mic_root / "run/rgds").mkdir(parents=True)
        (self.mic_root / "run/rgds/audio-capture.conf").write_text("pcm.rgds_mic { slave.pcm \"hw:2,0\" }\n")
        py, cc = self.microphone_pair([], samples)
        self.assertEqual(py.stdout, cc.stdout)
        self.assertGreater(py.stdout.count(b"\n"), 30)
        py, cc = self.microphone_pair(["--record"], samples[:9000])
        self.assertEqual(py.stdout, cc.stdout)
        self.assertTrue(cc.stdout.startswith(b"rec\n"))
        # silence and no device file
        (self.mic_root / "run/rgds/audio-capture.conf").unlink()
        py, cc = self.microphone_pair([], b"\0\0" * 4000)
        self.assertEqual(py.stdout, cc.stdout)

    def test_unknown_helper_and_python_switch(self):
        result = self.native(
            "device", ["frobnicate", "--app", str(self.app), "--data",
                       str(self.work / "d")], python=True
        )
        self.assertEqual(result.returncode, 2)  # argparse's refusal, from device_services.py itself
        self.assertIn(b"invalid choice", result.stderr)


if __name__ == "__main__":
    unittest.main()
