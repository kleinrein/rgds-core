"""Calculator (apps/calculator): the engine's own cases (--self-test, --calc) and the host build run headless with the
kit's scripts: a graph far from 0 no longer hangs, a value put back from the tape is replaced by a digit and replaces
the last operand, +/- then x squared, 1 / 3 * 3, = again, a bare number keeps off the tape, trace ends when nothing
is graphed, AC twice more clears the tape, and an older state.ini still loads."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
HOST = ROOT / 'build/apps/host/calculator/calculator'

# The Basic page's keys (apps/calculator/src/main.cpp key_box): column x centres and row y centres.
COL_X = [93, 245, 396, 547]
ROW_Y = [102, 185, 267, 349, 432]


def build():
    subprocess.run(
        [sys.executable, str(ROOT / 'tools/build_apps.py'), 'host', '--app', 'calculator'],
        cwd=ROOT,
        check=True,
        capture_output=True,
        text=True
    )


@unittest.skipUnless(shutil.which('sdl2-config'), 'SDL2 headers are needed for the host build')
class CalculatorApp(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        build()

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name)
        self.data = self.root / 'data'
        self.data.mkdir()
        self.env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', RGDS_APP_DATA=str(self.data))
        for name in ('RGDS_DATA', 'RGDS_APPKIT_THEME', 'RGDS_APPKIT_LANGUAGE'):
            self.env.pop(name, None)

    def tearDown(self):
        self.temp.cleanup()

    def run_app(self, *args, timeout=60):
        result = subprocess.run(
            [str(HOST), *args], env=self.env, capture_output=True, text=True, timeout=timeout, cwd=self.temp.name
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        return result

    def calc(self, keys, *extra):
        return self.run_app('--calc', keys, *extra).stdout.strip()

    def state(self):
        values = {}
        for line in (self.data / 'state.ini').read_text().splitlines():
            if '=' in line and not line.startswith('#'):
                key, value = line.split('=', 1)
                values[key] = value
        return values

    def tape(self):
        return [line[6:] for line in self.run_app('--dump').stdout.splitlines() if line.startswith('tape: ')]

    def tap(self, row, col):
        return ['--tap', '%d,%d' % (COL_X[col], ROW_Y[row])]

    def test_self_test(self):
        out = self.run_app('--self-test').stdout
        self.assertTrue(out.rstrip().endswith('0 failed'), out)

    def test_arithmetic(self):
        self.assertEqual(self.calc('1/3=*3='), 'result: 1')
        self.assertEqual(self.calc('0.1+0.2=-0.3='), 'result: 0')
        self.assertEqual(self.calc('2NQ='), 'result: 4')  # +/- makes the number negative: (-2)^2
        self.assertEqual(self.calc('-2Q='), 'result: -4')  # a minus typed first is the sign of the square
        self.assertEqual(self.calc('2N5='), 'result: -25')  # digits after +/- carry on the number
        self.assertEqual(self.calc('7+3=='), 'result: 13')  # = again repeats + 3
        self.assertEqual(self.calc('10/2=='), 'result: 2.5')
        self.assertEqual(self.calc('(2)3='), 'result: 6')  # a digit after ) multiplies, with a x shown

    def test_graph_far_from_zero_does_not_hang(self):
        # 10^17 + x: the y grid step is smaller than a double's spacing there; the drawing loop never ended.
        self.run_app('--keys', 'X+10^17', '--frames', '5', '--shot', str(self.root / 'far'), timeout=20)
        self.assertTrue((self.root / 'far-top.png').exists())

    def test_tape_value_put_back_then_a_digit(self):
        # 4 + 1 = then 2 + 3; L A puts the tape's 5 in place of the last operand (2 + 5), and a digit replaces it again.
        self.run_app(
            '--keys', '4+1=2+3', '--frames', '3', '--wait', '60', '--press', 'L', '--press', 'A', '--wait', '40'
        )
        self.assertEqual(self.state()['entry'], '2+[5]')
        self.run_app('--frames', '3', *self.tap(3, 2), '--wait', '10')  # the 3 key
        self.assertEqual(self.state()['entry'], '2+3')

    def test_bare_number_and_repeat_on_the_tape(self):
        self.run_app('--keys', '5=7+3==', '--frames', '3', '--wait', '60')
        self.assertEqual(self.tape(), ['7+3 = 10', '[10]+[3] = 13'])  # 5 = alone printed nothing
        self.assertEqual(self.state()['shown'], '13')

    def test_trace_ends_when_nothing_is_graphed(self):
        # x^2 = graphs; SELECT traces it. A digit tapped on the keypad leaves the trace, so START is = again.
        self.run_app(
            '--keys', 'X^2=', '--frames', '3', '--wait', '60', '--press', 'SELECT', *self.tap(2, 1), '--press', 'START',
            '--wait', '60'
        )
        state = self.state()
        self.assertEqual((state['entry'], state['shown']), ('', '5'))

    def test_ac_twice_more_clears_the_tape(self):
        self.run_app('--keys', '1+1=', '--frames', '3', '--wait', '60', '--press', 'X', '--press', 'X')
        self.assertEqual(len(self.tape()), 1)  # cleared the result, then only armed
        self.run_app('--frames', '3', '--press', 'X', '--press', 'X', '--wait', '5')
        self.assertEqual(self.tape(), [])

    def test_older_state_still_loads(self):
        # Before 2026-12-01 tape lines had three fields and results were kept to 12 digits.
        (self.data / 'state.ini').write_text(
            'ans=0.33333333333300003\nhas_ans=1\nshown=0.333333333333\nentry=\npage=0\n'
            'tape.count=1\ntape.0=1/3\t0.333333333333\t\n'
        )
        self.assertEqual(self.tape(), ['1/3 = 0.333333333333'])
        self.run_app('--frames', '3', '--press', 'L', '--press', 'A', '--wait', '40')
        self.assertEqual(self.state()['entry'], '[0.333333333333]')
        self.assertIn('\t', self.state()['tape.0'])


if __name__ == '__main__':
    unittest.main()
