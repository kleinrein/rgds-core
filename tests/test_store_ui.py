"""The app store's launcher side (docs/STORE.md#on-the-handheld): Home's Store tile in the Sound toy's place,
the Kid profile switch, the Store page's rows and the cards for a missing or unverified list. The device helper is a
stand-in that writes a fixed status file, as runtime/app_store.py would."""
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
BINARY = ROOT / 'build/host/rgds-launcher'


def bmp(path, width, height, colour):
    """A plain 32-bit BMP, as the store's pictures arrive (cache/store/<id>/cover.bmp)."""
    pixels = bytes((colour[2], colour[1], colour[0], 255)) * (width * height)
    header = struct.pack('<2sIHHI', b'BM', 54 + len(pixels), 0, 0, 54)
    info = struct.pack('<IiiHHIIiiII', 40, width, -height, 1, 32, 0, len(pixels), 2835, 2835, 0, 0)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(header + info + pixels)
    return path


def store_status(pictures, feed='ok', updates=1):
    rows = [
        dict(
            id='calculator',
            name='Calculator',
            author='RG DS Core',
            license='MIT',
            size=1258291,
            version='1.0',
            installed='',
            action='install',
            kind='app',
            category='tools',
            network=0,
            screens='both',
            about='A tape you can scroll, the sum typeset large and a keypad that clicks under your thumb.'
        ),
        dict(
            id='radio',
            name='Internet radio',
            author='RG DS Core',
            license='GPL-3.0',
            size=3355443,
            version='1.2',
            installed='1.1',
            action='update',
            kind='app',
            category='watch-listen',
            network=1,
            screens='both',
            about='Stations from around the world.'
        ),
        dict(
            id='notes',
            name='Notes',
            author='someone',
            license='MIT',
            size=524288,
            version='0.4',
            installed='0.4',
            action='open',
            kind='listed',
            category='create',
            network=0,
            screens='top',
            about='Write with the stylus.'
        ),
    ]
    lines = ['state=ready', f'st_feed={feed}', f'st_updates={updates}']
    if feed in ('ok', 'cached', 'bundled'):
        lines += ['st_section=all', f'st_count={len(rows)}']
        for n, row in enumerate(rows):
            row = dict(
                row, cover=str(pictures / f'{row["id"]}-cover.bmp'), shot=str(pictures / f'{row["id"]}-shot.bmp')
            )
            lines += [f'st_{n}_{key}={value}' for key, value in row.items()]
    return '\n'.join(lines) + '\n'


@unittest.skipUnless(BINARY.exists(), 'Build host launcher first')
class StoreUiTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name).resolve()
        self.data = self.root / 'data'
        (self.data / 'device').mkdir(parents=True)
        (self.data / 'setup.ini').write_text('done=1\n')
        (self.data / 'ui.ini').write_text('home_layout=carousel\nbackground=plain\n')
        pictures = self.root / 'pictures'
        for name, colour in (('calculator', (230, 120, 40)), ('radio', (40, 120, 230)), ('notes', (60, 170, 90))):
            bmp(pictures / f'{name}-cover.bmp', 96, 96, colour)
            bmp(pictures / f'{name}-shot.bmp', 256, 192, colour)
        self.pictures = pictures
        self.set_status(store_status(pictures))
        self.env = dict(
            os.environ,
            SDL_VIDEODRIVER='dummy',
            SDL_AUDIODRIVER='dummy',
            PATH=str(self.root / 'bin') + os.pathsep + os.environ.get('PATH', '')
        )

    def set_status(self, content):
        """Every device job (store-browse, device.info, ...) writes this status, as the helper would."""
        (self.data / 'device/status.ini').write_text(content)
        helper = self.root / 'bin/python3'
        helper.parent.mkdir(exist_ok=True)
        helper.write_text(
            '#!' + sys.executable + '\nimport sys\nfrom pathlib import Path\n'
            'p=Path(sys.argv[sys.argv.index("--data")+1])/"device"\np.mkdir(parents=True,exist_ok=True)\n'
            '(p/"status.ini").write_text(' + repr(content) + ')\n'
        )
        helper.chmod(0o755)

    def kid(self, **fields):
        folder = self.data / 'profiles/p1'
        folder.mkdir(parents=True, exist_ok=True)
        values = dict(schema=1, name='Ola', picture=2, restricted=1, age=7)
        values.update(fields)
        (folder / 'profile.ini').write_text(''.join(f'{k}={v}\n' for k, v in values.items()))
        (folder / 'ui.ini').write_text('home_layout=carousel\n')
        (self.data / 'profiles/index.ini').write_text('schema=1\nowner_name=Andreas\n')
        (self.data / 'profiles/active').write_text('p1\n')

    def run_ui(self, events=(), home=7, seconds=3, screenshot=None):
        (self.root / 'state').write_text(f'1 0 0 ""\nhome {home}\n')
        (self.root / 'input').write_text(
            ''.join(f'{400 + i * 150} {e if " " in e else "key " + e}\n' for i, e in enumerate(events))
        )
        command = [
            str(BINARY), '--preview', '--data',
            str(self.data), '--state',
            str(self.root / 'state'), '--input-script',
            str(self.root / 'input'), '--until-idle', '--seconds',
            str(seconds), '--cache-report',
            str(self.root / 'report')
        ]
        if screenshot: command += ['--screenshot', str(screenshot)]
        result = subprocess.run(command, cwd=ROOT, env=self.env, capture_output=True, text=True, timeout=40)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        return json.loads((self.root / 'report').read_text())

    def test_the_store_tile_takes_the_sound_toys_place(self):
        report = self.run_ui()
        store = report['store']
        self.assertTrue(store['available'])
        self.assertGreaterEqual(store['tile'], 0)
        # saved as 7 (the toy's number): Home comes back on the Store tile, the last of the carousel
        self.assertEqual(report['home_selected'], store['tile'])
        self.assertEqual(report['home_tiles'], store['tile'] + 1)
        self.assertIn('7', (self.root / 'state').read_text().split('home ')[-1])
        self.assertEqual(store['updates'], 1)  # the badge's count

    def test_a_kid_profile_sees_the_store_only_when_the_owner_allows_it(self):
        self.kid()
        self.assertFalse(self.run_ui()['store']['available'])
        self.kid(store=1)
        report = self.run_ui()
        self.assertTrue(report['store']['available'])
        self.assertEqual(report['store']['max_age'], 7)
        self.kid(store=1, simple=1)  # a Little kid never has it
        self.assertFalse(self.run_ui()['store']['available'])

    def test_the_store_lists_install_update_and_open(self):
        report = self.run_ui(['a', 'Down', 'Down'])
        store = report['store']
        self.assertTrue(store['open'], report)
        # one list with an update waiting: Update all first, then the entries, grouped by category
        self.assertEqual(store['actions'], ['update-all', 'install', 'update', 'open'])
        self.assertEqual(store['focus'], 2)
        self.assertGreater(store['groups'], 1)
        report = self.run_ui(['a', ']', ']'])  # R jumps group to group: Updates, then the first category's top
        self.assertTrue(report['store']['open'])
        self.assertEqual(report['store']['rows'], 4)
        self.assertGreater(report['store']['focus'], 1)
        report = self.run_ui(['a', 'Escape'])
        self.assertFalse(report['store']['open'])
        self.assertEqual(report['home_selected'], report['store']['tile'])

    def test_an_unverified_list_shows_its_card_and_no_rows(self):
        self.set_status(store_status(self.pictures, feed='untrusted'))
        store = self.run_ui(['a'])['store']
        self.assertTrue(store['open'])
        self.assertEqual(store['feed'], 'untrusted')
        self.assertEqual(store['rows'], 0)
        self.set_status(store_status(self.pictures, feed='none', updates=0))
        store = self.run_ui(['a'])['store']
        self.assertEqual((store['feed'], store['rows']), ('none', 0))

    def test_the_sound_toy_note_shows_once(self):
        (self.data / 'ui.ini').write_text('home_layout=carousel\ntoy_moved=0\n')
        report = self.run_ui()
        self.assertIn('The Sound toy is on the Apps shelf now', [t['text'] for t in report['toasts']])
        self.assertIn('toy_moved=1', (self.data / 'ui.ini').read_text())
        report = self.run_ui()
        self.assertNotIn('The Sound toy is on the Apps shelf now', [t['text'] for t in report['toasts']])


if __name__ == '__main__':
    unittest.main()
