"""The in-game Graphics page of a 3DS game: the Internal resolution row, driven by script on the host launcher."""
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BINARY = ROOT / 'build/host/rgds-launcher'
sys.path.insert(0, str(ROOT / 'runtime'))
from library import game_key, read_fields


@unittest.skipUnless(BINARY.exists(), 'Host launcher required')
class PlayGraphicsUiTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name)
        self.data = self.root / 'data'
        self.data.mkdir()
        (self.data / 'ui.ini').write_text('schema=1\nlayout=1\nanimations=0\nbackground=plain\n')
        # Rewind on (off by default since 2026-12-07): the full game menu the key paths count. ui.ini is read beside
        # --preferences.
        (self.root / 'ui.ini').write_text('schema=1\nrewind=1\n')
        self.rom = self.root / 'mk7.cci'
        self.rom.write_bytes(b'')
        self.state = self.root / 'state'
        self.state.write_text('1 0 0 ""\n')

    def tearDown(self):
        self.temp.cleanup()

    def run_menu(self, script):
        inputs = self.root / 'input'
        inputs.write_text(script)
        result = subprocess.run(
            [
                str(BINARY), '--preview', '--game-menu', '--game-core', 'rgds-play', '--game-rom',
                str(self.rom), '--game-system', '3ds', '--data',
                str(self.data), '--preferences',
                str(self.root / 'prefs.ini'), '--state',
                str(self.state), '--input-script',
                str(inputs), '--screenshot',
                str(self.root / 'screen.bmp'), '--seconds', '4'
            ],
            cwd=ROOT,
            env=dict(os.environ, SDL_VIDEODRIVER='dummy'),
            capture_output=True,
            text=True,
            timeout=20
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        return result.stdout

    def play_ini(self):
        return read_fields(self.data / 'library' / game_key(self.rom) / 'play.ini')

    def test_internal_resolution_choices(self):
        # Enter Graphics and open the 3DS resolution picker. Each new menu
        # starts on the previous saved choice. Return to 1x with eight upward steps.
        for value in ('1.25', '1.5', '1.75', '2', '2.25', '2.5', '2.75', '3', None):
            with self.subTest(scale=value):
                self.run_menu(
                    '200 key Down\n400 key Right\n600 key Right\n800 key A\n'
                    '1100 key Down\n1300 key Down\n1500 key Down\n1700 key Down\n1900 key A\n' + (
                        '2200 key Down\n2400 key A\n' if value else
                        '2050 key Up\n2200 key Up\n2350 key Up\n2500 key Up\n2650 key Up\n2800 key Up\n2950 key Up\n3100 key Up\n3250 key A\n'
                    )
                )
                self.assertEqual(self.play_ini().get('scale'), value)
