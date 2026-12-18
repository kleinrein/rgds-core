"""Regression checks for DSCore's on-device pacing measurements."""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

BENCH = Path(__file__).resolve().parents[1] / 'os/device-bench'


class FrameSpikeTests(unittest.TestCase):
    def test_one_repeat_in_a_second(self):
        with tempfile.TemporaryDirectory() as tmp:
            cad = Path(tmp) / 'trial.cad'
            cad.write_text('0 1 1 1 0 1 2 1 1\n' + ''.join(
                f'f 0 {i} {i * 16666667} 0 0 0\n' for i in range(61) if i != 27
            ))
            text = subprocess.check_output([sys.executable, BENCH / 'flips.py', cad, '0'], text=True)
            self.assertIn('59.00/s hitch>25ms 1', text)

    def test_partial_series_and_frame_bounds(self):
        with tempfile.TemporaryDirectory() as tmp:
            cad, series = Path(tmp) / 'trial.cad', Path(tmp) / 'trial.ms'
            cad.write_text('0 1 1 1 0 15000000 16666667 1 0\n'
                           '1 1 1 1 16666667 26000000 33333334 1 0\n'
                           'f 0 1 16666667 0 0 0\n'
                           '2 1 1 1 33333334 55000000 57000000 1 0\n'
                           'f 0 2 50000001 0 0 0\n'
                           '3 1 1 1 57000000 90000000 91000000 1 0\n')
            series.write_text('9 9.2 16700000 25700000 0 0 301\n'
                              '21 21.5 33400000 54400000 8 0.5 317\n'
                              '31 32 57100000 88100000 30 0 400\n')
            text = subprocess.check_output([sys.executable, BENCH / 'frame_spikes.py', cad, series,
                                            '--start', '2', '--end', '3'], text=True)
            self.assertIn('1 frames, 1 timed', text)
            self.assertIn('Panel 0 gaps over 25 ms 1', text)
            self.assertEqual(text.splitlines()[-1].split(), ['2', '21.500', '8.000', '0.500', '16'])
