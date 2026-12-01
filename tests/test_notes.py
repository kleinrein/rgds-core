"""Notes (apps/notes): the host build run headless with the kit's scripts (--drag, --press, --tap, --frames, --shot):
a stroke written in the magnified window lands on the page above, pages turn across the hinge and a new one is made
past the last, undo/redo, the eraser, a typed text block, everything saved in page files and found again after a
restart, a page exported as a PNG, the page sheet's new/delete, SIGTERM saving while idle, shots in light and dark,
and the device zip passing apps.py check/install."""
import os
from pathlib import Path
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
HOST = ROOT / 'build/apps/host/notes/notes'
ZIP = ROOT / 'build/apps/notes.zip'

# The layout the app draws (apps/notes/src/main.cpp).
TOP_K = 544 / 1600  # page units to top-panel layout units
PAGE_X, PAGE_Y = 16, 12
TOOLS_Y = 442
TOOL_X = {'pen': 37, 'marker': 88, 'eraser': 139, 'text': 190}


def build(target):
    subprocess.run(
        [sys.executable, str(ROOT / 'tools/build_apps.py'), target, '--app', 'notes'],
        cwd=ROOT,
        check=True,
        capture_output=True,
        text=True
    )


def read_png(path):
    """(width, height, rows of (r, g, b)) for an 8-bit RGB or RGBA PNG, any filter."""
    data = Path(path).read_bytes()
    assert data[:8] == b'\x89PNG\r\n\x1a\n'
    at, idat, width, height, channels = 8, b'', 0, 0, 3
    while at < len(data):
        length, kind = struct.unpack('>I4s', data[at:at + 8])
        body = data[at + 8:at + 8 + length]
        if kind == b'IHDR':
            width, height, depth, colour = struct.unpack('>IIBB', body[:10])
            assert depth == 8
            channels = 4 if colour == 6 else 3
        elif kind == b'IDAT':
            idat += body
        at += 12 + length
    raw = zlib.decompress(idat)
    stride = width * channels
    rows, previous = [], bytearray(stride)
    for y in range(height):
        kind = raw[y * (stride + 1)]
        line = bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for i in range(stride):
            a = line[i - channels] if i >= channels else 0
            b = previous[i]
            c = previous[i - channels] if i >= channels else 0
            if kind == 1: line[i] = (line[i] + a) & 255
            elif kind == 2: line[i] = (line[i] + b) & 255
            elif kind == 3: line[i] = (line[i] + (a + b) // 2) & 255
            elif kind == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[i] = (line[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        rows.append([tuple(line[x * channels:x * channels + 3]) for x in range(width)])
        previous = line
    return width, height, rows


def dark_pixels(rows, x0, y0, x1, y1, level=110):
    """How many pixels in the box are ink-dark (light theme paper is near white)."""
    count = 0
    for y in range(max(0, y0), min(len(rows), y1)):
        for x in range(max(0, x0), min(len(rows[0]), x1)):
            if sum(rows[y][x]) / 3 < level: count += 1
    return count


@unittest.skipUnless(shutil.which('sdl2-config'), 'SDL2 headers are needed for the host build')
class NotesApp(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        build('host')

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name)
        self.data = self.root / 'data'
        self.env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', RGDS_APP_DATA=str(self.data))
        for name in ('RGDS_DATA', 'RGDS_APPKIT_THEME', 'RGDS_APPKIT_LANGUAGE'):
            self.env.pop(name, None)

    def tearDown(self):
        self.temp.cleanup()

    def run_app(self, *args, theme=None, timeout=60):
        env = dict(self.env)
        if theme: env['RGDS_APPKIT_THEME'] = theme
        result = subprocess.run(
            [str(HOST), *args], env=env, capture_output=True, text=True, timeout=timeout, cwd=self.temp.name
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        return result

    def dump(self):
        out = self.run_app('--dump').stdout
        info = {'pages': [], 'texts': [], 'strokes': []}
        for line in out.splitlines():
            if line.startswith('pages: '): info['count'] = int(line.split()[1])
            elif line.startswith('current: '): info['current'] = int(line.split()[1])
            elif line.startswith('page '):
                words = line.split()
                fields = dict(word.split('=') for word in words[4:])
                info['pages'].append({'id': words[2], 'paper': words[3], **{k: int(v) for k, v in fields.items()}})
            elif line.startswith('  text: '):
                info['texts'].append(line[8:])
            elif line.startswith('  stroke '):
                info['strokes'].append(line.split()[1:])
        return info

    def stroke_box(self, stroke):
        box = [word for word in stroke if word.startswith('box=')][0][4:]
        (x0, y0), (x1, y1) = (tuple(int(v) for v in corner.split(',')) for corner in box.split('-'))
        return x0, y0, x1, y1

    def test_stroke_lands_on_the_page_and_survives_a_restart(self):
        # A stroke across the magnified window on the bottom panel...
        self.run_app('--frames', '3', '--drag', '100,200,360,250,14', '--shot', str(self.root / 'one'))
        info = self.dump()
        self.assertEqual(info['count'], 1)
        self.assertEqual(info['pages'][0]['strokes'], 1)
        self.assertGreaterEqual(info['pages'][0]['points'], 10)
        x0, y0, x1, y1 = self.stroke_box(info['strokes'][0])
        # ...lands at half the finger's size on the page (the window is magnified twice).
        self.assertAlmostEqual(x1 - x0, 130, delta=14)
        self.assertAlmostEqual(y1 - y0, 25, delta=14)
        # The top panel shows it small, where the page has it.
        _, _, rows = read_png(self.root / 'one-top.png')
        box = [
            int(PAGE_X + x0 * TOP_K) - 2,
            int(PAGE_Y + y0 * TOP_K) - 2,
            int(PAGE_X + x1 * TOP_K) + 3,
            int(PAGE_Y + y1 * TOP_K) + 3
        ]
        self.assertGreater(dark_pixels(rows, *box), 20)
        self.assertEqual(dark_pixels(rows, 300, 250, 540, 400), 0)  # and nowhere else on the page
        # The page has its own small file; the state is a few lines.
        page_file = self.data / 'pages' / (info['pages'][0]['id'] + '.txt')
        self.assertTrue(page_file.read_text().startswith('notes-page 1\npaper lined\ns p 0 '))
        self.assertLess(len((self.data / 'state.ini').read_text()), 400)

        # R past the last page makes a new one and turns to it; L turns back.
        self.run_app('--frames', '3', '--press', 'R', '--wait', '40')
        info = self.dump()
        self.assertEqual((info['count'], info['current']), (2, 2))
        self.assertEqual(info['pages'][1]['strokes'], 0)
        # An empty last page does not make another.
        self.run_app('--frames', '3', '--press', 'R', '--wait', '40')
        self.assertEqual(self.dump()['count'], 2)
        self.run_app('--frames', '3', '--press', 'L', '--wait', '40')
        self.assertEqual(self.dump()['current'], 1)

        # A restart finds the stroke again, drawn in the same place.
        self.run_app('--frames', '2', '--shot', str(self.root / 'two'))
        again = self.dump()
        self.assertEqual(again['strokes'][0], info['strokes'][0])
        _, _, rows = read_png(self.root / 'two-top.png')
        self.assertGreater(dark_pixels(rows, *box), 20)

    def test_flip_is_one_motion_across_the_hinge(self):
        self.run_app('--frames', '3', '--drag', '100,200,300,240,10')
        # Half way through the turn the new page is on its way up from the bottom panel...
        self.run_app(
            '--frames', '3', '--press', 'R', '--wait', '40', '--shot-step', '14', '--shot', str(self.root / 'flip')
        )
        _, _, bottom = read_png(self.root / 'flip-step-bottom.png')
        _, _, top = read_png(self.root / 'flip-step-top.png')
        paper = (255, 253, 247)
        self.assertGreater(sum(row.count(paper) for row in bottom[:200]), 10000)  # the page, on the lower panel
        # ...while the old page has slid up, off the top: its lower part is the panel's ground already.
        self.assertLess(sum(row[:560].count(paper) for row in top[380:420]), 4000)
        # And at the end it is in place on the top panel, the bottom back to the writing window.
        _, _, top = read_png(self.root / 'flip-top.png')
        self.assertGreater(sum(row.count(paper) for row in top[200:400]), 100000)

    def test_undo_redo_and_eraser(self):
        self.run_app('--frames', '3', '--drag', '100,150,260,170,8', '--drag', '100,250,260,270,8', '--press', 'B')
        self.assertEqual(self.dump()['pages'][0]['strokes'], 1)
        self.run_app('--frames', '3', '--drag', '100,320,200,330,8', '--press', 'B', '--press', 'X')
        self.assertEqual(self.dump()['pages'][0]['strokes'], 2)
        # The eraser takes the strokes it touches, as one undoable step.
        eraser = '%d,%d' % (TOOL_X['eraser'], TOOLS_Y)
        self.run_app('--frames', '3', '--tap', eraser, '--drag', '180,100,180,360,12', '--press', 'B')
        self.assertEqual(self.dump()['pages'][0]['strokes'], 2)
        self.run_app('--frames', '3', '--tap', eraser, '--drag', '180,100,180,360,12')
        self.assertEqual(self.dump()['pages'][0]['strokes'], 0)

    def test_marker_and_colours(self):
        self.run_app(
            '--frames', '3', '--tap', '%d,%d' % (TOOL_X['marker'], TOOLS_Y), '--tap', '336,442', '--drag',
            '100,200,250,200,8'
        )
        info = self.dump()
        self.assertEqual(info['strokes'][0][:2], ['m', 'colour=2'])

    def test_typed_text_block(self):
        # SELECT opens the kit's keyboard on the bottom panel; A types the focused key, START is Done.
        self.run_app(
            '--frames', '3', '--press', 'SELECT', '--press', 'A', '--press', 'RIGHT', '--press', 'A', '--shot-step',
            '6', '--shot', str(self.root / 'typing'), '--press', 'START'
        )
        info = self.dump()
        self.assertEqual(info['pages'][0]['texts'], 1)
        self.assertEqual(len(info['texts'][0]), 2)
        typed = info['texts'][0]
        # Typing, closed mid-word, is still kept.
        self.run_app('--frames', '3', '--press', 'SELECT', '--press', 'A')
        info = self.dump()
        self.assertEqual(info['pages'][0]['texts'], 2)
        self.assertIn(typed, info['texts'])
        # B on the keyboard keeps what was typed too (B is Undo everywhere else in Notes; Undo takes it back). The
        # window came back on the second block's line, so SELECT reopens that block and types at its end.
        second = [text for text in info['texts'] if text != typed][0]
        self.run_app('--frames', '3', '--press', 'SELECT', '--press', 'A', '--press', 'B')
        info = self.dump()
        self.assertEqual(info['pages'][0]['texts'], 2)
        self.assertIn(second + second[-1], info['texts'])
        # Undo (B again, the keys away) takes that edit back in one step.
        self.run_app('--frames', '3', '--press', 'SELECT', '--press', 'A', '--press', 'B', '--press', 'B')
        self.assertIn(second + second[-1], self.dump()['texts'])

    def test_typed_text_wraps_at_the_page_edge(self):
        # 90 letters in one word: the line breaks before the page's right edge instead of running off it.
        self.run_app('--frames', '3', '--press', 'SELECT', '--press', ' '.join(['A'] * 90), '--press', 'START')
        text = self.dump()['texts'][0]
        lines = text.split('\\n')
        self.assertGreater(len(lines), 1)
        self.assertEqual(sum(len(line) for line in lines), 90)
        self.assertLess(max(len(line) for line in lines), 60)

    def test_select_reopens_the_block_on_its_line(self):
        # Done moves the window to the next line; Up goes back to the typed one and SELECT reopens that block
        # (typing at its end) instead of starting another over it.
        self.run_app('--frames', '3', '--press', 'SELECT', '--press', 'A A', '--press', 'START', '--wait', '20')
        self.run_app(
            '--frames', '3', '--press', 'UP', '--wait', '20', '--press', 'SELECT', '--press', 'A', '--press', 'START'
        )
        info = self.dump()
        self.assertEqual(info['pages'][0]['texts'], 1)
        self.assertEqual(len(info['texts'][0]), 3)
        # On the next line SELECT starts a new block there.
        self.run_app('--frames', '3', '--press', 'SELECT', '--press', 'A', '--press', 'START')
        self.assertEqual(self.dump()['pages'][0]['texts'], 2)

    def test_closed_while_typing_keeps_the_window(self):
        self.run_app('--frames', '3', '--wait', '5')
        before = (self.data / 'state.ini').read_text()
        wy = [line for line in before.splitlines() if line.startswith('wy=')][0]
        # Closed with the keys up: the window saved is the writing one, not the short one above the keys.
        self.run_app('--frames', '3', '--press', 'SELECT', '--press', 'A')
        after = (self.data / 'state.ini').read_text()
        self.assertIn(wy, after.splitlines())

    def test_pad_picks_the_ink(self):
        # The page sheet's Ink item (down, down, right) steps through the four inks.
        self.run_app(
            '--frames', '3', '--press', 'START', '--press', 'DOWN', '--press', 'DOWN', '--press', 'RIGHT', '--press',
            'A', '--press', 'A', '--press', 'B', '--drag', '100,200,250,200,8'
        )
        self.assertEqual(self.dump()['strokes'][0][:2], ['p', 'colour=2'])

    def test_new_page_from_an_empty_page_makes_none(self):
        self.run_app('--frames', '3', '--press', 'START', '--press', 'A', '--wait', '40')
        self.assertEqual(self.dump()['count'], 1)
        self.run_app(
            '--frames', '3', '--drag', '100,200,300,240,10', '--press', 'START', '--press', 'A', '--wait', '40'
        )
        self.assertEqual(self.dump()['count'], 2)
        # Back on page 1, New page turns to the empty page after it rather than making another.
        self.run_app(
            '--frames', '3', '--press', 'L', '--wait', '40', '--press', 'START', '--press', 'A', '--wait', '40'
        )
        info = self.dump()
        self.assertEqual((info['count'], info['current']), (2, 2))

    def test_unreadable_page_file_is_kept(self):
        self.run_app('--frames', '3', '--drag', '100,200,300,240,10')
        self.run_app('--frames', '3', '--press', 'R', '--wait', '40', '--drag', '100,200,300,240,10')
        info = self.dump()
        bad = self.data / 'pages' / (info['pages'][0]['id'] + '.txt')
        bad.write_text('not a page\n')
        result = self.run_app('--frames', '3')
        self.assertIn('could not be read', result.stderr)
        self.assertEqual(self.dump()['count'], 1)
        self.assertFalse(bad.exists())
        self.assertEqual((self.data / 'pages' / (bad.name + '.bad')).read_text(), 'not a page\n')

    def test_export_png(self):
        self.run_app('--frames', '3', '--drag', '100,200,360,250,14')
        # START opens the page sheet; Export is the last item, across the bottom row (down three times).
        self.run_app(
            '--frames', '3', '--press', 'START', '--press', 'DOWN', '--press', 'DOWN', '--press', 'DOWN', '--press',
            'A', '--shot', str(self.root / 'sheet')
        )
        exports = sorted((self.data / 'exports').glob('notes-page-1-*.png'))
        self.assertEqual(len(exports), 1)
        width, height, rows = read_png(exports[0])
        self.assertEqual((width, height), (1600, 1200))
        self.assertGreater(dark_pixels(rows, 100, 0, 800, 400), 200)  # the stroke, full size
        self.assertEqual(rows[1150][1500], (255, 253, 247))  # light paper, whatever the theme
        self.assertLess(exports[0].stat().st_size, 400000)  # deflated, not stored

    def test_page_sheet_new_move_delete(self):
        self.run_app('--frames', '3', '--drag', '100,200,300,240,10')
        self.run_app('--frames', '3', '--press', 'START', '--press', 'A', '--wait', '40')  # New page
        info = self.dump()
        self.assertEqual((info['count'], info['current']), (2, 2))
        new_id = info['pages'][1]['id']
        # Move it earlier: it becomes page 1.
        self.run_app('--frames', '3', '--press', 'START', '--press', 'DOWN', '--press', 'A', '--press', 'B')
        info = self.dump()
        self.assertEqual((info['pages'][0]['id'], info['current']), (new_id, 1))
        # Delete needs a second press.
        self.run_app('--frames', '3', '--press', 'START', '--press', 'RIGHT', '--press', 'A', '--press', 'B')
        self.assertEqual(self.dump()['count'], 2)
        self.run_app('--frames', '3', '--press', 'START', '--press', 'RIGHT', '--press', 'A', '--press', 'A')
        info = self.dump()
        self.assertEqual(info['count'], 1)
        self.assertFalse((self.data / 'pages' / (new_id + '.txt')).exists())
        # Paper: lined, dotted, plain.
        self.run_app(
            '--frames', '3', '--press', 'START', '--press', 'DOWN', '--press', 'DOWN', '--press', 'A', '--press', 'B'
        )
        self.assertEqual(self.dump()['pages'][0]['paper'], 'dotted')

    def test_sigterm_saves_while_idle(self):
        self.run_app('--frames', '3', '--drag', '100,200,300,240,10')
        env = dict(self.env)
        process = subprocess.Popen([str(HOST)], env=env, cwd=self.temp.name)
        try:
            time.sleep(1.5)
            # Idle: the app sleeps (a few kit wake-ups a second at most).
            ticks = os.times()
            usage = subprocess.check_output(['ps', '-o', 'cputime=', '-p', str(process.pid)], text=True).strip()
            time.sleep(2)
            later = subprocess.check_output(['ps', '-o', 'cputime=', '-p', str(process.pid)], text=True).strip()
            seconds = lambda s: sum(float(part) * 60**i for i, part in enumerate(reversed(s.split(':'))))
            self.assertLess(seconds(later) - seconds(usage), .2, (usage, later, ticks))
            (self.data / 'state.ini').unlink()
            process.send_signal(signal.SIGTERM)
            self.assertEqual(process.wait(timeout=10), 0)
        finally:
            if process.poll() is None: process.kill()
        self.assertTrue((self.data / 'state.ini').exists())
        self.assertEqual(self.dump()['pages'][0]['strokes'], 1)

    def test_shots_light_and_dark(self):
        self.run_app('--frames', '3', '--drag', '100,200,360,250,14')
        for theme in ('light', 'dark'):
            with self.subTest(theme=theme):
                shot = self.root / theme
                self.run_app('--frames', '4', '--shot', str(shot), theme=theme)
                for side in ('top', 'bottom'):
                    width, height, _ = read_png('%s-%s.png' % (shot, side))
                    self.assertEqual((width, height), (640, 480))


@unittest.skipUnless(shutil.which('zig') and shutil.which('sdl2-config'), 'zig is needed for the device build')
class NotesPackage(unittest.TestCase):
    def test_device_zip(self):
        build('device')
        with zipfile.ZipFile(ZIP) as archive:
            # its translations (locales/<lang>.tsv) ride along; the rest is exactly the app
            names = sorted(n for n in archive.namelist() if not n.startswith('notes/locales/'))
            self.assertEqual(names, ['notes/app.ini', 'notes/icon.png', 'notes/notes'])
            self.assertTrue((archive.getinfo('notes/notes').external_attr >> 16) & 0o111)
            manifest = archive.read('notes/app.ini').decode()
        for line in (
            'name=Notes', 'exec=notes', 'screens=both', 'rating=PEGI 3', 'category=create', 'network=0',
            'author=RG DS Core', 'version=1.0.0'
        ):
            self.assertIn(line, manifest)
        with tempfile.TemporaryDirectory() as root:
            install = subprocess.run(
                [sys.executable, 'runtime/apps.py', 'install',
                 str(ZIP), '--root', root],
                cwd=ROOT,
                capture_output=True,
                text=True
            )
            self.assertEqual(install.returncode, 0, install.stdout + install.stderr)
            check = subprocess.run(
                [sys.executable, 'runtime/apps.py', 'check',
                 str(Path(root) / 'notes')],
                cwd=ROOT,
                capture_output=True,
                text=True
            )
            self.assertEqual(check.returncode, 0, check.stdout + check.stderr)


if __name__ == '__main__':
    unittest.main()
