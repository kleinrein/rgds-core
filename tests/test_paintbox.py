"""Paintbox (apps/paintbox): the host build run headless with the kit's --frames/--press/--shot and the app's own
--script/--dump; the brush, undo and redo, the bucket (with no pale halo left at a line's soft edge), mirror drawing,
stamps, shapes, magic effects, colouring pages, painting on an Album photo, Save to Album, the save and restart round
trip, SIGTERM saving, screenshots of every screen in light and dark and at the Plus's size, idle CPU, and the device
zip passing apps.py check/install."""
import os
from pathlib import Path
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
import zlib

ROOT = Path(__file__).resolve().parents[1]
HOST = ROOT / 'build/apps/host/paintbox/paintbox'
ZIP = ROOT / 'build/apps/paintbox.zip'
W, H = 640, 480
# The easel shows the whole picture at 0.75 from (8, 8): a picture pixel under a layout point.
RED, BLUE, BLACK, WHITE = (232, 56, 64), (56, 104, 224), (34, 28, 28), (255, 255, 255)


def build(target):
    subprocess.run(
        [sys.executable, str(ROOT / 'tools/build_apps.py'), target, '--app', 'paintbox'],
        cwd=ROOT,
        check=True,
        capture_output=True,
        text=True
    )


def png_chunks(data):
    assert data[:8] == b'\x89PNG\r\n\x1a\n'
    at, out = 8, []
    while at < len(data):
        n, = struct.unpack('>I', data[at:at + 4])
        kind, body = data[at + 4:at + 8], data[at + 8:at + 8 + n]
        crc, = struct.unpack('>I', data[at + 8 + n:at + 12 + n])
        assert zlib.crc32(kind + body) & 0xFFFFFFFF == crc, kind
        out.append((kind, body))
        at += 12 + n
    return out


def read_png(path):
    """An 8-bit RGB PNG with filter 0 rows (what the app writes): (w, h, rows of (r, g, b))."""
    chunks = png_chunks(Path(path).read_bytes())
    w, h, depth, colour = struct.unpack('>IIBB', chunks[0][1][:10])
    assert (depth, colour) == (8, 2), (depth, colour)
    raw = zlib.decompress(b''.join(body for kind, body in chunks if kind == b'IDAT'))
    stride = w * 3 + 1
    assert len(raw) == h * stride
    rows = []
    for y in range(h):
        assert raw[y * stride] == 0
        row = raw[y * stride + 1:(y + 1) * stride]
        rows.append([tuple(row[i:i + 3]) for i in range(0, len(row), 3)])
    return w, h, rows


def write_png(path, w, h, colour_at):
    raw = b''.join(b'\0' + b''.join(bytes(colour_at(x, y)) for x in range(w)) for y in range(h))

    def chunk(kind, body):
        return struct.pack('>I', len(body)) + kind + body + struct.pack('>I', zlib.crc32(kind + body) & 0xffffffff)

    Path(path).write_bytes(
        b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) +
        chunk(b'IDAT', zlib.compress(raw)) + chunk(b'IEND', b'')
    )


def near(a, b, slack=6):
    return all(abs(x - y) <= slack for x, y in zip(a, b))


def pic(lx, ly):
    """The picture pixel under a layout point of the easel (whole picture shown)."""
    return int((lx - 8) / .75), int((ly - 8) / .75)


@unittest.skipUnless(shutil.which('sdl2-config'), 'SDL2 headers are needed for the host build')
class PaintboxApp(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        build('host')

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name)
        self.data = self.root / 'data'
        self.env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', RGDS_APP_DATA=str(self.data))
        for name in ('RGDS_DATA', 'RGDS_APPKIT_THEME', 'RGDS_PANEL_WIDTH', 'RGDS_PANEL_HEIGHT'):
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

    def drawings(self):
        return sorted(p.stem for p in (self.data / 'drawings').glob('*.png') if '.' not in p.stem)

    def picture(self, drawing=None):
        drawing = drawing or self.state()['drawing']
        w, h, rows = read_png(self.data / 'drawings' / (drawing + '.png'))
        self.assertEqual((w, h), (W, H))
        return rows

    def at(self, rows, lx, ly):
        x, y = pic(lx, ly)
        return rows[y][x]

    def assert_shots(self, prefix, size=(640, 480)):
        for side in ('top', 'bottom'):
            data = Path('%s-%s.png' % (prefix, side)).read_bytes()
            self.assertEqual(data[:8], b'\x89PNG\r\n\x1a\n')
            self.assertEqual(struct.unpack('>II', data[16:24]), size)

    # ---- painting ---------------------------------------------------------------------------------------------
    def test_brush_undo_and_redo(self):
        self.run_app('--frames', '3', '--script', 'new 0; tool brush; ink 4; size 3; stroke 100,200 400,200')
        rows = self.picture()
        self.assertTrue(near(self.at(rows, 250, 200), RED))
        self.assertEqual(self.at(rows, 250, 120), WHITE)
        # The soft edge: one pixel beside the line is between red and white, not either.
        x, y = pic(250, 200)
        edge = [rows[yy][x] for yy in range(y - 16, y + 16)]
        self.assertTrue(any(c not in (WHITE, RED) and c[0] > 200 for c in edge), edge)
        # Undo lives in memory for the session: undo and redo in one run.
        self.run_app('--frames', '3', '--script', 'new 0; ink 4; size 3; stroke 100,200 400,200; undo; save')
        self.assertEqual(self.at(self.picture(), 250, 200), WHITE)
        self.run_app('--frames', '3', '--script', 'new 0; ink 4; size 3; stroke 100,200 400,200; undo; redo; save')
        self.assertTrue(near(self.at(self.picture(), 250, 200), RED))

    def test_bucket_fills_up_to_the_line_without_a_halo(self):
        script = 'new 0; tool shapes; shape-kind 1; filled 0; ink 0; size 1; shape 100,100 300,300; ink 9; fill 200,200'
        self.run_app('--frames', '3', '--script', script)
        rows = self.picture()
        self.assertTrue(near(self.at(rows, 200, 200), BLUE))
        self.assertEqual(self.at(rows, 50, 50), WHITE)  # outside the box
        # Inside the box no pixel is left pale: the line's soft inner edge was recoloured with the fill.
        x0, y0 = pic(100, 100)
        x1, y1 = pic(300, 300)
        pale = [(x, y) for y in range(y0, y1) for x in range(x0, x1) if min(rows[y][x]) > 200]
        self.assertEqual(pale, [])

    def test_bucket_patterns_and_rainbow(self):
        self.run_app('--frames', '3', '--script', 'new 0; ink 4; pattern 2; fill 200,200')
        stripes = {self.at(self.picture(), x, 200) for x in range(150, 250, 3)}
        self.assertIn(WHITE, stripes)
        self.assertTrue(any(near(c, RED) for c in stripes))
        self.run_app('--frames', '3', '--script', 'new 0; ink 12; pattern 0; fill 248,188')
        colours = {self.at(self.picture(), x, y) for x in range(20, 480, 40) for y in range(20, 360, 40)}
        self.assertGreater(len(colours), 20)  # a rainbow ringing out from the pour

    def test_mirror_and_stamps(self):
        self.run_app('--frames', '3', '--script', 'new 0; ink 4; size 3; sym 1; stroke 60,100 60,300')
        rows = self.picture()
        x, y = pic(60, 200)
        self.assertTrue(near(rows[y][x], RED))
        self.assertTrue(near(rows[y][W - 1 - x], RED))  # mirrored across the middle
        self.run_app('--frames', '3', '--script', 'sym 0; stamp 0; size 2; stamp-at 248,188; save')
        x, y = pic(248, 188)
        stamp = {
            rows_c
            for rows_c in (self.picture()[y + dy][x + dx] for dy in range(-40, 40, 4) for dx in range(-40, 40, 4))
        }
        self.assertIn((232, 56, 64), stamp)  # the heart stamp's red
        self.assertIn((28, 28, 34), stamp)  # and its outline

    def test_effects_flip_and_clear(self):
        self.run_app('--frames', '3', '--script', 'new 0; ink 0; size 4; stroke 20,100 20,300; effect 8')
        rows = self.picture()
        self.assertEqual(self.at(rows, 300, 200), (0, 0, 0))  # Negative: white paper went black
        self.run_app(
            '--frames', '3', '--script', 'new 0; ink 0; size 4; stroke 20,100 20,300; effect 8; undo; flip; save'
        )
        rows = self.picture()
        x, y = pic(20, 200)
        self.assertEqual(rows[y][x], WHITE)
        self.assertTrue(near(rows[y][W - 1 - x], BLACK, 30))
        self.run_app('--frames', '3', '--script', 'clear; save')
        self.assertTrue(all(c == WHITE for row in self.picture()[::20] for c in row[::20]))

    def test_effects_preview_the_picture_as_it_is_now(self):
        # Negative chosen once (then undone), effects opened again (Negative previewed on blank paper) and left, a
        # line drawn, effects opened and Negative applied: the line is in the result, not the old preview's sheet.
        script = 'new 0; effect 8; undo; effects; ink 0; size 4; stroke 20,100 20,300; effects; effect 8; save'
        self.run_app('--frames', '3', '--script', script)
        rows = self.picture()
        self.assertEqual(self.at(rows, 300, 200), (0, 0, 0))
        self.assertTrue(near(self.at(rows, 20, 200), WHITE, 40))  # the ink (34, 28, 28) turned over

    def test_colouring_pages_are_kept_at_once(self):
        self.run_app('--frames', '3', '--script', 'new 4')
        rows = self.picture()
        dark = sum(1 for row in rows for c in row if max(c) < 80)
        self.assertGreater(dark, 5000)  # the mandala's lines
        self.run_app('--frames', '3', '--script', 'new 5')
        self.assertEqual(len(self.drawings()), 2)
        # A blank sheet is written only when something is drawn on it.
        self.run_app('--frames', '3', '--script', 'new 0')
        self.assertEqual(len(self.drawings()), 2)

    def test_paint_on_a_photo(self):
        folder = self.data / 'album' / 'game'
        folder.mkdir(parents=True)
        (folder / 'album.ini').write_text('title=Game\n')
        # Both screens stacked: blue above, green below.
        write_png(folder / '20261201-101010.png', 64, 96, lambda x, y: (40, 90, 220) if y < 48 else (40, 200, 90))
        self.run_app('--frames', '10', '--script', 'photos', '--wait', '2', '--press', 'A')
        self.assertTrue(near(self.at(self.picture(), 248, 188), (40, 90, 220)))
        self.run_app('--frames', '10', '--script', 'photos', '--wait', '2', '--press', 'Y A')
        self.assertTrue(near(self.at(self.picture(), 248, 188), (40, 200, 90)))
        self.assertEqual(len(self.drawings()), 2)

    def test_save_to_album(self):
        self.run_app('--frames', '3', '--script', 'new 0; ink 7; fill 200,200; album')
        album = self.data / 'album' / 'paintbox'
        pngs = sorted(album.glob('*.png'))
        self.assertEqual(len(pngs), 1)
        self.assertEqual((album / 'album.ini').read_text(), 'title=Paintbox\n')
        thumb = pngs[0].with_name(pngs[0].stem + '.thumb.bmp').read_bytes()
        self.assertEqual(thumb[:2], b'BM')
        self.assertEqual(struct.unpack('<ii', thumb[18:26]), (160, -120))
        w, h, rows = read_png(pngs[0])
        self.assertEqual((w, h), (W, H))
        self.assertTrue(near(rows[240][320], (60, 184, 92)))
        # A press of A does the same, with confetti over both panels.
        self.run_app('--frames', '40', '--press', 'A', '--shot-step', '20', '--shot', str(self.root / 'confetti'))
        self.assertEqual(len(list(album.glob('*.png'))), 2)
        self.assertTrue((self.root / 'confetti-step-top.png').exists())

    def test_a_second_press_makes_no_second_copy(self):
        self.run_app(
            '--frames', '3', '--script', 'new 0; ink 7; fill 200,200', '--press', 'A', '--wait', '40', '--press', 'A'
        )
        self.assertEqual(len(list((self.data / 'album' / 'paintbox').glob('*.png'))), 1)

    def test_eraser_and_clear_bring_the_page_back(self):
        # `new 4` always draws the same mandala. Paint on it, erase: its lines are back, not a white band.
        page = 'new 4; '
        paint = 'tool brush; ink 4; size 3; stroke 60,200 440,200; '
        erase = 'tool eraser; size 4; stroke 40,200 460,200; save'
        self.run_app('--frames', '3', '--script', page + 'save')
        clean = self.picture()
        self.run_app('--frames', '3', '--script', page + paint + 'save')
        self.assertNotEqual(self.picture(), clean)
        self.run_app('--frames', '3', '--script', erase)  # after a restart
        self.assertEqual(self.picture(), clean)
        self.run_app('--frames', '3', '--script', page + paint + 'clear; save')
        self.assertEqual(self.picture(), clean)
        # The page turns with the picture, and back with undo.
        self.run_app('--frames', '3', '--script', page + 'flip; ' + paint + 'save')
        self.run_app('--frames', '3', '--script', erase)
        self.assertEqual(self.picture(), [list(reversed(row)) for row in clean])
        self.run_app('--frames', '3', '--script', page + 'flip; undo; ' + paint + erase)
        self.assertEqual(self.picture(), clean)

    @unittest.skipIf(os.geteuid() == 0, 'root writes anywhere')
    def test_a_drawing_that_cannot_be_saved_is_not_left(self):
        self.run_app('--frames', '3', '--script', 'new 0; ink 4; stroke 100,200 400,200; save')
        self.run_app('--frames', '3', '--script', 'new 4; save')
        current = self.state()['drawing']
        folder = self.data / 'drawings'
        folder.chmod(0o555)
        try:
            for keys in ('RIGHT A', 'LEFT A A'):  # the other drawing; New drawing and a sheet
                self.run_app('--frames', '3', '--script', 'ink 4; stroke 100,200 400,200; gallery', '--press', keys)
                self.assertEqual(self.state()['drawing'], current)
        finally:
            folder.chmod(0o755)
        self.run_app('--frames', '3', '--script', 'gallery', '--press', 'RIGHT A')
        self.assertNotEqual(self.state()['drawing'], current)  # the same keys do leave when it can be written

    def test_restart_and_sigterm(self):
        self.run_app('--frames', '3', '--script', 'new 0; tool spray; ink 9; sym 2; spray 200,200 300')
        first = self.state()
        self.assertEqual(first['tool'], '1')
        self.assertEqual(first['sym'], '2')
        self.run_app('--frames', '3')
        self.assertEqual(self.state()['drawing'], first['drawing'])
        before = self.picture()
        process = subprocess.Popen(
            [str(HOST), '--script', 'tool brush; ink 4; stroke 100,300 400,300'],
            env=self.env,
            cwd=self.temp.name,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL
        )
        time.sleep(1)
        process.send_signal(signal.SIGTERM)
        self.assertEqual(process.wait(timeout=10), 0)
        after = self.picture()
        self.assertNotEqual(before, after)
        self.assertTrue(near(self.at(after, 250, 300), RED))
        dump = self.run_app('--dump').stdout
        self.assertIn('open=' + first['drawing'], dump)

    def test_screenshots_light_dark_and_plus(self):
        self.run_app('--frames', '3', '--script', 'new 5; ink 4; fill 248,188; ink 12; stroke 30,30 200,60 400,40')
        for theme in ('light', 'dark'):
            self.env['RGDS_APPKIT_THEME'] = theme
            for name, script in (
                ('draw', 'tool shapes'), ('zoom', 'zoom 2'), ('menu', 'zoom 0; menu'), ('effects', 'effects'),
                ('gallery', 'gallery'), ('photos', 'photos'), ('papers', 'papers'), ('stamps', 'tool stamps')
            ):
                with self.subTest(theme=theme, screen=name):
                    shot = self.root / ('%s-%s' % (name, theme))
                    self.run_app('--frames', '40', '--script', script, '--shot', str(shot))
                    self.assert_shots(shot)
        self.env.update(RGDS_PANEL_WIDTH='1024', RGDS_PANEL_HEIGHT='768')
        self.run_app('--frames', '20', '--script', 'zoom 1', '--shot', str(self.root / 'plus'))
        self.assert_shots(self.root / 'plus', (1024, 768))

    def test_idle_cpu(self):
        self.run_app('--frames', '3', '--script', 'new 4; ink 12')
        before = resource.getrusage(resource.RUSAGE_CHILDREN)
        process = subprocess.Popen(
            [str(HOST)], env=self.env, cwd=self.temp.name, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL
        )
        time.sleep(6)
        self.assertIsNone(process.poll(), 'the app ended by itself')
        process.send_signal(signal.SIGTERM)
        self.assertEqual(process.wait(timeout=10), 0)
        after = resource.getrusage(resource.RUSAGE_CHILDREN)
        cpu = (after.ru_utime - before.ru_utime) + (after.ru_stime - before.ru_stime)
        # Start-up (fonts, SDL, the drawing) and the key hints fading after 3.5 s, then nothing: idle must not spin.
        self.assertLess(cpu, 1.5)


@unittest.skipUnless(shutil.which('zig') and shutil.which('sdl2-config'), 'zig is needed for the device build')
class PaintboxPackage(unittest.TestCase):
    def test_device_zip(self):
        build('device')
        with zipfile.ZipFile(ZIP) as archive:
            names = sorted(n for n in archive.namelist() if not n.startswith('paintbox/locales/'))
            self.assertEqual(names, ['paintbox/app.ini', 'paintbox/icon.png', 'paintbox/paintbox'])
            self.assertTrue((archive.getinfo('paintbox/paintbox').external_attr >> 16) & 0o111)
            self.assertEqual(archive.read('paintbox/paintbox')[:4], b'\x7fELF')
            self.assertIn('paintbox/locales/de-DE.tsv', archive.namelist())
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
                 str(Path(root) / 'paintbox')],
                cwd=ROOT,
                capture_output=True,
                text=True
            )
            self.assertEqual(check.returncode, 0, check.stdout)
            fields = dict(
                line.split('=', 1) for line in (Path(root) / 'paintbox/app.ini').read_text().splitlines() if '=' in line
            )
            self.assertEqual(fields['screens'], 'both')
            self.assertEqual(fields['name'], 'Paintbox')
            self.assertEqual(fields['category'], 'create')
            self.assertEqual(fields['rating'], 'PEGI 3')


if __name__ == '__main__':
    unittest.main()
