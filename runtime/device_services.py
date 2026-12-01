"""NetworkManager Wi-Fi (wpa_supplicant on RG DS OS, wpa_wifi.py) and local maintenance for the RGDS settings
screens."""
import argparse
import hashlib
import io
import json
import os
from pathlib import Path
import platform
import re
import shutil
import signal
import subprocess
import sys
import tarfile
import time
import uuid

sys.dont_write_bytecode = True
from library import read_fields, write_fields

REPORT_FILE_LIMIT = 2 * 1024 * 1024
# the second card's mount helper on RG DS OS (Settings > System > Device information > Second card)
GAMES_CARD = os.environ.get('RGDS_GAMES_CARD_HELPER', '/usr/libexec/rgds/games-card')
# Logs name the network and the machines on it; a report does not need to.
REPORT_PRIVATE = (
    (re.compile(rb"(?i)(ssid[=:\s]+)('[^'\n]*'|\"[^\"\n]*\"|\S+)"), rb"\1[network]"),
    (re.compile(rb"\b[0-9a-fA-F]{2}(?::[0-9a-fA-F]{2}){5}\b"), b"[mac]"),
    (re.compile(rb"\b(?:\d{1,3}\.){3}\d{1,3}\b"), b"[address]"),
)


def redacted(content):
    for pattern, replacement in REPORT_PRIVATE:
        content = pattern.sub(replacement, content)
    return content


def split_terse(line):
    values, value, escaped = [], "", False
    for char in line:
        if escaped:
            value += char
            escaped = False
        elif char == "\\":
            escaped = True
        elif char == ":":
            values.append(value)
            value = ""
        else:
            value += char
    values.append(value)
    return values


class Services:
    def __init__(self, app, data, preview=False):
        self.app, self.data, self.preview = Path(app), Path(data), preview
        self.status_file = self.data / "device/status.ini"
        self.fields = read_fields(self.status_file)
        # RG DS OS has no NetworkManager; the same page drives its wpa_supplicant.
        self.wpa = None
        if not preview and not shutil.which("nmcli"):
            import wpa_wifi
            if wpa_wifi.supported(): self.wpa = wpa_wifi.WpaWifi(self)
        from bluetooth import Bluetooth
        self.bluetooth = Bluetooth(self)

    def publish(self, **fields):
        self.fields.update({key: str(value) for key, value in fields.items()})
        write_fields(self.status_file, self.fields)

    def run_command(
        self,
        args,
        password=None,
        timeout=10,
        failure="Wi-Fi request failed. Check the password and signal, then try again."
    ):
        environment = os.environ.copy()
        environment.update(LC_ALL="C", NO_COLOR="1", PATH="/usr/sbin:/usr/bin:/sbin:/bin")
        environment.pop("LD_PRELOAD", None)
        environment.pop("LD_LIBRARY_PATH", None)
        for key in tuple(environment):
            if key.startswith("RGDS_"): environment.pop(key, None)
        try:
            result = subprocess.run(
                args,
                text=True,
                input=(password + "\n") if password is not None else None,
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                env=environment,
                timeout=timeout
            )
        except subprocess.TimeoutExpired:
            # A timeout exception can contain captured prompts/secrets. Keep it
            # out of UI status and let the user retry without restarting RGDS.
            raise ValueError("Wi-Fi request timed out. Check signal and try again.") from None
        if result.returncode:
            # nmcli can echo its input/error context. Never surface it or credentials.
            raise ValueError(failure)
        return result.stdout

    def command(self, args, password=None, timeout=10):
        return self.run_command(["nmcli", "--colors", "no", *args], password, timeout)

    def clear_networks(self):
        for key in list(self.fields):
            if key.startswith("network_"): self.fields.pop(key)
        self.publish(network_count=0)
        (self.data / "device/networks.json").write_text("[]")
        write_fields(self.data / "device/networks.ini", {})

    def network_status(self):
        if self.preview:
            enabled = self.fields.get("wifi", "1") != "0"
            self.publish(
                wifi_supported=1,
                wifi=int(enabled),
                wifi_radio=int(enabled),
                wifi_reason="" if enabled else "Turn Wi-Fi on to find networks.",
                connection=self.fields.get("connection", "Preview Wi-Fi") if enabled else "Not connected",
                ip="192.168.1.42" if enabled else "",
                wifi_signal=90 if enabled else -1,
                wifi_connected=int(enabled)
            )
            return "wlan0"
        if self.wpa: return self.wpa.network_status()
        if not shutil.which("nmcli"):
            self.publish(
                wifi_supported=0,
                wifi=0,
                wifi_radio=0,
                wifi_reason="Wi-Fi service is unavailable.",
                interface="",
                connection="Wi-Fi unavailable",
                ip="",
                wifi_signal=-1,
                wifi_connected=0
            )
            return None
        devices = [split_terse(line) for line in self.command(["-t", "-f", "DEVICE,TYPE,STATE", "device"]).splitlines()]
        # The vendor also exposes p2p0 as type wifi. It cannot scan/join as a station.
        stations = [row for row in devices if len(row) >= 3 and row[1] == "wifi" and not row[0].startswith("p2p")]
        stations.sort(
            key=lambda row: (row[2] in ("unmanaged", "unavailable", "unknown"), not row[2].startswith("connected"))
        )
        device = stations[0][0] if stations else None
        radio = self.command(["radio", "wifi"]).strip() == "enabled"
        if not device:
            self.publish(
                wifi_supported=0,
                wifi=0,
                wifi_radio=int(radio),
                wifi_reason="No Wi-Fi adapter. Turn Wi-Fi on to initialize it.",
                interface="",
                connection="No Wi-Fi adapter",
                ip="",
                wifi_signal=-1,
                wifi_connected=0
            )
            return None
        networking = self.command(["networking"]).strip() == "enabled"
        state = stations[0][2]
        usable = radio and networking and state not in ("unavailable", "unmanaged", "unknown")
        reason = (
            "Turn Wi-Fi on to find networks." if not radio else "Networking is disabled. Turn Wi-Fi on to enable it."
            if not networking else "Wi-Fi adapter is not ready. Turn Wi-Fi on to retry." if not usable else ""
        )
        connected = usable and state.startswith("connected")
        name = self.command(["-g", "GENERAL.CONNECTION", "device", "show", device]).strip() if connected else ""
        ip = self.command(["-g", "IP4.ADDRESS", "device", "show", device]).splitlines() if connected else []
        strength = -1
        if connected:
            try:
                rows = self.command(
                    ["-t", "-f", "IN-USE,SSID,SIGNAL", "device", "wifi", "list", "ifname", device, "--rescan", "no"]
                ).splitlines()
                for line in rows:
                    row = split_terse(line)
                    if len(row) == 3 and row[0] == "*":
                        name = row[1] or name
                        strength = max(0, min(100, int(row[2])))
                        break
            except (ValueError, OSError, subprocess.SubprocessError):
                pass
        self.publish(
            wifi_supported=1,
            wifi=int(usable),
            wifi_radio=int(radio),
            wifi_reason=reason,
            wifi_signal=strength,
            wifi_connected=int(connected),
            connection=name if name and name != "--" else "Not connected",
            ip=ip[0].split("/")[0] if ip else "",
            interface=device
        )
        return device

    def ready_wifi(self):
        """Recover an enabled but unavailable station without resetting its PHY."""
        device = self.network_status()
        if (not device or self.fields.get('wifi') == '0') and self.fields.get('wifi_radio') == '1':
            self.radio(True)
            device = self.fields.get('interface') or None
        return device

    def saved_wifi(self):
        """Identify station profiles by SSID and UUID, never by their display name."""
        if self.preview: return {}
        if self.wpa: return self.wpa.saved()
        rows = self.command(['-t', '-f', 'UUID,TYPE', 'connection', 'show']).splitlines()
        result, ranks = {}, {}
        for line in rows:
            row = split_terse(line)
            if len(row) != 2 or row[1] != '802-11-wireless' or not re.fullmatch(r'[0-9a-fA-F-]{36}', row[0]): continue
            try:
                values = self.command(
                    [
                        '-g',
                        '802-11-wireless.ssid,802-11-wireless.mode,connection.autoconnect-priority,connection.timestamp',
                        'connection', 'show', 'uuid', row[0]
                    ]
                ).splitlines()
            except ValueError:
                continue  # A profile may disappear during a scan.
            if len(values) < 2 or values[1] not in ('infrastructure', '--', ''): continue
            ssid = split_terse(values[0])
            if len(ssid) != 1 or not ssid[0]: continue
            try:
                rank = (int(values[2]), int(values[3])) if len(values) >= 4 else (0, 0)
            except ValueError:
                rank = (0, 0)
            if ssid[0] not in ranks or rank > ranks[ssid[0]]:
                result[ssid[0]], ranks[ssid[0]] = row[0], rank
        return result

    def scan(self):
        self.publish(state="busy", message="Looking for networks…")
        self.clear_networks()
        device = self.ready_wifi()
        if not device:
            raise ValueError(self.fields["wifi_reason"])
        if self.fields.get("wifi") == "0":
            self.publish(state="ready", network_count=0, message=self.fields["wifi_reason"])
            return
        if self.preview:
            rows = [
                ["*", "Preview Wi-Fi", "90", "WPA2"], ["", "Guest network", "65", ""],
                ["", "Library Wi-Fi", "40", "WPA2"]
            ]
        elif self.wpa:
            rows = self.wpa.scan(device)
        else:
            rows = [
                split_terse(line) for line in self.command(
                    [
                        "-t", "--escape", "yes", "-f", "IN-USE,SSID,SIGNAL,SECURITY", "device", "wifi", "list",
                        "ifname", device, "--rescan", "yes"
                    ],
                    timeout=15
                ).splitlines()
            ]
        saved = self.saved_wifi()
        networks = {}
        for row in rows:
            if len(row) != 4 or not row[1]: continue
            try:
                strength = max(0, min(100, int(row[2])))
            except ValueError:
                continue
            key = hashlib.sha256(row[1].encode()).hexdigest()[:16]
            entry = dict(
                id=key,
                ssid=row[1],
                signal=strength,
                security="" if row[3] == "--" else row[3],
                connected=row[0] == "*",
                saved=row[1] in saved
            )
            if key in networks:
                # One SSID may have multiple APs. A stronger neighbour must not
                # erase the connected mark from the AP we're actually using.
                entry['connected'] = entry['connected'] or networks[key]['connected']
            if key not in networks or networks[key]["signal"] < strength: networks[key] = entry
            else: networks[key]['connected'] = entry['connected']
        ordered = sorted(networks.values(), key=lambda entry: (not entry["connected"], -entry["signal"], entry["ssid"]))
        write_fields(self.data / "device/networks.ini", {f"{entry['id']}.ssid": entry["ssid"] for entry in ordered})
        (self.data / "device/networks.json").write_text(json.dumps(ordered))
        for key in list(self.fields):
            if key.startswith("network_"): self.fields.pop(key)
        for index, entry in enumerate(ordered):
            for key, value in entry.items():
                self.fields[f"network_{index}_{key}"] = str(int(value)) if isinstance(value, bool) else str(value)
        self.publish(
            state="ready",
            message="" if ordered else "No networks found. Try scanning again.",
            network_count=len(ordered)
        )

    def connect(self, payload):
        if not isinstance(payload, dict): raise ValueError("Select a network again.")
        key, password = payload.get("network", ""), payload.get("password", "")
        use_saved = payload.get('use_saved', False)
        if type(use_saved) is not bool: raise ValueError('Select a network again.')
        try:
            ssid = next(
                (
                    entry["ssid"]
                    for entry in json.loads((self.data / "device/networks.json").read_text()) if entry["id"] == key
                ), None
            )
        except (OSError, ValueError):
            ssid = None
        if not isinstance(password, str) or any(c in password
                                                for c in ('\n', '\r', '\0')) or len(password) > 128 or not ssid:
            raise ValueError("Select a network again and enter its password.")
        if self.fields.get('sharing') == '1':
            self.sharing(False)
        device = self.ready_wifi()
        if not device: raise ValueError("Wi-Fi is unavailable.")
        if self.fields.get('wifi') == '0': raise ValueError(self.fields.get('wifi_reason') or "Turn Wi-Fi on first.")
        self.publish(state="busy", message="Connecting…")
        if self.wpa:
            try:
                self.wpa.connect(device, ssid, password, use_saved)
            finally:
                # Never leave a stale "connected" row, whichever way the join went.
                try:
                    self.network_status()
                except (ValueError, OSError):
                    self.publish(wifi_connected=0, wifi_signal=-1, connection="Not connected", ip="")
        elif not self.preview:
            # This is an interactive request from the settings UI. The missing
            # secret is answered on stdin, never included in argv or our logs.
            candidate = None
            try:
                if use_saved:
                    profile = self.saved_wifi().get(ssid)
                    if not profile: raise ValueError('No saved details for this network. Choose Enter password.')
                    self.command(['--wait', '20', 'connection', 'up', 'uuid', profile, 'ifname', device], timeout=25)
                else:
                    args = ["--ask", "--wait", "20", "device", "wifi", "connect", ssid, "ifname", device]
                    if password:
                        # nmcli --ask silently keeps an existing profile's secret.
                        # A unique candidate makes it request the entered password
                        # without modifying a previously working profile.
                        candidate = 'RGDS-' + uuid.uuid4().hex
                        args += ['name', candidate]
                    self.command(args, password=password, timeout=25)
                self.verify_connection(device, ssid)
            except (ValueError, OSError, subprocess.SubprocessError, KeyboardInterrupt) as error:
                if candidate:
                    # Only this operation's random profile name is eligible for
                    # cleanup. Existing saved profiles are never deleted.
                    try:
                        self.command(['connection', 'delete', 'id', candidate])
                    except (ValueError, OSError, subprocess.SubprocessError):
                        pass
                # Refresh stale "connected"/IP fields even when activation
                # fails; do not claim the previously displayed network survived.
                try:
                    self.network_status()
                except (ValueError, OSError, subprocess.SubprocessError):
                    self.publish(wifi_connected=0, wifi_signal=-1, connection="Not connected", ip="")
                if use_saved and not isinstance(error, KeyboardInterrupt):
                    raise ValueError(
                        'Saved connection failed. Choose Enter password to update it, or scan and retry.'
                    ) from None
                raise
            if candidate:
                # Preference failure must not tear down a verified connection.
                try:
                    self.command(
                        [
                            'connection', 'modify', 'id', candidate, 'connection.autoconnect', 'yes',
                            'connection.autoconnect-priority', '10'
                        ]
                    )
                except (ValueError, OSError, subprocess.SubprocessError):
                    pass
        else:
            self.network_status()
        self.publish(state="ready", message="Connected.", **({"connection": ssid} if self.preview else {}))

    def verify_connection(self, device, ssid):
        """Check the active AP, not a profile name or an nmcli exit status."""
        deadline = time.monotonic() + 8
        while True:
            actual = self.network_status()
            rows = self.command(
                [
                    '-t', '--escape', 'yes', '-f', 'IN-USE,SSID', 'device', 'wifi', 'list', 'ifname', device,
                    '--rescan', 'no'
                ]
            ).splitlines()
            matched = any(split_terse(row) == ['*', ssid] for row in rows)
            if actual == device and self.fields.get('wifi_connected') == '1' and matched:
                self.publish(connection=ssid)
                return
            if time.monotonic() >= deadline:
                raise ValueError("Could not confirm the selected Wi-Fi connection. Scan and try again.")
            time.sleep(.25)

    def prepare_wifi(self, sysfs=Path("/sys")):
        if not self.wpa: raise ValueError("Wi-Fi is unavailable on this system.")
        # Only the kernel's WLAN rfkill switch is read or cleared, never Bluetooth's.
        rfkill = Path(sysfs) / "class/rfkill"
        for entry in sorted(rfkill.glob("rfkill*")):
            if (entry / "type").read_text().strip() != "wlan": continue
            if (entry / "hard").read_text().strip() == "1":
                raise ValueError("Wi-Fi is blocked by the hardware. Restart the handheld and try again.")
            if (entry / "soft").read_text().strip() == "1":
                (entry / "soft").write_text("0\n")
        return self.wpa.start()

    def radio(self, enabled):
        self.publish(state="busy", message="Turning Wi-Fi on…" if enabled else "Turning Wi-Fi off…")
        if not enabled:
            self.sharing(False)
        if self.preview:
            self.publish(wifi=int(enabled), connection="Preview Wi-Fi" if enabled else "Not connected")
        elif enabled:
            self.prepare_wifi()
        elif self.wpa:
            self.wpa.stop()
        else:
            self.command(["radio", "wifi", "off"])
        deadline = time.monotonic() + 8
        while True:
            self.network_status()
            if (enabled and self.fields.get("wifi") == "1") or (not enabled and self.fields.get("wifi_radio") == "0"):
                break
            if time.monotonic() >= deadline:
                raise ValueError(
                    (self.fields.get("wifi_reason") or "Wi-Fi did not turn on. Try again."
                     ) if enabled else "Wi-Fi is still on. Try turning it off again."
                )
            time.sleep(.25)
        if not enabled: self.clear_networks()
        self.publish(state="ready", message="Wi-Fi on." if enabled else "Wi-Fi off.")

    def sharing_status(self):
        if self.preview:
            enabled = self.fields.get('sharing') == '1' and self.fields.get('wifi_connected') == '1'
            self.publish(
                sharing_supported=1,
                sharing=int(enabled),
                sharing_mode=self.fields.get('sharing_mode', 'password') if enabled else '',
                sharing_name='RG DS' if enabled else '',
                sharing_address='smb://' + self.fields.get('ip', '') if enabled else '',
                sharing_login=str(self.data / 'device/sharing/login.ini') if enabled else ''
            )
        else:
            from file_sharing import Sharing
            self.publish(**Sharing(self.data, self.app).status(self.sharing_ip()))

    def usb_status(self):
        if self.preview:
            enabled = self.fields.get('usb', '1') != '0'
            self.publish(usb_supported=1, usb=int(enabled), usb_connected=0)
            return
        from file_sharing import USB_HELPER, USB_OFF
        supported = USB_HELPER.is_file()
        enabled = supported and not USB_OFF.exists()
        attached = False
        for state in Path('/sys/class/udc').glob('*/state'):
            try:
                attached = attached or state.read_text().strip() == 'configured'
            except OSError:
                pass
        self.publish(usb_supported=int(supported), usb=int(enabled), usb_connected=int(enabled and attached))

    def usb(self, enabled):
        if not self.preview:
            from file_sharing import USB_HELPER
            self.run_command(
                [str(USB_HELPER), 'on' if enabled else 'off'], failure='Could not change USB data transfer.'
            )
        else:
            self.publish(usb=int(enabled))
        self.usb_status()
        # the cable's address may have been the one sharing was on
        self.sharing_status()
        self.publish(state='ready', message='USB data transfer on.' if enabled else 'USB data transfer off.')

    def bring_over(self, step):
        """Setup's Bring over step (runtime/migrate.py): scan for an old system's files, then bring them (and with
        "games" the games) over. The answer goes out as import_* fields."""
        import migrate
        paths = migrate.device_paths(self.data)
        devices = not self.preview
        try:
            if step == "scan":
                self.publish(import_found=0, import_state="scanning")
                plan = migrate.best_plan(paths, devices)
                if plan is None:
                    self.publish(import_found=0, import_state="none", state="ready", message="")
                else:
                    self.publish(import_state="found", state="ready", message="", **plan.summary())
                return
            plan = migrate.best_plan(paths, devices)
            if plan is None:
                self.publish(import_state="done", state="ready", message="")
                return
            self.publish(import_state="copying", import_progress=0, state="busy", message="")
            shown = [-1]

            def progress(done, total):
                percent = min(100, done * 100 // max(1, total))
                if percent != shown[0]:
                    shown[0] = percent
                    self.publish(import_progress=percent)

            result = plan.apply(step == "games", progress)
            self.publish(
                import_state="done",
                state="ready",
                message="",
                **{
                    "import_done_" + key: value
                    for key, value in result.items()
                }
            )
        except ValueError as error:
            self.publish(import_state="error", state="ready", message=str(error))
        except OSError as error:
            print("bring over:", error, file=sys.stderr)
            self.publish(
                import_state="error",
                state="ready",
                message="Something could not be read or written. The old card was only read: try again."
            )
        finally:
            if devices: migrate.unmount_all()

    def games_card_eject(self):
        """The RG DS Plus's second card flushed and unmounted (usr/libexec/rgds/games-card), ready to take out. A game
        or a copy with a file open on it keeps it in: nothing is pulled from under them."""
        if self.preview:
            self.publish(state='ready', message='Second card ejected. You can take it out now.')
            return
        from emulators import core_running
        if core_running(self.data): raise ValueError('Return home from your game first.')
        result = subprocess.run([GAMES_CARD, 'eject'], capture_output=True, text=True, timeout=30)
        if result.returncode == 2: raise ValueError('A game or a copy is still using the second card.')
        if result.returncode: raise ValueError('Unavailable')
        self.publish(state='ready', message='Second card ejected. You can take it out now.')

    def usb_drive(self):
        """The session gives the data partition to the computer once the menu has quit (usr/libexec/rgds/usb)."""
        if self.preview:
            self.publish(state='ready', message='USB drive simulated.')
            return
        attached = any(state.read_text().strip() == 'configured' for state in Path('/sys/class/udc').glob('*/state'))
        if not attached:
            raise ValueError('Connect the handheld to a computer first.')
        if self.fields.get('sharing') == '1':
            self.sharing(False)
        Path('/run/rgds/usb-drive').touch()
        self.publish(state='ready', message='')

    def sharing_ip(self):
        """Wi-Fi's address, or the USB cable's without Wi-Fi; Samba listens on both when both are up."""
        from file_sharing import usb_address
        if self.fields.get('wifi_connected') == '1' and self.fields.get('ip'):
            return self.fields['ip']
        return usb_address()

    def sharing(self, enabled, guest=False):
        from file_sharing import Sharing, preview
        if enabled:
            self.network_status()
            if not self.sharing_ip():
                raise ValueError('Connect to Wi-Fi before turning file sharing on.')
        self.publish(state='busy', message='Starting file sharing…' if enabled else 'Stopping file sharing…')
        if self.preview:
            preview(self.data, enabled)
            self.publish(sharing=int(enabled), sharing_mode=('open' if guest else 'password') if enabled else '')
        elif enabled:
            from linux_platform import RGDS_OS_ROMS
            # One card, one layout: every system's folder is always shared.
            roots = [RGDS_OS_ROMS / 'nds']
            from play_options import SYSTEMS
            # Folders that do not exist (gg games live under sms) are skipped by Sharing.
            systems = [(system, RGDS_OS_ROMS / system) for system in SYSTEMS]
            # PlayStation needs its BIOS beside the games; the card keeps them in one folder.
            systems.append(('bios', RGDS_OS_ROMS.parent / 'rgds/bios'))
            from portmaster import Folders, installed
            if installed(): systems.append(('ports', Folders().ports))
            # Apps (docs/APPS.md): the folder is made here so an empty card still has an APPS share to copy into.
            apps = RGDS_OS_ROMS.parent / 'apps'
            try:
                apps.mkdir(exist_ok=True)
            except OSError:
                pass
            systems.append(('apps', apps))
            # The music player's songs (the session's --music-dir).
            music = RGDS_OS_ROMS.parent / 'music'
            Sharing(self.data, self.app).start(self.sharing_ip(), roots, guest=guest, systems=systems, music=music)
        else:
            Sharing(self.data, self.app).stop()
        self.sharing_status()
        self.publish(
            state='ready',
            message=('File sharing on. Find "RG DS" under Network.' if guest else 'File sharing on.')
            if enabled else 'File sharing off.'
        )

    def info(self):
        try:
            manifest = json.loads((self.app / "manifest.json").read_text())
        except (OSError, ValueError):
            manifest = {"build": "Desktop preview" if self.preview else "Development build"}
        firmware = platform.platform() if not Path("/etc/os-release").exists() else next(
            (
                line.partition("=")[2].strip('"')
                for line in Path("/etc/os-release").read_text().splitlines() if line.startswith("PRETTY_NAME=")
            ), "Linux"
        )
        usage = shutil.disk_usage(self.data if self.data.exists() else self.data.parent)
        root = self.data.parent
        try:
            previous = (root / "state/previous").read_text().strip()
        except OSError:
            previous = ""
        from linux_platform import rgds_os
        previous_version = ""
        if not self.preview and rgds_os():
            # RG DS OS keeps the previous build in the other root slot (os_update.py); a state/previous copied over
            # from a stock card names a stock release
            previous = ""
            try:
                from os_update import OsUpdater
                release = OsUpdater(self.app, self.data).previous()
            except Exception:  # a slot that cannot be read offers nothing; the rest of the report still comes
                release = None
            if release: previous, previous_version = release
        self.publish(
            build=manifest.get("build", "Development build"),
            firmware="Simulated handheld" if self.preview else firmware,
            kernel="Preview" if self.preview else platform.release(),
            free_gb=f"{usage.free/1024**3:.1f}",
            total_gb=f"{usage.total/1024**3:.1f}",
            previous=previous,
            previous_version=previous_version,
            state="ready",
            message=""
        )
        self.network_status()
        self.sharing_status()
        self.usb_status()
        self.bluetooth.status()

    def rollback(self):
        if self.preview:
            self.publish(state="ready", message="Rollback simulated.")
            return
        from linux_platform import rgds_os
        if rgds_os():
            # the other root slot on trial, with this one as the fallback (os_update.py); the handheld restarts
            from os_update import OsUpdater
            OsUpdater(self.app, self.data).rollback()
            self.publish(state="ready", message="Restarting into the previous version…")
            return
        from activate import rollback
        from emulators import activity_lock, core_running
        with activity_lock(self.data):
            if core_running(self.data): raise ValueError("Return home from your game first.")
            version = rollback(self.data.parent, stop=False)
        self.publish(
            state="ready", message="Previous build selected. Return to stock, then open RGDS again.", build=version
        )

    def clear_cache(self):
        from emulators import core_running
        if core_running(self.data): raise ValueError("Return home from your game first.")
        folder = self.data / "cache"
        if folder.is_symlink(): raise ValueError("Cache location is invalid.")
        if folder.exists(): shutil.rmtree(folder)
        self.publish(state="ready", message="Temporary game cache cleared. Saves and artwork are kept.")

    def storage(self):
        """What fills the card, per kind of content; started when the Storage view opens, never in the background."""
        import storage_usage
        used = None
        if not self.preview:
            try:
                usage = shutil.disk_usage(storage_usage.mount_root(self.data))
                used = usage.used
                self.publish(storage_total=usage.total, storage_free=usage.free)
            except OSError:
                pass

        def publish(totals, done):
            rest = dict(totals)
            if used is not None:
                rest['other'] = max(rest['other'], used - sum(v for k, v in rest.items() if k != 'other'))
            self.publish(
                storage_state="done" if done else "scanning",
                **{
                    f"storage_{key}": value
                    for key, value in rest.items()
                }
            )

        self.publish(storage_state="scanning")
        try:
            storage_usage.scan(self.data, publish, self.preview)
        except KeyboardInterrupt:
            self.publish(storage_state="stopped")

    def diagnostics(self):
        self.info()
        folder = self.data / "support"
        folder.mkdir(parents=True, exist_ok=True)
        safe = {key: self.fields.get(key, "") for key in ("build", "firmware", "kernel", "free_gb", "wifi_supported")}
        path = folder / f"device-{int(time.time())}.json"
        path.write_text(json.dumps(safe, indent=2) + "\n")
        self.bundle_report(folder, path)
        self.publish(state="ready", message="Device report saved in userdata/support/.")

    def bundle_report(self, folder, device):
        """One file to send: the logs a crash leaves, without addresses or network names, the last five kept."""
        logs, engines = self.data.parent / "logs", self.data / "logs"
        sources = [
            logs / name for name in (
                "dmesg.txt", "hardware.txt", "boot.txt", "messages.txt", "messages.prev.txt", "dmesg.prev.txt",
                "sleep.log", "pmic-before-sleep.txt", "pmic-boot.txt"
            )
        ]
        sources.append(engines / "sleep-journal.jsonl")
        sources += sorted(logs.glob("launcher.log*")) + sorted(engines.glob("*.log*"))
        sources += sorted(path for path in (logs / "pstore").glob("*/*"))
        contents = {device.name: device.read_bytes()}
        for source in sources:
            try:
                if source.is_symlink() or not source.is_file(): continue
                with source.open("rb") as stream:
                    stream.seek(max(0, source.stat().st_size - REPORT_FILE_LIMIT))
                    contents[source.relative_to(self.data.parent).as_posix()] = redacted(stream.read())
            except (OSError, ValueError):
                continue
        if not self.preview:
            try:
                run = subprocess.run(["dmesg"], capture_output=True, timeout=10)
                contents["dmesg-now.txt"] = redacted(run.stdout)
            except (OSError, subprocess.SubprocessError):
                pass
        with tarfile.open(folder / (device.stem.replace("device", "report") + ".tar.gz"), "w:gz") as archive:
            for name, content in contents.items():
                entry = tarfile.TarInfo(name)
                entry.size, entry.mtime = len(content), int(time.time())
                archive.addfile(entry, io.BytesIO(content))
        for old in sorted(folder.glob("report-*.tar.gz"), key=lambda path: path.stat().st_mtime)[:-5]:
            old.unlink(missing_ok=True)

    def startup_info(self):
        fields = read_fields(self.data / 'boot.ini')
        if self.preview:
            self.publish(
                boot_installed=1, boot_mode="rgds", boot_warning=fields.get("warning", "1"), state="ready", message=""
            )
            return
        self.publish(
            boot_installed=1,
            boot_mode="rgds",
            boot_warning=int(fields.get('warning', '0') == '1'),
            state="ready",
            message="Startup is managed by RGDS OS."
        )

    def startup(self, payload):
        if not isinstance(payload, dict): raise ValueError("Choose RG DS startup.")
        mode = payload.get("mode")
        warning = payload.get("warning", True)
        if mode != "rgds" or not isinstance(warning, bool): raise ValueError("Choose RG DS startup.")
        if self.preview:
            write_fields(self.data / "boot.ini", dict(schema=1, mode=mode, warning=int(warning)))
        else:
            from emulators import core_running
            if core_running(self.data): raise ValueError("Return home before changing startup.")
            write_fields(self.data / 'boot.ini', dict(schema=1, mode='rgds', warning=int(warning)))
        self.startup_info()
        self.publish(
            state='ready', message='Startup choice saved.' if not self.preview else 'Startup choice simulated.'
        )

    def system_exit(self, action):
        if self.preview:
            self.publish(state="ready", message=action.title() + " simulated.")
            return
        # BusyBox init takes the action from this process, after the check that no engine runs and the resume arming.
        from power import execute_system_action
        if action == 'poweroff':
            from profiles import ProfileError, player_root
            from quick_resume import arm
            try:
                arm(player_root(self.data))
            except ProfileError as error:
                print('Quick resume was not armed: ' + str(error), file=sys.stderr)
        self.publish(state="ready", message="Restarting…" if action == "reboot" else "Powering off…")
        try:
            execute_system_action(action, self.data)
        except BaseException:
            from profiles import look_root
            (look_root(self.data) / 'resume/armed.json').unlink(missing_ok=True)
            raise

    def poweroff(self):
        self.system_exit("poweroff")

    def reboot(self):
        self.system_exit("reboot")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "action",
        choices=(
            "info", "scan", "connect", "wifi-on", "wifi-off", "sharing-on", "sharing-open", "sharing-off", "rollback",
            "clear-cache", "diagnostics", "poweroff", "reboot", "startup", "startup-info", "update-info",
            "update-check", "update-download", "update-apply", "update-discard", "update-auto", "library", "bt-on",
            "bt-off", "bt-scan", "bt-pair", "bt-forget", "homebrew-browse", "homebrew-get", "store-browse", "store-get",
            "store-remove", "store-check", "usb-on", "usb-off", "usb-drive", "storage", "import-scan", "import-apply",
            "import-games", "games-card-eject"
        )
    )
    parser.add_argument("--app", required=True, type=Path)
    parser.add_argument("--data", required=True, type=Path)
    parser.add_argument("--preview", action="store_true")
    args = parser.parse_args()
    service = Services(args.app, args.data, args.preview)

    def cancelled(_signal, _frame):
        raise KeyboardInterrupt

    signal.signal(signal.SIGTERM, cancelled)
    signal.signal(signal.SIGINT, cancelled)
    try:
        if args.action == "library":
            from library_services import run
            run(service, json.loads(sys.stdin.read(16384)))
        elif args.action.startswith("update-"):
            from linux_platform import rgds_os
            if rgds_os():
                from os_update import OsUpdater as Updater  # the whole OS, into the slot that is not running
            else:
                from ota import Updater
            Updater(args.app, args.data, args.preview).run(args.action[7:])
            service.publish(state="ready", message="")
        elif args.action.startswith("homebrew-"):
            from homebrew_store import HomebrewStore
            getattr(HomebrewStore(service), args.action[9:])(json.loads(sys.stdin.read(4096)))
        elif args.action.startswith("store-"):
            from app_store import AppStore
            getattr(AppStore(service), args.action[6:])(json.loads(sys.stdin.read(4096) or "{}"))
        elif args.action in ("bt-pair", "bt-forget"):
            getattr(service.bluetooth, args.action[3:])(json.loads(sys.stdin.read(4096)))
        elif args.action.startswith("bt-"):
            getattr(service.bluetooth, args.action[3:])()
        elif args.action in ("connect", "startup"):
            getattr(service, args.action)(json.loads(sys.stdin.read(4096)))
        elif args.action in ("wifi-on", "wifi-off"):
            service.radio(args.action == "wifi-on")
        elif args.action.startswith("import-"):
            service.bring_over(args.action[7:])
        elif args.action in ("usb-on", "usb-off"):
            service.usb(args.action == "usb-on")
        elif args.action in ("sharing-on", "sharing-open", "sharing-off"):
            service.sharing(args.action != "sharing-off", guest=args.action == "sharing-open")
        else:
            getattr(service, args.action.replace("-", "_"))()
    except KeyboardInterrupt:
        service.publish(state="cancelled", message="Request cancelled.")
        return 130
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        service.publish(
            state="error",
            message=str(error) if isinstance(error, ValueError) and not isinstance(error, json.JSONDecodeError) else
            "Request failed. Check the connection or device log and try again."
        )
        return 1
    return 0


if __name__ == "__main__": sys.exit(main())
