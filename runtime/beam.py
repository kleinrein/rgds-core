#!/usr/bin/env python3
"""Beam: games from one RG DS to another with no router and no network (docs/BEAM.md).

Two radios, each for what it is good at:
- Bluetooth LE finds the other handhelds and carries the knock: every handheld with Beam open advertises its DS name,
  its colour and a state, and scans for the others. A send is a knock in the sender's advert, an answer is an accept
  in the receiver's. Through the kernel's Bluetooth management socket, so bluetoothd and Bluetooth audio can keep
  running beside it, and nothing has to be paired.
- The Wi-Fi radio carries the games: on an accept both handhelds leave whatever network they were on and form their
  own ad-hoc (IBSS) cell, its name, channel, cell address and IP addresses all worked out from the knock's nonce, so
  nothing else has to be said. The cell has a fixed cell address on both sides, so they meet at once instead of
  merging. Measured at 46 Mbit/s between two handhelds (docs/NETWORK.md#shared-radio-rules). Afterwards the Wi-Fi goes
  back to what it was: on and joined to its network, on, or off with the chip powered down.

The bytes: one TCP stream, the receiver connecting to the sender. The sender lists every file with its size, the
receiver says which it wants and from where (a file it already has is skipped, a part copy from an earlier try goes
on from where it stopped), and the sender streams them back to back with sendfile, nothing between them. Covers
first, so each game shows up with its picture.

Saves never travel. A game lands in the receiver's games folder for its system, under the same folders it had on
the sender; a name already taken by another file gets a number.

The launcher starts `beam.py serve` when Beam is wanted (a Control Center tile and sheet), sends it commands as
JSON datagrams on a Unix socket, and reads its state from a fields file. The helper leaves by itself once it is
neither visible nor moving anything.

Tests run two helpers on one Mac: RGDS_BEAM_AIR=<folder> swaps the radio for files in that folder and the link for
the loopback interface.
"""
import argparse
import ctypes
import ctypes.util
import fcntl
import hashlib
import json
import os
from pathlib import Path
import queue
import random
import re
import select
import shutil
import signal
import socket
import struct
import subprocess
import sys
import threading
import time

from fields import read_fields, write_fields
from library import game_key

VERSION = 1
UUID16 = 0x12ED  # in the advert's UUID list (what the kernel filters on) and its service data; shared with Nearby
KIND = 0x01  # the service data's first byte: 0x01 Beam, 0x02 Nearby presence (docs/NETWORK.md#nearby)
COMPANY = 0xFFFF  # the test company id, for the title in the scan response
PORT = 7071
MAGIC = b'RGDSBEAM1'
# How long things may take, in seconds.
VISIBLE_MINUTES = 10
KNOCK_WAIT = 60  # for the other one to answer
GONE_AFTER = 9  # a handheld not heard for this long has left
LINK_WAIT = 25  # both on the ad-hoc cell and the stream open
STALL = 20  # no byte for this long: the link is lost
# Folders on the sender never sent: saves, states, the Mac's clutter.
SKIP_SUFFIXES = {'.sav', '.srm', '.dsv', '.state', '.st0', '.ss0', '.mcr', '.eep', '.fla', '.rtc', '.part'}
SHEETS = ('.m3u', '.cue', '.gdi', '.ccd')
# Systems that share another's games folder (transfers.SHELVES).
SHELVES = {'gg': 'sms', 'sg': 'sms'}
# The system codes in an advert's one byte, for the receiver's prompt (an id not here reads as unknown).
SYSTEM_CODES = (
    'nds', 'gba', 'gbc', 'gb', 'nes', 'snes', 'n64', 'md', 'sms', 'gg', 'psx', 'psp', 'n3ds', 'pce', 'dc', 'ngp', 'ws',
    'arcade', 'dos', 'scummvm', 'c64', 'zx', 'zxnext', 'atari2600', 'lynx', 'vb', 'segacd', 'msx', 'cpc', 'pico8', 'music',
    'videos', 'books', 'easyrpg'
)
MUSIC = 'music'  # the "system" of an album or a song: it goes to the music player's folder
# The media "systems": each has a folder of its own on both handhelds (the music player's, the media app's).
MEDIA = ('music', 'videos', 'books')
# What travels with a game from its library folder (library/<game_key>/): the pictures, its details, its manual.
# Never stats.ini (that handheld's playtime).
ART = ('box.bmp', 'title.bmp', 'snap.bmp', 'icon.bmp', 'info.ini', 'manual.pdf')
ART_PATTERNS = ('synopsis.*.txt',)
CHUNK = 1 << 20
SOCKET_BUFFER = 4 << 20
SPARE = 64 << 20  # room kept free on the card beyond the games

# Advert states.
S_VISIBLE, S_KNOCK, S_ACCEPT, S_BUSY, S_DECLINE = 1, 2, 3, 4, 5


def now():
    return time.monotonic()


def human_size(count):
    value = float(count)
    for unit in ('B', 'KB', 'MB', 'GB'):
        if value < 1000 or unit == 'GB':
            return f'{value:.0f} {unit}' if unit in ('B', 'KB') or value >= 10 else f'{value:.1f} {unit}'
        value /= 1024
    return f'{value:.1f} GB'


def clean_rel(rel):
    """A relative path the receiver may write: no '..', no absolute part, no hidden or empty parts."""
    rel = str(rel).replace('\\', '/')
    parts = [part for part in rel.split('/') if part not in ('', '.')]
    if not parts or rel.startswith('/') or ':' in parts[0] or any(
        part == '..' or part.startswith('.') or '\0' in part for part in parts
    ):
        raise ValueError(f'not a name the receiver can use: {rel!r}')
    return '/'.join(parts)


# ---- the advert


class Advert:
    """What one handheld says about itself: 23 bytes of service data and a name (and a title) in the scan response."""
    __slots__ = (
        'state', 'ident', 'peer', 'nonce', 'count', 'mib', 'system', 'colour', 'plus', 'name', 'title', 'cut', 'rssi'
    )

    def __init__(
        self,
        state=S_VISIBLE,
        ident=b'\0' * 4,
        peer=b'\0' * 4,
        nonce=b'\0' * 4,
        count=0,
        mib=0,
        system='',
        colour=0,
        plus=False,
        name='',
        title='',
        cut=False,
        rssi=0
    ):
        self.state, self.ident, self.peer, self.nonce = state, ident, peer, nonce
        self.count, self.mib, self.system, self.colour, self.plus = count, mib, system, colour, plus
        self.name, self.title, self.cut, self.rssi = name, title, cut, rssi

    def service_data(self):
        code = SYSTEM_CODES.index(self.system) if self.system in SYSTEM_CODES else 255
        flags = (self.colour & 0x0F) | (0x40 if self.cut else 0) | (0x80 if self.plus else 0)
        return struct.pack(
            '<BB4s4s4sBHBB4x', KIND, VERSION << 4 | self.state, self.ident, self.peer, self.nonce, min(self.count, 255),
            min(self.mib, 0xFFFF), code, flags
        )

    def adv_bytes(self):
        uuid = struct.pack('<H', UUID16)
        data = self.service_data()
        return bytes([3, 0x03]) + uuid + bytes([len(data) + 3, 0x16]) + uuid + data

    def rsp_bytes(self):
        name = _cut_utf8(self.name, 20)
        out = bytes([len(name) + 1, 0x09]) + name
        if self.title:
            room = 31 - len(out) - 4
            title = _cut_utf8(self.title, room)
            if title:
                out += bytes([len(title) + 3, 0xFF]) + struct.pack('<H', COMPANY) + title
        return out

    @classmethod
    def parse(cls, eir, rssi=0):
        """An advert from the EIR data the kernel reports (advert and scan response together), or None."""
        found, name, title = None, '', ''
        i = 0
        while i < len(eir):
            length = eir[i]
            if length == 0 or i + 1 + length > len(eir):
                break
            kind, body = eir[i + 1], eir[i + 2:i + 1 + length]
            if kind == 0x16 and len(body) >= 2 + 23 and struct.unpack('<H', body[:2])[0] == UUID16:
                found = body[2:2 + 23]
            elif kind in (0x08, 0x09):
                name = body.decode('utf-8', 'replace')
            elif kind == 0xFF and len(body) >= 2 and struct.unpack('<H', body[:2])[0] == COMPANY:
                title = body[2:].decode('utf-8', 'replace')
            i += 1 + length
        if not found or found[0] != KIND or found[1] >> 4 != VERSION:
            return None
        _, state, ident, peer, nonce, count, mib, code, flags = struct.unpack('<BB4s4s4sBHBB4x', found)
        state &= 0x0F
        return cls(
            state, ident, peer, nonce, count, mib, SYSTEM_CODES[code] if code < len(SYSTEM_CODES) else '', flags & 0x0F,
            bool(flags & 0x80), name, title, bool(flags & 0x40), rssi
        )


def _cut_utf8(text, limit):
    data = text.encode('utf-8')
    if len(data) <= limit:
        return data
    data = data[:limit]
    while data and (data[-1] & 0xC0) == 0x80:
        data = data[:-1]
    if data and data[-1] >= 0xC0:
        data = data[:-1]
    return data


# ---- radios


class FakeAir:
    """Adverts as files in one folder: every helper in a test writes its own and reads the others'."""
    packet = Advert

    def __init__(self, folder, ident):
        self.folder = Path(folder)
        self.folder.mkdir(parents=True, exist_ok=True)
        self.mine = self.folder / (ident.hex() + '.adv')
        self.scanning = False
        self.rescan = 0

    def start(self):
        return True

    def advertise(self, advert, slow=False):
        if advert is None:
            self.mine.unlink(missing_ok=True)
            return
        adv, rsp = advert.adv_bytes(), advert.rsp_bytes()
        assert len(adv) <= 31 and len(rsp) <= 31, (len(adv), len(rsp))
        pending = self.mine.with_suffix('.tmp')
        pending.write_bytes(adv + rsp)
        os.replace(pending, self.mine)

    def scan(self, on):
        self.scanning = on

    def fileno(self):
        return None

    def poll(self):
        if not self.scanning:
            return []
        seen = []
        for path in self.folder.glob('*.adv'):
            if path == self.mine:
                continue
            try:
                found = self.packet.parse(path.read_bytes(), -30)
            except OSError:
                continue
            if found:
                seen.append(found)
        return seen

    def stop(self):
        self.advertise(None)


class Mgmt:
    """The kernel's Bluetooth management interface (AF_BLUETOOTH, HCI_CHANNEL_CONTROL), through libc: this Python is
    built without AF_BLUETOOTH. Works with or without bluetoothd."""
    packet = Advert
    AF_BLUETOOTH, BTPROTO_HCI, HCI_CHANNEL_CONTROL, NONE = 31, 1, 3, 0xFFFF
    OP_INDEX_LIST, OP_INFO, OP_POWERED, OP_LE = 0x0003, 0x0004, 0x0005, 0x000D
    OP_STOP_DISCOVERY, OP_ADD_ADV, OP_REMOVE_ADV, OP_SERVICE_DISCOVERY = 0x0024, 0x003E, 0x003F, 0x003A
    OP_EXT_ADV_PARAMS, OP_EXT_ADV_DATA = 0x0054, 0x0055
    EV_COMPLETE, EV_STATUS, EV_FOUND, EV_DISCOVERING = 0x0001, 0x0002, 0x0012, 0x0013
    LE_ADDRESSES = 0x06
    # Advertising every 100-150 ms while Beam is open: the other one finds it within a scan window.
    INTERVAL_MIN, INTERVAL_MAX = 160, 240  # 0.625 ms units
    RESCAN = 2.5  # discovery is restarted this often so a changed advert (a knock) is reported again

    def __init__(self):
        self.fd = -1
        self.index = 0
        self.found = []
        self.loaded = False  # this helper loaded the Bluetooth modules and powers them down again
        self.powered_by_us = False
        self.scanning = False
        self.scan_at = 0.0
        self.ext = True
        self.advertising = False
        self.rescan = self.RESCAN  # shorter while an answer is awaited (Beam.serve)

    def start(self, powered_only=False):
        if not Path('/sys/class/bluetooth/hci0').exists():
            if powered_only:
                return False
            for module in ('hci_uart', 'btrtl'):
                subprocess.run(['modprobe', module], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            self.loaded = True
            deadline = now() + 10
            while not Path('/sys/class/bluetooth/hci0').exists() and now() < deadline:
                time.sleep(.1)
            if not Path('/sys/class/bluetooth/hci0').exists():
                return False
        libc = ctypes.CDLL(ctypes.util.find_library('c') or 'libc.so.6', use_errno=True)
        fd = libc.socket(self.AF_BLUETOOTH, socket.SOCK_RAW | socket.SOCK_CLOEXEC, self.BTPROTO_HCI)
        if fd < 0:
            return False
        address = struct.pack('<HHH', self.AF_BLUETOOTH, self.NONE, self.HCI_CHANNEL_CONTROL)
        if libc.bind(fd, ctypes.c_char_p(address), len(address)) < 0:
            os.close(fd)
            return False
        self.fd = fd
        # hci0 shows in sysfs while its firmware still loads; the controller joins the list about a second later.
        deadline = now() + 10
        while True:
            status, reply = self.command(self.OP_INDEX_LIST, b'', index=self.NONE)
            if not status and len(reply) >= 4 and struct.unpack('<H', reply[:2])[0] > 0:
                break
            if powered_only or now() > deadline:
                return False
            time.sleep(.2)
        self.index = struct.unpack('<H', reply[2:4])[0]
        status, info = self.command(self.OP_INFO, b'')
        current = struct.unpack('<I', info[13:17])[0] if not status and len(info) >= 17 else 0
        if powered_only:
            return bool(current & 1 and current & (1 << 9))
        if not current & 1:
            self.command(self.OP_POWERED, b'\1')
            self.powered_by_us = True
        if not current & (1 << 9):
            self.command(self.OP_LE, b'\1')
        return True

    def fileno(self):
        return self.fd if self.fd >= 0 else None

    def _event(self, timeout):
        ready, _, _ = select.select([self.fd], [], [], timeout)
        if not ready:
            return None
        data = os.read(self.fd, 1024)
        if len(data) < 6:
            return None
        code, index, length = struct.unpack('<HHH', data[:6])
        return code, index, data[6:6 + length]

    def _keep(self, event):
        code, _, body = event
        if code == self.EV_FOUND and len(body) >= 14:
            rssi = struct.unpack('<b', body[7:8])[0]
            eir_len = struct.unpack('<H', body[12:14])[0]
            advert = self.packet.parse(body[14:14 + eir_len], rssi)
            if advert:
                self.found.append(advert)
        elif code == self.EV_DISCOVERING and len(body) >= 2 and not body[1]:
            self.scan_at = 0  # the kernel ended the discovery: start it again on the next poll

    def command(self, opcode, params, index=None):
        """(status, return parameters); status 0xFF when no answer came."""
        index = self.index if index is None else index
        os.write(self.fd, struct.pack('<HHH', opcode, index, len(params)) + params)
        deadline = now() + 3
        while now() < deadline:
            event = self._event(deadline - now())
            if not event:
                break
            code, controller, body = event
            if controller != index:
                continue
            if code in (self.EV_COMPLETE, self.EV_STATUS) and len(body) >= 3 and struct.unpack('<H',
                                                                                               body[:2])[0] == opcode:
                return body[2], body[3:]
            self._keep(event)
        return 0xFF, b''

    def advertise(self, advert, slow=False):
        if self.fd < 0:
            return
        if advert is None:
            if self.advertising:
                self.command(self.OP_REMOVE_ADV, b'\1')
            self.advertising = False
            return
        adv, rsp = advert.adv_bytes(), advert.rsp_bytes()
        if self.ext:
            # Instance 1, no flags (not connectable, not discoverable: a beacon), with our own intervals.
            low, high = (1600, 1760) if slow else (self.INTERVAL_MIN, self.INTERVAL_MAX)  # 1-1.1 s while moving
            params = struct.pack('<BIHHIIb', 1, (1 << 14) | (1 << 16), 0, 0, low, high, 127)
            status, _ = self.command(self.OP_EXT_ADV_PARAMS, params)
            if status == 0:
                status, _ = self.command(self.OP_EXT_ADV_DATA, bytes([1, len(adv), len(rsp)]) + adv + rsp)
                if status == 0:
                    self.advertising = True
                    return
            self.ext = False  # an older kernel or controller: the plain call, at the kernel's interval
        status, _ = self.command(self.OP_ADD_ADV, struct.pack('<BIHHBB', 1, 0, 0, 0, len(adv), len(rsp)) + adv + rsp)
        self.advertising = status == 0

    def scan(self, on):
        if self.fd < 0 or on == self.scanning:
            return
        self.scanning = on
        if not on:
            self.command(self.OP_STOP_DISCOVERY, bytes([self.LE_ADDRESSES]))
        self.scan_at = 0

    def _restart(self):
        self.command(self.OP_STOP_DISCOVERY, bytes([self.LE_ADDRESSES]))
        base = bytes.fromhex('fb349b5f80000080001000000000' + '0000')
        uuid = base[:12] + struct.pack('<H', UUID16) + b'\0\0'
        self.command(self.OP_SERVICE_DISCOVERY, struct.pack('<BbH', self.LE_ADDRESSES, 127, 1) + uuid)
        self.scan_at = now()

    def poll(self):
        if self.fd < 0:
            return []
        while True:
            event = self._event(0)
            if not event:
                break
            self._keep(event)
        if self.scanning and now() - self.scan_at >= self.rescan:
            self._restart()
        found, self.found = self.found, []
        return found

    def stop(self):
        if self.fd < 0:
            return
        self.scan(False)
        self.advertise(None)
        # Back as it was: powered down if this helper powered it up and nothing else (bluetoothd: Bluetooth on in
        # the Control Center, a headset) uses it; the modules unloaded if this helper loaded them.
        alone = subprocess.run(['pidof', 'bluetoothd'], stdout=subprocess.DEVNULL).returncode != 0
        if self.powered_by_us and alone:
            self.command(self.OP_POWERED, b'\0')
        os.close(self.fd)
        self.fd = -1
        if self.loaded and alone:
            subprocess.run(['rmmod', 'hci_uart', 'btrtl'], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


# ---- the link


def cell(nonce):
    """The ad-hoc cell both sides work out from a knock's nonce: (ssid, MHz, cell address, sender IP, receiver IP)."""
    digest = hashlib.sha256(b'rgds-beam' + nonce).digest()
    ssid = 'RGDS-Beam-' + nonce.hex()
    freq = (2412, 2437, 2462)[digest[0] % 3]
    bssid = ':'.join(f'{b:02x}' for b in bytes([0x02, 0x52, 0x47]) + digest[1:4])
    net = digest[4] % 250 + 1
    return ssid, freq, bssid, f'10.79.{net}.1', f'10.79.{net}.2'


class FakeLink:
    """The loopback interface: both helpers in a test are on one computer."""
    def __init__(self, folder):
        self.folder = Path(folder)

    def up(self, nonce, role, stop):
        _, _, _, sender, receiver = cell(nonce)
        return '127.0.0.1', '127.0.0.1'

    def down(self):
        pass

    @staticmethod
    def port(nonce):
        # Two pairs in one test run must not meet on one port.
        return 20000 + int.from_bytes(hashlib.sha256(nonce).digest()[:2], 'little') % 20000


class WifiLink:
    """wlan0 as an ad-hoc cell for the transfer, then back to what it was (usr/libexec/rgds/net)."""
    NET = '/usr/libexec/rgds/net'
    RUN = Path('/run/rgds')
    # Whoever takes wlan0 out of station mode says so here (pid and a label) and removes it once `net wifi` has
    # restored it; Nearby's Rooms honour it, and Beam honours theirs.
    OWNER = Path('/run/rgds/wlan0.owner')
    WIFI_HOST, MMC = 'fe000000.mmc', Path('/sys/bus/platform/drivers/dwmmc_rockchip')

    def __init__(self, folder):
        self.folder = Path(folder)
        self.before = None

    @staticmethod
    def _alive(pidfile):
        try:
            pid = int(Path(pidfile).read_text().split()[0])
            os.kill(pid, 0)
            return pid
        except (OSError, ValueError, IndexError):
            return 0

    def _stop(self, pidfile):
        pid = self._alive(pidfile)
        if pid:
            try:
                os.kill(pid, signal.SIGTERM)
            except OSError:
                pass
            for _ in range(30):
                if not self._alive(pidfile):
                    break
                time.sleep(.05)
        Path(pidfile).unlink(missing_ok=True)

    @staticmethod
    def _run(*args, timeout=10):
        try:
            return subprocess.run(
                list(args), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=timeout, text=True
            ).stdout
        except (OSError, subprocess.SubprocessError):
            return ''

    def take(self, label):
        """Temporarily borrow wlan0 for Beam's ad-hoc link or its browser hotspot."""
        with (self.RUN / 'wlan0.lock').open('a') as lock:
            fcntl.flock(lock, fcntl.LOCK_EX)
            try:
                pid = int(self.OWNER.read_text().split()[0])
                os.kill(pid, 0)
                if pid != os.getpid():
                    raise LinkError('The Wi-Fi radio is busy with something else.')
            except (OSError, ValueError, IndexError):
                pass
            self.OWNER.write_text(f'{os.getpid()} {label}\n')
        self.before = dict(station=bool(self._alive(self.RUN / 'wpa.pid')), chip=Path('/sys/class/net/wlan0').exists())
        for name in ('wpa-event', 'wpa', 'udhcpc'):
            self._stop(self.RUN / f'{name}.pid')
        if not Path('/sys/class/net/wlan0').exists():
            if not (self.MMC / self.WIFI_HOST).exists():
                try:
                    (self.MMC / 'bind').write_text(self.WIFI_HOST)
                except OSError:
                    pass
            self._run('modprobe', 'rtw88_8821cs')
            deadline = now() + 6
            while not Path('/sys/class/net/wlan0').exists() and now() < deadline:
                time.sleep(.05)
        if not Path('/sys/class/net/wlan0').exists():
            raise LinkError('The Wi-Fi radio did not start.')
        self._run('ip', 'addr', 'flush', 'dev', 'wlan0')
        self._run('ip', 'link', 'set', 'wlan0', 'up')
        self.folder.mkdir(parents=True, exist_ok=True)

    def up(self, nonce, role, stop):
        ssid, freq, bssid, sender, receiver = cell(nonce)
        # Being measured on the handhelds (docs/BEAM.md): another channel, a country for its rules, a wider channel.
        freq = int(os.environ.get('RGDS_BEAM_FREQ') or freq)
        country = os.environ.get('RGDS_BEAM_COUNTRY', '')
        wide = ' ht40=1\n' if os.environ.get('RGDS_BEAM_HT40') == '1' else ''
        mine = sender if role == 'sender' else receiver
        self.take('beam')
        conf = self.folder / 'wpa.conf'
        # Open: Beam's cell lives for one transfer, and only the receiver that answered the knock gets the games.
        conf.write_text(
            f'ctrl_interface={self.folder}/ctrl\nap_scan=2\n' + (f'country={country}\n' if country else '') +
            f'network={{\n ssid="{ssid}"\n mode=1\n frequency={freq}\n'
            f' fixed_freq=1\n bssid={bssid}\n key_mgmt=NONE\n{wide}}}\n'
        )
        self._run(
            'wpa_supplicant', '-B', '-i', 'wlan0', '-c', str(conf), '-P', str(self.folder / 'wpa.pid'), '-f',
            str(self.folder / 'wpa.log')
        )
        deadline = now() + 15
        while now() < deadline and not stop.is_set():
            if 'wpa_state=COMPLETED' in self._run('wpa_cli', '-p', str(self.folder / 'ctrl'), 'status', timeout=2):
                break
            time.sleep(.1)
        else:
            raise LinkError('The two handhelds could not reach each other.')
        self._run('ip', 'addr', 'add', mine + '/24', 'dev', 'wlan0')
        return sender, receiver

    def down(self):
        if self.before is None:
            return
        before, self.before = self.before, None
        self._stop(self.folder / 'wpa.pid')
        self._run('ip', 'addr', 'flush', 'dev', 'wlan0')
        if before['station']:
            self._run(self.NET, 'wifi', timeout=30)
        elif not before['chip']:
            self._run(self.NET, 'wifi-sleep', timeout=15)
        else:
            self._run('ip', 'link', 'set', 'wlan0', 'down')
        self.OWNER.unlink(missing_ok=True)

    @staticmethod
    def port(nonce):
        return PORT


def pin_to_free_core():
    """The calling thread onto the last core: the launcher and the games are held to the others (the session's
    taskset -c 0-2), so the bytes never wait behind a menu frame."""
    try:
        if (os.cpu_count() or 0) >= 4:
            os.sched_setaffinity(0, {os.cpu_count() - 1})
    except (AttributeError, OSError):
        pass


class LinkError(Exception):
    pass


class Cancelled(Exception):
    pass


# ---- what is sent


def _companions(path):
    """The other files a disc sheet names, beside or under its folder."""
    out = []
    suffix = path.suffix.lower()
    try:
        text = path.read_text(errors='replace') if path.stat().st_size < (1 << 20) else ''
    except OSError:
        return out
    names = []
    if suffix == '.cue':
        names = re.findall(r'^\s*FILE\s+"([^"]+)"', text,
                           re.M | re.I) + re.findall(r'^\s*FILE\s+([^"\s]\S*)\s', text, re.M | re.I)
    elif suffix == '.gdi':
        for line in text.splitlines()[1:]:
            quoted = re.search(r'"([^"]+)"', line)
            fields = line.split()
            if quoted:
                names.append(quoted.group(1))
            elif len(fields) >= 5:
                names.append(fields[4])
    elif suffix == '.m3u':
        names = [line.strip() for line in text.splitlines() if line.strip() and not line.startswith('#')]
    elif suffix == '.ccd':
        names = [path.with_suffix(ext).name for ext in ('.img', '.sub')]
    for name in names:
        member = (path.parent / name.replace('\\', '/'))
        if member.is_file():
            out.append(member)
            if member.suffix.lower() in SHEETS and member != path:
                out.extend(_companions(member))
    return out


def _shelf_root(path, system):
    """The sender's games folder for the system, when the game is inside one: names under it travel with it."""
    shelf = SHELVES.get(system, system).lower()
    for folder in path.parents:
        if folder.name.lower() in (shelf, system.lower()):
            return folder
    return None


def game_files(path, system):
    """[(file, relative name in the system's folder)] for one library game."""
    path = Path(path)
    root = _shelf_root(path, system) or path.parent
    # An EasyRPG game is listed by its database (RPG_RT.ldb) and is the whole folder holding it.
    if system == 'easyrpg' and path.suffix.lower() == '.ldb' and not path.is_dir():
        if root == path.parent:  # not under a folder named easyrpg (rpgmaker, ...): the game's folder goes as itself
            root = path.parent.parent
        path = path.parent
    if path.is_dir():
        members = [p for p in sorted(path.rglob('*')) if p.is_file()]
    else:
        members = [path] + _companions(path)
    seen, out = set(), []
    for member in members:
        if member in seen or member.suffix.lower() in SKIP_SUFFIXES:
            continue
        if any(part.startswith('.') for part in member.relative_to(root).parts):
            continue
        seen.add(member)
        out.append((member, member.relative_to(root).as_posix()))
    return out


def media_files(path, root):
    """[(file, relative name in its media folder)] for a folder (an album, a series: its own files with the cover,
    lyrics and subtitles beside them; sub-folders are items of their own) or one file (a song, a film, a book, with
    the files named after it beside it: its subtitles, its cover)."""
    path = Path(path)
    root = Path(root) if root else path.parent
    try:
        path.relative_to(root)
    except ValueError:
        root = path.parent
    if path.is_dir():
        members = sorted(p for p in path.iterdir() if p.is_file())
    else:
        members = [path] + sorted(
            p for p in path.parent.iterdir()
            if p != path and p.is_file() and p.name.startswith(path.stem + '.') and p.suffix.lower() in SIDECARS
        )
    return [(member, member.relative_to(root).as_posix()) for member in members if not member.name.startswith('.')]


# What may sit beside one film or book and travels with it: subtitles and a cover named after it.
SIDECARS = {'.srt', '.ass', '.ssa', '.vtt', '.sub', '.idx', '.jpg', '.jpeg', '.png', '.webp', '.nfo'}
music_files = media_files


def art_files(library, rom):
    folder = Path(library) / game_key(rom)
    out = [folder / name for name in ART if (folder / name).is_file()]
    for pattern in ART_PATTERNS:
        out += sorted(p for p in folder.glob(pattern) if p.is_file())
    return out


def manifest(items, library=None, music=None, roots=None):
    """The list both sides agree on: games with their files, each file once, the pictures ahead of their game's
    files (the cover shows while the game is still on its way). `main` is the file the library opens."""
    games, files = [], []
    for item in items:
        system = item['system']
        rom = Path(item['path'])
        if system in MEDIA:
            root = (roots or {}).get(system) or (music if system == MUSIC else None)
            members = media_files(rom, root)
            if not members:
                continue
            entry = dict(title=item.get('title') or rom.stem, system=system, files=[], main=len(files))
            for path, rel in members:
                files.append(
                    dict(game=len(games), kind='media', rel=clean_rel(rel), size=path.stat().st_size, path=str(path))
                )
            games.append(entry)
            continue
        members = game_files(rom, system)
        if not members:
            continue
        entry = dict(title=item.get('title') or rom.stem, system=system, files=[], main=-1)
        if library:
            for path in art_files(library, rom):
                files.append(dict(game=len(games), kind='art', rel=path.name, size=path.stat().st_size, path=str(path)))
        for path, rel in members:
            if path == rom:
                entry['main'] = len(files)
            files.append(
                dict(game=len(games), kind='game', rel=clean_rel(rel), size=path.stat().st_size, path=str(path))
            )
        if entry['main'] < 0:  # a folder game: its first file stands for it
            entry['main'] = next(i for i, f in enumerate(files) if f['game'] == len(games) and f['kind'] == 'game')
        games.append(entry)
    for index, record in enumerate(files):
        games[record['game']]['files'].append(index)
    return dict(games=games, files=files)


# ---- the helper


class Beam:
    def __init__(
        self,
        data,
        roms,
        library=None,
        name='',
        colour=0,
        plus=False,
        air=None,
        run=None,
        log=None,
        music=None,
        videos=None,
        books=None
    ):
        self.data = Path(data)
        self.roms = Path(roms)
        # The media folders (the music player's, the media app's); without them, beside the games (roms/../music).
        self.music = Path(music) if music else self.roms.parent / 'music'
        self.media = dict(
            music=self.music,
            videos=Path(videos) if videos else self.roms.parent / 'videos',
            books=Path(books) if books else self.roms.parent / 'books'
        )
        self.library = Path(library) if library else self.data / 'library'
        self.folder = self.data / 'beam'
        self.folder.mkdir(parents=True, exist_ok=True)
        self.run_folder = Path(run) if run else (Path('/run/rgds/beam') if sys.platform == 'linux' else self.folder)
        self.run_folder.mkdir(parents=True, exist_ok=True)
        self.status_path = self.data / 'session/beam.ini'
        self.socket_path = self.run_folder / 'beam.sock'
        self.ident = self._identity()
        self.name = name or 'RG DS'
        self.colour, self.plus = colour, plus
        self.air = FakeAir(air, self.ident) if air else Mgmt()
        self.link = FakeLink(self.run_folder) if air else WifiLink(self.run_folder / 'link')
        # Tests and screenshots: the loopback slowed to a radio's pace (bytes a second), with the fake radio only.
        self.throttle = float(os.environ.get('RGDS_BEAM_TEST_RATE', '0') or 0) if air else 0
        self.log = log or (lambda text: print(time.strftime('%H:%M:%S'), text, flush=True))
        self.lock = threading.RLock()
        self.peers = {}  # ident -> (Advert, last seen)
        self.visible_until = 0.0
        self.job = None  # dict while a send or a receive is on
        self.result = {}
        self.serial = int(read_fields(self.status_path).get('serial', '0') or 0)
        self.stop_event = threading.Event()
        self.quit = False
        self.published_at = 0.0
        self.starting = False  # the radio is coming up
        self.advert_sent = None
        self.declined_nonces = set()

    def _identity(self):
        path = self.folder / 'id'
        try:
            ident = bytes.fromhex(path.read_text().strip())
            if len(ident) == 4:
                return ident
        except (OSError, ValueError):
            pass
        ident = os.urandom(4)
        path.write_text(ident.hex() + '\n')
        return ident

    # -- the advert this handheld sends now

    def advert(self):
        with self.lock:
            job = self.job
            if job is None:
                if now() >= self.visible_until:
                    return None
                return Advert(S_VISIBLE, self.ident, name=self.name, colour=self.colour, plus=self.plus)
            base = dict(
                ident=self.ident,
                name=self.name,
                colour=self.colour,
                plus=self.plus,
                nonce=job['nonce'],
                peer=job['peer']
            )
            if job['role'] == 'sender' and job['state'] == 'knocking':
                first = job['manifest']['games'][0]
                return Advert(
                    S_KNOCK,
                    count=len(job['manifest']['games']),
                    mib=(job['total'] + (1 << 20) - 1) >> 20,
                    system=first['system'],
                    title=first['title'],
                    cut=len(first['title'].encode()) > 14,
                    **base
                )
            if job['role'] == 'receiver' and job['state'] == 'declined':
                return Advert(S_DECLINE, **base)
            if job['role'] == 'receiver' and job['state'] in ('linking',):
                return Advert(S_ACCEPT, **base)
            if job['state'] in ('asked',):
                return Advert(S_VISIBLE, self.ident, name=self.name, colour=self.colour, plus=self.plus)
            return Advert(S_BUSY, **base)

    # -- commands from the launcher

    def handle(self, message):
        try:
            command = json.loads(message)
        except ValueError:
            return
        kind = command.get('cmd')
        self.log(f'command {kind}')
        with self.lock:
            if kind == 'visible':
                self.visible_until = now() + 60 * float(command.get('minutes', VISIBLE_MINUTES))
                if command.get('name'):
                    self.name = str(command['name'])[:20]
                self.result = {} if not self.job else self.result
            elif kind == 'hide':
                self.visible_until = 0
            elif kind == 'send':
                self._send(command)
            elif kind == 'accept':
                self._accept()
            elif kind == 'decline':
                self._decline()
            elif kind == 'cancel':
                self._cancel()
            elif kind == 'clear':
                if not self.job:
                    self.result = {}
            elif kind == 'quit':
                self._cancel()
                self.quit = True
        self.publish(force=True)

    def _send(self, command):
        if self.job:
            return
        peer = bytes.fromhex(command.get('to', ''))
        try:
            items = command.get('items')
            if items is None:
                items = json.loads(Path(command['file']).read_text())
            plan = manifest(items, self.library, self.music, self.media)
        except (OSError, ValueError, KeyError) as error:
            self.result = dict(outcome='failed', message='Could not read those games.')
            return
        if not plan['games']:
            self.result = dict(outcome='failed', message='Nothing to send.')
            return
        known = self.peers.get(peer)
        self.visible_until = max(self.visible_until, now() + 120)
        self.job = dict(
            role='sender',
            state='knocking',
            peer=peer,
            peer_name=known[0].name if known else '',
            nonce=os.urandom(4),
            manifest=plan,
            total=sum(f['size'] for f in plan['files']),
            done=0,
            at=now(),
            rate=0.0,
            game=0,
            skipped=0,
            sent_games=0,
            message=''
        )
        self.result = {}
        self.log(f'knocking {peer.hex()} with {len(plan["games"])} games, {self.job["total"]} bytes')

    def _accept(self):
        job = self.job
        if not job or job['role'] != 'receiver' or job['state'] != 'asked':
            return
        free = shutil.disk_usage(self.roms if self.roms.exists() else self.data).free
        if job['mib'] * (1 << 20) + SPARE > free:
            self.job = None
            self.result = dict(outcome='failed', message=_room(job['mib'] * (1 << 20) + SPARE - free))
            return
        job['state'] = 'linking'
        job['at'] = now()
        self.stop_event.clear()
        threading.Thread(target=self._receive, args=(job,), daemon=True).start()

    def _decline(self):
        job = self.job
        if job and job['role'] == 'receiver' and job['state'] == 'asked':
            job['state'] = 'declined'
            job['at'] = now()

    def _cancel(self):
        job = self.job
        if not job:
            return
        if job['state'] in ('knocking', 'asked', 'declined'):
            self.job = None
            self.result = dict(outcome='cancelled', message='') if job['state'] == 'knocking' else {}
        else:
            job['cancelled'] = True
            self.stop_event.set()

    # -- what the radio heard

    def heard(self, advert):
        with self.lock:
            self.peers[advert.ident] = (advert, now())
            job = self.job
            mine = advert.peer == self.ident
            if job is None:
                if advert.state == S_KNOCK and mine and now() < self.visible_until:
                    if advert.nonce in self._declined():
                        return
                    self.job = dict(
                        role='receiver',
                        state='asked',
                        peer=advert.ident,
                        peer_name=advert.name,
                        nonce=advert.nonce,
                        count=advert.count,
                        mib=advert.mib,
                        system=advert.system,
                        title=advert.title + ('…' if advert.cut else ''),
                        at=now(),
                        total=advert.mib << 20,
                        done=0,
                        rate=0.0,
                        game=0,
                        skipped=0,
                        sent_games=0,
                        message='',
                        plus=advert.plus,
                        colour=advert.colour
                    )
                    self.result = {}
                    self.log(f'knock from {advert.name} ({advert.ident.hex()}): {advert.count} games')
                return
            if advert.ident != job['peer']:
                return
            job['peer_name'] = advert.name or job.get('peer_name', '')
            if job['role'] == 'sender' and job['state'] == 'knocking' and mine and advert.nonce == job['nonce']:
                if advert.state == S_ACCEPT:
                    job['state'] = 'linking'
                    job['at'] = now()
                    self.stop_event.clear()
                    threading.Thread(target=self._serve, args=(job,), daemon=True).start()
                elif advert.state == S_DECLINE:
                    self.job = None
                    self.result = dict(outcome='declined', message=_said(job["peer_name"], 'said no thanks.'))
            elif job['role'] == 'receiver' and job['state'] == 'asked' and (
                advert.state != S_KNOCK or advert.nonce != job['nonce'] or not mine
            ):
                # The sender changed its mind (or sent something else).
                self.job = None
                self.result = dict(outcome='withdrawn', message=_said(job["peer_name"], 'stopped sending.'))

    def _declined(self):
        return self.declined_nonces

    # -- the moving

    def _progress(self, job, done):
        t = now()
        span = t - job.get('tick', t)
        if span >= .25:
            rate = (done - job.get('tick_done', 0)) / span
            job['rate'] = rate if not job['rate'] else job['rate'] * .7 + rate * .3
            job['tick'], job['tick_done'] = t, done
        elif 'tick' not in job:
            job['tick'], job['tick_done'] = t, done
        job['done'] = done

    def _serve(self, job):
        """The sender's side: the cell, then the stream."""
        error = ''
        server = None
        if isinstance(self.link, WifiLink):
            pin_to_free_core()
        try:
            sender_ip, _ = self.link.up(job['nonce'], 'sender', self.stop_event)
            self.log(f'link up as sender in {now() - job["at"]:.1f} s')
            job['state'] = 'moving'
            server = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
            server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
            _prepare(server)  # the accepted stream inherits it
            server.bind((sender_ip, self.link.port(job['nonce'])))
            server.listen(2)
            server.settimeout(.5)
            deadline = now() + LINK_WAIT
            while True:
                if self.stop_event.is_set():
                    raise Cancelled()
                if now() > deadline:
                    raise LinkError(_said(job["peer_name"], 'did not connect.', 'The other handheld'))
                try:
                    conn, _ = server.accept()
                except socket.timeout:
                    continue
                conn.settimeout(STALL)
                try:
                    hello = _read_line(conn, 200)
                except (OSError, ValueError):
                    conn.close()
                    continue
                parts = hello.split()
                if len(parts) != 3 or parts[0] != MAGIC.decode() or parts[1] != job['nonce'].hex(
                ) or parts[2] != job['peer'].hex():
                    conn.close()
                    continue
                break
            with conn:
                _tune(conn)
                public = dict(
                    games=job['manifest']['games'],
                    from_name=self.name,
                    files=[{
                        k: v
                        for k, v in f.items() if k != 'path'
                    } for f in job['manifest']['files']]
                )
                conn.sendall(json.dumps(public).encode() + b'\n')
                want = json.loads(_read_line(conn, 1 << 22))['want']
                files = job['manifest']['files']
                job['total'] = sum(files[i]['size'] - offset for i, offset in want)
                wanted = set(files[i]['game'] for i, _ in want)
                job['skipped'] = len(job['manifest']['games']) - len(wanted)
                job['skipped_set'] = set(range(len(job['manifest']['games']))) - wanted
                done = 0
                for index, offset in want:
                    record = files[index]
                    job['game'] = record['game']
                    with open(record['path'], 'rb') as stream:
                        _read_ahead(stream, offset)
                        left = record['size'] - offset
                        position = offset
                        while left > 0:
                            if self.stop_event.is_set():
                                raise Cancelled()
                            sent = _send_file(conn, stream, position, min(left, CHUNK if self.throttle else 8 * CHUNK))
                            if sent <= 0:
                                raise LinkError('The link dropped. Send again to go on from here.')
                            position += sent
                            left -= sent
                            done += sent
                            self._progress(job, done)
                            if self.throttle:
                                time.sleep(sent / self.throttle)
                answer = _read_line(conn, 4096)
                if answer.strip() != 'ok':
                    raise LinkError('The other handheld could not keep the games.')
                job['sent_games'] = len(job['manifest']['games']) - job['skipped']
        except Cancelled:
            error = 'cancelled'
        except (LinkError, OSError, ValueError, KeyError) as problem:
            error = str(problem
                        ) if isinstance(problem, LinkError) else 'The link dropped. Send again to go on from here.'
            self.log(f'send failed: {problem!r}')
        finally:
            if server:
                server.close()
            self._finish(job, error)

    def _receive(self, job):
        """The receiver's side: the cell, the stream, the games in their folders and their pictures in the library."""
        error = ''
        placed = 0
        if isinstance(self.link, WifiLink):
            pin_to_free_core()
        try:
            sender_ip, _ = self.link.up(job['nonce'], 'receiver', self.stop_event)
            self.log(f'link up as receiver in {now() - job["at"]:.1f} s')
            conn = None
            deadline = now() + LINK_WAIT
            while conn is None:
                if self.stop_event.is_set():
                    raise Cancelled()
                attempt = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
                _prepare(attempt)
                attempt.settimeout(1)
                try:
                    attempt.connect((sender_ip, self.link.port(job['nonce'])))
                    conn = attempt
                except OSError:
                    attempt.close()
                    if now() > deadline:
                        raise LinkError(
                            f'Could not reach {job["peer_name"]}.'
                            if job['peer_name'] else 'Could not reach the other handheld.'
                        )
                    time.sleep(.1)
            with conn:
                _tune(conn)
                conn.settimeout(STALL)
                job['state'] = 'moving'
                self.log(f'stream open {now() - job["at"]:.1f} s after the accept')
                conn.sendall(f'{MAGIC.decode()} {job["nonce"].hex()} {self.ident.hex()}\n'.encode())
                plan = json.loads(_read_line(conn, 1 << 24))
                games, files = plan['games'], plan['files']
                job['count'] = len(games)
                systems = _known_systems()
                for game in games:
                    if game['system'] not in systems and game['system'] not in MEDIA:
                        raise LinkError('Those games are for a system this handheld does not know.')
                for index, record in enumerate(files):
                    record['index'] = index
                    record['rel'] = clean_rel(record['rel'])
                    if record['kind'] == 'art' and '/' in record['rel']:
                        raise ValueError('a picture in a folder')
                    if (record['kind'] == 'media') != (games[record['game']]['system'] in MEDIA):
                        raise ValueError('a song among the games, or a game among the songs')
                # A game whose main file is here already, at the same size, is skipped whole.
                # Music goes song by song: an album half here gets only the songs it lacks.
                here = set()
                for number, game in enumerate(games):
                    members = [files[i] for i in game['files']] if game['system'] in MEDIA else [files[game['main']]]
                    if all(self._is_here(game, member) for member in members):
                        here.add(number)
                want = []
                for index, record in enumerate(files):
                    if record['game'] in here:
                        continue
                    if record['kind'] == 'media' and self._is_here(games[record['game']], record):
                        continue
                    part = self._part(games[record['game']], record)
                    size = part.stat().st_size if part.is_file() else 0
                    want.append([index, size if size <= record['size'] else 0])
                total = sum(files[i]['size'] - offset for i, offset in want)
                free = shutil.disk_usage(self.roms if self.roms.exists() else self.data).free
                if total + SPARE > free:
                    raise LinkError(_room(total + SPARE - free))
                job['total'] = total
                job['skipped'] = len(here)
                job['games'] = games
                job['skipped_set'] = here
                conn.sendall(json.dumps(dict(want=want)).encode() + b'\n')
                writer = Writer()
                open_files = set()
                placements = []
                done = 0
                arrived = {}  # game -> [(part, record)], placed once the whole game is here
                try:
                    for position, (index, offset) in enumerate(want):
                        record = files[index]
                        game = games[record['game']]
                        job['game'] = record['game']
                        job['title_now'] = game['title']
                        job['system_now'] = game['system']
                        part = self._part(game, record)
                        part.parent.mkdir(parents=True, exist_ok=True)
                        left = record['size'] - offset
                        fd = os.open(part, os.O_WRONLY | os.O_CREAT, 0o644)
                        open_files.add(fd)
                        os.ftruncate(fd, offset)
                        os.lseek(fd, offset, os.SEEK_SET)
                        while left > 0:
                            if self.stop_event.is_set():
                                raise Cancelled()
                            buffer = writer.buffer()
                            got = conn.recv_into(buffer, min(left, CHUNK))
                            if not got:
                                writer.free.put(buffer)
                                raise LinkError('The link dropped. Send again to go on from here.')
                            writer.write(fd, buffer, got)
                            left -= got
                            done += got
                            self._progress(job, done)

                        def close_file(fd=fd, durable=record['kind'] == 'game', part=part, record=record):
                            if durable:
                                os.fsync(fd)
                            os.close(fd)
                            open_files.discard(fd)
                            if record['kind'] == 'art' and record['rel'] == 'box.bmp':
                                job['cover'] = str(part)
                                job['cover_game'] = record['game']

                        writer.call(close_file)
                        arrived.setdefault(record['game'], []).append((part, record))
                        last_of_game = position + 1 == len(want) or files[want[position +
                                                                               1][0]]['game'] != record['game']
                        if last_of_game:
                            members = arrived.pop(record['game'])
                            writer.call(
                                lambda game=game, members=members: placements.append(self._place(game, members, job))
                            )
                    writer.close()
                finally:
                    if writer.thread.is_alive():  # a stop or a dropped link: let the queued writes finish
                        writer.work.put(None)
                        writer.thread.join()
                    for fd in list(open_files):
                        os.close(fd)
                    placed += sum(placements)
                conn.sendall(b'ok\n')
                job['sent_games'] = len(games) - job['skipped']
        except Cancelled:
            error = 'cancelled'
        except (LinkError, OSError, ValueError, KeyError, IndexError) as problem:
            error = str(problem
                        ) if isinstance(problem, LinkError) else 'The link dropped. Send again to go on from here.'
            self.log(f'receive failed: {problem!r}')
        finally:
            if placed:
                self.serial += 1
            self._finish(job, error)

    def _game_target(self, game, record):
        system = game['system']
        if system in MEDIA:
            return self.media[system] / record['rel']
        return self.roms / SHELVES.get(system, system) / record['rel']

    def _is_here(self, game, record):
        target = self._game_target(game, record)
        return target.is_file() and target.stat().st_size == record['size']

    def _place(self, game, members, job):
        """Moves one finished game into its folder and its pictures into the library folder its new path names."""
        moved, main_target = 0, None
        main = members_main(members, game)
        for part, record in members:
            if record['kind'] not in ('game', 'media'):
                continue
            target = self._game_target(game, record)
            if target.exists():
                if (record is not main
                    or record['kind'] == 'media') and target.is_file() and target.stat().st_size == record['size']:
                    part.unlink(missing_ok=True)  # the same track, already here for another copy
                    continue
                # Never over another file: this one gets a number.
                target = _free_name(target)
            target.parent.mkdir(parents=True, exist_ok=True)
            os.replace(part, target)
            moved += 1
            if record is main:
                main_target = target
        if main_target is None:
            return moved
        folder = self.library / game_key(main_target)
        for part, record in members:
            if record['kind'] != 'art':
                continue
            folder.mkdir(parents=True, exist_ok=True)
            target = folder / record['rel']
            if target.exists():
                part.unlink(missing_ok=True)
                continue
            os.replace(part, target)
            if job.get('cover') == str(part):
                job['cover'] = str(target)
        return moved

    def _part(self, game, record):
        key = hashlib.sha256(
            f'{game["system"]}\0{record["kind"]}\0{record["rel"]}\0{record["size"]}\0'
            f'{game["title"]}'.encode()
        ).hexdigest()[:24]
        return self.folder / 'incoming' / (key + '.part')

    def _finish(self, job, error):
        try:
            self.link.down()
        except Exception as problem:  # the Wi-Fi coming back must never stop the helper
            self.log(f'link down: {problem!r}')
        seconds = max(0.0, now() - job.get('started', job['at']))
        with self.lock:
            if self.job is job:
                self.job = None
            if error == 'cancelled':
                self.result = dict(outcome='cancelled', message='Stopped. Send again to go on from here.')
            elif error:
                self.result = dict(outcome='failed', message=error)
            else:
                count = job.get('sent_games', 0)
                games = job['manifest']['games'] if 'manifest' in job else job.get('games', [])
                skipped = job.get('skipped_set', set())
                self.result = dict(
                    # How many of what arrived: media items, and which kind they were when they were all one kind.
                    music=sum(1 for i, g in enumerate(games) if g['system'] == MUSIC and i not in skipped),
                    videos=sum(1 for i, g in enumerate(games) if g['system'] == 'videos' and i not in skipped),
                    books=sum(1 for i, g in enumerate(games) if g['system'] == 'books' and i not in skipped),
                    media=','.join(sorted({g['system']
                                           for i, g in enumerate(games) if i not in skipped})),
                    outcome='done',
                    role=job['role'],
                    count=count,
                    skipped=job.get('skipped', 0),
                    peer=job.get('peer_name', ''),
                    bytes=job.get('done', 0),
                    seconds=f'{seconds:.1f}'
                )
            self.result['serial'] = self.serial
        self.log(f'{job["role"]} finished: {error or "done"} after {seconds:.1f} s, {job.get("done", 0)} bytes')
        self.publish(force=True)

    # -- the status file

    def publish(self, force=False):
        t = now()
        if not force and t - self.published_at < .15:
            return
        self.published_at = t
        with self.lock:
            out = dict(pid=os.getpid(), me=self.name, ident=self.ident.hex(), serial=self.serial)
            out['visible'] = int(t < self.visible_until)
            out['starting'] = int(self.starting)
            out['visible_left'] = max(0, int(self.visible_until - t))
            peers = sorted(
                (p for p in self.peers.values() if t - p[1] < GONE_AFTER), key=lambda p: (-p[0].rssi, p[0].name)
            )
            out['peers'] = len(peers)
            for i, (advert, _) in enumerate(peers[:12]):
                out[f'peer_{i}_id'] = advert.ident.hex()
                out[f'peer_{i}_name'] = advert.name or 'RG DS'
                out[f'peer_{i}_plus'] = int(advert.plus)
                out[f'peer_{i}_colour'] = advert.colour
                out[f'peer_{i}_busy'] = int(
                    advert.state in (S_BUSY, S_ACCEPT) or (advert.state == S_KNOCK and advert.peer != self.ident)
                )
                out[f'peer_{i}_near'] = int(advert.rssi >= -50)
            job = self.job
            if job:
                out['job'] = job['state']
                out['role'] = job['role']
                out['peer'] = job.get('peer_name', '')
                out['peer_id'] = job['peer'].hex()
                if job['role'] == 'sender':
                    games = job['manifest']['games']
                    out['count'] = len(games)
                    out['title'] = games[0]['title']
                    out['system'] = games[0]['system']
                    out['title_now'] = games[min(job['game'], len(games) - 1)]['title']
                    out['system_now'] = games[min(job['game'], len(games) - 1)]['system']
                else:
                    out['count'] = job.get('count', 0)
                    out['title'] = job.get('title', '')
                    out['system'] = job.get('system', '')
                    out['title_now'] = job.get('title_now', '')
                    out['system_now'] = job.get('system_now', '')
                    out['cover'] = job.get('cover', '')
                    out['peer_plus'] = int(job.get('plus', False))
                    out['peer_colour'] = job.get('colour', 0)
                out['game'] = job['game']
                out['total'] = job['total']
                out['done'] = job['done']
                out['rate'] = int(job['rate'])
                out['skipped'] = job.get('skipped', 0)
                left = job['total'] - job['done']
                out['eta'] = int(left / job['rate']) if job['rate'] > 1 and job['state'] == 'moving' else -1
                out['since'] = int(t - job['at'])
            for key, value in self.result.items():
                out['result_' + key] = value
        write_fields(self.status_path, out, durable=False)

    # -- the loop

    def serve(self):
        # One at a time: a helper still putting its radio away finishes before this one touches it or the socket.
        with open(self.run_folder / 'beam.lock', 'w') as lock:
            deadline = now() + 15
            while True:
                try:
                    fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
                    break
                except OSError:
                    if now() > deadline:
                        self.log('another helper is still running')
                        return 1
                    time.sleep(.1)
            return self._serve_commands()

    def _serve_commands(self):
        self.socket_path.unlink(missing_ok=True)
        commands = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
        commands.bind(str(self.socket_path))
        os.chmod(self.socket_path, 0o600)
        self.starting = True
        self.publish(force=True)
        radio = self.air.start()
        self.starting = False
        if not radio:
            # (its own serial, so a second failure is not taken for one already seen)
            self.result = dict(outcome='failed', message='Bluetooth did not start.', serial=f'start{os.getpid()}')
            self.publish(force=True)
            fields = read_fields(self.status_path)
            fields['pid'] = 0
            write_fields(self.status_path, fields, durable=False)
            self.log('no radio')
            commands.close()
            self.socket_path.unlink(missing_ok=True)
            return 1
        self.log(f'serving as {self.name} ({self.ident.hex()})')
        quiet_since = now()
        try:
            while not self.quit:
                watch = [commands]
                if self.air.fileno() is not None:
                    watch.append(self.air.fileno())
                ready, _, _ = select.select(watch, [], [], .05)
                if commands in ready:
                    while True:
                        try:
                            self.handle(commands.recv(1 << 16, socket.MSG_DONTWAIT))
                        except BlockingIOError:
                            break
                for advert in self.air.poll():
                    self.heard(advert)
                self._tick()
                wanted = self.advert()
                # The link's radio time is the games': no scanning while they move.
                moving = self.job is not None and self.job['state'] in (
                    'linking', 'moving'
                ) and not (self.job['role'] == 'sender' and self.job['state'] == 'linking')
                self.air.scan(wanted is not None and not moving)
                # Waiting for an answer, or for the sender to see ours: look again often (a knock seen a second
                # sooner is the link a second sooner). Otherwise the slower pace saves the radio for the Wi-Fi.
                waiting = self.job is not None and self.job['state'] in ('knocking', 'linking')
                self.air.rescan = .8 if waiting else Mgmt.RESCAN
                # While the games move, the advert slows to once a second: the antenna is shared with the Wi-Fi.
                key = None if wanted is None else (wanted.adv_bytes(), wanted.rsp_bytes(), moving)
                if key != self.advert_sent:
                    self.air.advertise(wanted, slow=moving)
                    self.advert_sent = key
                self.publish()
                if wanted is None and self.job is None:
                    if now() - quiet_since > 3 and not select.select([commands], [], [], 0)[0]:
                        # Deaf first, then one last look: a command that came in between the look above and the
                        # unlink was taken by the launcher as sent, and is served here instead of closed unread.
                        self.socket_path.unlink(missing_ok=True)
                        late = []
                        while True:
                            try:
                                late.append(commands.recv(1 << 16, socket.MSG_DONTWAIT))
                            except BlockingIOError:
                                break
                        if not late:
                            break
                        commands.close()
                        commands = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
                        commands.bind(str(self.socket_path))
                        os.chmod(self.socket_path, 0o600)
                        for message in late:
                            self.handle(message)
                        quiet_since = now()
                else:
                    quiet_since = now()
        finally:
            # Deaf before the radio goes: a command sent from here on starts the next helper instead of being lost.
            self.socket_path.unlink(missing_ok=True)
            commands.close()
            self.stop_event.set()
            self.air.stop()
            with self.lock:
                self.visible_until = 0
                self.peers = {}
            self.publish(force=True)
            fields = read_fields(self.status_path)
            fields['pid'] = 0
            write_fields(self.status_path, fields, durable=False)
        return 0

    def _tick(self):
        with self.lock:
            job = self.job
            if not job:
                return
            t = now()
            if job['state'] == 'knocking':
                seen = self.peers.get(job['peer'])
                if t - job['at'] > KNOCK_WAIT:
                    self.job = None
                    self.result = dict(outcome='failed', message=_said(job["peer_name"], 'did not answer.'))
                elif seen is None and t - job['at'] > GONE_AFTER or seen and t - seen[1] > GONE_AFTER + 6:
                    self.job = None
                    self.result = dict(outcome='failed', message=_said(job["peer_name"], 'went out of reach.'))
            elif job['state'] == 'asked' and t - job['at'] > KNOCK_WAIT + 5:
                self.job = None
            elif job['state'] == 'declined' and t - job['at'] > 4:
                self.declined_nonces.add(job['nonce'])
                self.job = None
            elif job['state'] == 'moving' and 'started' not in job:
                job['started'] = t


def members_main(members, game):
    """The record of a game's main file among the parts that arrived (the plan's `main` index)."""
    for _, record in members:
        if record.get('index') == game['main']:
            return record
    return None


# The words the screen shows: whole sentences with at most one name or size in them, so the launcher's catalogs can
# translate them ("{0} said no thanks." in assets/locales).
def _said(name, rest, nobody='They'):
    return f'{name or nobody} {rest}'


def _room(more):
    return f'Not enough room: {human_size(max(more, 1 << 20))} more is needed.'


def _known_systems():
    try:
        from play_options import SYSTEMS
        return set(SYSTEMS) | {'nds', 'ports'} | set(SYSTEM_CODES)
    except Exception:
        return set(SYSTEM_CODES) | {'ports'}


def _free_name(target):
    stem, suffix = target.stem, target.suffix
    for number in range(2, 1000):
        candidate = target.with_name(f'{stem} ({number}){suffix}')
        if not candidate.exists():
            return candidate
    raise LinkError(f'There are too many copies of {target.name} already.')


class Writer:
    """The receiver's card writes on a thread of their own, in order: the radio never waits for the card (an SD card
    stalls now and then for tens of milliseconds, and a stalled receive is a stalled sender). The stream fills
    buffers from a free pool; a closing or placing step queued behind a file's writes runs once they are done."""
    BUFFERS = 24  # MiB of slack between the radio and the card

    def __init__(self):
        self.free = queue.Queue()
        for _ in range(self.BUFFERS):
            self.free.put(bytearray(CHUNK))
        self.work = queue.Queue()
        self.error = None
        self.thread = threading.Thread(target=self._run, daemon=True)
        self.thread.start()

    def buffer(self):
        self.check()
        try:
            return self.free.get(timeout=STALL)
        except queue.Empty:
            raise LinkError('The card is not keeping up.')

    def write(self, fd, buffer, count):
        self.work.put((fd, buffer, count))

    def call(self, step):
        self.work.put((step,))

    def check(self):
        if self.error is not None:
            raise self.error

    def _run(self):
        while True:
            item = self.work.get()
            if item is None:
                return
            try:
                if len(item) == 3:
                    fd, buffer, count = item
                    if self.error is None:
                        view, written = memoryview(buffer)[:count], 0
                        while written < count:
                            written += os.write(fd, view[written:])
                    self.free.put(buffer)
                elif self.error is None:
                    item[0]()
            except Exception as problem:  # handed to the stream's thread by check() and close()
                self.error = problem if isinstance(problem, (OSError, LinkError)) else OSError(str(problem))
                if len(item) == 3:
                    self.free.put(item[1])

    def close(self):
        """Waits for every queued write and step; raises what went wrong in them."""
        self.work.put(None)
        self.thread.join()
        self.check()


def _prepare(sock):
    """Before connect or listen, the only time the window scale is agreed: big buffers, and BBR where the kernel has
    it (Wi-Fi loses packets at random, which the default congestion control mistakes for congestion)."""
    for option in (socket.SO_SNDBUF, socket.SO_RCVBUF):
        try:
            sock.setsockopt(socket.SOL_SOCKET, option, SOCKET_BUFFER)
        except OSError:
            pass
    congestion = getattr(socket, 'TCP_CONGESTION', None)
    if congestion is not None:
        try:
            sock.setsockopt(socket.IPPROTO_TCP, congestion, b'bbr')
        except OSError:
            pass


def _read_ahead(stream, offset):
    """Tells the kernel the file is read front to back, so the card is read ahead of the radio."""
    advise = getattr(os, 'posix_fadvise', None)
    if advise:
        try:
            advise(stream.fileno(), offset, 0, os.POSIX_FADV_SEQUENTIAL)
            advise(stream.fileno(), offset, 64 << 20, os.POSIX_FADV_WILLNEED)
        except OSError:
            pass


def _tune(conn):
    for option in (socket.SO_SNDBUF, socket.SO_RCVBUF):
        try:
            conn.setsockopt(socket.SOL_SOCKET, option, SOCKET_BUFFER)
        except OSError:
            pass


def _read_line(conn, limit):
    data = bytearray()
    while not data.endswith(b'\n'):
        chunk = conn.recv(65536 if limit > 65536 else 1)
        if not chunk:
            raise LinkError('The link dropped. Send again to go on from here.')
        data += chunk
        if len(data) > limit:
            raise ValueError('line too long')
    return data.decode('utf-8')


def _send_file(conn, stream, offset, count):
    """Bytes of a file straight from the page cache to the socket (sendfile), waiting on the socket as it fills."""
    return conn.sendfile(stream, offset, count)


def send_command(run_folder, command):
    """For the launcher and the tests: one JSON datagram to the running helper; False when none is listening."""
    path = Path(run_folder) / 'beam.sock'
    try:
        with socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM) as out:
            out.sendto(json.dumps(command).encode(), str(path))
        return True
    except OSError:
        return False


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    parser.add_argument('--data', required=True)
    parser.add_argument('--roms', required=True)
    parser.add_argument('--art', default='')
    parser.add_argument('--music', default='', help="the music player's folder")
    parser.add_argument('--videos', default='', help="the media app's videos folder")
    parser.add_argument('--books', default='', help="the media app's books folder")
    parser.add_argument('--name', default='')
    parser.add_argument('--colour', type=int, default=0)
    parser.add_argument('--plus', action='store_true')
    parser.add_argument('--run', default='')
    parser.add_argument('action', choices=('serve', 'send'))
    parser.add_argument('payload', nargs='?', default='')
    args = parser.parse_args(argv)
    air = os.environ.get('RGDS_BEAM_AIR', '')
    if args.action == 'send':
        run = args.run or (Path('/run/rgds/beam') if sys.platform == 'linux' else Path(args.data) / 'beam')
        return 0 if send_command(run, json.loads(args.payload)) else 1
    plus = args.plus
    try:  # an RG DS Plus says so in its device tree ("Anbernic RG DS Plus")
        plus = plus or 'plus' in Path('/proc/device-tree/model').read_text(errors='replace').lower()
    except OSError:
        pass
    beam = Beam(
        args.data,
        args.roms,
        args.art or None,
        args.name,
        args.colour,
        plus,
        air or None,
        args.run or None,
        music=args.music or None,
        videos=args.videos or None,
        books=args.books or None
    )
    signal.signal(signal.SIGTERM, lambda *_: setattr(beam, 'quit', True))
    if not air and os.geteuid() != 0:
        print('beam: needs root for the radios', file=sys.stderr)
        return 1
    return beam.serve()


if __name__ == '__main__':
    sys.exit(main())
