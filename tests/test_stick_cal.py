"""Stick calibration (src/pad/rgds_stick_cal.h), shared by rgds-pad, the RG DS Plus's kernel joypad driver and the
launcher: compiled here with the host's C compiler. The launcher's screen is driven at the end."""
import os
import shutil
import struct
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BINARY = ROOT / 'build/host/rgds-launcher'
DEFAULT = '0 0 0 1800 1800 0 1800 1800 0 1800 1800 0 1800 1800'

HARNESS = r'''
#include <stdio.h>
#include "rgds_stick_cal.h"
int main(int argc, char **argv) {
	struct rgds_stick_cal c;
	int stick, x, y;
	rgds_stick_cal_reset(&c);
	if (argc < 2 || !rgds_stick_cal_parse(argv[1], &c)) return 2;
	while (scanf("%d %d %d", &stick, &x, &y) == 3) {
		rgds_stick_cal_apply(&c, stick, &x, &y);
		printf("%d %d\n", x, y);
	}
	return 0;
}
'''


def calibration(inner=0, outer=0, left_x=(0, 1800, 1800)):
    return f'{inner} {outer} {left_x[0]} {left_x[1]} {left_x[2]} 0 1800 1800 0 1800 1800 0 1800 1800'


@unittest.skipIf(shutil.which('cc') is None, 'no C compiler')
class StickCalibrationMath(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        src = Path(cls.tmp.name, 'harness.c')
        src.write_text(HARNESS)
        cls.binary = Path(cls.tmp.name, 'harness')
        subprocess.run(
            ['cc', '-std=c99', '-Wall', '-Werror', '-I',
             str(ROOT / 'src/pad'),
             str(src), '-o',
             str(cls.binary)],
            check=True
        )

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def apply(self, text, points, stick=0):
        out = subprocess.run(
            [str(self.binary), text],
            input=''.join(f'{stick} {x} {y}\n' for x, y in points),
            capture_output=True,
            text=True,
            check=True
        ).stdout
        return [tuple(map(int, line.split())) for line in out.splitlines()]

    def test_the_defaults_change_nothing(self):
        steps = list(range(-1800, 1801, 97)) + [-1800, -1, 0, 1, 1800]
        points = [(x, y) for x in steps for y in steps]
        self.assertEqual(self.apply(DEFAULT, points), points)

    def test_a_short_side_is_stretched_to_full_and_the_other_is_left_alone(self):
        # the report in the issue: 1.0 to the right, 0.8 to the left
        got = self.apply(calibration(left_x=(0, 1396, 1746)), [(-1440, 0), (-1396, 0), (1800, 0), (-698, 0)])
        self.assertEqual(got, [(-1800, 0), (-1800, 0), (1800, 0), (-900, 0)])
        self.assertEqual(self.apply(calibration(left_x=(0, 1396, 1746)), [(-1440, 0)], stick=1), [(-1440, 0)])

    def test_a_rest_off_centre_reads_zero(self):
        self.assertEqual(self.apply(calibration(left_x=(100, 1700, 1600)), [(100, 0), (1700, 0)]), [(0, 0), (1800, 0)])

    def test_the_deadzones_are_radial(self):
        got = self.apply(calibration(inner=10, outer=10), [(180, 0), (120, 120), (181, 0), (1620, 0), (-1620, 0)])
        self.assertEqual(got[:2], [(0, 0), (0, 0)])
        self.assertLess(got[2][0], 5)
        self.assertEqual(got[3:], [(1800, 0), (-1800, 0)])

    def test_a_measured_stick_is_round_on_the_diagonals(self):
        # past its travel on both axes at once: full, but on the circle rather than in the square's corner
        got = self.apply(calibration(left_x=(0, 1700, 1700)), [(1800, 1800), (-1800, -1800), (1800, 0)])
        for x, y in got[:2]:
            self.assertAlmostEqual((x * x + y * y)**.5, 1800, delta=3)
        self.assertLess(abs(got[0][0] - got[0][1]), 80)
        self.assertEqual(got[2], (1800, 0))
        # deadzones alone leave an unmeasured stick's corners as they were
        self.assertEqual(self.apply(calibration(inner=10, outer=10), [(1800, 1800)]), [(1800, 1800)])

    def test_bad_text_is_refused(self):
        for text in (
            '', '0 0 1', calibration(inner=31), calibration(left_x=(0, 100, 1800)),
            calibration(left_x=(900, 1800, 1800))
        ):
            result = subprocess.run([str(self.binary), text], input='', capture_output=True, text=True)
            self.assertEqual(result.returncode, 2, text)


@unittest.skipUnless(BINARY.is_file(), 'Build the host launcher first')
class StickCalibrationScreen(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.data = self.root / 'data'
        self.data.mkdir()
        (self.data / 'preferences.ini').write_text('schema=1\nmode=light\nfont=rounded\ncore=1\n')
        self.saved = self.data / 'sticks.cal'
        self.live = self.root / 'live'

    def stored(self):
        """The line of the stored file that the pad is given."""
        return self.saved.read_text().splitlines()[0]

    def run_ui(self, script, seconds=3, device=False, model='rg-ds'):
        path = self.root / 'input'
        # Settings > Controls, down to its fifth row, A.
        path.write_text(''.join(f'{100 + i * 60} key Down\n' for i in range(4)) + '800 key A\n' + script)
        env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', RGDS_STICK_LIVE=str(self.live))
        env['RGDS_DEVICE_MODEL'] = model
        if device:
            env.update(RGDS_SESSION_PLATFORM='independent', RGDS_INPUT_PROFILE='mainline-rg-ds', RGDS_OS='1')
        result = subprocess.run(
            [
                str(BINARY), '--preview', '--preferences',
                str(self.data / 'preferences.ini'), '--data',
                str(self.data), '--state',
                str(self.root / 'state'), '--input-script',
                str(path), '--until-idle', '--seconds',
                str(seconds), '--settings', '--section', 'controls', '--screenshot',
                str(self.root / 'screen.bmp')
            ],
            cwd=ROOT,
            env=env,
            capture_output=True,
            text=True,
            timeout=seconds + 30
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    # Calibrate, Next, then every axis to both ends; the left stick only reaches 0.8 to the left.
    LEFT_MOVES = ('1900 joy-axis 0 32767\n1950 joy-axis 0 -26214\n2000 joy-axis 1 32767\n2050 joy-axis 1 -32768\n')
    MOVES = LEFT_MOVES + (
        '2100 joy-axis 2 32767\n2150 joy-axis 2 -32768\n2200 joy-axis 3 32767\n2250 joy-axis 3 -32768\n'
    )
    SWEEP = '1000 key A\n1700 key A\n' + MOVES

    def test_preview_shows_only_the_fitted_sticks(self):
        for model, expected in [('rg-ds-plus', [320]), ('rg-ds', [172, 468])]:
            with self.subTest(model=model):
                self.run_ui('', seconds=2, model=model)
                bmp = (self.root / 'screen.bmp').read_bytes()
                offset = struct.unpack_from('<I', bmp, 10)[0]
                width, height = struct.unpack_from('<ii', bmp, 18)

                # The resting dot at each gauge centre contrasts with the plain card.
                def pixel(x):
                    start = offset + ((height - 1 - 250) * width + x) * 4
                    return bmp[start:start + 3]

                self.assertEqual([x for x in (172, 320, 468) if pixel(x) != pixel(48)], expected)

    def test_plus_uses_only_the_left_stick_even_with_phantom_axes(self):
        # A held RX must neither block Next nor contribute to the resting deadzone.
        self.run_ui(
            '1000 key A\n1200 joy-axis 2 32767\n1700 key A\n' + self.LEFT_MOVES + '2500 key A\n',
            device=True,
            model='rg-ds-plus'
        )
        self.assertEqual(self.stored(), '0 0 0 1396 1746 0 1746 1746 0 1800 1800 0 1800 1800')
        self.assertEqual(self.live.read_text(), self.stored() + '\n')

    def test_original_still_requires_right_stick(self):
        self.run_ui('1000 key A\n1700 key A\n' + self.LEFT_MOVES + '2500 key A\n', device=True)
        self.assertFalse(self.saved.exists())

    def test_plus_still_requires_all_four_directions(self):
        self.run_ui(self.SWEEP.replace('2050 joy-axis 1 -32768\n', '') + '2500 key A\n', model='rg-ds-plus')
        self.assertFalse(self.saved.exists())

    def test_calibrating_saves_and_applies_the_travel(self):
        self.run_ui(self.SWEEP + '2500 key A\n')
        self.assertEqual(self.stored().split()[:5], ['0', '0', '0', '1396', '1746'])
        self.assertEqual(self.live.read_text(), self.stored() + '\n')

    def test_nothing_is_saved_until_every_direction_was_reached(self):
        self.run_ui('1000 key A\n1700 key A\n2100 key A\n')
        self.assertFalse(self.saved.exists())

    def test_a_stick_held_over_is_not_taken_as_the_centre(self):
        # left X held at 0.3 through Next: still on the first step, so nothing after it can be saved
        self.run_ui('1000 key A\n1200 joy-axis 0 9830\n1700 key A\n' + self.MOVES + '2500 key A\n')
        self.assertFalse(self.saved.exists())

    def test_a_double_press_does_not_measure_the_centre(self):
        self.run_ui('1000 key A\n1100 key A\n' + self.MOVES + '2500 key A\n')
        self.assertFalse(self.saved.exists())

    def test_a_resting_offset_becomes_a_deadzone_not_a_shifted_centre(self):
        # left X rests at about 200 of 1800: the pad may read 0 there next time, so nothing is subtracted from it
        self.run_ui('1000 key A\n1200 joy-axis 0 3641\n1700 key A\n' + self.MOVES + '2500 key A\n')
        self.assertEqual(self.stored().split()[:5], ['14', '0', '0', '1396', '1746'])
        # calibrating again without the offset takes that deadzone away again
        self.run_ui(self.SWEEP + '2500 key A\n')
        self.assertEqual(self.stored().split()[:2], ['0', '0'])

    def test_a_picked_deadzone_survives_calibrating(self):
        self.run_ui('1100 key Down\n1300 key Right\n1500 key Right\n')
        self.run_ui(self.SWEEP + '2500 key A\n')
        self.assertEqual(self.stored().split()[:5], ['4', '0', '0', '1396', '1746'])

    def test_the_handhelds_rows_and_buttons(self):
        # as RG DS OS runs it: its own settings rows, and gamepad buttons (raw 1 is A, 0 is B on the mainline pad)
        sweep = '1000 joy-down 1\n1040 joy-up 1\n1700 joy-down 1\n1740 joy-up 1\n' + self.MOVES
        self.run_ui(sweep + '2500 joy-down 1\n2540 joy-up 1\n', device=True)
        self.assertEqual(self.stored().split()[:5], ['0', '0', '0', '1396', '1746'])

    def test_a_half_push_is_not_full_travel(self):
        self.run_ui(self.SWEEP.replace('-26214', '-16000') + '2500 key A\n')
        self.assertFalse(self.saved.exists())

    def test_leaving_in_the_middle_puts_the_saved_calibration_back(self):
        # B (cancel), Menu (Home) and the menu closing: measuring turns calibration off, so each must restore it
        kept = calibration(inner=4) + '\n'
        for leave in ('1500 key B\n', '1500 key Home\n', ''):
            with self.subTest(leave=leave):
                self.saved.write_text(kept)
                self.live.unlink(missing_ok=True)
                self.run_ui('1000 key A\n' + leave)
                self.assertEqual(self.saved.read_text(), kept)
                self.assertEqual(self.live.read_text(), kept)

    def test_deadzone_steps_and_reset(self):
        self.run_ui('1100 key Down\n1300 key Right\n1500 key Right\n')
        self.assertEqual(self.stored().split()[:2], ['4', '0'])
        self.run_ui('1100 key Down\n1200 key Down\n1300 key Down\n1500 key A\n')
        self.assertEqual(self.stored(), DEFAULT)


if __name__ == '__main__':
    unittest.main()
