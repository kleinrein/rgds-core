"""Flipbook (apps/flipbook): the host build run headless with the kit's --frames/--press/--tap/--shot and the app's own
--script/--dump; drawing in two frames, playback, the GIF export (parsed block by block and decoded
here, as the standard library has no GIF reader), the library (new, rename with the keyboard, delete), the save and
restart round trip, screenshots in light and dark, idle CPU, and the device zip passing apps.py check/install."""
import os
from pathlib import Path
import random
import resource
import shutil
import signal
import struct
import subprocess
import sys
import tempfile
import time
import unittest
import zipfile

ROOT = Path(__file__).resolve().parents[1]
HOST = ROOT / 'build/apps/host/flipbook/flipbook'
ZIP = ROOT / 'build/apps/flipbook.zip'
W, H = 256, 192
# The app's paper and eight inks (src/book.hpp).
PALETTE = (0xFBF7EE, 0x24272F, 0x9AA1AB, 0xE0474C, 0xF29A2E, 0xF2CE3A, 0x3FA35E, 0x3A7BE6, 0x8A5CF2)


def build(target):
    subprocess.run(
        [sys.executable, str(ROOT / 'tools/build_apps.py'), target, '--app', 'flipbook'],
        cwd=ROOT,
        check=True,
        capture_output=True,
        text=True
    )


# ---- formats ----------------------------------------------------------------------------------------------------


def read_frame(path):
    """A frame file: 'FBF1', u16 width, u16 height, then (LEB128 run length - 1, index) pairs."""
    data = Path(path).read_bytes()
    assert data[:4] == b'FBF1', data[:4]
    w, h = struct.unpack('<HH', data[4:8])
    assert (w, h) == (W, H)
    out, at = bytearray(), 8
    while at < len(data):
        n, shift = 0, 0
        while True:
            b = data[at]
            at += 1
            n |= (b & 0x7F) << shift
            shift += 7
            if not b & 0x80: break
        out += bytes([data[at]]) * (n + 1)
        at += 1
    assert len(out) == W * H, len(out)
    return bytes(out)


def sub_blocks(data, at):
    out = bytearray()
    while True:
        n = data[at]
        at += 1
        if n == 0: return bytes(out), at
        out += data[at:at + n]
        at += n


def lzw_decode(data, min_size, count):
    clear, eoi = 1 << min_size, (1 << min_size) + 1
    size = min_size + 1
    table = [bytes([i]) for i in range(clear)] + [b'', b'']
    out, prev, bit = bytearray(), None, 0
    codes = clears = 0
    while bit + size <= len(data) * 8:
        code = int.from_bytes(data[bit // 8:bit // 8 + 3].ljust(3, b'\0'), 'little') >> (bit % 8) & ((1 << size) - 1)
        bit += size
        codes += 1
        if code == clear:
            table = table[:clear + 2]
            size, prev = min_size + 1, None
            clears += 1
            continue
        if code == eoi: break
        if prev is None:
            entry = table[code]
        elif code < len(table):
            entry = table[code]
            table.append(prev + entry[:1])
        elif code == len(table):
            entry = prev + prev[:1]
            table.append(entry)
        else:
            raise ValueError('bad LZW code %d (table %d)' % (code, len(table)))
        out += entry
        prev = entry
        if len(table) == (1 << size) and size < 12: size += 1
    else:
        raise ValueError('no end-of-information code')
    if len(out) != count: raise ValueError('decoded %d pixels, wanted %d' % (len(out), count))
    return bytes(out), codes, clears


def parse_gif(data):
    """Walks every block of a GIF89a and decodes each image. Returns a dict of what it found."""
    assert data[:6] == b'GIF89a', data[:6]
    w, h, packed, _bg, _aspect = struct.unpack('<HHBBB', data[6:13])
    assert packed & 0x80, 'no global colour table'
    table_size = 2 << (packed & 7)
    colours = [int.from_bytes(data[13 + 3 * i:16 + 3 * i], 'big') for i in range(table_size)]
    at = 13 + 3 * table_size
    found = {'size': (w, h), 'colours': colours, 'frames': [], 'delays': [], 'loop': None, 'codes': 0, 'clears': 0}
    while True:
        kind = data[at]
        at += 1
        if kind == 0x3B: break
        if kind == 0x21:
            label = data[at]
            at += 1
            body, at = sub_blocks(data, at)
            if label == 0xF9:
                assert len(body) == 4
                found['delays'].append(struct.unpack('<H', body[1:3])[0])
            elif label == 0xFF and body.startswith(b'NETSCAPE2.0'):
                found['loop'] = struct.unpack('<H', body[12:14])[0]
        elif kind == 0x2C:
            x, y, fw, fh, flags = struct.unpack('<HHHHB', data[at:at + 9])
            at += 9
            assert (x, y, fw, fh) == (0, 0, w, h)
            assert not flags & 0x80, 'unexpected local colour table'
            min_size = data[at]
            at += 1
            body, at = sub_blocks(data, at)
            pixels, codes, clears = lzw_decode(body, min_size, fw * fh)
            found['frames'].append(pixels)
            found['codes'] += codes
            found['clears'] += clears
        else:
            raise ValueError('unknown block 0x%02x at %d' % (kind, at - 1))
    assert at == len(data), 'bytes after the trailer'
    return found


def upscale(frame):
    out = bytearray()
    for y in range(H * 2):
        row = frame[(y // 2) * W:(y // 2 + 1) * W]
        out += bytes(v for v in row for _ in (0, 1))
    return bytes(out)


# ---- the app ------------------------------------------------------------------------------------------------------


@unittest.skipUnless(shutil.which('sdl2-config'), 'SDL2 headers are needed for the host build')
class FlipbookApp(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        build('host')

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name)
        self.data = self.root / 'data'
        self.env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', RGDS_APP_DATA=str(self.data))
        for name in ('RGDS_DATA', 'RGDS_APPKIT_THEME'):
            self.env.pop(name, None)

    def tearDown(self):
        self.temp.cleanup()

    def run_app(self, *args, timeout=60):
        result = subprocess.run(
            [str(HOST), *args], env=self.env, capture_output=True, text=True, timeout=timeout, cwd=self.temp.name
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        return result

    def state(self):
        return dict(line.split('=', 1) for line in (self.data / 'state.ini').read_text().splitlines() if '=' in line)

    def dump(self):
        """{book id: {'name', 'fps', 'frames': [(ink, sum)]}} and the open book's id."""
        books, current, opened = {}, None, None
        for line in self.run_app('--dump').stdout.splitlines():
            if line.startswith('book '):
                words = line.split(' ')
                current = words[1]
                fields = dict(w.split('=', 1) for w in words[2:] if '=' in w)
                books[current] = {
                    'name': line.split('name=', 1)[1].split(' fps=')[0],
                    'fps': int(fields['fps']),
                    'frames': []
                }
            elif line.startswith('frame '):
                fields = dict(w.split('=', 1) for w in line.split(' ')[2:])
                books[current]['frames'].append((int(fields['ink']), fields['sum']))
            elif line.startswith('open='):
                opened = line[5:]
        return books, opened

    def frames_on_disk(self, book):
        ini = dict(
            line.split('=', 1) for line in (self.data / 'books' / book / 'book.ini').read_text().splitlines()
            if '=' in line
        )
        return [read_frame(self.data / 'books' / book / 'frames' / (k + '.fbf')) for k in ini['frames'].split(',')]

    def assert_shots(self, prefix):
        for side in ('top', 'bottom'):
            data = Path('%s-%s.png' % (prefix, side)).read_bytes()
            self.assertEqual(data[:8], b'\x89PNG\r\n\x1a\n')
            self.assertEqual(struct.unpack('>II', data[16:24]), (640, 480))

    def test_draw_two_frames_play_and_export(self):
        script = (
            'ink 1; stroke 40,370 500,370; ink 4; size 2; stroke 100,100 140,140 180,100; '
            'blank; ink 7; stroke 300,60 300,300; ink 8; fill 450,60; play'
        )
        self.run_app('--frames', '60', '--script', script, '--shot', str(self.root / 'play'))
        self.assert_shots(self.root / 'play')
        state = self.state()
        self.assertEqual(state['playing'], '1')
        self.assertGreater(int(state['play_ticks']), 3)  # 60 steps of 16 ms at 8 fps
        frames = self.frames_on_disk('b1')
        self.assertEqual(len(frames), 2)
        # Frame 1: the ground line and an orange zigzag, frame 2 a blue line beside a violet fill, no charcoal.
        self.assertIn(1, frames[0])
        self.assertIn(4, frames[0])
        self.assertNotIn(7, frames[0])
        self.assertIn(7, frames[1])
        self.assertIn(8, frames[1])
        self.assertNotIn(1, frames[1])
        self.assertGreater(frames[1].count(8), W * H // 3)  # the bucket filled the right side

        self.run_app('--frames', '3', '--script', 'fps 12; export')
        # The GIF goes to the Album (outside RG DS Core: the app's own "album" folder); nothing piles up beside it.
        album = sorted((self.data / 'album' / 'flipbook').iterdir())
        gifs = [p for p in album if p.suffix == '.gif']
        self.assertEqual(len(gifs), 1, album)
        self.assertFalse((self.data / 'exports').exists())
        self.assertRegex(gifs[0].name, r'^\d{8}-\d{6}\.gif$')
        gif = parse_gif(gifs[0].read_bytes())
        self.assertEqual(gif['size'], (W * 2, H * 2))
        self.assertEqual(gif['loop'], 0)
        self.assertEqual(len(gif['frames']), 2)
        self.assertEqual(gif['delays'], [8, 9])  # 12 fps: 8.33 hundredths, carried so the film keeps its speed
        self.assertEqual(gif['colours'][:len(PALETTE)], list(PALETTE))
        for got, want in zip(gif['frames'], frames):
            self.assertEqual(got, upscale(want))

    def test_gif_lzw_through_a_full_table(self):
        """Busy frames make the encoder grow to 12-bit codes and start the table over."""
        rnd = random.Random(7)
        commands = []
        for frame in range(3):
            if frame: commands.append('blank')
            for _ in range(70):
                points = ' '.join('%d,%d' % (rnd.randrange(16, 528), rnd.randrange(16, 400)) for _ in range(4))
                commands.append('ink %d; size %d; stroke %s' % (rnd.randrange(1, 9), rnd.randrange(0, 3), points))
        commands.append('export')
        self.run_app('--frames', '2', '--script', '; '.join(commands))
        gif = parse_gif(next((self.data / 'album' / 'flipbook').glob('*.gif')).read_bytes())
        self.assertGreater(gif['clears'], 3)  # one at each start, more when the table filled
        for got, want in zip(gif['frames'], self.frames_on_disk('b1')):
            self.assertEqual(got, upscale(want))

    def test_touch_and_buttons(self):
        # A tap on the canvas leaves a dot; the red swatch, then A adds a frame; R/L step; B undoes the new frame.
        self.run_app('--frames', '6', '--tap', '200,200', '--tap', '144,440', '--tap', '220,220', '--press', 'A')
        books, _ = self.dump()
        frames = books['b1']['frames']
        self.assertEqual(len(frames), 2)
        self.assertEqual(frames[1][0], 0)  # A adds a blank frame (the last one shows through as a ghost)
        self.assertGreater(frames[0][0], 0)
        self.assertEqual(self.state()['ink'], '3')
        self.assertEqual(self.state()['frame'], '1')
        self.assertEqual(self.state()['copies'], '0')
        # An owner who had A copy the frame keeps that: a copy of the first, after it; B undoes it.
        state = (self.data / 'state.ini').read_text().replace('copies=0', 'copies=1')
        (self.data / 'state.ini').write_text(state)
        self.run_app('--frames', '6', '--press', 'L A')
        frames = self.dump()[0]['b1']['frames']
        self.assertEqual(len(frames), 3)
        self.assertEqual(frames[0], frames[1])
        self.run_app('--frames', '6', '--press', 'L A B')
        self.assertEqual(len(self.dump()[0]['b1']['frames']), 3)
        self.run_app('--frames', '4', '--press', 'L L R')
        self.assertEqual(self.state()['frame'], '1')
        # The Eraser tool button, a tap over the red dot on the first frame, then undo it.
        self.run_app('--frames', '4', '--press', 'L')
        before = self.frames_on_disk('b1')[0]
        self.run_app('--frames', '4', '--tap', '580,96', '--tap', '220,220')
        self.assertEqual(self.state()['tool'], '1')
        erased = self.frames_on_disk('b1')[0]
        self.assertLess(erased.count(3), before.count(3))
        # A new stroke and its undo leave the frame as it was.
        self.run_app('--frames', '4', '--script', 'tool pen; stroke 300,300 320,320; undo')
        books, _ = self.dump()
        self.assertEqual(len(books['b1']['frames']), 3)
        self.assertEqual(self.frames_on_disk('b1')[0], erased)

    def test_drag_draws_a_stroke(self):
        # The kit's --drag: a finger across the canvas leaves a continuous line, not dots.
        self.run_app('--frames', '20', '--drag', '60,60,460,360,12')
        frame = self.frames_on_disk('b1')[0]
        self.assertGreater(frame.count(1), 400)
        for fx in range(30, 220, 10):  # every column the line crosses has ink near y = 22 + 0.75 (x - 22)
            fy = int(22 + 0.75 * (fx - 22))
            self.assertTrue(any(frame[y * W + fx] for y in range(fy - 4, fy + 5)), (fx, fy))

    def test_frame_buttons_by_touch(self):
        """The back and forward buttons under the canvas step between frames; nothing is drawn on the way."""
        self.run_app('--frames', '4', '--script', 'stroke 100,100 200,200; blank; blank')
        self.assertEqual(self.state()['frame'], '2')
        self.run_app('--frames', '8', '--tap', '415,440', '--tap', '415,440')  # back twice
        self.assertEqual(self.state()['frame'], '0')
        self.run_app('--frames', '8', '--tap', '473,440')  # forward
        self.assertEqual(self.state()['frame'], '1')
        frames = self.dump()[0]['b1']['frames']
        self.assertEqual([f[0] for f in frames[1:]], [0, 0])

    def test_two_fingers_on_the_canvas_draw_nothing(self):
        """Two fingers are a swipe between frames, not a stroke: the first finger's start is taken back."""
        self.run_app('--frames', '6', '--fingers', '100,200 300,200,8')
        self.assertEqual(self.dump()[0]['b1']['frames'][0][0], 0)

    def test_export_into_the_album_the_launcher_reads(self):
        sys.path.insert(0, str(ROOT / 'runtime'))
        import screenshots
        userdata = self.root / 'userdata'
        (userdata / 'profiles' / 'p2').mkdir(parents=True)
        (userdata / 'profiles' / 'active').write_text('p2\n')
        (userdata / 'profiles' / 'index.ini').write_text('')
        self.env['RGDS_DATA'] = str(userdata)
        script = '; '.join(
            ['ink %d; stroke %d,100 %d,300; blank' % (1 + i % 8, 40 + i * 12, 60 + i * 12) for i in range(30)]
        ) + '; export'
        self.run_app('--frames', '4', '--script', script)
        # The active profile's album, as runtime/profiles.py's player_root finds it.
        entries = screenshots.entries(userdata / 'profiles' / 'p2')
        self.assertEqual(len(entries), 1, entries)
        path, key, title, _, date = entries[0]
        self.assertEqual(key, 'flipbook')
        self.assertEqual(title, 'Flipbook')
        self.assertRegex(path.name, r'^\d{8}-\d{6}\.png$')
        picture = screenshots.decode_png(path.read_bytes())  # the Album's own reader: truecolour, in its limits
        self.assertEqual(picture.width, 6 * W + 7 * 8)
        self.assertEqual(picture.height, 4 * H + 5 * 8)  # 31 frames: 24 of them spread over the film
        thumb = screenshots.read_bmp(path.with_name(path.stem + '.thumb.bmp'))
        self.assertEqual(thumb.width, 160)
        gif = parse_gif(path.with_suffix('.gif').read_bytes())
        self.assertEqual(len(gif['frames']), 31)
        self.assertEqual(sum(gif['delays']), 31 * 100 // 8 + 1)  # 8 fps on the whole
        self.assertFalse(list(path.parent.glob('*.part')))

    def test_frame_operations(self):
        self.run_app('--frames', '4', '--script', 'stroke 100,100 200,200; dup; dup; insert; delete; delete; blank')
        books, _ = self.dump()
        self.assertEqual(len(books['b1']['frames']), 3)
        self.run_app('--frames', '4', '--script', 'undo')
        self.assertEqual(len(self.dump()[0]['b1']['frames']), 3)  # undo does not outlive the program
        self.run_app('--frames', '4', '--script', 'delete; undo')
        self.assertEqual(len(self.dump()[0]['b1']['frames']), 3)
        self.run_app('--frames', '4', '--press', 'START', '--tap', '125,122')
        self.assertEqual(len(self.dump()[0]['b1']['frames']), 4)  # menu: New blank frame
        files = list((self.data / 'books/b1/frames').glob('*.fbf'))
        self.assertEqual(len(files), 4)  # deleted frames' files are gone

    # ---- a card that fails ------------------------------------------------------------------------------------------

    def three_frames(self):
        self.run_app(
            '--frames', '4', '--script',
            'stroke 100,100 200,200; blank; ink 3; stroke 60,60 300,60; blank; ink 5; stroke 60,300 300,300'
        )
        return self.dump()[0]['b1']['frames']

    def test_a_damaged_book_ini_loses_no_frame(self):
        frames = self.three_frames()
        folder = self.data / 'books/b1'
        for damage in ('', 'name=Flip', 'name=Flipbook 1\nfps=8\nnext_key=9\nmodified=5\nframes=1', None):
            for backup in (True, False):
                with self.subTest(damage=damage, backup=backup):
                    if damage is None:
                        (folder / 'book.ini').unlink()
                    else:
                        (folder / 'book.ini').write_text(damage)
                    if not backup: (folder / 'book.ini.bak').unlink(missing_ok=True)
                    self.run_app('--frames', '4')
                    self.assertEqual(self.dump()[0]['b1']['frames'], frames)
                    self.assertEqual(len(self.frames_on_disk('b1')), 3)
                    # Written again after a change, for the next round's backup.
                    self.run_app('--frames', '4', '--script', 'fps 9')

    def test_frame_files_the_book_does_not_list_are_kept(self):
        self.three_frames()
        folder = self.data / 'books/b1'
        stray = folder / 'frames/1.fbf'
        ini = (folder / 'book.ini').read_text().replace('frames=1,', 'frames=')
        (folder / 'book.ini').write_text(ini)
        self.run_app('--frames', '4', '--script', 'stroke 100,100 200,100')
        self.assertTrue(stray.exists())

    def test_a_damaged_frame_keeps_its_place_and_its_file(self):
        frames = self.three_frames()
        path = self.data / 'books/b1/frames/2.fbf'
        path.with_name('2.fbf.bak').unlink(missing_ok=True)
        path.write_bytes(path.read_bytes()[:-3])
        broken = path.read_bytes()
        self.run_app('--frames', '4', '--script', 'fps 10')
        after = self.dump()[0]['b1']['frames']
        self.assertEqual((after[0], after[1][0], after[2]), (frames[0], 0, frames[2]))
        self.assertEqual(path.read_bytes(), broken)

    def test_a_card_that_takes_no_frame_keeps_the_book_as_it_was(self):
        frames = self.three_frames()
        folder = self.data / 'books/b1/frames'
        ini = (folder.parent / 'book.ini').read_text()
        folder.chmod(0o555)
        try:
            # Another book is not opened over work that could not be saved.
            self.run_app('--frames', '4', '--script', 'blank; stroke 60,60 90,90; book-new')
            self.assertEqual((folder.parent / 'book.ini').read_text(), ini)
            self.assertFalse((self.data / 'books/b2').exists())
        finally:
            folder.chmod(0o755)
        self.assertEqual(self.dump()[0]['b1']['frames'], frames)

    def test_a_save_that_failed_is_tried_again(self):
        self.three_frames()
        folder = self.data / 'books/b1/frames'
        folder.chmod(0o555)
        process = subprocess.Popen(
            [str(HOST), '--script', 'blank; ink 2; stroke 60,60 300,300'],
            env=self.env,
            cwd=self.temp.name,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL
        )
        try:
            time.sleep(5)
            folder.chmod(0o755)
            for _ in range(60):
                time.sleep(.5)
                if len(list(folder.glob('*.fbf'))) == 4: break
            self.assertEqual(len(list(folder.glob('*.fbf'))), 4)
        finally:
            folder.chmod(0o755)
            process.kill()
            process.wait()

    def test_a_second_finger_takes_the_bucket_back(self):
        self.run_app('--frames', '6', '--script', 'tool fill', '--fingers', '100,200 300,200,8')
        self.assertEqual(self.dump()[0]['b1']['frames'][0][0], 0)
        self.run_app('--frames', '6', '--script', 'tool fill', '--tap', '100,200')
        self.assertEqual(self.dump()[0]['b1']['frames'][0][0], W * H)

    def test_save_and_restart_round_trip(self):
        self.run_app(
            '--frames', '4', '--script', 'ink 6; size 0; stroke 50,50 400,300; blank; tool eraser; fps 15; onion 2'
        )
        first, opened = self.dump()
        self.assertEqual(opened, 'b1')
        self.assertEqual(first['b1']['fps'], 15)
        state = self.state()
        self.assertEqual(
            (state['ink'], state['size'], state['tool'], state['onion'], state['frame']), ('6', '0', '1', '2', '1')
        )
        # A plain start and stop changes nothing on disk.
        self.run_app('--frames', '3')
        self.assertEqual(self.dump()[0], first)
        # SIGTERM while drawing saves too (the kit's save path).
        process = subprocess.Popen(
            [str(HOST), '--script', 'tool pen; prev; stroke 60,300 500,300'],
            env=self.env,
            cwd=self.temp.name,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL
        )
        time.sleep(1.5)
        process.send_signal(signal.SIGTERM)
        self.assertEqual(process.wait(timeout=5), 0)
        after = self.dump()[0]['b1']['frames']
        self.assertNotEqual(after[0], first['b1']['frames'][0])
        self.assertEqual(after[1], first['b1']['frames'][1])

    def test_library(self):
        self.run_app('--frames', '4', '--script', 'stroke 100,100 300,300; book-new; rename Rainy day')
        books, opened = self.dump()
        self.assertEqual(sorted(books), ['b1', 'b2'])
        self.assertEqual(books['b2']['name'], 'Rainy day')
        self.assertEqual(books['b1']['name'], 'Flipbook 1')
        self.assertEqual(opened, 'b2')
        # The library: the newest first; Down selects Flipbook 1, A opens it.
        self.run_app('--frames', '6', '--press', 'SELECT DOWN A', '--shot', str(self.root / 'lib'))
        self.assertEqual(self.dump()[1], 'b1')
        # Rename with the kit's keyboard: X clears the name, then Shift, h, i by touch and START.
        presses = ' '.join(['X'] * 12)
        self.run_app(
            '--frames', '24', '--script', 'keyboard', '--press', presses, '--tap', '56,345', '--tap', '315,297',
            '--tap', '387,253', '--press', 'START', '--shot', str(self.root / 'keyboard')
        )
        books, _ = self.dump()
        self.assertEqual(books['b1']['name'], 'Hi')
        # Delete the open book: the other one opens.
        self.run_app('--frames', '6', '--script', 'confirm', '--press', 'A')
        books, opened = self.dump()
        self.assertEqual(sorted(books), ['b2'])
        self.assertEqual(opened, 'b2')
        # Deleting the last starts a fresh one.
        self.run_app('--frames', '6', '--script', 'confirm', '--press', 'A')
        books, opened = self.dump()
        self.assertEqual(len(books), 1)
        self.assertEqual(books[opened]['name'], 'Flipbook 1')

    def test_library_scrolls_by_touch_and_a_second_tap_opens(self):
        self.run_app('--frames', '4', '--script', '; '.join(['book-new'] * 6))
        self.assertEqual(self.dump()[1], 'b7')
        # Seven books, newest first: a drag up the list brings the oldest into view; a tap picks it, another opens it.
        reach = ['--frames', '40', '--press', 'SELECT', '--drag', '300,380,300,80,12', '--wait', '40']
        self.run_app(*reach, '--tap', '300,350')
        self.assertEqual(self.dump()[1], 'b7')
        self.run_app(*reach, '--tap', '300,350', '--wait', '40', '--tap', '300,350')
        self.assertEqual(self.dump()[1], 'b1')

    def test_screenshots_light_and_dark(self):
        scene = (
            'ink 1; stroke 40,370 500,370; ink 3; stroke 100,100 140,140; blank; stroke 200,200 240,240; '
            'onion 2; prev'
        )
        self.run_app('--frames', '3', '--script', scene)
        for theme in ('light', 'dark'):
            self.env['RGDS_APPKIT_THEME'] = theme
            for name, extra in (
                ('desk', []), ('menu', ['--script',
                                        'menu']), ('library', ['--script',
                                                               'library']), ('keyboard', ['--script', 'keyboard']),
                ('confirm', ['--script',
                             'confirm']), ('play', ['--script',
                                                    'play']), ('fly', ['--script', 'new', '--shot-step', '12'])
            ):
                with self.subTest(theme=theme, screen=name):
                    shot = self.root / ('%s-%s' % (name, theme))
                    self.run_app('--frames', '30', *extra, '--shot', str(shot))
                    self.assert_shots(shot)

    def test_idle_and_playing_cpu(self):
        for script, limit in (('stop', 1.5), ('play', 2.5)):
            with self.subTest(script=script):
                before = resource.getrusage(resource.RUSAGE_CHILDREN)
                process = subprocess.Popen(
                    [str(HOST), '--script', script],
                    env=self.env,
                    cwd=self.temp.name,
                    stdout=subprocess.DEVNULL,
                    stderr=subprocess.DEVNULL
                )
                time.sleep(3)
                self.assertIsNone(process.poll(), 'the app ended by itself')
                process.send_signal(signal.SIGTERM)
                self.assertEqual(process.wait(timeout=5), 0)
                after = resource.getrusage(resource.RUSAGE_CHILDREN)
                cpu = (after.ru_utime - before.ru_utime) + (after.ru_stime - before.ru_stime)
                # Start-up (fonts, SDL) plus three seconds: idle must not spin; playing redraws only the top panel
                # at the film's speed.
                self.assertLess(cpu, limit)


@unittest.skipUnless(shutil.which('zig') and shutil.which('sdl2-config'), 'zig is needed for the device build')
class FlipbookPackage(unittest.TestCase):
    def test_device_zip(self):
        build('device')
        with zipfile.ZipFile(ZIP) as archive:
            # its translations (locales/<lang>.tsv) ride along; the rest is exactly the app
            names = sorted(n for n in archive.namelist() if not n.startswith('flipbook/locales/'))
            self.assertEqual(names, ['flipbook/app.ini', 'flipbook/flipbook', 'flipbook/icon.png'])
            self.assertTrue((archive.getinfo('flipbook/flipbook').external_attr >> 16) & 0o111)
            self.assertEqual(archive.read('flipbook/flipbook')[:4], b'\x7fELF')
        with tempfile.TemporaryDirectory() as root:
            install = subprocess.run(
                [sys.executable, 'runtime/apps.py', 'install',
                 str(ZIP), '--root', root],
                cwd=ROOT,
                capture_output=True,
                text=True
            )
            self.assertEqual(install.returncode, 0, install.stderr)
            check = subprocess.run(
                [sys.executable, 'runtime/apps.py', 'check',
                 str(Path(root) / 'flipbook')],
                cwd=ROOT,
                capture_output=True,
                text=True
            )
            self.assertEqual(check.returncode, 0, check.stdout)
            fields = dict(
                line.split('=', 1) for line in (Path(root) / 'flipbook/app.ini').read_text().splitlines() if '=' in line
            )
            self.assertEqual(fields['screens'], 'both')
            self.assertEqual(fields['name'], 'Flipbook')
            self.assertEqual(fields['category'], 'create')
            self.assertEqual(fields['rating'], 'PEGI 3')
            self.assertEqual(fields['network'], '0')


if __name__ == '__main__':
    unittest.main()
