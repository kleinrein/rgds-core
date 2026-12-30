"""The in-game Graphics page of a 3DS game: the 3D resolution row, driven by script on the host launcher."""
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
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

    def run_menu(self, script, rom=None, system='3ds'):
        inputs = self.root / 'input'
        inputs.write_text(script)
        result = subprocess.run(
            [
                str(BINARY), '--preview', '--game-menu', '--game-core', 'rgds-play', '--game-rom',
                str(rom or self.rom), '--game-system', system, '--data',
                str(self.data), '--preferences',
                str(self.root / 'prefs.ini'), '--state',
                str(self.state), '--input-script',
                str(inputs), '--screenshot',
                str(self.root / 'screen.bmp'), '--until-idle', '--seconds', '4'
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

    def test_switch_game_has_only_its_resolution(self):
        # No checkpoints and no rewind: Resume and Screenshot on top, Graphics below Screenshot.
        rom = self.root / 'Kart.nro'
        rom.write_bytes(b'')
        opened = '200 key Right\n400 key Down\n600 key A\n900 key A\n'
        self.run_menu(opened + '1200 key Down\n1400 key Down\n1600 key A\n', rom=rom, system='switch')
        chosen = read_fields(self.data / 'library' / game_key(rom) / 'switch.ini')
        self.assertEqual(chosen, {'size': '1280x720'})
        self.assertFalse((self.data / 'library' / game_key(rom) / 'play.ini').exists())

    def test_3d_resolution_choices(self):
        # Enter Graphics and open the 3DS resolution picker. Each new menu
        # starts on the previous saved choice. The last goes back to the default, Automatic, which this engine
        # cannot do and shows as 1x: eight upward steps, and 1 is then the player's own choice.
        for value in ('1.25', '1.5', '1.75', '2', '2.25', '2.5', '2.75', '3', '1'):
            with self.subTest(scale=value):
                self.run_menu(
                    '200 key Down\n400 key Right\n600 key Right\n800 key A\n'
                    '1100 key Down\n1300 key Down\n1500 key Down\n1700 key Down\n1900 key A\n' + (
                        '2200 key Down\n2400 key A\n' if value != '1' else
                        '2050 key Up\n2200 key Up\n2350 key Up\n2500 key Up\n2650 key Up\n2800 key Up\n2950 key Up\n3100 key Up\n3250 key A\n'
                    )
                )
                self.assertEqual(self.play_ini().get('scale'), value)

    def test_automatic_3d_resolution_needs_an_engine_that_can(self):
        engine = self.root / 'engine'
        engine.mkdir()
        (engine / 'run.sh').touch()
        # One step from where the picker opens: Automatic, or 1x on an engine that cannot do it
        keys = (
            '200 key Down\n400 key Right\n600 key Right\n800 key A\n1100 key Down\n1300 key Down\n1500 key Down\n'
            '1700 key Down\n1900 key A\n2200 key %s\n2400 key A\n'
        )
        able, unable = 'content 1\nauto-scale 1\n', 'content 1\n'
        with patch.dict(os.environ, RGDS_3DS_ENGINE=str(engine)):
            for features, key, expected in (
                (able, 'Down', '1'), (able, 'Up', None), (unable, 'Down', '1.25'), (unable, 'Up', '1')
            ):
                with self.subTest(features=features, key=key):
                    (engine / 'features').write_text(features)
                    self.run_menu(keys % key)
                    self.assertEqual(self.play_ini().get('scale'), expected)

    def test_vice_city_detail_distance(self):
        # The row is there for that disc only; anywhere else the same keys press Save as system default.
        keys = (
            '200 key Right\n400 key Down\n800 key A\n'
            '1100 key Down\n1300 key Down\n1500 key Down\n1700 key Down\n1900 key A\n2200 key Down\n2400 key A\n'
        )
        for name, disc, expected in (('vice.iso', b'SLUS_205.52;1', '50'), ('other.iso', b'SLUS_200.62;1', None)):
            with self.subTest(game=name):
                rom = self.root / name
                rom.write_bytes(disc)
                self.run_menu(keys, rom, 'ps2')
                settings = self.data / 'library' / game_key(rom) / 'vice-city.ini'
                self.assertEqual(read_fields(settings).get('distance') if settings.exists() else None, expected)
