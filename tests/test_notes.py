"""Notes (apps/notes): the host build run headless with the kit's scripts (--press, --tap, --top-tap, --touch-hold,
--frames, --shot): a note typed on the keyboard is saved in its own file and found again, checklists continue on Enter
and end on Enter in an empty item, Backspace takes an item's box away, a tap on the top panel ticks an item, an empty
note is never kept, a held row's Delete moves the note to trash/, SELECT pins it first, an unreadable file is kept,
SIGTERM saves while idle, shots in light and dark, and the device zip passing apps.py check/install."""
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

# The bottom panel while writing (apps/notes/src/main.cpp and the kit's keyboard, its keys from y 186).
CHECKLIST, TICK = '240,128', '414,128'
KEY = {'h': '315,298', 'i': '387,253', 'enter': '590,297', 'backspace': '592,206', 'delete': '102,390'}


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
        for name in ('RGDS_DATA', 'RGDS_PLAYER_DATA', 'RGDS_APPKIT_THEME', 'RGDS_APPKIT_LANGUAGE'):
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

    def notes(self):
        """The notes as --dump lists them, in the list's order: [{id, pinned, title, text}]."""
        out, found = self.run_app('--dump').stdout, []
        for line in out.splitlines():
            if line.startswith('note '):
                words = line.split(' ', 4)
                found.append({'id': words[1], 'pinned': words[2] == 'pinned=1', 'title': words[4][6:]})
            elif line.startswith('  text: '):
                found[-1]['text'] = line[8:].replace('\\n', '\n')
        return found

    def write(self, *keys):
        """Taps on the writing toolbar and keyboard."""
        out = []
        for k in keys:
            out += ['--tap', CHECKLIST if k == 'checklist' else KEY[k]]
        return out

    def seed(self, name, text, pinned=0, modified=1000):
        (self.data / 'notes').mkdir(parents=True, exist_ok=True)
        (self.data / 'notes' /
         (name + '.txt')).write_text('rgds-note 1\ncreated 1\nmodified %d\npinned %d\n\n%s' % (modified, pinned, text))

    def test_a_typed_checklist_is_saved_and_found_again(self):
        # Y: a new note; Checklist on, "hi", Enter (a new item), "h", Enter, Enter in the empty item (the list ends), "h"
        self.run_app(
            '--frames', '3', '--press', 'Y', *self.write('checklist', 'h', 'i', 'enter', 'h', 'enter', 'enter', 'h'),
            '--press', 'START'
        )
        notes = self.notes()
        self.assertEqual(len(notes), 1)
        self.assertEqual(notes[0]['text'], '[ ] hi\n[ ] h\nh')
        self.assertEqual(notes[0]['title'], 'hi')
        files = list((self.data / 'notes').glob('*.txt'))
        self.assertEqual(len(files), 1)
        self.assertTrue(files[0].read_text().startswith('rgds-note 1\n'))
        # Found again after a restart, and selected.
        self.assertIn('selected=' + files[0].stem, (self.data / 'state.ini').read_text())

    def test_backspace_at_an_items_start_takes_its_box_away(self):
        self.run_app(
            '--frames', '3', '--press', 'Y', *self.write('checklist', 'h', 'backspace', 'backspace', 'h'), '--press',
            'START'
        )
        self.assertEqual([n['text'] for n in self.notes()], ['h'])

    def test_an_empty_note_is_never_kept(self):
        self.run_app('--frames', '3', '--press', 'Y', '--press', 'START', '--press', 'Y', '--press', 'B')
        self.assertEqual(self.notes(), [])
        self.assertEqual(list((self.data / 'notes').glob('*.txt')) if (self.data / 'notes').exists() else [], [])

    def test_a_tap_on_the_top_panel_ticks_an_item(self):
        self.seed('n1', 'Shopping\n[ ] Milk\n[x] Bread\n')
        # The first item's box: left of the text, on the row under the title (56 + 42 + 10 + 15).
        self.run_app('--frames', '3', '--top-tap', '55,123')
        self.assertEqual(self.notes()[0]['text'], 'Shopping\n[x] Milk\n[x] Bread\n')
        self.run_app('--frames', '3', '--top-tap', '55,153')
        self.assertEqual(self.notes()[0]['text'], 'Shopping\n[x] Milk\n[ ] Bread\n')

    def test_select_pins_a_note_first(self):
        self.seed('n1', 'Newer', modified=2000)
        self.seed('n2', 'Older', modified=1000)
        self.run_app('--frames', '3', '--press', 'DOWN SELECT')
        notes = self.notes()
        self.assertEqual([(n['title'], n['pinned']) for n in notes], [('Older', True), ('Newer', False)])

    def test_hold_and_delete_moves_the_note_to_trash(self):
        self.seed('n1', 'Keep', modified=2000)
        self.seed('n2', 'Throw away', modified=1000)
        # The second row (76 + 64 + 32), held; then the sheet's Delete.
        self.run_app('--frames', '3', '--touch-hold', '300,172,40', '--wait', '5', '--tap', '320,264')
        self.assertEqual([n['title'] for n in self.notes()], ['Keep'])
        trashed = list((self.data / 'trash').glob('n2-*.txt'))
        self.assertEqual(len(trashed), 1)
        self.assertIn('Throw away', trashed[0].read_text())

    def test_l_moves_the_caret_out_of_a_checklist_item(self):
        self.seed('n1', 'Title\n[ ] Milk')
        # A: the caret at the end; four L reach the item's text start, the fifth leaves the item for the title's end.
        self.run_app('--frames', '3', '--press', 'A L L L L L', *self.write('h'), '--press', 'START')
        self.assertEqual(self.notes()[0]['text'], 'Titleh\n[ ] Milk')

    def test_home_on_a_new_empty_note_keeps_nothing(self):
        # --frames ends the way Home does: save, then quit, with the empty note still open.
        self.run_app('--frames', '3', '--press', 'Y')
        self.assertEqual(self.notes(), [])
        self.assertEqual(list((self.data / 'notes').iterdir()) if (self.data / 'notes').exists() else [], [])

    def test_a_ticked_empty_item_is_kept(self):
        self.run_app(
            '--frames', '3', '--press', 'Y', *self.write('checklist'), '--top-tap', '55,71', '--press', 'START'
        )
        self.assertEqual([n['text'] for n in self.notes()], ['[x] '])

    def test_delete_right_after_an_edit_trashes_the_edit_and_leaves_no_copy_behind(self):
        self.seed('n1', 'Keep', modified=2000)
        self.seed('n2', 'Old', modified=1000)
        (self.data / 'notes/n2.txt.bak').write_text('an older copy')
        # Open the second note, type "h", Done (it is now the newest, the first row), then at once hold it and Delete.
        self.run_app(
            '--frames', '3', '--press', 'DOWN A', *self.write('h'), '--press', 'START', '--touch-hold', '300,108,40',
            '--wait', '5', '--tap', '320,264'
        )
        self.assertEqual([n['title'] for n in self.notes()], ['Keep'])
        trashed = list((self.data / 'trash').glob('n2-*.txt'))
        self.assertEqual(len(trashed), 1)
        self.assertTrue(trashed[0].read_text().endswith('Oldh'))
        self.assertFalse((self.data / 'notes/n2.txt.bak').exists())

    def test_done_keeps_the_page_where_it_was(self):
        self.seed('n1', 'Long\n' + '\n'.join('line %d' % i for i in range(40)))
        before, after = self.root / 'before', self.root / 'after'
        self.run_app('--frames', '3', '--shot', str(before))
        self.run_app('--frames', '3', '--press', 'A', *self.write('h'), '--press', 'START', '--shot', str(after))
        _, _, top = read_png(str(before) + '-top.png')
        _, _, end = read_png(str(after) + '-top.png')
        # The title's rows (y 56-98) show other text now: the page still shows the end, where the caret was.
        self.assertNotEqual([r[40:300] for r in top[60:96]], [r[40:300] for r in end[60:96]])

    def test_unreadable_note_file_is_kept(self):
        (self.data / 'notes').mkdir(parents=True)
        (self.data / 'notes/n9.txt').write_bytes(b'not a\x00note')
        self.seed('n1', 'Fine')
        self.run_app('--frames', '3')
        self.assertEqual([n['title'] for n in self.notes()], ['Fine'])
        self.assertEqual((self.data / 'notes/n9.txt.bad').read_bytes(), b'not a\x00note')

    def test_a_note_with_only_its_previous_copy_is_read_from_it(self):
        # A power cut between write_durably's two renames: no n1.txt, only n1.txt.bak (and the unfinished .tmp).
        self.seed('n1', 'Saved before')
        (self.data / 'notes/n1.txt').rename(self.data / 'notes/n1.txt.bak')
        (self.data / 'notes/n1.txt.tmp').write_text('rgds-note 1\ncreated 1\nmodi')
        self.assertEqual([n['title'] for n in self.notes()], ['Saved before'])
        self.run_app('--frames', '3')
        self.assertIn('Saved before', (self.data / 'notes/n1.txt').read_text())

    def test_an_empty_note_file_is_read_from_its_previous_copy(self):
        self.seed('n1', 'Older text')
        (self.data / 'notes/n1.txt').rename(self.data / 'notes/n1.txt.bak')
        (self.data / 'notes/n1.txt').write_text('')
        self.run_app('--frames', '3')
        self.assertEqual([n['title'] for n in self.notes()], ['Older text'])
        self.assertFalse(list((self.data / 'notes').glob('*.bad')))

    def test_clearing_a_note_by_hand_puts_it_in_the_trash(self):
        self.seed('n1', 'hi')
        # A: the caret at the end; Backspace twice, then Done with nothing left.
        self.run_app('--frames', '3', '--press', 'A', *self.write('backspace', 'backspace'), '--press', 'START')
        self.assertEqual(self.notes(), [])
        trashed = list((self.data / 'trash').glob('n1-*.txt'))
        self.assertEqual(len(trashed), 1)
        self.assertTrue(trashed[0].read_text().endswith('hi'))

    def test_home_on_a_cleared_note_keeps_its_last_text(self):
        self.seed('n1', 'hi')
        # --frames ends the way Home does: the note is still open, and empty.
        self.run_app('--frames', '3', '--press', 'A', *self.write('backspace', 'backspace'))
        self.assertEqual([n['text'] for n in self.notes()], ['hi'])

    def test_typed_text_from_notes_1_0_pages_becomes_notes(self):
        pages = self.data / 'pages'
        pages.mkdir(parents=True)
        (pages / '3.txt').write_text(
            'notes-page 1\npaper lined\nt 0 120 400 Second line\ns p 0 10,10,45 2,2,45\n'
            't 1 120 240 Shopping\\nMilk \\\\ bread\n'
        )
        (pages / '4.txt').write_text('notes-page 1\npaper plain\ns p 0 10,10,45 2,2,45\n')
        self.run_app('--frames', '3')
        self.assertEqual([n['text'] for n in self.notes()], ['Shopping\nMilk \\ bread\nSecond line'])
        self.assertFalse(pages.exists())
        self.assertTrue((self.data / 'pages-1.0/4.txt').exists())
        self.run_app('--frames', '3')
        self.assertEqual(len(self.notes()), 1)

    def test_sigterm_saves_while_idle(self):
        self.seed('n1', 'Idle')
        env = dict(self.env)
        process = subprocess.Popen([str(HOST)], env=env, cwd=self.temp.name)
        try:
            time.sleep(1.5)
            # Idle: the app sleeps (a few kit wake-ups a second at most).
            usage = subprocess.check_output(['ps', '-o', 'cputime=', '-p', str(process.pid)], text=True).strip()
            time.sleep(2)
            later = subprocess.check_output(['ps', '-o', 'cputime=', '-p', str(process.pid)], text=True).strip()
            seconds = lambda s: sum(float(part) * 60**i for i, part in enumerate(reversed(s.split(':'))))
            self.assertLess(seconds(later) - seconds(usage), .2, (usage, later))
            process.send_signal(signal.SIGTERM)
            self.assertEqual(process.wait(timeout=10), 0)
        finally:
            if process.poll() is None: process.kill()
        self.assertIn('selected=n1', (self.data / 'state.ini').read_text())

    def test_sigterm_keeps_an_edit(self):
        self.seed('n1', 'Idle')
        # Writing when the signal comes: the edit is in the note's file after it, not lost with the process.
        # (scripted input runs only with --frames: a count far past the 1.5 s keeps it running until the signal)
        process = subprocess.Popen(
            [str(HOST), '--frames', '1000000', '--press', 'A', *self.write('h')],
            env=dict(self.env),
            cwd=self.temp.name
        )
        try:
            time.sleep(1.5)
            (self.data / 'state.ini').unlink(missing_ok=True)
            process.send_signal(signal.SIGTERM)
            self.assertEqual(process.wait(timeout=10), 0)
        finally:
            if process.poll() is None: process.kill()
        self.assertTrue((self.data / 'state.ini').exists())
        self.assertEqual([n['text'] for n in self.notes()], ['Idleh'])

    def test_self_test(self):
        self.assertEqual(self.run_app('--self-test').stdout, '0 failed\n')  # dates by language, text files

    def test_a_text_file_from_a_computer_becomes_a_note(self):
        folder = self.data / 'notes'
        folder.mkdir(parents=True)
        (folder / 'shop.txt').write_bytes(b'\xef\xbb\xbfShop\r\n[ ] Milk\r\n')
        (folder / '._shop.txt').write_bytes(b'\x00\x05\x16\x07')
        self.run_app('--frames', '3')
        self.assertEqual([(n['id'], n['text']) for n in self.notes()], [('shop', 'Shop\n[ ] Milk\n')])
        self.assertTrue((folder / 'shop.txt').read_text().startswith('rgds-note 1\n'))
        self.assertEqual((folder / 'shop.txt.bak').read_bytes(), b'\xef\xbb\xbfShop\r\n[ ] Milk\r\n')
        self.assertTrue((folder / '._shop.txt').exists())
        self.assertFalse(list(folder.glob('*.bad')))

    def test_ticking_by_the_toolbar_and_by_the_pad(self):
        self.seed('n1', 'Shopping\n[ ] Milk\n[ ] Bread')
        # The caret is in the last item: L3 ticks it, L2 goes a line up, the Tick button ticks that one.
        self.run_app('--frames', '3', '--press', 'A L3 L2', '--tap', TICK, '--press', 'START')
        self.assertEqual(self.notes()[0]['text'], 'Shopping\n[x] Milk\n[x] Bread')
        self.run_app(
            '--frames', '3', '--press', 'A R3 L2 L2 L3', '--tap', TICK, '--press', 'START'
        )  # none on the title
        self.assertEqual(self.notes()[0]['text'], 'Shopping\n[x] Milk\n[ ] Bread')

    def test_delete_at_a_lines_end_takes_the_next_items_box(self):
        self.seed('n1', 'Title\n[ ] Milk')
        self.run_app('--frames', '3', '--press', 'A L L L L L', *self.write('delete'), '--press', 'START')
        self.assertEqual(self.notes()[0]['text'], 'TitleMilk')

    def test_undo_brings_a_deleted_note_back(self):
        self.seed('n1', 'Keep', modified=2000)
        self.seed('n2', 'Back again', pinned=1, modified=1000)
        for undo in (['--press', 'B'], ['--tap', '452,396']):
            with self.subTest(undo=undo[0]):
                self.run_app('--frames', '3', '--press', 'X DOWN A', '--wait', '5', *undo)
                self.assertEqual(
                    [(n['title'], n['pinned']) for n in self.notes()], [('Back again', True), ('Keep', False)]
                )
                self.assertEqual(list((self.data / 'trash').iterdir()), [])

    @unittest.skipIf(os.geteuid() == 0, 'root writes everywhere')
    def test_a_failed_save_is_said_and_tried_again(self):
        self.seed('n1', 'Idle')
        folder, still, said = self.data / 'notes', self.root / 'still', self.root / 'said'
        self.run_app('--frames', '3', '--press', 'A', *self.write('h'), '--wait', '300', '--shot', str(still))
        folder.chmod(0o500)
        process = None
        try:
            self.run_app('--frames', '3', '--press', 'A', *self.write('h'), '--wait', '300', '--shot', str(said))
            # The toast: over the keys, which are else the same picture.
            self.assertNotEqual(
                (self.root / 'still-bottom.png').read_bytes(), (self.root / 'said-bottom.png').read_bytes()
            )
            self.assertEqual(self.notes()[0]['text'], 'Idleh')
            process = subprocess.Popen(
                [str(HOST), '--frames', '10000000', '--press', 'A', *self.write('i')], env=self.env, cwd=self.temp.name
            )
            time.sleep(5)
            self.assertEqual(self.notes()[0]['text'], 'Idleh')
            folder.chmod(0o700)  # room again: written by itself, the app still open
            end = time.time() + 60
            while time.time() < end and self.notes()[0]['text'] != 'Idlehi':
                time.sleep(.5)
            self.assertIsNone(process.poll())
            self.assertEqual(self.notes()[0]['text'], 'Idlehi')
        finally:
            folder.chmod(0o700)
            if process:
                process.kill()
                process.wait()

    def test_shots_light_and_dark(self):
        self.seed('n1', 'Shopping\n[ ] Milk\n')
        for theme in ('light', 'dark'):
            for script in ([], ['--press', 'A']):
                with self.subTest(theme=theme, writing=bool(script)):
                    shot = self.root / theme
                    self.run_app('--frames', '4', *script, '--shot', str(shot), theme=theme)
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
            'author=RG DS Core', 'version=1.1.1'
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
