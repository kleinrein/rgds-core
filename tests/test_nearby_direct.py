"""The Bluetooth rendezvous works without sharing a LAN or a long-term identity."""
import os
from pathlib import Path
import sys
import unittest
import tempfile
import threading
from unittest.mock import Mock, patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'runtime'))
import nearby_direct as direct
import beam


@unittest.skipUnless(direct.crypto.available(), 'needs OpenSSL 3')
class Rendezvous(unittest.TestCase):
    def packet(self, sender, state=direct.IDLE):
        packet = sender.packet(state)
        self.assertEqual((len(packet.adv_bytes()), len(packet.rsp_bytes())), (31, 31))
        raw = packet.adv_bytes() + packet.rsp_bytes()
        self.assertIsNone(beam.Advert.parse(raw))
        for n in range(len(raw)):
            self.assertIsNone(direct.Beacon.parse(raw[:n]))
        return direct.Beacon.parse(raw)

    def test_friend_hint_is_local_and_rotates(self):
        secret, key = os.urandom(32), os.urandom(32)
        a = direct.Session(0, friends=[(key, secret, 1, 'Anna')])
        b = direct.Session(0, secret)
        a.hear(self.packet(b), 0)
        self.assertEqual(a.peers[b.me.ident][1], key.hex())
        self.assertNotEqual(b.me.tag, direct.Session(0, secret).me.tag)
        a.hear(self.packet(direct.Session(1)), 1)
        self.assertEqual(len(a.peers), 1)
        stranger = direct.Session(0)
        stranger.hear(self.packet(b), 0)
        self.assertEqual(stranger.peers[b.me.ident][1], '')

    def test_invite_and_reply_are_bound_to_both_keys(self):
        a, b, c = (direct.Session(1) for _ in range(3))
        self.assertTrue(a.select(self.packet(b), False))
        ask = self.packet(a, direct.ASK)
        self.assertIsNone(c.hear(ask, 1))
        self.assertEqual(b.hear(ask, 1), direct.ASK)
        self.assertEqual(a.code(), b.code())
        self.assertEqual(a.key, b.key)
        accept = self.packet(b, direct.ACCEPT)
        accept.tag = os.urandom(8)
        self.assertIsNone(a.hear(accept, 2))
        self.assertEqual(a.hear(self.packet(b, direct.ACCEPT), 3), direct.ACCEPT)
        self.assertEqual(a.hear(self.packet(b, direct.DECLINE), 4), direct.DECLINE)

    def test_crossed_invites_choose_one_receiver(self):
        a, b = direct.Session(1), direct.Session(1)
        a.select(b.me, False)
        b.select(a.me, False)
        a.hear(self.packet(b, direct.ASK), 1)
        b.hear(self.packet(a, direct.ASK), 1)
        self.assertNotEqual(a.incoming, b.incoming)
        self.assertEqual(a.code(), b.code())

    def test_host_guest_use_matching_temporary_credentials_and_no_dhcp(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            stop = threading.Event()
            link = direct.DirectLink(root, stop)
            key = os.urandom(32)
            with patch.object(link, 'take'), patch.object(link, 'spawn') as spawn, \
                    patch.object(link, 'status', return_value={'state': 'ENABLED'}), \
                    patch.object(direct.subprocess, 'run') as run:
                link.connect(key, True, '10.78.3.1')
                host = (root / 'hostapd.conf').read_text()
                link.connect(key, False, '10.78.3.2')
                guest = (root / 'wpa.conf').read_text()
                self.assertIn('ssid=' + link.ssid, host)
                self.assertIn('ssid="' + link.ssid + '"', guest)
                self.assertIn('wpa_passphrase=' + link.password, host)
                self.assertIn('psk="' + link.password + '"', guest)
                self.assertEqual([c.args[0] for c in spawn.call_args_list], ['hostapd', 'wpa_supplicant'])
                self.assertEqual([c.args[0][3] for c in run.call_args_list], ['10.78.3.1/24', '10.78.3.2/24'])

    def test_partial_setup_always_releases_wifi(self):
        a, b = direct.Session(0), direct.Session(0)
        a.select(b.me, False)
        with patch.object(direct, 'DirectLink') as link:
            link.return_value.connect.side_effect = beam.LinkError('radio failed')
            with self.assertRaises(beam.LinkError):
                direct.hold(a, Mock(), Path('/unused'), False, threading.Event())
            link.return_value.down.assert_called_once()
