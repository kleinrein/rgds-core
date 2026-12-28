"""Beam's Wi-Fi handoff with a simulated radio, including cancellation and the browser pairing step."""
import http.client
import json
import os
from pathlib import Path
import signal
import sys
import tempfile
import threading
import time
import unittest
from unittest.mock import Mock, patch
from types import SimpleNamespace
from urllib.parse import urlsplit

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'runtime'))
import beam_hotspot
import beam_files
from beam import LinkError, WifiLink
from fields import read_fields
import qr


class HotspotTests(unittest.TestCase):
    def enter(self, context):  # enterContext, which Python only has from 3.11
        context.__enter__()
        self.addCleanup(context.__exit__, None, None, None)

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name).resolve()
        self.args = SimpleNamespace(data=self.root / 'data', beam=self.root, hotspot=True, script=None)
        self.session = self.args.data / 'session'
        self.status = self.session / 'port-files.ini'
        for sig in (signal.SIGTERM, signal.SIGUSR1):
            self.addCleanup(signal.signal, sig, signal.getsignal(sig))
        self.enter(patch.object(WifiLink, 'RUN', self.root))
        self.enter(patch.object(WifiLink, 'OWNER', self.root / 'wlan0.owner'))
        self.enter(patch('beam_hotspot.shutil.which', return_value='present'))

    def test_busy_radio_is_left_alone(self):
        with patch.object(WifiLink, '_run') as run, patch.object(WifiLink, '_alive', return_value=0):
            WifiLink.OWNER.write_text(f'{os.getppid()} room\n')
            with self.assertRaises(LinkError):
                WifiLink(self.root).take('hotspot')
            run.assert_not_called()
            self.assertIn('room', WifiLink.OWNER.read_text())

    def test_restore_station_or_power_off(self):
        for station, command in [(True, 'wifi'), (False, 'wifi-sleep')]:
            ap = beam_hotspot.Hotspot(self.root)
            ap.before = dict(station=station, chip=station)
            WifiLink.OWNER.write_text('test')
            with patch.object(ap, '_run') as run:
                ap.down()
                self.assertIn(command, run.call_args.args)
                self.assertFalse(WifiLink.OWNER.exists())

    def test_failure_stops_children_and_restores_radio(self):
        child = Mock()
        child.poll.return_value = 1
        with patch.object(WifiLink, 'take') as take, patch.object(WifiLink, 'down') as down, \
                patch('beam_hotspot.subprocess.Popen', return_value=child):
            serve = Mock()
            self.assertEqual(beam_hotspot.run(self.args, serve), 1)
            take.assert_called_once_with('hotspot')
            down.assert_called_once()
            serve.assert_not_called()
            self.assertEqual(read_fields(self.status)['state'], 'error')
            self.assertFalse(list(self.root.glob('ap-*')))

    def test_cancel_during_startup(self):
        with patch.object(WifiLink, 'take', autospec=True, side_effect=lambda ap, mode: ap.stop()), \
                patch.object(WifiLink, 'down') as down:
            serve = Mock()
            self.assertEqual(beam_hotspot.run(self.args, serve), 0)
            down.assert_called_once()
            serve.assert_not_called()

    def test_wifi_qr_then_browser_qr_and_cleanup(self):
        children = [Mock(), Mock()]
        for child in children:
            child.poll.return_value = None
        connected = threading.Event()
        results = {}

        def radio_status():
            return {'state': 'ENABLED', 'num_sta[0]': int(connected.is_set())}

        def browser():
            deadline = time.monotonic() + 8
            try:
                while time.monotonic() < deadline:
                    status = read_fields(self.status)
                    if status.get('joined') == '0':
                        results['first'] = status
                        results['qr'] = (self.session / 'port-files.join').read_text().splitlines()
                        connected.set()
                    if status.get('joined') == '1':
                        results['second'] = status
                        results['link'] = (self.session / 'port-files.qr').read_text().splitlines()
                        url = urlsplit(status['address'])
                        conn = http.client.HTTPConnection(url.hostname, url.port, timeout=3)
                        conn.request('POST', '/api/pair', json.dumps(dict(code=status['code'])))
                        response = conn.getresponse()
                        results['pair'] = response.status
                        response.read()
                        conn.close()
                        break
                    time.sleep(.05)
            finally:
                done.set()

        done = threading.Event()
        with patch.object(beam_hotspot, 'ADDRESS', '127.0.0.1'), patch.object(WifiLink, 'take'), \
                patch.object(WifiLink, 'down') as down, patch('beam_hotspot.subprocess.run'), \
                patch('beam_hotspot.subprocess.Popen', side_effect=children) as spawn, \
                patch.object(beam_hotspot.Hotspot, 'status', side_effect=radio_status), \
                patch.object(beam_hotspot.Hotspot, 'active', side_effect=lambda: not done.is_set()):
            thread = threading.Thread(target=browser, daemon=True)
            thread.start()
            self.assertEqual(beam_files.serve_beam(self.args), 0)
            thread.join(10)
            down.assert_called_once()
            self.assertEqual([c.args[0][0] for c in spawn.call_args_list], ['hostapd', 'udhcpd'])
        for child in children:
            child.terminate.assert_called_once()
        first = results['first']
        self.assertEqual(results['qr'], qr.text_rows(f"WIFI:T:WPA;S:{first['ssid']};P:{first['password']};;"))
        self.assertEqual(results['link'], qr.text_rows(results['second']['link']))
        self.assertEqual(results['second']['named'], '')
        self.assertEqual(results['pair'], 200)
        self.assertFalse(list(self.session.glob('port-files.*')))
