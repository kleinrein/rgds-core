"""A timed, friends-only Bluetooth walk. Prints stamp events, never network presence or game invitations."""
import argparse
import fcntl
import hmac
import os
from pathlib import Path
import random
import select
import struct
import sys
import time

import beam
import nearby
import pictochat_net

WALK = 15 * 60
ROTATE = 45
UUID = struct.pack('<H', beam.UUID16)
PREFIX = b'\x03\x03' + UUID + b'\x1a\x16' + UUID + b'\x02\x10'  # Nearby, version 1
DOMAIN = b'rgds-pocket-v1'


def tag(secret, message):
    return hmac.digest(secret, DOMAIN + message, 'sha256')[:7]


class Beacon:
    """One legacy advert. Even the scan response is empty. No shared wall clock needed."""
    def __init__(self, nonce, hello, answer):
        self.nonce, self.hello, self.answer = nonce, hello, answer

    def adv_bytes(self):
        return PREFIX + self.nonce + self.hello + self.answer

    def rsp_bytes(self):
        return b''

    @classmethod
    def parse(cls, eir, rssi=0):
        offset = 0
        while offset < len(eir):
            end = offset + 1 + eir[offset]
            if end > len(eir) or end == offset + 1:
                return None
            field = eir[offset:end]
            if len(field) == 27 and field.startswith(PREFIX[4:]):
                return cls(field[6:13], field[13:20], field[20:27])
            offset = end
        return None


class Walk:
    """A hello only earns an answer. A stamp needs an answer bound to our own fresh challenge.

    Presence secrets are shared with friends. These short tags are for collectibles only. Never use a walk to
    authorize pairing, reveal status, accept invitations or change another profile.
    """
    def __init__(self, secret, friends, now):
        self.secret, self.friends = secret, friends
        self.met = set()
        self.pending = {}
        self.rotate(now)

    def rotate(self, now):
        self.nonce = os.urandom(7)
        self.hello = tag(self.secret, b'H' + self.nonce)
        self.blank = os.urandom(7)
        self.rotate_at = now + ROTATE
        self.answer_until = now
        self.answer = self.blank

    def hear(self, packet, now):
        if now >= self.rotate_at:
            self.rotate(now)
        if packet.nonce == self.nonce:
            return None
        for key, presence in self.friends.items():
            if not hmac.compare_digest(packet.hello, tag(presence, b'H' + packet.nonce)):
                continue
            # Keep responding after we have a stamp, in case the other handheld missed ours.
            self.pending[key] = (packet.nonce, now)
            proof = tag(presence, b'A' + self.secret + packet.nonce + self.nonce)
            if key not in self.met and hmac.compare_digest(proof, packet.answer):
                self.met.add(key)
                return key
            break
        return None

    def beacon(self, now):
        if now >= self.rotate_at:
            self.rotate(now)
        if now >= self.answer_until:
            self.answer = self.blank
            while self.pending:
                key = next(iter(self.pending))
                nonce, seen = self.pending.pop(key)
                if now - seen < 15:
                    self.answer = tag(self.secret, b'A' + self.friends[key] + self.nonce + nonce)
                    self.answer_until = now + 8
                    break
        return Beacon(self.nonce, self.hello, self.answer)


class Preview(beam.FakeAir):
    packet = Beacon


class Radio(beam.Mgmt):
    packet = Beacon

    def start(self):
        # Never load drivers, power on a disabled radio, commandeer someone else's scan or override another advert.
        if not super().start(powered_only=True):
            return False
        pictochat_net.drop_privileges()
        status, info = self.command(0x003d, b'')  # Read Advertising Features
        if status or len(info) < 8 or info[4] < 31 or len(info) < 8 + info[7]:
            return False
        occupied = info[8:8 + info[7]]
        self.instance = 2 if info[6] >= 2 else 1
        return info[6] > 0 and self.instance not in occupied

    def advertise(self, advert):
        raw = advert.adv_bytes()
        # Finite even if the launcher and helper die together. Refreshed every 10 s or on change.
        data = struct.pack('<BIHHBB', self.instance, 0, 0, 15, len(raw), 0) + raw
        status, _ = self.command(self.OP_ADD_ADV, data)
        if status:
            raise OSError('advertising unavailable')
        self.advertising = True

    def scan(self, on):
        if on == self.scanning:
            return
        if on:
            uuid = bytes.fromhex('fb349b5f8000008000100000') + UUID + b'\0\0'
            status, _ = self.command(self.OP_SERVICE_DISCOVERY, struct.pack('<BbH', self.LE_ADDRESSES, 127, 1) + uuid)
            if status:
                raise OSError('discovery busy')
        else:
            self.command(self.OP_STOP_DISCOVERY, bytes([self.LE_ADDRESSES]))
        self.scanning = on

    def _keep(self, event):
        code, index, data = event
        if index != self.index:
            return
        if code == self.EV_DISCOVERING and len(data) >= 2 and data[0] == self.LE_ADDRESSES and not data[1]:
            self.scanning = False
        elif code == self.EV_FOUND and self.scanning and len(self.found) < 32:
            super()._keep(event)

    def poll(self):
        for _ in range(64):
            event = self._event(0)
            if not event:
                break
            self._keep(event)
        found, self.found = self.found, []
        return found

    def stop(self):
        if self.fd < 0:
            return
        try:
            if self.advertising:
                self.command(self.OP_REMOVE_ADV, bytes([self.instance]))
            self.scan(False)
        finally:
            os.close(self.fd)
            self.fd = -1


def serve(folder, run, air, seconds=WALK):
    run.mkdir(parents=True, exist_ok=True)
    with (run / 'beam.lock').open('a') as lock:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        with (folder / 'key').open('rb') as stream:
            stream.seek(32)  # never read the signing seed
            secret = stream.read(33)
        friends = {key: presence for key, presence, _, _ in nearby.load_friends(folder)}
        if len(secret) != 32 or not friends:
            return 1
        walk = Walk(secret, friends, time.monotonic())
        try:
            if not air.start():
                return 1
            start = time.monotonic()
            next_scan = scan_end = refresh = start
            last = None
            ready = False
            while True:
                now = time.monotonic()
                if now - start >= seconds:
                    print('DONE', flush=True)
                    return 0
                for packet in air.poll():
                    met = walk.hear(packet, now)
                    if met:
                        print('MET\t' + met.hex(), flush=True)
                beacon = walk.beacon(now)
                if now >= refresh or beacon.adv_bytes() != last:
                    air.advertise(beacon)
                    refresh, last = now + 10, beacon.adv_bytes()
                # Leave gaps for audio and for controllers that pause advertising during discovery.
                if now >= next_scan:
                    next_scan, scan_end = now + random.uniform(5, 7), now + 2.5
                    air.scan(True)
                    if not ready:
                        print('READY', flush=True)
                        ready = True
                elif now >= scan_end:
                    air.scan(False)
                # Either QUIT or the launcher closing its pipe ends the walk.
                if select.select([sys.stdin], [], [], .1)[0]:
                    return 0
        finally:
            air.stop()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--folder', type=Path, required=True)
    parser.add_argument('--run', type=Path, required=True)
    parser.add_argument('--preview-air', type=Path)
    args = parser.parse_args()
    try:
        air = Preview(args.preview_air, os.urandom(8)) if args.preview_air else Radio()
        return serve(args.folder, args.run, air)
    except OSError:
        return 1


if __name__ == '__main__':
    sys.exit(main())
