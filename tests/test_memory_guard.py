"""When low memory saves and closes a game (src/runtime/memory_guard.hpp), on a /proc of our own. What the supervisor
then does is in rgds_run_supervisor_test.cpp (low_memory_...)."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
PROBE = ROOT / 'build/host/memory-guard-probe'
MIB = 1024
TIMES = (30, 30.25, 30.5)


class MemoryGuardTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        PROBE.parent.mkdir(parents=True, exist_ok=True)
        subprocess.run(
            [
                os.environ.get('CXX', 'clang++'), '-std=c++17', '-Wall', '-Wextra', '-Werror',
                'tests/memory_guard_probe.cpp', '-o',
                str(PROBE)
            ],
            cwd=ROOT,
            check=True
        )

    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.proc = Path(temporary.name)

    def memory(self, available, swap=0, free=0, full=None):
        (self.proc / 'meminfo').write_text(
            'MemTotal:        1990000 kB\nMemFree:           10000 kB\nMemAvailable:   %7d kB\nHugePages_Total:  0\n'
            'SwapCached:   0 kB\nSwapTotal:   %7d kB\nSwapFree:    %7d kB\n' % (available, swap, free)
        )
        (self.proc / 'pressure').mkdir(exist_ok=True)
        if full is not None:
            (self.proc / 'pressure/memory').write_text(
                'some avg10=88.00 avg60=9.00 avg300=1.00 total=1\nfull avg10=%.2f avg60=1.00 avg300=1.00 total=1\n' %
                full
            )

    def run_guard(self, *times):
        out = subprocess.run([str(PROBE), str(self.proc), *map(str, times)], capture_output=True, text=True, check=True)
        *read, alarms = out.stdout.split(' ')
        return [float(value) for value in read], alarms

    def test_reads_what_the_kernel_says(self):
        self.memory(100 * MIB, 512 * MIB, 90 * MIB, 21.5)
        self.assertEqual(self.run_guard()[0], [102400, 524288, 92160, 21.5])

    def test_three_samples_in_a_row(self):
        self.memory(127 * MIB)
        self.assertEqual(self.run_guard(*TIMES)[1], '001')
        self.assertEqual(self.run_guard(30, 30.1, 30.25, 30.5)[1], '0-01')  # never more often than every 250 ms
        self.assertEqual(self.run_guard(30, 30.25, 40, 40.25, 40.5)[1], '00001')  # slept in between

    def test_available_memory(self):
        self.memory(128 * MIB)
        self.assertEqual(self.run_guard(*TIMES)[1], '000')

    def test_swap_and_pressure(self):
        for free, full, alarm in (
            (300 * MIB, 5, '000'), (300 * MIB, 20, '000'), (300 * MIB, 20.5, '001'), (127 * MIB, 0, '001'),
            (128 * MIB, None, '000')
        ):
            with self.subTest(free=free, full=full):
                (self.proc / 'pressure/memory').unlink(missing_ok=True)
                self.memory(100 * MIB, 512 * MIB, free, full)
                self.assertEqual(self.run_guard(*TIMES)[1], alarm)

    def test_quiet_at_the_start_and_after_an_alarm(self):
        self.memory(50 * MIB)
        self.assertEqual(self.run_guard(1, 19, 19.9, 20, 20.25, 20.5)[1], '---001')
        self.assertEqual(self.run_guard(*TIMES, 31, 90, 90.5, 90.75, 91)[1], '001--000')
        self.assertEqual(self.run_guard(*TIMES, 31, 90, '=25', 90.5, 90.75, 91)[1], '001--001')  # half is gone

    def test_told_once_until_there_is_room_again(self):
        self.memory(100 * MIB)
        times = (*TIMES, 100, 100.25, 100.5, 200, 200.25, 200.5)
        self.assertEqual(self.run_guard(*times)[1], '001000000')
        # above the line but not clearly, clearly, low again
        self.assertEqual(
            self.run_guard(*TIMES, '=150', 100, 100.25, 100.5, '=100', 100.75, 101, 101.25)[1], '001000000'
        )
        self.assertEqual(
            self.run_guard(*TIMES, '=200', 100, 100.25, 100.5, '=100', 100.75, 101, 101.25)[1], '001000001'
        )

    def test_a_kernel_that_does_not_say(self):
        self.assertEqual(self.run_guard(*TIMES), ([-1, -1, -1, -1], '000'))


if __name__ == '__main__':
    unittest.main()
