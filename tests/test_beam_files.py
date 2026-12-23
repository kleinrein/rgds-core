"""Beam's mobile page, paired on a loopback socket with a temporary card."""
import http.client
import io
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import threading
import time
import unittest
from unittest import mock
from urllib.parse import urlencode
import zipfile

sys.path[:0] = [str(Path(__file__).resolve().parents[1] / 'runtime'), str(Path(__file__).resolve().parent)]
import beam_files
from beam_files import Library, BeamHandler
from ctr_fixture import MK7, cartridge, cia, extra_of, mod, update_of
from port_files import Server, Status
import port_files


class BeamSession(unittest.TestCase):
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


class BrowserTransferTests(BeamSession):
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


def packed(files, links=()):
    out = io.BytesIO()
    with zipfile.ZipFile(out, 'w') as archive:
        for name, content in files.items():
            info = zipfile.ZipInfo(name)
            if name in links: info.external_attr = 0o120777 << 16
            archive.writestr(info, content)
    return out.getvalue()


class AddonTests(BeamSession):
    """Files for a 3DS game: sent from its Updates & mods page (--game), or in an ordinary session."""
    def setUp(self):
        super().setUp()
        self.shelf = self.card / 'roms/3ds'
        self.shelf.mkdir(parents=True)
        self.lib.game = self.shelf / 'Mario.3ds'
        self.lib.game.write_bytes(cartridge(MK7))
        self.mods = self.shelf / 'mods/0004000000030700'
        self.pair()
        self.sent = 0

    def give(self, name, content, expected=200):
        """What the launcher's status file says after this file."""
        self.sent += 1
        half = len(content) // 2
        if half: self.send(name, '3ds', str(self.sent), 0, len(content), content[:half])
        self.send(name, '3ds', str(self.sent), half, len(content), content[half:], expected)
        fields = self.status.fields
        self.assertFalse(list(self.card.rglob('*.part')) + list(self.card.rglob('*.pending')))
        return tuple(fields[key] for key in ('addon', 'addon_name', 'addon_title', 'addon_fault'))

    def test_every_file_is_for_the_game(self):
        plans = self.call('POST', '/plan', json.dumps(['a.cia', 'a.zip', 'a.txt', 'a.mp3']))
        self.assertEqual(plans, [['3ds']] * 4)
        self.send('a.mp3', '3ds', expected=400)
        self.send('HD/romfs/a.bin', '3ds', expected=400)

    def test_updates_and_extra_content(self):
        update = cia(update_of(MK7), 1040)
        self.assertEqual(self.give('Fix.cia', update), ('update', 'Fix.cia', '0004000E00030700', ''))
        self.assertEqual((self.shelf / 'updates/Fix.cia').read_bytes(), update)
        self.assertEqual(self.give('Fix.cia', update)[1], 'Fix (2).cia')
        self.assertEqual(self.give('More.cia', cia(extra_of(MK7)))[0], 'extra')
        self.assertEqual(self.give('Game.cia', cia(MK7)), ('game', 'Game.cia', '0004000000030700', ''))
        self.assertTrue((self.shelf / 'Game.cia').is_file())
        self.assertEqual(self.status.fields['game_system'], '3ds')
        # another game's: kept, and said
        self.assertEqual(
            self.give('Other.cia', cia(update_of(0x55d00))), ('refused', 'Other.cia', '0004000E00055D00', 'wronggame')
        )
        self.assertTrue((self.shelf / 'updates/Other.cia').is_file())
        # neither an update nor extra content, though it has the game's number
        self.assertEqual(self.give('Demo.cia', cia(0x00040002 << 32 | MK7 & 0xffffffff))[3], 'wronggame')

    def test_a_cia_nothing_can_be_done_with_is_not_kept(self):
        locked = cia(update_of(MK7), contents=[(0, b'\xa5' * 0x800)], encrypted=True)
        self.assertEqual(self.give('Locked.cia', locked, 400), ('refused', 'Locked.cia', '', 'encrypted'))
        self.assertEqual(self.give('Short.cia', cia(update_of(MK7))[:-1], 400)[3], 'broken')
        self.assertEqual(self.give('Not.cia', b'something else', 400)[3], 'broken')
        self.assertEqual([path.name for path in self.shelf.rglob('*') if path.is_file()], ['Mario.3ds'])
        # the next file says nothing of these
        self.assertEqual(self.give('Fix.cia', cia(update_of(MK7)))[3], '')

    def test_an_ordinary_session_sorts_them_too(self):
        self.lib.game = None
        self.assertEqual(self.call('POST', '/plan', json.dumps(['nds/a.cia'])), [['3ds']])
        self.assertEqual(self.give('Fix.cia', cia(update_of(MK7)))[0], 'update')
        self.assertEqual(self.give('Ware.cia', cia(0x0004800400001234)), ('', '', '', ''))
        self.assertTrue((self.card / 'roms/nds/Ware.cia').is_file())
        self.assertEqual(self.status.fields['game_system'], 'nds')
        self.assertEqual(self.give('Old.cia', b'no title at all'), ('', '', '', ''))
        self.assertTrue((self.card / 'roms/nds/Old.cia').is_file())

    def test_codes_take_the_name_the_engine_reads(self):
        folder = self.data / 'emulators/rgds-play/cheats/3ds'
        self.assertEqual(self.give('My codes.txt', b'[A]\n1'), ('codes', 'My codes.txt', '0004000000030700', ''))
        self.give('new.txt', b'[B]\n2')
        self.assertEqual((folder / '0004000000030700.txt').read_bytes(), b'[B]\n2')
        self.assertEqual((folder / '0004000000030700 (2).txt').read_bytes(), b'[A]\n1')
        self.assertEqual(self.give('big.txt', b'x' * ((1 << 20) + 1), 400)[3], 'broken')

    def test_mods(self):
        plain = {'romfs/a/b.bin': b'1', 'code.ips': b'PATCH'}
        self.assertEqual(self.give('HD.zip', packed(plain)), ('mod', 'HD', '0004000000030700', ''))
        self.assertEqual((self.mods / 'HD/romfs/a/b.bin').read_bytes(), b'1')
        self.assertEqual(self.give('HD.zip', packed(plain))[1], 'HD (2)')
        # the ways people pack them
        wrapped = {'Pack v2/HD/' + name: content for name, content in plain.items()}
        self.give('Wrapped.zip', packed(dict(wrapped, **{'Pack v2/readme.txt': b'hi', '__MACOSX/._x': b''})))
        self.assertEqual((self.mods / 'Wrapped/code.ips').read_bytes(), b'PATCH')
        self.give('Titled.zip', packed({'0004000000030700/romfs/x': b'2'}))
        self.assertEqual((self.mods / 'Titled/romfs/x').read_bytes(), b'2')
        self.assertEqual(self.give('Luma.zip', packed({'luma/titles/0004000000030700/romfs/x': b'3'}))[0], 'mod')
        both = {'luma/titles/%016X/code.ips' % title: b'5' for title in (0x0004000000020000, MK7)}
        self.assertEqual(self.give('Both.zip', packed(both))[2:], ('0004000000030700', ''))
        # a mod for another game goes to that game
        for name, inside in (('A', '0004000000055D00/romfs/x'), ('B', 'luma/titles/0004000000055D00/code.ips')):
            self.assertEqual(
                self.give(name + '.zip', packed({inside: b'4'})), ('refused', name, '0004000000055D00', 'wronggame')
            )
            self.assertTrue((self.shelf / 'mods/0004000000055D00' / name).is_dir())

    def test_mods_that_are_refused(self):
        good = {'romfs/x': b'1'}
        damaged = bytearray(packed({'romfs/x': b'0123456789'}))
        damaged[damaged.index(b'0123456789')] ^= 1
        broken = {
            'up': packed(dict(good, **{'../up.bin': b''})),
            'deep': packed(dict(good, **{'romfs/../../../up.bin': b''})),
            'windows': packed(dict(good, **{'romfs\\..\\..\\up.bin': b''})),
            'absolute': packed(dict(good, **{'/up.bin': b''})),
            'link': packed(dict(good, **{'romfs/y': b'/etc/passwd'}), links=['romfs/y']),
            'damaged': bytes(damaged),
            'nozip': b'something else'
        }
        for name, content in broken.items():
            with self.subTest(name):
                self.assertEqual(self.give(name + '.zip', content, 400), ('refused', name + '.zip', '', 'broken'))
        self.assertEqual(self.give('pictures.zip', packed({'cover.png': b'1'}), 400)[3], 'empty')
        with mock.patch.object(beam_files, 'MOD_BYTES', 3):
            self.assertEqual(self.give('big.zip', packed({'romfs/x': b'1234'}), 400)[3], 'broken')
        with mock.patch.object(beam_files.ctr_content, 'MAX_FILES', 1):
            self.assertEqual(self.give('many.zip', packed({'romfs/x': b'1', 'romfs/y': b'1'}), 400)[3], 'broken')
        self.assertFalse([path for path in self.card.rglob('*') if path.is_file() and path != self.lib.game])

    def test_no_room(self):
        with mock.patch.object(beam_files, 'free_bytes', lambda path: beam_files.SPARE_BYTES + 1000):
            self.assertEqual(self.give('HD.zip', packed({'romfs/x': bytes(100)}))[0], 'mod')
            small = io.BytesIO()
            with zipfile.ZipFile(small, 'w', zipfile.ZIP_DEFLATED) as archive:
                archive.writestr('romfs/x', bytes(5000))
            self.assertEqual(self.give('Packed.zip', small.getvalue(), 400)[3], 'nospace')
            self.send('Fix.cia', '3ds', 'last', 0, 1001, b'abc', 400)
        self.assertEqual(self.status.fields['addon_fault'], 'nospace')

    def test_a_refused_file_can_be_sent_again_from_the_start(self):
        """The page's own script, against this server: Retry says why again, and works once there is room."""
        node = shutil.which('node')
        if not node: self.skipTest('node required')
        content, room = packed({'romfs/x': bytes(3 << 20)}), [False]
        script = Path(beam_files.__file__).with_name('beam.html').read_text().split('<script>')[1].split('</script>')[0]
        run = script[script.index('async function run(){'):]
        run = run[:run.index('\n}\n') + 3]
        program = """
let running=false; const buttons=[], said=[], body=require('fs').readFileSync(0);
const file={name:'HD.zip',size:body.length,slice:(a,b)=>body.subarray(a,b)};
const jobs=[{file,path:'HD.zip',target:'3ds',id:'page',offset:0,bar:{},detail:{},row:{}}];
const summary=()=>{}, progress=()=>{}, thumbnail=()=>{}, title=x=>x, bytes=x=>x;
const element=()=>{const b={remove(){}};buttons.push(b);return b};
async function api(url,body,method){
  const res=await fetch('http://127.0.0.1:'+process.argv[1]+url,{method,body,headers:{Cookie:process.argv[2]}});
  const value=await res.json();
  if(!res.ok) throw Object.assign(new Error(value.error),{status:res.status});
  return value;
}
""" + run + """
(async()=>{
  await run(); said.push(jobs[0].detail.textContent);
  for(let n=0;n<2;n++){buttons.pop().onclick(); while(running) await new Promise(r=>setTimeout(r,10));
    said.push(jobs[0].detail.textContent)}
  console.log(JSON.stringify([said,jobs[0].saved]));
})();"""
        asked = []

        def free(path):
            asked.append(path)  # two questions for each try: for the .zip, and for what is in it
            return 1 << 40 if len(asked) % 2 or len(asked) > 4 else 0

        with mock.patch.object(beam_files, 'free_bytes', free):
            done = subprocess.run(
                [node, '-e', program, str(self.port), self.cookie], input=content, capture_output=True, timeout=30
            )
        self.assertEqual(done.returncode, 0, done.stderr)
        said, saved = json.loads(done.stdout)
        self.assertEqual(said[:2], ['Not enough space on the card.'] * 2)
        self.assertEqual(saved, 'HD')

    def test_leaving_the_page_stops_the_unpacking(self):
        archive = self.shelf / 'mods/.beam-x.part'
        archive.parent.mkdir()
        archive.write_bytes(packed({'romfs/%d' % n: b'1' for n in range(50)}))
        seen, ended = [], []

        def unpack():
            try:
                self.lib.unpack(archive, archive.parent, 'HD', MK7, progress)
            except beam_files.Refused as error:
                ended.append(str(error))

        def progress(done, total):
            seen.append((done, total))
            if len(seen) == 1: threading.Thread(target=self.lib.close).start()
            while not self.lib.closing.is_set():
                time.sleep(.001)

        thread = threading.Thread(target=unpack)
        thread.start()
        thread.join(5)
        self.assertEqual(len(ended), 1)
        self.assertLess(seen[-1][0], 50)
        self.assertEqual(list(self.mods.iterdir()), [])

    def test_unpacking_is_shown(self):
        states = []
        update = self.status.update
        with mock.patch.object(
            self.status, 'update', lambda force=False, **fields: (states.append(fields), update(force, **fields))
        ):
            self.give('HD.zip', packed({'romfs/a': bytes(3000), 'romfs/b': bytes(1000)}))
        shown = [(fields['state'], fields['done'], fields['total']) for fields in states if fields.get('total') == 4000]
        self.assertEqual(shown[-1], ('receiving', 4000, 4000))
        self.assertGreater(len(shown), 1)

    def test_what_a_killed_page_left_is_removed(self):
        left = [self.mods / ('.' + 'ab' * 12 + '.pending'), self.shelf / 'updates' / ('.beam-' + 'cd' * 12 + '.part')]
        (left[0] / 'romfs').mkdir(parents=True)
        left[1].parent.mkdir()
        left[1].write_bytes(b'half')
        own = mod(self.mods / 'HD', {'romfs/a': b'1'})
        other = mod(self.mods / '.pending', {'x': b'1'})
        self.lib.sweep().join(5)
        self.assertEqual([path.exists() for path in left + [own, other]], [False, False, True, True])

    def test_a_game_kept_elsewhere_gets_its_files_where_it_looks(self):
        elsewhere = self.card / 'other/3ds/Racing'
        elsewhere.mkdir(parents=True)
        self.lib.game = self.lib.game.rename(elsewhere / 'Mario.3ds')
        self.give('Fix.cia', cia(update_of(MK7)))
        self.assertTrue((self.card / 'other/3ds/updates/Fix.cia').is_file())

    def test_game_needs_beam(self):
        with mock.patch.object(sys, 'argv', ['port_files.py', 'serve', '--data', 'x', '--game', 'y']), \
                mock.patch.object(sys, 'stderr', io.StringIO()) as said, self.assertRaises(SystemExit):
            port_files.main()
        self.assertIn('--game needs --beam', said.getvalue())


if __name__ == '__main__':
    unittest.main()
