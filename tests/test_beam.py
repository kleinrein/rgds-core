"""Beam (runtime/beam.py): two helpers on one computer over the fake radio (files) and the loopback link."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import threading
import time
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'runtime'))
import beam
from beam import Advert, Beam, clean_rel, game_files, manifest, send_command
from fields import read_fields
from library import game_key


class Handheld:
    def __init__(self, root, air, name):
        self.root = root / name
        self.data = self.root / 'data'
        self.roms = self.root / 'roms'
        self.run = Path(tempfile.mkdtemp(prefix='bm'))
        self.music = self.root / 'music'
        self.beam = Beam(
            self.data, self.roms, name=name, colour=3, air=air, run=self.run, log=lambda text: None, music=self.music
        )
        self.thread = threading.Thread(target=self.beam.serve, daemon=True)

    def start(self):
        self.thread.start()
        self.wait(lambda f: f.get('pid', '0') not in ('', '0'))

    def say(self, **command):
        for _ in range(100):
            if send_command(self.run, command):
                return
            time.sleep(.02)
        raise AssertionError('helper not listening')

    def status(self):
        return read_fields(self.data / 'session/beam.ini')

    def wait(self, test, seconds=20):
        deadline = time.monotonic() + seconds
        while time.monotonic() < deadline:
            fields = self.status()
            if fields and test(fields):
                return fields
            time.sleep(.02)
        raise AssertionError(f'timed out; status {self.status()}')

    def stop(self):
        send_command(self.run, dict(cmd='quit'))
        self.thread.join(5)


class Fixture(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.air = self.root / 'air'
        self.a = Handheld(self.root, self.air, 'Andreas')
        self.b = Handheld(self.root, self.air, 'Kari')
        for handheld in (self.a, self.b):
            handheld.start()
            self.addCleanup(handheld.stop)
            handheld.say(cmd='visible', minutes=5)

    def game(self, handheld, rel, data):
        path = handheld.roms / rel
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
        return path

    def art(self, handheld, rom, name, data):
        folder = handheld.data / 'library' / game_key(rom)
        folder.mkdir(parents=True, exist_ok=True)
        (folder / name).write_bytes(data)

    def see_each_other(self):
        self.a.wait(lambda f: f.get('peers') == '1' and f.get('peer_0_name') == 'Kari')
        self.b.wait(lambda f: f.get('peers') == '1' and f.get('peer_0_name') == 'Andreas')

    def send(self, items, accept=True):
        self.see_each_other()
        self.a.say(cmd='send', to=self.b.beam.ident.hex(), items=items)
        asked = self.b.wait(lambda f: f.get('job') == 'asked')
        if accept:
            self.b.say(cmd='accept')
        else:
            self.b.say(cmd='decline')
        a = self.a.wait(lambda f: f.get('result_outcome') and 'job' not in f, 40)
        b = self.b.wait(lambda f: f.get('result_outcome') and 'job' not in f, 40) if accept else self.b.status()
        return asked, a, b


class LauncherModelTest(unittest.TestCase):
    def test_the_model(self):
        """src/launcher/beam.hpp under sanitizers (tests/beam_test.cpp)."""
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp) / 'beam_test'
            build = subprocess.run(
                [
                    'clang++', '-std=c++17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all', '-I' + str(ROOT / 'src'),
                    str(ROOT / 'tests/beam_test.cpp'), '-o',
                    str(binary)
                ],
                capture_output=True,
                text=True
            )
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([str(binary)], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('beam: ok', run.stdout)


class AdvertTest(unittest.TestCase):
    def test_round_trip_fits(self):
        advert = Advert(
            beam.S_KNOCK, b'abcd', b'wxyz', b'1234', 3, 1400, 'gba', 11, True, 'Åsmund Øyå',
            'Mario & Luigi: Superstar Saga', True
        )
        adv, rsp = advert.adv_bytes(), advert.rsp_bytes()
        self.assertLessEqual(len(adv), 31)
        self.assertLessEqual(len(rsp), 31)
        back = Advert.parse(adv + rsp, -40)
        self.assertEqual((back.state, back.ident, back.peer, back.nonce), (beam.S_KNOCK, b'abcd', b'wxyz', b'1234'))
        self.assertEqual((back.count, back.mib, back.system, back.colour, back.plus), (3, 1400, 'gba', 11, True))
        self.assertEqual(back.name, 'Åsmund Øyå')
        self.assertTrue('Mario & Luigi'.startswith(back.title[:5]) and back.cut)
        self.assertIsNone(Advert.parse(b'\x02\x01\x06'))

    def test_cell_is_the_same_on_both_sides(self):
        self.assertEqual(beam.cell(b'\1\2\3\4'), beam.cell(b'\1\2\3\4'))
        ssid, freq, bssid, sender, receiver = beam.cell(b'\1\2\3\4')
        self.assertIn(freq, (2412, 2437, 2462))
        self.assertTrue(bssid.startswith('02:52:47'))
        self.assertEqual(sender.rsplit('.', 1)[0], receiver.rsplit('.', 1)[0])

    def test_names_the_receiver_may_write(self):
        self.assertEqual(clean_rel('Final Fantasy/disc 1.cue'), 'Final Fantasy/disc 1.cue')
        for bad in ('../x', '/etc/passwd', '.hidden', 'a/../../b', ''):
            with self.assertRaises(ValueError):
                clean_rel(bad)


class FilesTest(unittest.TestCase):
    def test_disc_sheets_and_folders(self):
        with tempfile.TemporaryDirectory() as temporary:
            roms = Path(temporary) / 'roms'
            disc = roms / 'psx/Vagrant'
            disc.mkdir(parents=True)
            (disc / 'Vagrant.m3u').write_text('Vagrant (Disc 1).cue\n')
            (disc / 'Vagrant (Disc 1).cue').write_text('FILE "Vagrant (Disc 1) (Track 1).bin" BINARY\n')
            (disc / 'Vagrant (Disc 1) (Track 1).bin').write_bytes(b'x' * 10)
            (disc / 'Vagrant.srm').write_bytes(b'save')
            rels = [rel for _, rel in game_files(disc / 'Vagrant.m3u', 'psx')]
            self.assertEqual(
                rels, ['Vagrant/Vagrant.m3u', 'Vagrant/Vagrant (Disc 1).cue', 'Vagrant/Vagrant (Disc 1) (Track 1).bin']
            )
            folder = roms / 'scummvm/monkey'
            (folder / 'sub').mkdir(parents=True)
            (folder / 'monkey.000').write_bytes(b'1')
            (folder / 'sub/a.dat').write_bytes(b'2')
            (folder / '.DS_Store').write_bytes(b'3')
            self.assertEqual(
                [rel for _, rel in game_files(folder, 'scummvm')], ['monkey/monkey.000', 'monkey/sub/a.dat']
            )
            plan = manifest([dict(path=str(folder), system='scummvm', title='Monkey')])
            self.assertEqual(plan['games'][0]['main'], 0)


class BeamTest(Fixture):
    def test_games_arrive_with_their_pictures(self):
        gba = self.game(self.a, 'gba/Golden Sun.gba', os.urandom(300_000))
        cue = self.game(self.a, 'psx/Vagrant/Vagrant.cue', b'FILE "Vagrant.bin" BINARY\n')
        self.game(self.a, 'psx/Vagrant/Vagrant.bin', os.urandom(500_000))
        self.art(self.a, gba, 'box.bmp', b'BMcover')
        self.art(self.a, gba, 'info.ini', b'title=Golden Sun\n')
        self.art(self.a, gba, 'stats.ini', b'seconds=999\n')  # the sender's playtime stays behind
        items = [
            dict(path=str(gba), system='gba', title='Golden Sun'),
            dict(path=str(cue), system='psx', title='Vagrant Story')
        ]
        asked, a, b = self.send(items)
        self.assertEqual(
            (asked['peer'], asked['count'], asked['title'], asked['system']), ('Andreas', '2', 'Golden Sun', 'gba')
        )
        self.assertEqual(a['result_outcome'], 'done', a)
        self.assertEqual(b['result_outcome'], 'done', b)
        self.assertEqual((a['result_count'], b['result_count'], b['result_peer']), ('2', '2', 'Andreas'))
        self.assertEqual((self.b.roms / 'gba/Golden Sun.gba').read_bytes(), gba.read_bytes())
        self.assertEqual(
            (self.b.roms / 'psx/Vagrant/Vagrant.bin').read_bytes(),
            (self.a.roms / 'psx/Vagrant/Vagrant.bin').read_bytes()
        )
        folder = self.b.data / 'library' / game_key(self.b.roms / 'gba/Golden Sun.gba')
        self.assertEqual((folder / 'box.bmp').read_bytes(), b'BMcover')
        self.assertTrue((folder / 'info.ini').is_file())
        self.assertFalse((folder / 'stats.ini').exists())
        self.assertNotEqual(b['result_serial'], '0')
        self.assertFalse(list((self.b.data / 'beam/incoming').glob('*.part')))

        # The same again: nothing moves.
        _, a, b = self.send(items)
        self.assertEqual(
            (b['result_outcome'], b['result_count'], b['result_skipped'], b['result_bytes']), ('done', '0', '2', '0')
        )

    def test_albums_and_songs_go_to_the_music_folder(self):
        album = self.a.music / 'Joe Hisaishi/Spirited Away'
        album.mkdir(parents=True)
        tracks = {
            name: os.urandom(40_000 + i)
            for i, name in enumerate(('01 One Summer Day.flac', '02 The Dragon Boy.flac', 'cover.jpg'))
        }
        for name, data in tracks.items():
            (album / name).write_bytes(data)
        (album / '.DS_Store').write_bytes(b'x')
        song = self.a.music / 'Loose Song.mp3'
        song.write_bytes(os.urandom(12_345))
        # Kari has the first track already, and another song where this one wants to go.
        theirs = self.b.music / 'Joe Hisaishi/Spirited Away'
        theirs.mkdir(parents=True)
        (theirs / '01 One Summer Day.flac').write_bytes(tracks['01 One Summer Day.flac'])
        (self.b.music / 'Loose Song.mp3').write_bytes(b'another song')
        items = [
            dict(path=str(album), system='music', title='Spirited Away'),
            dict(path=str(song), system='music', title='Loose Song')
        ]
        asked, a, b = self.send(items)
        self.assertEqual((asked['system'], asked['count']), ('music', '2'))
        self.assertEqual((b['result_outcome'], b['result_count'], b['result_music']), ('done', '2', '2'), b)
        for name, data in tracks.items():
            self.assertEqual((theirs / name).read_bytes(), data)
        self.assertFalse((theirs / '.DS_Store').exists())
        self.assertEqual((self.b.music / 'Loose Song.mp3').read_bytes(), b'another song')
        self.assertEqual((self.b.music / 'Loose Song (2).mp3').read_bytes(), song.read_bytes())
        # Only what was missing moved: not the track Kari had.
        self.assertEqual(
            int(b['result_bytes']),
            sum(len(d) for n, d in tracks.items() if not n.startswith('01')) + 12_345
        )
        self.assertFalse((self.b.roms / 'music').exists())

    def test_films_and_books_go_to_their_folders(self):
        videos, books = self.a.root / 'videos', self.a.root / 'books'
        film = videos / 'Spirited Away (2001).mkv'
        film.parent.mkdir(parents=True)
        film.write_bytes(os.urandom(70_000))
        (videos / 'Spirited Away (2001).en.srt').write_bytes(b'1\n00:00:01,000 --> 00:00:02,000\nHi\n')
        (videos / 'Other Film.mkv').write_bytes(b'not this one')
        series = videos / 'Bluey' / 'Season 1'
        series.mkdir(parents=True)
        for n in (1, 2):
            (series / f'Bluey S01E0{n}.mp4').write_bytes(os.urandom(9_000 + n))
        book = books / 'Tolkien' / 'The Hobbit.epub'
        book.parent.mkdir(parents=True)
        book.write_bytes(os.urandom(33_000))
        items = [
            dict(path=str(film), system='videos', title='Spirited Away'),
            dict(path=str(series), system='videos', title='Season 1'),
            dict(path=str(book), system='books', title='The Hobbit')
        ]
        asked, a, b = self.send(items)
        self.assertEqual(asked['system'], 'videos')
        self.assertEqual(
            (
                b['result_outcome'], b['result_count'], b['result_music'], b['result_videos'], b['result_books'],
                b['result_media']
            ), ('done', '3', '0', '2', '1', 'books,videos'), b
        )
        theirs = self.b.root / 'videos'
        self.assertEqual((theirs / 'Spirited Away (2001).mkv').read_bytes(), film.read_bytes())
        self.assertTrue((theirs / 'Spirited Away (2001).en.srt').is_file())
        self.assertFalse((theirs / 'Other Film.mkv').exists())
        self.assertEqual(
            sorted(p.name for p in (theirs / 'Bluey/Season 1').iterdir()), ['Bluey S01E01.mp4', 'Bluey S01E02.mp4']
        )
        self.assertEqual((self.b.root / 'books/Tolkien/The Hobbit.epub').read_bytes(), book.read_bytes())

    def test_a_no_thanks(self):
        gba = self.game(self.a, 'gba/Metroid.gba', b'm' * 1000)
        _, a, _ = self.send([dict(path=str(gba), system='gba')], accept=False)
        self.assertEqual(a['result_outcome'], 'declined')
        self.assertIn('Kari', a['result_message'])
        self.assertFalse((self.b.roms / 'gba/Metroid.gba').exists())

    def test_another_file_with_the_name_is_kept(self):
        gba = self.game(self.a, 'gba/Zelda.gba', b'new' * 1000)
        self.game(self.b, 'gba/Zelda.gba', b'old')
        _, a, b = self.send([dict(path=str(gba), system='gba')])
        self.assertEqual(b['result_outcome'], 'done')
        self.assertEqual((self.b.roms / 'gba/Zelda.gba').read_bytes(), b'old')
        self.assertEqual((self.b.roms / 'gba/Zelda (2).gba').read_bytes(), b'new' * 1000)

    def test_goes_on_from_a_part_copy(self):
        data = os.urandom(1_000_000)
        gba = self.game(self.a, 'gba/Long.gba', data)
        plan = manifest([dict(path=str(gba), system='gba')])
        part = self.b.beam._part(plan['games'][0], plan['files'][0])
        part.parent.mkdir(parents=True, exist_ok=True)
        part.write_bytes(data[:600_000])
        _, a, b = self.send([dict(path=str(gba), system='gba')])
        self.assertEqual(b['result_outcome'], 'done')
        self.assertEqual(b['result_bytes'], '400000')
        self.assertEqual((self.b.roms / 'gba/Long.gba').read_bytes(), data)

    def test_stop_while_moving_keeps_the_part(self):
        big = self.game(self.a, 'nds/Big.nds', b'')
        with big.open('wb') as stream:
            stream.truncate(3 << 30)  # sparse: big enough to still be moving when stopped
        self.see_each_other()
        self.a.say(cmd='send', to=self.b.beam.ident.hex(), items=[dict(path=str(big), system='nds')])
        self.b.wait(lambda f: f.get('job') == 'asked')
        self.b.say(cmd='accept')
        self.b.wait(lambda f: f.get('job') == 'moving' and int(f.get('done', 0)) > 0)
        self.b.say(cmd='cancel')
        b = self.b.wait(lambda f: f.get('result_outcome') and 'job' not in f)
        a = self.a.wait(lambda f: f.get('result_outcome') and 'job' not in f)
        self.assertEqual(b['result_outcome'], 'cancelled')
        self.assertEqual(a['result_outcome'], 'failed')
        self.assertTrue(list((self.b.data / 'beam/incoming').glob('*.part')))
        self.assertFalse((self.b.roms / 'nds/Big.nds').exists())

    def test_speed(self):
        size = 256 << 20
        big = self.game(self.a, 'nds/Speed.nds', b'')
        with big.open('wb') as stream:
            stream.truncate(size)
        started = time.monotonic()
        _, a, b = self.send([dict(path=str(big), system='nds')])
        self.assertEqual(b['result_outcome'], 'done')
        self.assertEqual((self.b.roms / 'nds/Speed.nds').stat().st_size, size)
        print(f'\n256 MiB over loopback in {time.monotonic() - started:.1f} s (moving {b["result_seconds"]} s)')


if __name__ == '__main__':
    unittest.main()
