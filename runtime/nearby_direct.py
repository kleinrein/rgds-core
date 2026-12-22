"""Two handhelds, one foreground session. BLE discovery and consent, then a private WPA2 link."""
import argparse
import fcntl
import hashlib
import hmac
import os
from pathlib import Path
import queue
import signal
import socket
import struct
import subprocess
import tempfile
import threading
import time

import beam
from beam_hotspot import Hotspot
import nearby
import nearby_crypto as crypto

IDLE, ASK, ACCEPT, DECLINE = range(4)
UUID = struct.pack('<H', beam.UUID16)
PREFIX = b'\x03\x03' + UUID + b'\x1a\x16' + UUID + b'\x03'
RESPONSE = b'\x1e\xff\xff\xffRD'
EMPTY = bytes(6)
DOMAIN = b'rgds-direct-v1'


class Beacon:
    """Legacy advertising and scan response, 31 bytes each. No persistent identifiers."""
    def __init__(self, public, mode, state, target, tag):
        self.public, self.mode, self.state, self.target, self.tag = public, mode, state, target, tag
        self.ident = hashlib.sha256(public).digest()[:6]

    def adv_bytes(self):
        return PREFIX + bytes([0x10 | self.mode << 2 | self.state]) + self.public[:7] + self.target + self.tag

    def rsp_bytes(self):
        return RESPONSE + self.public[7:]

    @classmethod
    def parse(cls, eir, rssi=0):
        adv = response = None
        while eir and eir[0]:
            end = eir[0] + 1
            if end > len(eir):
                return None
            field, eir = eir[:end], eir[end:]
            if field.startswith(PREFIX[4:]):
                adv = field[5:]
            elif field.startswith(RESPONSE):
                response = field[6:]
        if not adv or not response or adv[0] >> 3 != 2:
            return None
        return cls(adv[1:8] + response, (adv[0] >> 2) & 1, adv[0] & 3, adv[8:14], adv[14:])


def hint(secret, mode, public):
    return crypto.mac(secret, DOMAIN, b'hint', bytes([mode]), public)[:8]


class Session:
    def __init__(self, mode, presence=None, friends=()):
        self.mode = mode
        self.secret = os.urandom(32)
        public = crypto.agree_public(self.secret)
        tag = hint(presence, mode, public) if presence else os.urandom(8)
        self.me = Beacon(public, mode, IDLE, EMPTY, tag)
        self.friends = friends
        self.peers = {}
        self.peer = self.key = None
        self.incoming = False

    def packet(self, state):
        if state == IDLE:
            return self.me
        tag = crypto.mac(self.key, b'control', bytes([state]), self.me.public)[:8]
        return Beacon(self.me.public, self.mode, state, self.peer.ident, tag)

    def valid(self, packet):
        return (
            packet.public == self.peer.public and packet.target == self.me.ident and
            hmac.compare_digest(packet.tag,
                                crypto.mac(self.key, b'control', bytes([packet.state]), packet.public)[:8])
        )

    def select(self, peer, incoming):
        shared = crypto.agree(self.secret, peer.public)
        if not shared:
            return False
        self.peer = peer
        self.incoming = incoming
        self.key = crypto.mac(shared, DOMAIN, bytes([self.mode]), *sorted((self.me.public, peer.public)))
        if incoming and not self.valid(peer):
            self.peer = self.key = None
            return False
        return True

    def code(self):
        return '%06d' % (int.from_bytes(crypto.mac(self.key, b'compare')[:4], 'big') % 1000000)

    def hear(self, packet, now):
        if packet.mode != self.mode or packet.ident == self.me.ident:
            return None
        if self.peer:
            if packet.state and self.valid(packet):
                # If both players invited at once, one still gets the explicit Accept screen.
                if packet.state == ASK and self.me.ident > self.peer.ident:
                    self.incoming = True
                return packet.state
        elif packet.state == ASK and packet.target == self.me.ident:
            if self.select(packet, True):
                return ASK
        elif packet.state == IDLE and (packet.ident in self.peers or len(self.peers) < 16):
            old = self.peers.get(packet.ident)
            if old and old[0].public == packet.public and old[0].tag == packet.tag:
                friend = old[1]
            else:
                friend = next(
                    (
                        key.hex() for key, secret, _, _ in self.friends
                        if hmac.compare_digest(packet.tag, hint(secret, self.mode, packet.public))
                    ), ''
                )
            self.peers[packet.ident] = packet, friend, now
        return None


def say(*fields):
    print(*fields, sep='\t', flush=True)


def discover(session, air, commands, stop):
    air.packet = Beacon
    if not air.start():
        raise beam.LinkError('Bluetooth did not start.')
    air.scan(True)
    air.rescan = .8
    air.advertise(session.me)
    say('SCAN', session.me.ident.hex())
    deadline, previous, last_ask = time.monotonic() + 120, None, None
    while not stop.wait(.08):
        now = time.monotonic()
        if now >= deadline:
            raise beam.LinkError('No answer. Try again.')
        for packet in air.poll():
            event = session.hear(packet, now)
            if event == ASK and session.incoming:
                last_ask = now
                if previous == 'incoming':
                    continue
                previous = 'incoming'
                say('IN', packet.ident.hex(), session.code())
                deadline = now + 45
            elif event == ACCEPT and not session.incoming:
                return True
            elif event == DECLINE:
                raise beam.LinkError('Invitation declined.')
        if last_ask and now - last_ask > 9:
            raise beam.LinkError('Invitation expired.')
        if not session.peer:
            session.peers = {k: v for k, v in session.peers.items() if now - v[2] < 8}
            rows = [k.hex() + ':' + friend for k, (_, friend, _) in session.peers.items()]
            if rows != previous:
                say('LIST', *rows)
                previous = rows
        try:
            cmd = commands.get_nowait()
        except queue.Empty:
            continue
        if cmd.startswith('ASK ') and not session.peer:
            peer = next((p for k, (p, _, _) in session.peers.items() if k.hex() == cmd[4:]), None)
            if peer and session.select(peer, False):
                air.advertise(session.packet(ASK))
                say('OUT', peer.ident.hex(), session.code())
                deadline = now + 45
        elif session.peer and (cmd == 'NO' or (cmd == 'YES' and session.incoming)):
            air.advertise(session.packet(ACCEPT if cmd == 'YES' else DECLINE))
            if cmd == 'YES':
                return True
            stop.wait(2)
            return False
    return False


class DirectLink(Hotspot):
    def __init__(self, folder, stop):
        super().__init__(folder)
        self.cancelled = stop

    def active(self):
        return super().active() and not self.cancelled.is_set()

    def connect(self, key, host, mine):
        self.ssid = 'RGDS-' + crypto.mac(key, b'ssid')[:6].hex()
        self.password = crypto.mac(key, b'wpa2')[:24].hex()
        if host:
            self.start_ap()
        else:
            self.take('hotspot')
            if not self.active():
                return
            conf = self.folder / 'wpa.conf'
            conf.write_text(
                'network={\n' + f' ssid="{self.ssid}"\n psk="{self.password}"\n'
                ' key_mgmt=WPA-PSK\n proto=RSN\n}\n'
            )
            self.spawn('wpa_supplicant', '-i', 'wlan0', '-c', str(conf))
        if self.active():
            subprocess.run(['ip', 'addr', 'add', mine + '/24', 'dev', 'wlan0'], check=True, timeout=5)


def hold(session, air, folder, fake, stop):
    host, key = session.incoming, session.key
    # One station, fixed addresses. No DHCP, DNS, browser server or saved Wi-Fi credentials.
    net = '10.78.%d.' % crypto.mac(key, b'network')[0]
    mine, peer = (net + '1', net + '2') if host else (net + '2', net + '1')
    port = remote = 49331
    link = None
    if fake:
        mine = peer = '127.0.0.1'
        base = beam.FakeLink.port(key)
        port, remote = base + int(host), base + int(not host)
    else:
        link = DirectLink(folder, stop)
    try:
        if link:
            link.connect(key, host, mine)
        if stop.is_set():
            return
        hello = crypto.mac(key, b'alive', bytes([host]))
        expected = crypto.mac(key, b'alive', bytes([not host]))
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
            if not fake:
                sock.setsockopt(socket.SOL_SOCKET, socket.SO_BINDTODEVICE, b'wlan0\0')
            sock.bind((mine, port))
            sock.setblocking(False)
            deadline, up = time.monotonic() + 28, False
            while not stop.is_set():
                if link:
                    link.check()
                if time.monotonic() >= deadline:
                    raise beam.LinkError('Connection lost.' if up else 'Could not connect.')
                try:
                    sock.sendto(hello, (peer, remote))
                    data, address = sock.recvfrom(64)
                except OSError:
                    pass
                else:
                    if address == (peer, remote) and hmac.compare_digest(data, expected):
                        deadline = time.monotonic() + 10
                        if not up:
                            up = True
                            air.advertise(None)
                            say('UP', mine, peer, 'host' if host else 'guest')
                stop.wait(.5 if up else .2)
    finally:
        if link:
            link.down()


def read_commands(commands, stop):
    pending = b''
    try:
        while True:
            line = os.read(0, 256)
            if not line:
                break
            pending += line
            while b'\n' in pending:
                raw, pending = pending.split(b'\n', 1)
                command = raw.decode('ascii')
                if command == 'QUIT':
                    return
                commands.put(command)
    finally:
        stop.set()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--run', type=Path, required=True)
    parser.add_argument('--folder', type=Path)
    parser.add_argument('--chat', action='store_true')
    parser.add_argument('--preview-air')
    args = parser.parse_args()
    stop, commands = threading.Event(), queue.Queue()
    signal.signal(signal.SIGTERM, lambda *_: stop.set())
    threading.Thread(target=read_commands, args=(commands, stop), daemon=True).start()
    presence, friends = None, []
    if args.folder and (args.folder / 'key').is_file():
        raw = (args.folder / 'key').read_bytes()
        if len(raw) == 64:
            presence, friends = raw[32:], nearby.load_friends(args.folder)
    session = Session(int(args.chat), presence, friends)
    air = beam.FakeAir(args.preview_air, session.me.ident) if args.preview_air else beam.Mgmt()
    args.run.mkdir(parents=True, exist_ok=True)
    with (args.run / 'beam.lock').open('a') as lock:
        deadline = time.monotonic() + 6
        while not stop.is_set():
            try:
                fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
                break
            except BlockingIOError:
                if time.monotonic() >= deadline:
                    raise beam.LinkError('Bluetooth is busy.')
                stop.wait(.1)
        if stop.is_set():
            return
        try:
            if discover(session, air, commands, stop):
                air.scan(False)
                say('LINK')
                # Wait for the launcher to shut down LAN listeners before borrowing wlan0.
                deadline = time.monotonic() + 5
                while not stop.is_set() and time.monotonic() < deadline:
                    try:
                        if commands.get(timeout=.1) == 'GO':
                            break
                    except queue.Empty:
                        continue
                else:
                    return
                with tempfile.TemporaryDirectory(dir=args.run, prefix='direct-') as tmp:
                    hold(session, air, Path(tmp), args.preview_air, stop)
        finally:
            air.stop()


if __name__ == '__main__':
    try:
        main()
    except beam.LinkError as error:
        say('ERROR', str(error))
    except (OSError, subprocess.SubprocessError):
        say('ERROR', 'Could not start the direct link.')
