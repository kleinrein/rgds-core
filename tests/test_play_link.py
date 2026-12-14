"""runtime/play_link.py over the loopback stand-in for the radio: both sides work out one cell, and it lets go."""
import os
from pathlib import Path
import signal
import subprocess
import sys
import tempfile
import time
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'runtime'))
import play_link  # noqa: E402


class PlayLinkTests(unittest.TestCase):
    def test_both_sides_agree_on_the_cell_and_take_opposite_ends(self):
        a, b = bytes(range(32)), bytes(range(1, 33))
        (nonce_a, role_a), (nonce_b, role_b) = play_link.cell_for(a, b), play_link.cell_for(b, a)
        self.assertEqual(nonce_a, nonce_b)
        self.assertEqual({role_a, role_b}, {'sender', 'receiver'})

    def run_helper(self, folder, friend):
        ready = folder / 'ready'
        helper = subprocess.Popen(
            [sys.executable, '-B',
             str(ROOT / 'runtime/play_link.py'),
             str(folder), friend,
             str(ready)],
            env=dict(os.environ, RGDS_BEAM_AIR=str(folder / 'air')),
            stderr=subprocess.DEVNULL
        )
        self.addCleanup(helper.kill)
        deadline = time.monotonic() + 15
        while time.monotonic() < deadline and not (ready.exists() and ready.read_text()):
            time.sleep(.05)
        return helper, ready.read_text()

    def test_it_holds_the_link_until_told_to_stop(self):
        with tempfile.TemporaryDirectory() as folder:
            helper, said = self.run_helper(Path(folder), 'ab' * 32)
            self.assertEqual(said, 'up\n')
            self.assertIsNone(helper.poll())
            helper.send_signal(signal.SIGTERM)
            self.assertEqual(helper.wait(10), 0)

    def test_a_bad_key_says_no(self):
        with tempfile.TemporaryDirectory() as folder:
            helper, said = self.run_helper(Path(folder), 'ab')
            self.assertTrue(said.startswith('no '), said)
            self.assertEqual(helper.wait(10), 1)


if __name__ == '__main__':
    unittest.main()
