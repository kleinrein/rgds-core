"""Beam in the preview launcher's Control Center, against a second helper ("Kari") on the fake radio: the tile turns
it on and opens the sheet, Kari shows up, games are picked and sent; and the other way, Kari's request brings the
shade down by itself and A accepts it. The report's beam block says which view shows."""
import fcntl
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import threading
import time
import unittest

ROOT = Path(__file__).resolve().parents[1]
BINARY = Path(os.environ.get('RGDS_TEST_LAUNCHER', ROOT / 'build/host/rgds-launcher'))
sys.path.insert(0, str(ROOT / 'runtime'))
from beam import Beam, send_command
from fields import read_fields

PEOPLE, GAMES, INCOMING, WAITING, MOVING, DONE, FAILED = range(7)
BEAM_TILE = (470, 48)  # the top row's third tile, left of its chevron
FIRST_ROW_Y = 92 + 60 + 4 + 22
SEND_BUTTON = (20 + 600 - 128 - 14 + 64, 92 + 30)
CATEGORY_PILL = (20 + 286 + 75, 92 + 30)


def menu_row(i):
    """The drop-down's row i (0 Games, 1 Music, 2 Videos, 3 Books), under the category pill."""
    return (20 + 286 + 100, 92 + 60 - 6 + 6 + i * 42 + 21)


@unittest.skipUnless(BINARY.exists(), 'Build host launcher first')
class BeamUITests(unittest.TestCase):
    def setUp(self):
        self.root = Path(tempfile.mkdtemp(prefix='rgbm'))
        self.addCleanup(shutil.rmtree, self.root, True)
        self.data = self.root / 'data'
        self.data.mkdir()
        self.roms = self.root / 'roms'
        (self.roms / 'gba').mkdir(parents=True)
        self.state = self.root / 'state.txt'
        self.state.write_text('1 0 0 ""\n')
        self.air = self.root / 'air'
        self.kari_data = self.root / 'kari'
        self.kari_roms = self.root / 'kari-roms'
        self.kari_run = Path(tempfile.mkdtemp(prefix='bk'))
        self.music = self.root / 'music'
        self.music.mkdir()
        self.kari_music = self.root / 'kari-music'
        self.media = self.root / 'media'  # the launcher's videos and books (RGDS_MEDIA_ROOT)
        self.kari_media = self.root / 'kari-media'
        self.kari = Beam(
            self.kari_data,
            self.kari_roms,
            name='Kari',
            colour=4,
            air=self.air,
            run=self.kari_run,
            log=lambda text: None,
            music=self.kari_music,
            videos=self.kari_media / 'videos',
            books=self.kari_media / 'books'
        )
        thread = threading.Thread(target=self.kari.serve, daemon=True)
        thread.start()
        self.addCleanup(thread.join, 5)
        self.addCleanup(send_command, self.kari_run, dict(cmd='quit'))
        for _ in range(100):
            if send_command(self.kari_run, dict(cmd='visible', minutes=5)):
                break
            time.sleep(.02)

    def kari_status(self):
        return read_fields(self.kari_data / 'session/beam.ini')

    def run_ui(self, script, seconds, beside=None):
        (self.root / 'input.txt').write_text(script)
        launcher = subprocess.Popen(
            [
                str(BINARY), '--preview', '--data',
                str(self.data), '--preferences',
                str(self.root / 'preferences.ini'), '--state',
                str(self.state), '--input-script',
                str(self.root / 'input.txt'), '--cache-report',
                str(self.root / 'report.json'), '--rom-dir',
                str(self.roms), '--music-dir',
                str(self.music), '--until-idle', '--seconds',
                str(seconds)
            ],
            cwd=ROOT,
            env=dict(
                os.environ,
                SDL_VIDEODRIVER='dummy',
                SDL_AUDIODRIVER='dummy',
                RGDS_BEAM_AIR=str(self.air),
                RGDS_MEDIA_ROOT=str(self.media)
            ),
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True
        )
        if beside:
            beside()
        output, _ = launcher.communicate(timeout=seconds + 60)
        self.assertEqual(launcher.returncode, 0, output)
        # The launcher's own helper leaves once nothing needs it; make sure it does in the test.
        send_command(self.data / 'beam', dict(cmd='quit'))
        return json.loads((self.root / 'report.json').read_text())

    def wait_kari(self, test, seconds=20):
        deadline = time.monotonic() + seconds
        while time.monotonic() < deadline:
            fields = self.kari_status()
            if fields and test(fields):
                return fields
            time.sleep(.05)
        raise AssertionError(f'Kari timed out: {self.kari_status()}')

    def test_browser_button_opens_the_qr_page_and_done_closes_it(self):
        observed = {}
        status = self.data / 'session/port-files.ini'

        def watch():
            deadline = time.monotonic() + 5
            while time.monotonic() < deadline:
                current = read_fields(status)
                if current.get('downloads') == '1':
                    observed.update(current)
                    break
                time.sleep(.05)

        report = self.run_ui(
            '300 key n\n800 click 470 48\n1500 click 405 127\n'
            '3200 key Down\n3400 key A\n4800 key B\n', 5.8, watch
        )
        self.assertEqual(len(observed.get('code', '')), 4)
        self.assertFalse(status.exists())
        self.assertEqual(report['page'], 0)

    def test_the_tile_finds_kari_and_sends_her_a_game(self):
        # The preview scans DS games by default (other systems wait for the setup's "all systems").
        (self.roms / 'Golden Sun DS.nds').write_bytes(os.urandom(200_000))
        answered = {}

        def kari_accepts():
            asked = self.wait_kari(lambda f: f.get('job') == 'asked', 30)
            answered['asked'] = asked
            send_command(self.kari_run, dict(cmd='accept'))
            answered['result'] = self.wait_kari(lambda f: f.get('result_outcome') and 'job' not in f, 30)

        x, y = BEAM_TILE
        script = (
            f'300 key n\n800 click {x} {y}\n'  # the shade, then Beam: on, with its sheet
            f'3000 click 320 {FIRST_ROW_Y}\n'  # Kari
            f'3600 click 320 {FIRST_ROW_Y}\n'  # the first game
            f'4200 click {SEND_BUTTON[0]} {SEND_BUTTON[1]}\n'
        )
        report = self.run_ui(script, 12, beside=lambda: threading.Thread(target=kari_accepts, daemon=True).start())
        beam = report['beam']
        self.assertEqual(report['control_center']['sheet'], 6, report['control_center'])
        self.assertEqual((beam['view'], beam['outcome']), (DONE, 'done'), beam)
        self.assertEqual(answered['asked']['system'], 'nds')
        self.assertEqual(answered['result']['result_outcome'], 'done')
        self.assertEqual(
            (self.kari_roms / 'nds/Golden Sun DS.nds').read_bytes(), (self.roms / 'Golden Sun DS.nds').read_bytes()
        )

    def test_the_list_of_games_has_a_scrollbar_to_drag(self):
        for i in range(20):
            (self.roms / f'Game {i:02}.nds').write_bytes(b'fixture')
        x, y = BEAM_TILE
        script = f'300 key n\n800 click {x} {y}\n3000 click 320 {FIRST_ROW_Y}\n'
        script += '3800 tap 594 180\n3900 drag 594 260\n4000 drag 594 470\n4200 release\n'
        report = self.run_ui(script, 5)
        self.assertEqual(report['beam']['view'], GAMES, report['beam'])
        self.assertEqual(report['sheet_scroll'], 20 * 50 - 268)
        self.assertEqual(report['beam']['picked'], 0)  # the bar, not the row beside it

    def test_reopened_while_the_last_helper_leaves_it_starts_without_an_error(self):
        # A helper that keeps the lock for a while, as one putting the radio away does.
        (self.data / 'beam').mkdir()
        lock = open(self.data / 'beam/beam.lock', 'w')
        fcntl.flock(lock, fcntl.LOCK_EX)
        threading.Timer(7, lock.close).start()
        x, y = BEAM_TILE
        beam = self.run_ui(f'300 key n\n800 click {x} {y}\n', 13)['beam']
        self.assertEqual((beam['visible'], beam['peers']), (1, 1), beam)

    def test_a_status_left_by_a_lost_power_is_not_how_it_is(self):
        (self.data / 'session').mkdir()
        (self.data / 'session/beam.ini').write_text('pid=99999\nvisible=1\nresult_outcome=failed\nresult_message=Old\n')
        x, y = BEAM_TILE
        self.assertEqual(self.run_ui('300 key n\n', 2)['beam']['visible'], 0)
        beam = self.run_ui(f'300 key n\n800 click {x} {y}\n', 5)['beam']
        self.assertEqual((beam['view'], beam['visible']), (PEOPLE, 1), beam)

    def test_a_request_brings_the_shade_down_and_a_accepts(self):
        source = self.kari_roms / 'gba/Metroid Fusion.gba'
        source.parent.mkdir(parents=True)
        source.write_bytes(os.urandom(150_000))

        def kari_sends():
            launcher = self.wait_kari(lambda f: f.get('peers') == '1', 30)
            time.sleep(2.5)  # a person picking a game: after the script has put the shade away
            send_command(
                self.kari_run,
                dict(
                    cmd='send',
                    to=launcher['peer_0_id'],
                    items=[dict(path=str(source), system='gba', title='Metroid Fusion')]
                )
            )

        x, y = BEAM_TILE
        # Beam on, the shade put away again; Kari's request comes while Home shows, then A.
        script = f'300 key n\n800 click {x} {y}\n1400 key n\n6500 key A\n'
        report = self.run_ui(script, 12, beside=lambda: threading.Thread(target=kari_sends, daemon=True).start())
        beam = report['beam']
        self.assertEqual((beam['view'], beam['outcome']), (DONE, 'done'), beam)
        self.assertEqual(report['control_center']['sheet'], 6)
        self.assertEqual((self.roms / 'gba/Metroid Fusion.gba').read_bytes(), source.read_bytes())

    def test_an_album_from_the_music_tab(self):
        album = self.music / 'Joe Hisaishi/Spirited Away'
        album.mkdir(parents=True)
        (album / '01 One Summer Day.flac').write_bytes(os.urandom(90_000))
        (album / 'cover.jpg').write_bytes(b'cover')
        answered = {}

        def kari_accepts():
            answered['asked'] = self.wait_kari(lambda f: f.get('job') == 'asked', 30)
            send_command(self.kari_run, dict(cmd='accept'))
            answered['result'] = self.wait_kari(lambda f: f.get('result_outcome') and 'job' not in f, 30)

        x, y = BEAM_TILE
        script = (
            f'300 key n\n800 click {x} {y}\n'
            f'3000 click 320 {FIRST_ROW_Y}\n'  # Kari
            f'3400 click {CATEGORY_PILL[0]} {CATEGORY_PILL[1]}\n'  # the categories
            f'3700 click {menu_row(1)[0]} {menu_row(1)[1]}\n'  # Music
            f'4000 click 320 {FIRST_ROW_Y}\n'  # the album
            f'4400 click {SEND_BUTTON[0]} {SEND_BUTTON[1]}\n'
        )
        report = self.run_ui(script, 12, beside=lambda: threading.Thread(target=kari_accepts, daemon=True).start())
        self.assertEqual((report['beam']['view'], report['beam']['outcome']), (DONE, 'done'), report['beam'])
        self.assertEqual((answered['asked']['system'], answered['asked']['title']), ('music', 'Spirited Away'))
        self.assertEqual(answered['result']['result_music'], '1')
        arrived = self.kari_music / 'Joe Hisaishi/Spirited Away'
        self.assertEqual(
            (arrived / '01 One Summer Day.flac').read_bytes(), (album / '01 One Summer Day.flac').read_bytes()
        )
        self.assertEqual((arrived / 'cover.jpg').read_bytes(), b'cover')

    def test_a_book_from_the_books_category(self):
        book = self.media / 'books' / 'Tolkien' / 'The Hobbit.epub'
        book.parent.mkdir(parents=True)
        book.write_bytes(os.urandom(40_000))
        answered = {}

        def kari_accepts():
            answered['asked'] = self.wait_kari(lambda f: f.get('job') == 'asked', 30)
            send_command(self.kari_run, dict(cmd='accept'))
            answered['result'] = self.wait_kari(lambda f: f.get('result_outcome') and 'job' not in f, 30)

        x, y = BEAM_TILE
        script = (
            f'300 key n\n800 click {x} {y}\n'
            f'3000 click 320 {FIRST_ROW_Y}\n'  # Kari
            f'3400 click {CATEGORY_PILL[0]} {CATEGORY_PILL[1]}\n'
            f'3700 click {menu_row(3)[0]} {menu_row(3)[1]}\n'  # Books
            f'4000 click 320 {FIRST_ROW_Y}\n'  # the book
            f'4400 click {SEND_BUTTON[0]} {SEND_BUTTON[1]}\n'
        )
        report = self.run_ui(script, 12, beside=lambda: threading.Thread(target=kari_accepts, daemon=True).start())
        self.assertEqual((report['beam']['view'], report['beam']['outcome']), (DONE, 'done'), report['beam'])
        self.assertEqual((answered['asked']['system'], answered['asked']['title']), ('books', 'The Hobbit'))
        self.assertEqual((self.kari_media / 'books/Tolkien/The Hobbit.epub').read_bytes(), book.read_bytes())


if __name__ == '__main__':
    unittest.main()
