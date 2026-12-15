"""RomM network places against a loopback server, including the launcher and real transfer queue."""
import base64
import json
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path
import sys
import tempfile
import threading
import unittest
from unittest.mock import patch
import email.parser
from urllib.parse import parse_qs, quote, urlsplit

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'runtime'))
from net_sources import Cancelled, SourceError, add_source, config_paths, open_source, remove_source
from transfers import Queue, Runner, add
import romm_sync
import net_sources
from library import game_key


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_POST(self):
        url = urlsplit(self.path)
        if url.path != '/games/api/saves' or parse_qs(url.query) != {'rom_id': ['14'], 'overwrite': ['false']}:
            self.send_error(400)
            return
        header = 'Content-Type: ' + self.headers['Content-Type'] + '\r\n\r\n'
        form = email.parser.BytesParser(
        ).parsebytes(header.encode() + self.rfile.read(int(self.headers['Content-Length'])))
        part, = form.get_payload()
        if part.get_param('name', header='content-disposition') != 'saveFile':
            self.send_error(400)
            return
        self.server.save = part.get_payload(decode=True)
        self.server.uploads += 1
        self.send_response(201)
        self.end_headers()

    def do_GET(self):
        server = self.server
        url = urlsplit(self.path)
        server.requests.append((self.path, self.headers.get('Authorization'), self.headers.get('Range')))
        if server.error:
            self.send_response(server.error)
            self.send_header('Location', '/login')
            self.end_headers()
            return
        status = 200
        headers = {}
        if url.path == '/games/api/platforms':
            body = json.dumps([server.platform]).encode()
        elif url.path == '/games/api/roms/14':
            saves = [] if server.save is None else [dict(id=77, file_name=Path(server.filename).stem + '.sav')]
            body = json.dumps(dict(server.items[0], user_saves=saves, path_cover_large=server.cover)).encode()
        elif url.path == '/games/api/saves/77/content':
            body = server.save
        elif url.path == '/games/assets/romm/cover.png':
            body = b'cover'
        elif url.path == '/games/api/roms':
            args = parse_qs(url.query)
            if args.get('platform_ids') != ['8']:
                self.send_error(400)
                return
            start = int(args['offset'][0])
            limit = min(server.page_limit, int(args['limit'][0]))
            body = json.dumps(dict(items=server.items[start:start + limit], total=len(server.items))).encode()
        elif url.path == '/games/api/roms/14/content/' + quote(server.filename):
            body = server.content
            if self.headers.get('Range') and server.ranges:
                status = 206
                start = int(self.headers['Range'][6:-1])
                headers['Content-Range'] = server.override_range or f'bytes {start}-{len(body) - 1}/{len(body)}'
                body = body[start:]
        else:
            self.send_error(404)
            return
        self.send_response(status)
        self.send_header('Content-Length', str(len(body)))
        for key, value in headers.items():
            self.send_header(key, value)
        self.end_headers()
        self.wfile.write(body)


def serve(test):
    server = HTTPServer(('127.0.0.1', 0), Handler)
    server.url = f'http://127.0.0.1:{server.server_port}/games'
    server.requests = []
    server.save = server.cover = None
    server.uploads = 0
    server.filename = 'Spill #1 + Ø.chd'
    server.platform = {'id': 8, 'slug': 'dc', 'name': 'Sega Dreamcast'}
    server.content = b'0123456789' * 100
    server.items = [
        dict(
            id=14,
            platform_id=8,
            fs_name=server.filename,
            fs_size_bytes=len(server.content),
            has_simple_single_file=True
        )
    ]
    server.error = server.override_range = None
    server.ranges = True
    server.page_limit = 100
    thread = threading.Thread(target=server.serve_forever, args=(0.02,), daemon=True)
    thread.start()
    test.addCleanup(server.server_close)
    test.addCleanup(thread.join)
    test.addCleanup(server.shutdown)
    return server


class RomMTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.data = self.root / 'data'
        self.server = serve(self)
        self.ident = add_source(self.data, 'romm', host=self.server.url + '/api/', password='rmm_secret')
        self.source = open_source(self.data, self.ident)

    def game(self):
        return self.source.list(self.source.list()[0].name)[0]

    def test_queue_resumes_by_id_and_keeps_the_platform_for_ambiguous_files(self):
        game = self.game()
        job = add(self.data, self.ident, game.download_path)
        queue = Queue(self.data)
        runner = Runner(self.data, self.root / 'roms', self.root / 'inbox', self.root / 'status', sleep=lambda s: None)
        target = runner.target_of(job, game.name)
        target.parent.mkdir(parents=True)
        target.with_name(game.name + '.part').write_bytes(self.server.content[:81])
        runner.run()
        self.assertEqual(queue.job(job['id'])['state'], 'done')
        self.assertEqual((self.root / 'roms/dc' / self.server.filename).read_bytes(), self.server.content)
        self.assertIn('bytes=81-', [header for _, _, header in self.server.requests])
        self.assertTrue(all(header == 'Bearer rmm_secret' for _, header, _ in self.server.requests))
        public, private = config_paths(self.data)
        self.assertNotIn('rmm_secret', public.read_text() + queue.path.read_text())
        self.assertIn('rmm_secret', private.read_text())
        remove_source(self.data, self.ident)
        self.assertNotIn('rmm_secret', private.read_text())

    def install(self):
        self.server.platform['slug'] = 'gba'
        self.server.filename = self.server.items[0]['fs_name'] = 'Demo.gba'
        self.path = self.game().download_path
        add(self.data, self.ident, self.path)
        Runner(self.data, self.root / 'roms', self.root / 'inbox', self.root / 'status').run()
        self.rom = self.root / 'roms/gba/Demo.gba'
        self.save = self.data / 'emulators/rgds-play/saves/gba/Demo.sav'
        self.item = self.data / 'library' / game_key(self.rom)

    def sync(self, mode='sync'):
        out = self.root / 'result'
        net_sources.main(['--data', str(self.data), '--out', str(out), 'romm', self.ident, self.path, mode])
        return out.read_text()

    def test_bidirectional_sync_conflict_and_backup(self):
        self.install()
        self.save.parent.mkdir(parents=True)
        self.save.write_bytes(b'local')
        self.assertIn('uploaded', self.sync())
        self.assertEqual(self.server.save, b'local')
        self.assertIn('already match', self.sync())
        self.server.save = b'cloud'
        self.assertIn('downloaded', self.sync())
        self.assertEqual(self.save.read_bytes(), b'cloud')
        self.assertEqual(next(self.item.rglob('*.sav')).read_bytes(), b'local')
        self.save.write_bytes(b'other')
        self.assertIn('uploaded', self.sync())
        self.server.save = b'newer'
        self.save.write_bytes(b'newly')
        self.assertIn('Saves differ', self.sync())
        self.assertEqual(self.save.read_bytes(), b'newly')
        self.assertEqual(self.server.save, b'newer')
        self.assertIn('downloaded', self.sync('download'))
        self.assertEqual(self.save.read_bytes(), b'newer')
        self.assertEqual(self.server.uploads, 2)
        self.server.save = b'incompatible'
        self.assertIn('sizes differ', self.sync('download'))
        self.assertEqual(self.save.read_bytes(), b'newer')

    def test_old_download_recovers_link_and_preserves_existing_cover(self):
        self.install()
        romm_sync.link_path(self.data, self.source, '14').unlink()
        self.server.save = b'progress'
        self.assertIn('downloaded', self.sync())
        self.assertEqual(self.save.read_bytes(), b'progress')
        (self.item / 'box.bmp').write_bytes(b'custom')
        self.server.cover = '/assets/romm/cover.png'
        with patch('scraper.image_to_bmp') as convert:
            self.install()
            convert.assert_not_called()

    def test_profile_boundary_and_first_download(self):
        self.install()
        self.server.save = b'progress'
        (self.data / 'profiles/p1').mkdir(parents=True)
        active = self.data / 'profiles/active'
        active.write_text('p1')
        self.assertIn('own RomM place', self.sync())
        self.assertFalse(self.save.exists())
        active.write_text('owner')
        self.assertIn('downloaded', self.sync())
        self.assertEqual(self.save.read_bytes(), b'progress')

    def test_cover_on_install_and_manual_refresh(self):
        self.server.cover = '/assets/romm/cover.png'
        with patch('scraper.image_to_bmp') as convert:
            self.install()
            convert.assert_called_once_with(b'cover', self.item / 'box.bmp')
            self.assertIn('provider=RomM', (self.item / 'info.ini').read_text())
            self.assertIn('cover saved', self.sync('cover'))
            self.server.cover = 'https://another.example/assets/cover.png'
            self.assertIn('error', self.sync('cover'))
            self.assertEqual(convert.call_count, 2)

    def test_basic_and_guest(self):
        for user, password in [('alice', 'test %'), ('', '')]:
            ident = add_source(self.data, 'romm', host=self.server.url, user=user, password=password)
            open_source(self.data, ident).list()
            expected = 'Basic ' + base64.b64encode(b'alice:test %').decode() if user else None
            self.assertEqual(self.server.requests[-1][1], expected)

    def test_archives_and_ambiguous_extensions_follow_the_platform(self):
        runner = Runner(self.data, self.root / 'roms', self.root / 'inbox', self.root / 'status', sleep=lambda s: None)
        for slug, filename, system in [
            ('nds', 'Demo.7z', 'nds'), ('gba', 'Demo.7z', 'gba'), ('pico', 'Demo.p8.png', 'pico8'),
            ('sega-pico', 'Demo.bin', 'pico')
        ]:
            with self.subTest(slug=slug):
                self.server.platform['slug'] = slug
                self.server.filename = self.server.items[0]['fs_name'] = filename
                add(self.data, self.ident, self.game().download_path)
                runner.run()
                self.assertEqual((self.root / 'roms' / system / filename).read_bytes(), self.server.content)

    def test_skip_folders_missing_games_and_unsafe_names_across_pages(self):
        self.server.page_limit = 2
        row = self.server.items[0]
        self.server.items += [dict(row, fs_name=name) for name in ('../bad.gba', 'x\\y', 'a\tb', 'a:b', '.', '..')]
        self.server.items += [
            dict(row, has_multiple_files=True),
            dict(row, has_nested_single_file=True),
            dict(row, missing_from_fs=True),
            dict(row, is_physical=True),
            dict(row, platform_id=4),
            dict(row, id=20)
        ]
        games = self.source.list('Sega Dreamcast')
        self.assertEqual([game.name for game in games], [row['fs_name'], row['fs_name'] + ' [20]'])
        self.assertEqual(self.source.stat(games[1].download_path).name, row['fs_name'])
        self.assertNotEqual(games[0].download_path, games[1].download_path)
        with self.assertRaises(SourceError):
            self.source.stat('Sega Dreamcast')

    def test_large_platform_is_browsable_in_ranges(self):
        row = self.server.items[0]
        self.server.items = [dict(row, id=i + 1, fs_name=f'Game {i:04d}.chd') for i in range(501)]
        ranges = self.source.list('Sega Dreamcast')
        self.assertEqual(len(ranges), 2)
        self.assertTrue(all(entry.is_dir for entry in ranges))
        last = self.source.list('Sega Dreamcast/' + ranges[1].name)
        self.assertEqual([game.name for game in last], ['Game 0500.chd'])

    def test_invalid_urls_and_server_errors(self):
        for url in ('', 'https://user:pass@host', 'http://host:bad', 'ftp://nas', 'nas?token=secret', 'nas\nfoo'):
            with self.assertRaises(SourceError):
                add_source(self.data, 'romm', host=url)
        for status in (401, 403, 302, 500):
            self.server.error = status
            with self.assertRaises(SourceError) as caught:
                self.source.list()
            self.assertEqual(caught.exception.transient, status == 500)
        self.assertEqual(len(self.server.requests), 4)

    def test_range_validation_restart_and_cancellation(self):
        path = self.game().download_path
        part = self.root / 'file.part'
        part.write_bytes(b'prev')
        self.server.override_range = 'bytes 0-999/1000'
        with self.assertRaises(SourceError):
            self.source.fetch(path, part)
        self.assertEqual(part.read_bytes(), b'prev')
        self.server.ranges = False
        self.source.fetch(path, part)
        self.assertEqual(part.read_bytes(), self.server.content)
        part.unlink()
        with self.assertRaises(Cancelled):
            self.source.fetch(path, part, lambda: True)
        self.server.content += b'extra'
        with self.assertRaises(SourceError):
            self.source.fetch(path, part)
        self.assertEqual(part.stat().st_size, 0)


if __name__ == '__main__':
    unittest.main()
