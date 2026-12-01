"""rgds-run's in-game supervisor (src/runtime/supervisor_*.hpp): builds tests/rgds_run_supervisor_test.cpp with the
host compiler and runs it. The C++ tests repeat test_game_menu.py's, test_lid_sleep.py's and test_idle_watch.py's
scenarios against the port, so both implementations answer to the same expectations while both exist."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import unittest

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / 'tests/rgds_run_supervisor_test.cpp'
BINARY = ROOT / 'build/host/rgds_run_supervisor_test'


def sources():
    return [SOURCE, *sorted((ROOT / 'src/runtime').glob('*.hpp'))]


def build():
    newest = max(path.stat().st_mtime_ns for path in sources())
    if BINARY.is_file() and BINARY.stat().st_mtime_ns >= newest:
        return
    BINARY.parent.mkdir(parents=True, exist_ok=True)
    pending = BINARY.with_name(BINARY.name + f'.{os.getpid()}.pending')
    compiler = os.environ.get('CXX', 'clang++' if shutil.which('clang++') else 'g++')
    command = [
        compiler, '-std=c++17', '-O0', '-g', '-Wall', '-Wextra', '-Werror', '-Isrc/runtime',
        str(SOURCE), '-o',
        str(pending)
    ]
    if sys.platform != 'darwin': command += ['-pthread', '-ldl']
    subprocess.run(command, cwd=ROOT, check=True)
    os.replace(pending, BINARY)


@unittest.skipUnless(shutil.which(os.environ.get('CXX', 'clang++')) or shutil.which('g++'), 'no C++ compiler')
class SupervisorPortTests(unittest.TestCase):
    def test_cpp_supervisor_matches_the_python_contract(self):
        build()
        result = subprocess.run([str(BINARY), str(ROOT)], capture_output=True, text=True, timeout=120)
        self.assertEqual(result.returncode, 0, result.stdout[-4000:] + result.stderr[-4000:])
        self.assertIn(' 0 failures', result.stdout)


if __name__ == '__main__':
    unittest.main()
