#!/usr/bin/env python3
"""A direct Wi-Fi link to a friend for one DS session (docs/NETWORK.md#the-direct-link): the two handhelds leave the
router and form Beam's kind of ad-hoc cell, so inputs make one hop instead of two.

Run by rgds-run as `play_link.py <nearby folder> <friend key> <ready file>` before the engine starts. Both sides work
the cell out from their two Nearby keys, so nothing has to be said. It writes "up" (or "no <why>") to the ready file,
holds the link until SIGTERM or until its parent is gone, then puts Wi-Fi back.

RGDS_BEAM_AIR (tests): the loopback interface in place of the radio.
"""
import hashlib
import os
from pathlib import Path
import signal
import sys
import threading
import time

import beam
import nearby
import nearby_crypto as crypto

# The invite's answer is still on its way through the router when the game starts.
ANSWER_GRACE = 1.0


def cell_for(mine, friend):
    """(Beam cell nonce, role) both sides agree on from the two public keys."""
    low, high = sorted((mine, friend))
    return hashlib.sha256(b'rgds-play' + low + high).digest()[:8], 'sender' if mine == low else 'receiver'


def main(argv):
    folder, friend, ready = Path(argv[1]), bytes.fromhex(argv[2]), Path(argv[3])
    parent = os.getppid()
    stop = threading.Event()
    signal.signal(signal.SIGTERM, lambda *_: stop.set())
    signal.signal(signal.SIGINT, lambda *_: stop.set())
    fake = os.environ.get('RGDS_BEAM_AIR')
    link = None
    try:
        if len(friend) != 32:
            raise ValueError('not a friend key')
        nonce, role = cell_for(crypto.sign_public(nearby.load_key(str(folder))[0]), friend)
        if fake:
            link = beam.FakeLink(fake)
        elif Path(beam.WifiLink.NET).exists():
            # wpa_supplicant puts a control socket here, which the card's exFAT cannot hold: tmpfs, like Beam's.
            link = beam.WifiLink(beam.WifiLink.RUN / 'play-link')
            stop.wait(ANSWER_GRACE)
        else:
            raise beam.LinkError('no direct link on this system')
        link.up(nonce, role, stop)
        if not fake:
            # The engines find each other by broadcast, and this network has no default route.
            link._run('ip', 'route', 'add', '255.255.255.255', 'dev', 'wlan0')
        ready.write_text('up\n')
        while not stop.is_set() and os.getppid() == parent:
            stop.wait(0.5)
        return 0
    except (beam.LinkError, OSError, ValueError) as error:
        print(f'play link: {error}', file=sys.stderr)
        ready.write_text(f'no {error}\n')
        return 1
    finally:
        if link:
            link.down()


if __name__ == '__main__':
    started = time.monotonic()
    code = main(sys.argv)
    print(f'play link: held {time.monotonic() - started:.0f} s', file=sys.stderr)
    sys.exit(code)
