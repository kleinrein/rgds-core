"""Beam's mobile page, paired on a loopback socket with a temporary card."""
import http.client
import json
from pathlib import Path
import sys
import tempfile
import threading
import unittest
from urllib.parse import urlencode

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'runtime'))
from beam_files import Library, BeamHandler
from port_files import Server, Status


class BrowserTransferTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.card = Path(tmp.name).resolve()
        self.data = self.card / 'rgds/userdata'
        self.lib = Library(self.data, self.card)
        self.status = Status(None, {})
        server = Server(('127.0.0.1', 0), self.lib, self.status, '0012', '', BeamHandler)
        self.port = server.server_port
        self.addCleanup(server.server_close)
        self.addCleanup(server.shutdown)
        threading.Thread(target=server.serve_forever, args=(.02,), daemon=True).start()
        self.cookie = ''

    def call(self, method, path, body=b'', expected=200):
        conn = http.client.HTTPConnection('127.0.0.1', self.port, timeout=5)
        conn.request(method, path, body, {'Cookie': self.cookie})
        response = conn.getresponse()
        if response.getheader('Set-Cookie'):
            self.cookie = response.getheader('Set-Cookie').split(';')[0]
        result = response.read()
        conn.close()
        self.assertEqual(response.status, expected, result)
        return json.loads(result) if response.getheader('Content-Type') == 'application/json' else result

    def pair(self):
        self.call('POST', '/api/pair', b'{"code":"0012"}')

    def send(self, name, target, ident='1', offset=0, size=3, content=b'abc', expected=200):
        q = urlencode(dict(path=name, target=target, id=ident, offset=offset, size=size))
        return self.call('PUT', '/send?' + q, content, expected)

    def test_pair_and_plan(self):
        self.assertIn(b'Choose files', self.call('GET', '/?c=0012'))
        self.call('GET', '/info', expected=401)
        self.send('a.nds', 'nds', expected=401)
        self.call('POST', '/api/pair', b'{"code":"1234"}', 403)
        self.pair()
        self.call('POST', '/api/unpack', expected=404)
        plans = self.call(
            'POST', '/plan',
            json.dumps(
                [
                    'a.NDS', 'x.gba', 'a.mp4', 'a.pdf', 'a.odd', 'x.iso', 'psp/x.iso', 'album/a.flac', 'bios7.bin',
                    '.DS_Store'
                ]
            )
        )
        self.assertEqual(plans[:5], [['nds'], ['gba'], ['videos'], ['books'], ['inbox']])
        self.assertIn('psp', plans[5])
        self.assertIn('segacd', plans[5])
        self.assertEqual(plans[6:], [['psp'], ['music'], ['bios'], []])

    def test_resume_and_repeat_final_request(self):
        self.pair()
        self.send('A/é.nds', 'nds', size=6)
        final = self.card / 'roms/nds/A/é.nds'
        self.assertFalse(final.exists())
        for _ in range(2):
            result = self.send('A/é.nds', 'nds', size=6, offset=3, content=b'def')
            self.assertEqual(result, dict(offset=6, saved='é.nds'))
        self.assertEqual(final.read_bytes(), b'abcdef')
        self.assertEqual(self.send('A/é.nds', 'nds', '2')['saved'], 'é (2).nds')
        self.assertEqual(final.read_bytes(), b'abcdef')
        self.assertEqual(self.status.fields['received'], '2')
        self.assertTrue((self.data / 'session/beam-received.ini').is_file())
        self.send('partial.gba', 'gba', '3', size=6)
        self.lib.close()
        self.assertFalse(list(self.card.rglob('*.part')))

    def test_theme_artwork_and_completion(self):
        self.lib.appearance('129a81' * 8, True, True)
        page = self.call('GET', '/')
        self.assertIn(b'--accent:#129a81', page)
        self.assertIn(b'class="pixel still"', page)
        self.call('GET', '/system?id=gba', expected=401)
        self.pair()
        self.assertTrue(self.call('GET', '/system?id=gba').startswith(b'BM'))
        self.call('GET', '/system?id=../private', expected=404)
        cover = self.card / 'roms/gba/Imgs/Example.png'
        cover.parent.mkdir(parents=True)
        cover.write_bytes(b'cover')
        self.send('Example.gba', 'gba')
        self.assertEqual(self.status.fields['art'], str(cover))
        self.assertEqual(self.status.fields['game_system'], 'gba')
        self.send('book.epub', 'books', '2')
        self.assertEqual(self.status.fields['art'], '')
        self.assertEqual(self.status.fields['bytes'], '6')

    def test_restricted_paths(self):
        self.pair()
        self.send('../bad.nds', 'nds', expected=400)
        self.send('file.nds', '../outside', expected=400)
        self.send('run.sh', 'ports', expected=400)
        (self.card / 'music').symlink_to(self.card)
        self.send('album/a.mp3', 'music', expected=400)
        self.send('DC_BOOT.BIN', 'bios')
        self.assertEqual((self.card / 'rgds/bios/dc/dc_boot.bin').read_bytes(), b'abc')
        self.send('dc_boot.bin', 'bios', '2', expected=400)

    def test_downloads_require_handheld_opt_in(self):
        self.pair()
        exports = self.data / 'exports'
        exports.mkdir(parents=True)
        (exports / 'save-backup-123.zip').write_bytes(b'backup')
        (exports / 'other.zip').write_bytes(b'other')
        shots = self.data / 'screenshots/game'
        shots.mkdir(parents=True)
        (shots / 'a.png').write_bytes(b'picture')
        self.call('GET', '/files', expected=403)
        self.lib.toggle_downloads(self.status)
        files = self.call('GET', '/files')
        self.assertEqual(len(files), 2)
        link = '/download?' + urlencode(dict(key=files[0]['key']))
        self.assertEqual(self.call('GET', link), b'backup')
        self.assertEqual(self.call('GET', '/download?key=game/a.png'), b'picture')
        self.lib.toggle_downloads(self.status)
        self.call('GET', link, expected=403)

    def test_player_downloads_exclude_shared_exports_and_other_albums(self):
        player = self.data / 'profiles/p2'
        (player / 'screenshots/game').mkdir(parents=True)
        (player / 'screenshots/game/my.png').write_bytes(b'photo')
        (self.data / 'screenshots/game').mkdir(parents=True)
        (self.data / 'screenshots/game/owner.png').write_bytes(b'owner')
        (self.data / 'exports').mkdir()
        (self.data / 'exports/save-backup-2.zip').write_bytes(b'private')
        active = self.data / 'profiles/active'
        active.write_text('p2')
        lib = Library(self.data, self.card)
        lib.toggle_downloads(self.status)
        self.assertEqual(list(lib.exports()), ['game/my.png'])
        active.write_text('owner')
        from port_files import Refused
        with self.assertRaises(Refused):
            lib.exports()
