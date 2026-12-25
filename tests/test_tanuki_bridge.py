"""The 3DS engine's side of the game menu and its Automatic resolution, compiled from the patches: every control
message gets the one answer the supervisor knows, and scripted sessions change the resolution only when they may."""
import shutil
import subprocess
import unittest
from pathlib import Path

TOOLS = Path(__file__).resolve().parents[1] / 'tools/tanuki3ds'


@unittest.skipUnless(shutil.which('clang') and shutil.which('patch'), 'needs clang and patch')
class TanukiBridgeTest(unittest.TestCase):
    def check(self, script, said):
        run = subprocess.run(['sh', TOOLS / script], capture_output=True, text=True, timeout=120)
        self.assertEqual(run.returncode, 0, run.stderr[-2000:])
        self.assertIn(said, run.stdout)

    def test_every_message_gets_its_answer(self):
        self.check('test_bridge.sh', 'bridge ok')

    def test_automatic_resolution(self):
        self.check('test_autoscale.sh', 'autoscale ok')

    def test_holes_in_the_taller_view_are_found(self):
        self.check('test_fill.sh', 'fill ok')

    @unittest.skipUnless(
        any(Path(base, 'include/zstd.h').is_file() for base in ('/usr', '/opt/homebrew', '/usr/local')), 'needs zstd'
    )
    def test_a_save_point_survives_a_power_cut_while_the_card_is_busy(self):
        self.check('test_keep.sh', 'keep: ok')

    def test_the_software_keyboard_answers_cancels_and_outlives_the_menu(self):
        self.check('test_keyboard.sh', 'keyboard ok')


if __name__ == '__main__':
    unittest.main()
