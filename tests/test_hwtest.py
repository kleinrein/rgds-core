"""Hardware test (apps/hwtest): the host build run headless through every page with the kit's --frames/--press/--tap/
--shot, the button checklist, tabs by touch, the report in $RGDS_APP_DATA (device model, date, battery from a fake
/sys/class/power_supply), SIGTERM saving while idle, and the device zip passing apps.py check/install."""
import os
from pathlib import Path
import resource
import shutil
import signal
import struct
import subprocess
import sys
import tempfile
import time
import unittest
import zipfile

ROOT = Path(__file__).resolve().parents[1]
HOST = ROOT / 'build/apps/host/hwtest/hwtest'
ZIP = ROOT / 'build/apps/hwtest.zip'
PAGES = ('Buttons', 'Touch', 'Screens', 'Sound', 'Rumble', 'Battery', 'Report')


def build(target):
    subprocess.run(
        [sys.executable, str(ROOT / 'tools/build_apps.py'), target, '--app', 'hwtest'],
        cwd=ROOT,
        check=True,
        capture_output=True,
        text=True
    )


def tab(page):
    """The centre of a page's tab on the bottom panel (tabs along y 10-54, x 16-624)."""
    return '%d,32' % (16 + 608 * (2 * page + 1) // 14)


@unittest.skipUnless(shutil.which('sdl2-config'), 'SDL2 headers are needed for the host build')
class HardwareTestApp(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        build('host')

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name)
        self.data = self.root / 'data'
        self.power = self.root / 'power'
        self.env = dict(
            os.environ,
            SDL_VIDEODRIVER='dummy',
            SDL_AUDIODRIVER='dummy',
            # Only the scripted buttons belong in the twelve-button checklist.
            SDL_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT='0xffff/0xffff',
            RGDS_APP_DATA=str(self.data),
            RGDS_HWTEST_POWER=str(self.power)
        )
        for name in (
            'RGDS_DATA', 'RGDS_LID_DEV', 'RGDS_HWTEST_MODEL', 'RGDS_HWTEST_JACK', 'RGDS_HWTEST_PAD',
            'RGDS_DEVICE_MODEL', 'RGDS_APPKIT_THEME', 'RGDS_APPKIT_LANGUAGE'
        ):
            self.env.pop(name, None)

    def tearDown(self):
        self.temp.cleanup()

    def run_app(self, *args, timeout=60):
        result = subprocess.run(
            [str(HOST), *args], env=self.env, capture_output=True, text=True, timeout=timeout, cwd=self.temp.name
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        return result

    def report(self):
        return (self.data / 'report.txt').read_text()

    def state(self):
        return dict(line.split('=', 1) for line in (self.data / 'state.ini').read_text().splitlines() if '=' in line)

    def fake_battery(self):
        battery = self.power / 'battery'
        battery.mkdir(parents=True)
        for name, value in (
            ('type', 'Battery'), ('status', 'Discharging'), ('capacity', '76'), ('voltage_now', '3912000'),
            ('current_now', '-412000'), ('temp', '312')
        ):
            (battery / name).write_text(value + '\n')
        usb = self.power / 'usb'
        usb.mkdir()
        (usb / 'type').write_text('USB\n')
        (usb / 'online').write_text('1\n')

    def assert_shots(self, prefix):
        for side in ('top', 'bottom'):
            data = Path('%s-%s.png' % (prefix, side)).read_bytes()
            self.assertEqual(data[:8], b'\x89PNG\r\n\x1a\n')
            self.assertEqual(struct.unpack('>II', data[16:24]), (640, 480))

    def test_every_page_runs_and_draws(self):
        self.fake_battery()
        actions = {
            0: ['--press', 'A B UP L'],
            1: ['--tap', '100,120', '--tap', '320,240', '--press', 'Y', '--tap', '40,40', '--press', 'Y X'],
            2: ['--press', 'A A Y B Y X X', '--tap', '300,300'],
            3: ['--tap', '100,130', '--tap', '250,130', '--tap', '120,270', '--press', 'B'],
            4: ['--tap', '400,200', '--tap', '540,88', '--tap', '120,430', '--press', 'B'],
            5: ['--tap', '240,116', '--press', 'RIGHT A'],
            6: ['--tap', '530,90', '--press', 'START'],
        }
        for page, extra in actions.items():
            with self.subTest(page=PAGES[page]):
                shot = self.root / ('page%d' % page)
                self.run_app('--page', str(page), '--frames', '8', *extra, '--shot', str(shot))
                self.assert_shots(shot)
                self.assertEqual(self.state()['page'], str(page))
        report = self.report()
        for line in (
            'RG DS Core hardware test', 'Device: ', 'Date: ', 'System: ', 'Buttons: ', 'Touch: ', 'Screens: ',
            'Speakers: ', 'Microphone: ', 'Rumble: ', 'Battery and lid'
        ):
            self.assertIn(line, report)
        self.assertIn('Speakers: Not checked (Played left, right)', report)
        self.assertIn('battery (Battery) Discharging, 76%, 3.912 V, -412 mA, 31.2 C', report)
        self.assertIn('usb (USB) online', report)
        self.assertIn('lid: not tested here', report)
        self.assertIn('Battery: Works (76% charged)', report)

    def test_button_checklist_and_stamp(self):
        self.run_app('--frames', '20', '--press', 'A B X Y UP DOWN LEFT RIGHT L R START SELECT')
        state = self.state()
        self.assertEqual(state['ticked'][:10], '1' * 10)
        self.assertEqual(state['ticked'][12:14], '11')
        self.assertEqual(state['stamped'], '1')
        report = self.report()
        self.assertIn('Buttons: Works (12 of 12 ticked)', report)
        self.assertIn('checklist: 12 of 12 (all)', report)
        # Done: L and R turn the pages again.
        self.run_app('--frames', '3', '--press', 'R')
        self.assertEqual(self.state()['page'], '1')

    def test_unfinished_checklist_keeps_l_and_r(self):
        self.run_app('--frames', '4', '--press', 'R R')
        self.assertEqual(self.state()['page'], '0')
        self.assertIn('not pressed: A, B, X, Y', self.report())
        # The tabs still leave it.
        self.run_app('--frames', '4', '--tap', tab(3))
        self.assertEqual(self.state()['page'], '3')

    def test_touch_grid_and_verdicts(self):
        taps, top = [], []
        for row in range(6):
            for col in range(8):
                taps += ['--tap', '%d,%d' % (col * 80 + 40, row * 80 + 40)]
                top += ['--top-tap', '%d,%d' % (col * 80 + 40, row * 80 + 40)]
        self.run_app('--page', '1', '--frames', '4', '--press', 'Y', *taps)
        state = self.state()
        self.assertEqual(state['grid'], '1' * 48)
        self.assertEqual(state['grid_done'], '1')
        # The lower panel alone is not the whole test where the top panel is a touchscreen too (the RG DS; here
        # the simulator's top window).
        self.assertIn('Touch: Not checked (48 of 48 squares, top 0 of 48)', self.report())
        self.run_app('--page', '1', '--frames', '4', '--press', 'Y', *top)
        state = self.state()
        self.assertEqual(state['top_grid'], '1' * 48)
        self.assertEqual(state['grid'], '1' * 48)  # kept: only the panel not done starts over
        self.assertIn('Touch: Works (48 of 48 squares, top 48 of 48)', self.report())
        # On the Report page: Screens marked as a problem with a tap, then saved with START.
        self.run_app('--page', '6', '--frames', '4', '--tap', '530,170', '--tap', '530,170', '--press', 'START')
        self.assertIn('Screens: Problem', self.report())
        # Round again: Not checked, then back to the automatic verdict (Touch: Works by itself).
        self.run_app('--page', '6', '--frames', '4', '--tap', '530,126', '--tap', '530,126', '--tap', '530,126')
        self.assertIn('Touch: Works', self.report())
        self.assertEqual(self.state()['verdict.1'], '-1')

    def test_top_panel_touches_stay_on_the_top_panel(self):
        # Touches on the top panel never paint the lower panel's squares or map.
        self.run_app('--page', '1', '--frames', '4', '--press', 'Y', '--top-drag', '20,20,620,460,30')
        state = self.state()
        self.assertEqual(state['grid'], '0' * 48)
        self.assertGreater(state['top_grid'].count('1'), 6)  # a fast diagonal still paints every square it crossed
        self.assertIn('top screen: squares', self.report())

    def test_l_and_r_turn_pages_once_ticked(self):
        # The checklist is not done, but L and R are ticked: they turn the pages again.
        self.run_app('--frames', '4', '--press', 'L R')
        self.assertEqual(self.state()['page'], '0')
        self.run_app('--frames', '3', '--press', 'R')
        self.assertEqual(self.state()['page'], '1')

    def test_start_over_asks_first(self):
        self.run_app('--frames', '4', '--press', 'A B')
        self.assertEqual(self.state()['ticked'][:2], '11')
        restart = '516,446'
        self.run_app('--page', '6', '--frames', '4', '--tap', restart)
        self.assertEqual(self.state()['ticked'][:2], '11')
        self.run_app('--page', '6', '--frames', '4', '--tap', restart, '--tap', restart)
        self.assertEqual(self.state()['ticked'][:2], '00')

    def test_speakers_both_and_the_jack(self):
        self.env['RGDS_HWTEST_JACK'] = 'in'
        self.run_app('--page', '3', '--frames', '6', '--tap', '400,130', '--press', 'B')
        self.env['RGDS_HWTEST_JACK'] = 'out'
        self.run_app('--page', '3', '--frames', '4')
        report = self.report()
        # The tone went to the headphones: it says nothing about the speakers. The jack's switch, seen in and out,
        # says nothing about the sound either.
        self.assertIn('Speakers: Not checked (Nothing played yet)', report)
        self.assertIn('Headphones: Not checked (Played both)', report)

    def test_jack_switch_alone_is_not_working_headphones(self):
        for jack in ('in', 'out'):
            self.env['RGDS_HWTEST_JACK'] = jack
            self.run_app('--page', '3', '--frames', '4')
        self.assertIn('Headphones: Not checked (Plugged in and out)', self.report())
        # Heard on each side and answered with START: that is what works.
        self.env['RGDS_HWTEST_JACK'] = 'in'
        self.run_app('--page', '3', '--frames', '6', '--tap', '100,130', '--tap', '250,130', '--press', 'START')
        report = self.report()
        self.assertIn('Headphones: Works (Played left, right)', report)
        self.assertIn('Speakers: Not checked', report)

    # ---- did it work? -------------------------------------------------------------------------------------------
    def test_did_it_work(self):
        # Screens: nothing is asked before a few patterns were seen; then No by touch, and again to take it back.
        self.run_app('--page', '2', '--frames', '4', '--press', 'A START')
        self.assertEqual(self.state()['verdict.2'], '-1')
        self.run_app('--page', '2', '--frames', '4', '--press', 'A A A', '--tap', '530,416')
        self.assertIn('Screens: Problem (', self.report())
        self.run_app('--page', '2', '--frames', '4', '--tap', '530,416')
        self.assertIn('Screens: Not checked', self.report())
        # Speakers: each side alone first.
        self.run_app('--page', '3', '--frames', '4', '--tap', '100,130', '--press', 'START')
        self.assertIn('Speakers: Not checked (Played left)', self.report())
        self.run_app('--page', '3', '--frames', '4', '--tap', '250,130', '--tap', '370,448')
        self.assertIn('Speakers: Works (Played left, right)', self.report())
        # Microphone: after the recording, not while it runs. Speakers keep their answer.
        self.run_app('--page', '3', '--frames', '4', '--tap', '120,270', '--press', 'SELECT')
        self.assertIn('Microphone: Not checked', self.report())
        # Rumble, with the pad's focus on the button.
        self.run_app('--page', '4', '--frames', '4', '--press', 'START')
        self.assertIn('Rumble: Not checked', self.report())
        self.run_app('--page', '4', '--frames', '4', '--tap', '100,140', '--press', 'SELECT')
        report = self.report()
        self.assertIn('Rumble: Problem', report)
        self.assertIn('Speakers: Works', report)

    # ---- the way out by touch -------------------------------------------------------------------------------------
    def test_full_screen_pattern_is_left_by_touch(self):
        for target in ('320,355', '520,355'):
            with self.subTest(target=target):
                # A tap steps the pattern and stays; a held finger brings the tabs back, and its lift does nothing.
                self.run_app('--page', '2', '--frames', '4', '--tap', target, '--tap', tab(6))
                self.assertEqual(self.state()['page'], '2')
                self.run_app(
                    '--page', '2', '--frames', '4', '--tap', target, '--touch-hold', '300,355,60', '--tap', tab(6)
                )
                self.assertEqual(self.state()['page'], '6')

    def test_square_test_is_left_by_touch(self):
        # One square answers, the others stay dark: after three seconds that one is Stop.
        self.run_app('--page', '1', '--frames', '4', '--press', 'Y', '--tap', '40,40', '--tap', tab(6), '--wait', '20')
        self.assertEqual(self.state()['page'], '1')
        out = ['--wait', '200', '--tap', tab(6)]
        self.run_app('--page', '1', '--frames', '4', '--press', 'Y', '--tap', '280,440', *out, *out)
        self.assertEqual(self.state()['page'], '1')  # taps elsewhere paint squares
        self.run_app('--page', '1', '--frames', '4', '--press', 'Y', *out[:2], '--tap', '280,440', '--tap', tab(6))
        self.assertEqual(self.state()['page'], '6')

    def test_report_scrolls_by_touch(self):
        shots = []
        for name, taps in (('one', []), ('two', ['--tap', '348,446'])):
            self.run_app('--page', '6', '--frames', '4', *taps, '--shot', str(self.root / name))
            shots.append((self.root / (name + '-top.png')).read_bytes())
        self.assertNotEqual(*shots)

    # ---- a wrong "Works" ------------------------------------------------------------------------------------------
    def test_a_dead_strip_is_not_painted_over(self):
        # Two reports at the panel's two ends: only the squares under them answered.
        self.run_app('--page', '1', '--frames', '4', '--press', 'Y', '--drag', '10,40,630,40,1')
        self.assertEqual(self.state()['grid'], '10000001' + '0' * 40)
        # Reports close enough together still count what they passed.
        self.run_app('--page', '1', '--frames', '4', '--press', 'Y', '--drag', '10,120,630,120,12')
        self.assertEqual(self.state()['grid'][8:16], '1' * 8)

    def pad_state(self, model, **fields):
        """The handheld's own pad (the scripts stand in for it) on `model`, with these keys in state.ini."""
        path = self.root / 'model'
        path.write_bytes(model.encode() + b'\0')
        self.env.update(RGDS_HWTEST_MODEL=str(path), RGDS_HWTEST_PAD='1')
        self.data.mkdir(exist_ok=True)
        (self.data / 'state.ini').write_text(''.join('%s=%s\n' % item for item in fields.items()))

    def test_dead_right_stick_on_the_rg_ds(self):
        ticked = '1' * 16 + '00'  # all but R3 and the right stick
        self.pad_state('Anbernic RG DS', ticked=ticked, stamped=1, stick_settled=1, stick_rest='0.02')
        self.run_app('--frames', '4')
        report = self.report()
        self.assertIn('Buttons: Not checked (16 of 18 ticked)', report)
        self.assertIn('not pressed: R3, Right stick', report)
        self.assertEqual(self.state()['stamped'], '0')
        # The Plus has none, and a model not known here is not failed for one it never showed.
        for model in ('Anbernic RG DS Plus', 'Something else'):
            with self.subTest(model=model):
                self.pad_state(model, ticked=ticked, stamped=1, stick_settled=1, stick_rest='0.02')
                self.run_app('--frames', '4')
                self.assertIn('Buttons: Works (16 of 16 ticked)', self.report())

    def test_drifting_stick(self):
        ticked = '1' * 16 + '00'
        plus = 'Anbernic RG DS Plus'
        # Let go a third of the way out, and there to the end (the kit stops 600 steps after --frames; a script that
        # finished would have centred the stick).
        self.pad_state(plus, ticked=ticked)
        self.run_app('--frames', '4', '--stick', '.35,0,900')
        report = self.report()
        self.assertIn('Buttons: Problem (A stick does not rest in the middle: 35%)', report)
        self.assertEqual(self.state()['stamped'], '0')
        # A thumb that held it there: read again once it is let go.
        self.pad_state(plus, ticked=ticked)
        self.run_app('--frames', '4', '--stick', '.35,0,125', '--wait', '130')
        self.assertIn('Buttons: Works', self.report())
        self.assertEqual(self.state()['stamped'], '1')
        # Held with a button down, held all the way out, or only for a moment: not judged.
        self.pad_state(plus, ticked=ticked)
        self.run_app('--frames', '4', '--down', 'L3', '--stick', '.35,0,900')
        self.assertIn('Buttons: Not checked (Let go', self.report())
        for stick in ('1,0,900', '.35,0,40'):
            with self.subTest(stick=stick):
                self.pad_state(plus, ticked=ticked)
                self.run_app('--frames', '4', '--stick', stick)
                self.assertIn('Buttons: Not checked (Let go', self.report())

    def test_old_state_loads(self):
        # A rest saved before it was read only when let go is not held against the stick.
        self.pad_state(
            'Anbernic RG DS Plus',
            ticked='1' * 16 + '00',
            stamped=1,
            stick_range='0.98',
            stick_rest='0.29',
            page=6,
            played=3,
            jack_seen=3
        )
        self.run_app('--frames', '4')
        report = self.report()
        self.assertNotIn('Problem', report)
        self.assertIn('stick: reach 98%', report)
        self.assertIn('Speakers: Not checked (Played left, right)', report)
        self.assertEqual(self.state()['page'], '6')

    def test_state_survives_an_emptied_file(self):
        # A power cut can leave state.ini empty: the copy kept as state.ini.bak is read instead.
        self.run_app('--page', '3', '--frames', '2')
        self.run_app('--page', '3', '--frames', '2')
        (self.data / 'state.ini').write_text('')
        self.run_app('--frames', '2')
        self.assertEqual(self.state()['page'], '3')

    def test_plus_ignores_saved_right_stick(self):
        self.data.mkdir()
        (self.data / 'state.ini').write_text('stick_range_r=95\nticked=000000000000000011\n')
        model = self.root / 'model'
        model.write_bytes(b'Anbernic RG DS Plus\0')
        self.env['RGDS_HWTEST_MODEL'] = str(model)
        self.run_app('--page', '0', '--frames', '3')
        self.assertNotIn('R3', self.report())
        self.assertNotIn('right stick', self.report())
        self.assertEqual(self.state()['ticked'][-2:], '00')

    def test_report_device_model_and_no_battery(self):
        model = self.root / 'model'
        model.write_bytes(b'Anbernic RG DS\0')
        self.env['RGDS_HWTEST_MODEL'] = str(model)
        self.run_app('--page', '5', '--frames', '3', '--shot', str(self.root / 'battery'))
        report = self.report()
        self.assertIn('Device: Anbernic RG DS\n', report)
        self.assertIn('no power supplies under', report)

    def test_sigterm_saves_and_idles(self):
        self.fake_battery()
        before = resource.getrusage(resource.RUSAGE_CHILDREN)
        process = subprocess.Popen(
            [str(HOST), '--page', '6'],
            env=self.env,
            cwd=self.temp.name,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL
        )
        time.sleep(3)
        self.assertIsNone(process.poll(), 'the app ended by itself')
        started = time.monotonic()
        process.send_signal(signal.SIGTERM)
        process.wait(timeout=5)
        self.assertLess(time.monotonic() - started, 1.0)
        self.assertEqual(process.returncode, 0)
        after = resource.getrusage(resource.RUSAGE_CHILDREN)
        cpu = (after.ru_utime - before.ru_utime) + (after.ru_stime - before.ru_stime)
        # Start-up (fonts, SDL) plus three idle seconds: an idle page must not spin.
        self.assertLess(cpu, 1.5)
        self.assertIn('76%', self.report())
        self.assertEqual(self.state()['page'], '6')


@unittest.skipUnless(shutil.which('zig') and shutil.which('sdl2-config'), 'zig is needed for the device build')
class HardwareTestPackage(unittest.TestCase):
    def test_device_zip(self):
        build('device')
        with zipfile.ZipFile(ZIP) as archive:
            # its translations (locales/<lang>.tsv) ride along; the rest is exactly the app
            names = sorted(n for n in archive.namelist() if not n.startswith('hwtest/locales/'))
            self.assertEqual(names, ['hwtest/app.ini', 'hwtest/hwtest', 'hwtest/icon.png'])
            self.assertTrue((archive.getinfo('hwtest/hwtest').external_attr >> 16) & 0o111)
            self.assertEqual(archive.read('hwtest/hwtest')[:4], b'\x7fELF')
        with tempfile.TemporaryDirectory() as root:
            install = subprocess.run(
                [sys.executable, 'runtime/apps.py', 'install',
                 str(ZIP), '--root', root],
                cwd=ROOT,
                capture_output=True,
                text=True
            )
            self.assertEqual(install.returncode, 0, install.stderr)
            check = subprocess.run(
                [sys.executable, 'runtime/apps.py', 'check',
                 str(Path(root) / 'hwtest')],
                cwd=ROOT,
                capture_output=True,
                text=True
            )
            self.assertEqual(check.returncode, 0, check.stdout)
            fields = dict(
                line.split('=', 1) for line in (Path(root) / 'hwtest/app.ini').read_text().splitlines() if '=' in line
            )
            self.assertEqual(fields['screens'], 'both')
            self.assertEqual(fields['name'], 'Hardware test')
            self.assertEqual(fields['network'], '0')


if __name__ == '__main__':
    unittest.main()
