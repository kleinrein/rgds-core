"""The Control Center: the model under sanitizers (tests/control_center_test.cpp), and in the preview launcher the shade
pulled down from the top edge of either screen or opened with Select, its tiles, sliders and sheets, and the ways it
goes away. The cache report's control_center block says how far down it is and what it holds."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
BINARY = Path(os.environ.get('RGDS_TEST_LAUNCHER', ROOT / 'build/host/rgds-launcher'))
SETTINGS_PAGE = 1  # Page::Settings
WIFI_SHEET, POWER_MODE_SHEET, POWER_MENU_SHEET, ABOUT_SHEET = 1, 3, 5, 7  # cc::Sheet


@unittest.skipUnless(shutil.which('clang++'), 'C++ compiler required')
class ControlCenterModelTests(unittest.TestCase):
    def test_the_model(self):
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp) / 'control_center_test'
            build = subprocess.run(
                [
                    'clang++', '-std=c++17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all', '-I' + str(ROOT / 'src'),
                    str(ROOT / 'tests/control_center_test.cpp'), '-o',
                    str(binary)
                ],
                capture_output=True,
                text=True
            )
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([str(binary)], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('control center: ok', run.stdout)


def pull(at, to_y=230):
    """A finger from the lower screen's top edge down to `to_y`, quick enough to count as a pull."""
    steps = [30, 90, 180, to_y]
    lines = [f'{at} tap 320 5']
    lines += [f'{at + 30 * (i + 1)} drag 320 {y}' for i, y in enumerate(steps)]
    lines.append(f'{at + 30 * len(steps) + 20} release')
    return '\n'.join(lines) + '\n'


@unittest.skipUnless(BINARY.exists(), 'Build host launcher first')
class ControlCenterUITests(unittest.TestCase):
    def setUp(self):
        self.root = Path(tempfile.mkdtemp(prefix='rgcc'))
        self.addCleanup(shutil.rmtree, self.root, True)
        self.data = self.root / 'data'
        self.data.mkdir()
        self.state = self.root / 'state.txt'
        self.state.write_text('1 0 0 ""\n')

    def run_ui(self, script, seconds=2):
        (self.root / 'input.txt').write_text(script)
        result = subprocess.run(
            [
                str(BINARY), '--preview', '--data',
                str(self.data), '--preferences',
                str(self.root / 'preferences.ini'), '--state',
                str(self.state), '--input-script',
                str(self.root / 'input.txt'), '--cache-report',
                str(self.root / 'report.json'), '--until-idle', '--seconds',
                str(seconds)
            ],
            cwd=ROOT,
            env=dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy'),
            capture_output=True,
            text=True,
            timeout=60
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        return json.loads((self.root / 'report.json').read_text())['control_center']

    def test_a_pull_from_the_top_edge_brings_it_down(self):
        cc = self.run_ui(pull(300))
        self.assertEqual((cc['down'], cc['shown']), (1, 1), cc)

    def test_the_page_under_a_pull_is_drawn_once(self):
        # Moving frames copy the page and the shade's rows instead of drawing them again (the RG DS Plus's frame
        # budget).
        cc = self.run_ui('300 tap 320 5\n330 drag 320 60\n360 drag 320 140\n390 drag 320 200\n420 drag 320 230\n')
        self.assertEqual((cc['visible'], cc['page_draws'], cc['layer_draws']), (1, 1, 1), cc)
        self.assertGreater(cc['frames'], 20, cc)
        # Once on the way down, and once more as it leaves, for whatever changed in the shade meanwhile.
        cc = self.run_ui('300 key n\n900 key b\n')
        self.assertEqual((cc['visible'], cc['page_draws']), (0, 2), cc)

    def test_the_page_and_rows_are_drawn_ahead_while_nothing_moves(self):
        # Drawn as the shade set off, the canvases cost the RG DS Plus's GPU the next ~40 ms. After a quiet moment
        # they are ready before it moves: neither the way down nor the way up draws one.
        cc = self.run_ui('1300 key n\n2400 key b\n', seconds=3)
        self.assertEqual((cc['visible'], cc['late_draws']), (0, 0), cc)
        self.assertGreaterEqual(cc['page_draws'], 1, cc)
        # Light / Dark changes the page under it and the rows: a quick B draws both again as it leaves.
        cc = self.run_ui('1300 key n\n1800 click 168 128\n1900 key b\n', seconds=3)
        self.assertEqual((cc['visible'], cc['dark'], cc['late_draws']), (0, 1, 2), cc)

    def test_a_short_pull_springs_back(self):
        cc = self.run_ui('300 tap 320 5\n340 drag 320 30\n600 drag 320 60\n700 release\n')
        self.assertEqual(cc['visible'], 0, cc)

    def test_a_tap_on_the_top_edge_is_the_page_s(self):
        cc = self.run_ui('300 click 320 5\n')
        self.assertEqual(cc['visible'], 0, cc)

    def test_a_pull_from_the_upper_screen_brings_it_down(self):
        # The preview's upper half stands in for the upper panel's own touch screen.
        moves = ''.join(f'{330 + 30 * i} finger-move 0.5 {y} 2\n' for i, y in enumerate((0.06, 0.13, 0.22, 0.3)))
        cc = self.run_ui('300 finger-down 0.5 0.02 2\n' + moves + '440 finger-up 0.5 0.3 2\n')
        self.assertEqual(cc['down'], 1, cc)

    def test_select_opens_and_closes_it(self):
        cc = self.run_ui('300 joy-down 6\n350 joy-up 6\n')
        self.assertEqual(cc['down'], 1, cc)
        cc = self.run_ui('300 joy-down 6\n350 joy-up 6\n900 joy-down 6\n950 joy-up 6\n')
        self.assertEqual(cc['visible'], 0, cc)

    def test_b_and_a_push_up_put_it_away(self):
        self.assertEqual(self.run_ui('300 key n\n900 key b\n')['visible'], 0)
        cc = self.run_ui(
            '300 key n\n800 tap 320 455\n830 drag 320 420\n860 drag 320 330\n890 drag 320 220\n910 release\n'
        )
        self.assertEqual(cc['visible'], 0, cc)

    def test_the_sliders_follow_the_finger_and_the_d_pad(self):
        cc = self.run_ui('300 key n\n800 tap 100 268\n850 drag 300 268\n900 drag 500 268\n950 release\n')
        self.assertEqual(cc['brightness'], 84, cc)
        # Down past Wi-Fi, two rows of toggles and Brightness to Volume, then two steps up.
        keys = ''.join(f'{600 + 100 * i} key Down\n' for i in range(4)) + '1100 key Right\n1200 key Right\n'
        cc = self.run_ui('300 key n\n' + keys)
        self.assertEqual((cc['volume'], cc['down']), (35, 1), cc)

    def test_toggles_act_in_place(self):
        cc = self.run_ui('300 key n\n700 click 168 128\n')  # Light / Dark
        self.assertEqual((cc['dark'], cc['down'], cc['page']), (1, 1, 0), cc)
        cc = self.run_ui('300 key n\n700 click 470 128\n')  # Vibration
        self.assertEqual(cc['haptics'], 0, cc)

    def test_power_mode_is_a_sheet_inside_the_shade(self):
        cc = self.run_ui('300 key n\n700 click 269 128\n')
        self.assertEqual((cc['sheet'], cc['page']), (POWER_MODE_SHEET, 0), cc)
        cc = self.run_ui('300 key n\n700 click 269 128\n1100 click 269 291\n')  # Performance, the sheet's third row
        self.assertEqual((cc['power'], cc['sheet'], cc['down']), (3, 0, 1), cc)

    def test_wifi_lists_its_networks_inline(self):
        # A long press on Wi-Fi: its networks. A tap only switches it.
        cc = self.run_ui('300 key n\n700 tap 118 52\n1300 release\n', seconds=3)
        self.assertEqual((cc['sheet'], cc['page'], cc['down']), (WIFI_SHEET, 0, 1), cc)
        # A tap beside the sheet closes the sheet, not the shade.
        cc = self.run_ui('300 key n\n700 tap 118 52\n1300 release\n1600 click 320 60\n', seconds=3)
        self.assertEqual((cc['sheet'], cc['down']), (0, 1), cc)

    def test_power_off_asks_for_a_second_press(self):
        cc = self.run_ui('300 key n\n700 click 571 200\n1100 click 466 363\n')
        self.assertEqual((cc['sheet'], cc['down']), (POWER_MENU_SHEET, 1), cc)

    def radios(self, wifi, bt):
        device = self.data / 'device'
        device.mkdir()
        status = device / 'status.ini'
        status.write_text(f'state=ready\nwifi_supported=1\nwifi={wifi}\nwifi_radio={wifi}\nbt_supported=1\nbt={bt}\n')
        return status

    def test_airplane_mode_restores_bluetooth_without_enabling_wifi(self):
        status = self.radios(0, 1)
        cc = self.run_ui('300 key n\n1200 click 370 128\n4200 click 370 128\n', seconds=8)
        self.assertEqual(cc['queued'], 0)
        self.assertIn('wifi=0', status.read_text())
        self.assertIn('bt=1', status.read_text())

    def test_airplane_mode_turns_both_radios_off(self):
        self.radios(1, 1)
        self.run_ui('300 key n\n1200 click 370 128\n', seconds=6)
        status = (self.data / 'device/status.ini').read_text()
        self.assertIn('wifi=0', status)
        self.assertIn('bt=0', status)

    def test_a_long_press_or_x_tells_what_a_control_is(self):
        # Vibration held: its About card, and the lift does not switch it.
        cc = self.run_ui('300 key n\n700 tap 470 128\n1300 release\n')
        self.assertEqual((cc['sheet'], cc['haptics'], cc['down']), (ABOUT_SHEET, 1, 1), cc)
        # From the D-pad: X on Mute (down from Wi-Fi), then B puts the card away and leaves the shade down.
        cc = self.run_ui('300 key n\n700 key Down\n800 key x\n')
        self.assertEqual(cc['sheet'], ABOUT_SHEET, cc)
        cc = self.run_ui('300 key n\n700 key Down\n800 key x\n1200 key b\n')
        self.assertEqual((cc['sheet'], cc['down']), (0, 1), cc)

    def test_settings_leaves_for_the_settings_page(self):
        cc = self.run_ui('300 key n\n800 click 470 200\n')
        self.assertEqual((cc['visible'], cc['page']), (0, SETTINGS_PAGE), cc)


if __name__ == '__main__':
    unittest.main()
