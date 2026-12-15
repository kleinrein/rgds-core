"""Friends-only Bluetooth walks, including the on-air format and a controller that is already busy."""
import fcntl
import io
import os
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest.mock import Mock, patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'runtime'))
import beam
import pocket


class WalkTests(unittest.TestCase):
    def setUp(self):
        self.a, self.b = os.urandom(32), os.urandom(32)
        self.ola = pocket.Walk(self.a, {b'kari': self.b}, 0)
        self.kari = pocket.Walk(self.b, {b'ola': self.a}, 0)

    def test_legacy_size_empty_response_no_static_identifiers(self):
        packet = self.ola.beacon(0)
        raw = packet.adv_bytes()
        self.assertEqual((len(raw), packet.rsp_bytes()), (31, b''))
        self.assertIsNone(beam.Advert.parse(raw))
        self.assertIsNone(pocket.Beacon.parse(beam.Advert().adv_bytes()))
        for n in range(31):
            self.assertIsNone(pocket.Beacon.parse(raw[:n]))
        self.assertEqual(pocket.Beacon.parse(b'\x02\x01\x06' + raw).adv_bytes(), raw)
        self.assertNotEqual(raw[10:], self.ola.beacon(pocket.ROTATE).adv_bytes()[10:])

    def test_both_must_answer_once(self):
        hello = self.ola.beacon(0)
        self.assertIsNone(self.kari.hear(hello, 0))
        answer = self.kari.beacon(1)
        self.assertEqual(self.ola.hear(answer, 1), b'kari')
        self.assertIsNone(self.ola.hear(answer, 2))
        self.assertEqual(self.kari.hear(self.ola.beacon(2), 2), b'ola')

    def test_old_or_modified_answers_and_strangers_do_not_count(self):
        self.kari.hear(self.ola.beacon(0), 0)
        answer = self.kari.beacon(1)
        raw = answer.adv_bytes()
        self.assertIsNone(self.ola.hear(pocket.Beacon.parse(raw[:-1] + bytes([raw[-1] ^ 1])), 2))
        self.assertIsNone(self.ola.hear(answer, 50))
        stranger = pocket.Walk(os.urandom(32), {}, 0)
        self.assertIsNone(stranger.hear(answer, 1))
        self.assertFalse(stranger.pending)
        self.assertFalse(self.ola.met)

    def test_friends_take_turns_even_with_duplicate_adverts(self):
        other = pocket.Walk(os.urandom(32), {b'ola': self.a}, 0)
        self.ola.friends[b'eva'] = other.secret
        for n in range(20):
            for friend in [self.kari, other]:
                self.ola.hear(friend.beacon(n), n)
                friend.hear(self.ola.beacon(n), n)
        self.assertEqual(self.ola.met, {b'kari', b'eva'})
        self.assertEqual(self.kari.met, other.met)
        self.assertEqual(other.met, {b'ola'})

    def test_beam_has_exclusive_use(self):
        with tempfile.TemporaryDirectory() as d:
            folder = Path(d)
            with (folder / 'beam.lock').open('a') as lock:
                fcntl.flock(lock, fcntl.LOCK_EX)
                air = Mock()
                with self.assertRaises(BlockingIOError):
                    pocket.serve(folder, folder, air)
                air.start.assert_not_called()

    def test_timer_stops_advertising_without_any_command(self):
        with tempfile.TemporaryDirectory() as d:
            folder = Path(d)
            (folder / 'key').write_bytes(os.urandom(32) + self.a)
            (folder / 'friends.tsv').write_text('00' * 32 + '\t' + self.b.hex() + '\t1\t2026-01-01\tKari\n')
            radio = Mock()
            radio.poll.return_value = []
            with patch('sys.stdout', new_callable=io.StringIO
                       ) as out, patch('pocket.select.select',
                                       return_value=([], [],
                                                     [])), patch('pocket.time.monotonic', side_effect=[0, 0, 0, 901]):
                self.assertEqual(pocket.serve(folder, folder, radio), 0)
            self.assertEqual(out.getvalue(), 'READY\nDONE\n')
            radio.stop.assert_called_once()

    def test_single_slot_and_cleanup(self):
        r = pocket.Radio()
        r.fd = 123
        info = struct.pack('<IBBBB', 0, 31, 0, 1, 0)
        r.command = Mock(return_value=(0, info))
        with patch.object(beam.Mgmt, 'start',
                          return_value=True) as opened, patch('pocket.pictochat_net.drop_privileges'):
            self.assertTrue(r.start())
            opened.assert_called_once_with(powered_only=True)
        r.advertise(self.ola.beacon(0))
        self.assertEqual(r.command.call_args.args[1][:11], struct.pack('<BIHHBB', 1, 0, 0, 15, 31, 0))
        r.scan(True)
        with patch('pocket.os.close'):
            r.stop()
        self.assertEqual([c.args[0] for c in r.command.call_args_list], [0x003d, 0x003e, 0x003a, 0x003f, 0x0024])

    def test_cannot_cancel_another_scan(self):
        radio = pocket.Radio()
        radio.command = Mock(return_value=(10, b''))
        with self.assertRaises(OSError):
            radio.scan(True)
        radio.scan(False)
        radio.command.assert_called_once()


if __name__ == '__main__':
    unittest.main()
