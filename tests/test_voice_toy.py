"""The sound toy: its voices under sanitizers (tests/voice_toy_test.cpp), and its screens in the preview launcher."""
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
BINARY = Path(os.environ.get('RGDS_TEST_LAUNCHER', ROOT / 'build/host/rgds-launcher'))


@unittest.skipUnless(shutil.which('clang++'), 'C++ compiler required')
class VoiceToyEngineTests(unittest.TestCase):
    def test_voices_curve_and_files(self):
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp) / 'voice_toy_test'
            build = subprocess.run(
                [
                    'clang++', '-std=c++17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all', '-I' + str(ROOT / 'src'),
                    str(ROOT / 'tests/voice_toy_test.cpp'), '-o',
                    str(binary)
                ],
                capture_output=True,
                text=True
            )
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([str(binary)], capture_output=True, text=True, timeout=120)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('voice toy: ok', run.stdout)


def keys(start, *names, gap=150):
    return ''.join(
        f'{start + i * gap} key {name}\n{start + i * gap + 30} key-up {name}\n' for i, name in enumerate(names)
    )


@unittest.skipUnless(BINARY.exists(), 'Build host launcher first')
class VoiceToyUITests(unittest.TestCase):
    def setUp(self):
        self.root = Path(tempfile.mkdtemp(prefix='rgvt'))
        self.addCleanup(shutil.rmtree, self.root, True)
        self.prefs = self.root / 'preferences.ini'
        self.prefs.write_text('schema=1\nmode=light\nfont=rounded\n')
        self.ui = self.root / 'ui.ini'
        self.ui.write_text('schema=1\nhome_layout=carousel\nbackground=plain\nshow_systems=1\n')
        self.data = self.root / 'data'

    def run_ui(self, script='', extra=(), seconds=2):
        (self.root / 'input.txt').write_text(script)
        result = subprocess.run(
            [
                str(BINARY), '--preview', '--data',
                str(self.data), '--preferences',
                str(self.prefs), '--state',
                str(self.root / 'state'), '--input-script',
                str(self.root / 'input.txt'), '--until-idle', '--seconds',
                str(seconds), '--cache-report',
                str(self.root / 'report.json'), *extra
            ],
            cwd=ROOT,
            env=dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy'),
            capture_output=True,
            text=True,
            timeout=60
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        return result

    def open_toy(self):
        """Home on Games, then the way a person gets to the toy: A opens the Systems step, Right moves to the Apps
        card (Sound toy is pinned first on its shelf), A opens the shelf, A opens the toy. Returns the script's keys;
        later keys start at TOY_READY."""
        (self.root / 'state').write_text('1 0 0 ""\nhome 1\n')
        return keys(400, 'a', 'right', 'a', 'a')

    TOY_READY = 1100

    def test_the_toy_is_on_the_apps_shelf_and_its_setting_hides_it(self):
        self.run_ui(self.open_toy() + keys(self.TOY_READY, 'b'))
        report = json.loads((self.root / 'report.json').read_text())
        self.assertEqual(report['shown_system'], 'apps')
        self.assertEqual(report['listed_systems'], 3)
        self.assertIn('builtin/sound-toy', (self.root / 'state').read_text())  # back on the shelf, on the toy
        self.ui.write_text(self.ui.read_text() + 'sound_toy=0\n')
        self.run_ui(self.open_toy() + keys(self.TOY_READY, 'b'))
        report = json.loads((self.root / 'report.json').read_text())
        # the Apps card is gone, and with it the toy
        self.assertEqual(report['listed_systems'], 2)
        self.assertNotEqual(report['shown_system'], 'apps')
        self.assertNotIn('sound-toy', (self.root / 'state').read_text())

    def test_recording_saves_a_sound_and_the_startup_sound_follows_it(self):
        # Open, record the preview's stand-in "hello" (it stops by itself after 1.55 s and plays), pick Robot, make
        # it the startup sound with Start (joystick button 7), then leave.
        t = self.TOY_READY
        script = self.open_toy() + keys(t + 400, 'x') + keys(t + 2800, 'right', 'right')
        script += f'{t + 3300} joy-down 7\n{t + 3330} joy-up 7\n' + keys(t + 3600, 'b')
        self.run_ui(script, seconds=6)
        folder = self.data / 'sound-toy'
        wav = (folder / 'slot-1.wav').read_bytes()
        self.assertEqual(wav[:4], b'RIFF')
        rate, = struct.unpack_from('<I', wav, 24)
        self.assertEqual(rate, 16000)
        self.assertGreater(len(wav), 44 + 16000)  # more than half a second of sound
        self.assertIn('voice=2', (folder / 'slot-1.ini').read_text())
        self.assertEqual((folder / 'startup.ini').read_text(), 'slot=1\n')
        startup = (folder / 'startup.wav').read_bytes()
        self.assertEqual(startup[:4], b'RIFF')
        self.assertGreater(len(startup), 44 + 16000)
        self.assertIn('builtin/sound-toy', (self.root / 'state').read_text())  # back on the Apps shelf, on the toy

    def test_clear_takes_the_drawing_then_twice_erases_the_sound(self):
        # Record, then draw a stroke across the pad (lower screen), then Y: the drawing goes, the sound stays.
        t = self.TOY_READY
        script = self.open_toy() + keys(t + 300, 'x')
        script += f'{t + 2200} tap 100 150\n{t + 2220} drag 300 120\n{t + 2240} drag 500 140\n{t + 2260} release\n'
        script += keys(t + 2600, 'y')
        self.run_ui(script, seconds=5)
        folder = self.data / 'sound-toy'
        self.assertTrue((folder / 'slot-1.wav').exists())
        bend = (folder / 'slot-1.ini').read_text().split('bend=')[1]
        self.assertEqual({float(v) for v in bend.split(',')}, {0.0})
        # Nothing drawn now: Y once only asks, Y again erases the sound.
        self.run_ui(self.open_toy() + keys(t + 400, 'y'), seconds=3)
        self.assertTrue((folder / 'slot-1.wav').exists())
        self.run_ui(self.open_toy() + keys(t + 400, 'y', 'y'), seconds=3)
        self.assertFalse((folder / 'slot-1.wav').exists())

    def test_right_walks_through_every_voice_onto_the_next_pages(self):
        t = self.TOY_READY
        script = self.open_toy() + keys(t + 300, 'x') + keys(t + 2200, *['right'] * 13)
        self.run_ui(script, seconds=6)
        self.assertIn('voice=13', (self.data / 'sound-toy/slot-1.ini').read_text())  # Megaphone, page three

    def test_the_column_has_its_apps_in_one_dock_row_and_walks_them(self):
        # The dock: PictoChat, Music, Album, Sound toy. Settings sits beside Recents above it.
        self.ui.write_text('schema=1\nhome_layout=vertical\nbackground=plain\nmusic_player=1\n')
        (self.root / 'state').write_text('1 0 0 ""\nhome 0\n')
        self.run_ui(keys(400, 'down'))  # Settings is on the right: down lands on the dock's last app
        self.assertIn('home 7', (self.root / 'state').read_text())
        self.run_ui(keys(400, 'left'))  # the Album, written as 10 (tile 6)
        self.assertIn('home 10', (self.root / 'state').read_text())
        (self.root / 'state').write_text('1 0 0 ""\nhome 4\n')
        self.run_ui(keys(400, 'up'))  # PictoChat, the first app, leads up to Recents
        self.assertIn('home 3', (self.root / 'state').read_text())


if __name__ == '__main__':
    unittest.main()
