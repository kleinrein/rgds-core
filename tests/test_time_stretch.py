"""Sound of a game that runs slow, without gaps (play/src/frontend/time_stretch.hpp), tests/time_stretch_test.cpp."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


@unittest.skipUnless(shutil.which('clang++'), 'C++ compiler required')
class TimeStretchTests(unittest.TestCase):
    def test_slow_sound_keeps_its_pitch_and_has_no_gaps(self):
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp) / 'time_stretch_test'
            build = subprocess.run(
                [
                    'clang++', '-std=c++17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all', '-I' + str(ROOT / 'play/src'),
                    str(ROOT / 'tests/time_stretch_test.cpp'), '-o',
                    str(binary)
                ],
                capture_output=True,
                text=True
            )
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([str(binary)], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('time stretch: ok', run.stdout)


if __name__ == '__main__':
    unittest.main()
