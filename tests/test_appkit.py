"""rgds-appkit and Calculator (sdk/appkit, apps/calculator): the arithmetic, the kit's headless run with its state
round trip through $RGDS_APP_DATA, SIGTERM saving, screenshots, and the device zip passing apps.py check/install."""
import os
from pathlib import Path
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
HOST = ROOT / 'build/apps/host/calculator/calculator'
ZIP = ROOT / 'build/apps/calculator.zip'


def build(target):
    subprocess.run(
        [sys.executable, str(ROOT / 'tools/build_apps.py'), target, '--app', 'calculator'],
        cwd=ROOT,
        check=True,
        capture_output=True,
        text=True
    )


@unittest.skipUnless(shutil.which('sdl2-config'), 'SDL2 headers are needed for the host build')
class CalculatorTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        build('host')

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.data = Path(self.temp.name) / 'data'
        self.env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', RGDS_APP_DATA=str(self.data))
        self.env.pop('RGDS_DATA', None)

    def tearDown(self):
        self.temp.cleanup()

    def run_app(self, *args, timeout=30):
        return subprocess.run(
            [str(HOST), *args], env=self.env, capture_output=True, text=True, timeout=timeout, cwd=self.temp.name
        )

    def calc(self, keys, *extra):
        out = self.run_app('--calc', keys, *extra).stdout.strip()
        return out.split(': ', 1)[1] if out.startswith('result: ') else out

    def test_self_test(self):
        result = self.run_app('--self-test')
        self.assertEqual(result.returncode, 0, result.stdout)
        self.assertIn('0 failed', result.stdout)

    def test_arithmetic(self):
        cases = {
            '0.1+0.2=': '0.3',
            '1/3*3=': '1',
            '2+3*4=': '14',
            '(2+3)*4=': '20',
            '2^10=': '1024',
            '200+10%=': '220',
            '200-10%=': '180',
            'R16)=': '4',
            '1/7=': '0.142857142857',
            '0.3-0.1=': '0.2',
            '1.1*1.1=': '1.21',
            '2P=': '6.28318530718',
            'S30)=': '0.5',
            'C90)=': '0',
            '5N=': '-5',
            '2(3+4=': '14',
            '3Q=': '9',
            '8I=': '0.125',
            '12M3M=Am=': '15',
            '99999999999*99999999999=': '9.9999999998e21',
        }
        for keys, want in cases.items():
            with self.subTest(keys=keys):
                self.assertEqual(self.calc(keys), want)
        self.assertEqual(self.calc('SP/2)=', '--rad'), '1')
        self.assertEqual(self.calc('XQ+1=', '--x', '3'), '10')
        self.assertEqual(self.calc('1/0='), 'error: Cannot divide by zero')
        self.assertEqual(self.calc('T90)='), 'error: Not defined for that number')

    def test_state_round_trip(self):
        # Keys through the real app (flights, tape, memory), then a second start reads it all back.
        first = self.run_app('--keys', '12+30=7*6=M', '--frames', '4', '--press', 'X')
        self.assertEqual(first.returncode, 0, first.stderr)
        state = (self.data / 'state.ini').read_text()
        self.assertIn('tape.count=2', state)
        dump = self.run_app('--dump').stdout
        self.assertIn('tape: 12+30 = 42', dump)
        self.assertIn('tape: 7*6 = 42', dump)
        self.assertIn('memory: 42', dump)
        # A second run restores it and adds to it.
        second = self.run_app('--keys', 'm+1=', '--frames', '2')
        self.assertEqual(second.returncode, 0, second.stderr)
        dump = self.run_app('--dump').stdout
        self.assertIn('tape: [42]+1 = 43', dump)
        self.assertIn('memory: 42', dump)

    def test_sigterm_saves_within_a_second(self):
        process = subprocess.Popen(
            [str(HOST), '--keys', '6*7='],
            env=self.env,
            cwd=self.temp.name,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL
        )
        time.sleep(1.5)
        self.assertIsNone(process.poll(), 'the app ended by itself')
        started = time.monotonic()
        process.send_signal(signal.SIGTERM)
        process.wait(timeout=5)
        self.assertLess(time.monotonic() - started, 1.0)
        self.assertEqual(process.returncode, 0)
        self.assertIn('tape.0=6*7\t42', (self.data / 'state.ini').read_text())

    def test_world_from_player_profile_takes_precedence_over_classic_contrast(self):
        root = Path(self.temp.name)
        player = root / 'player'
        player.mkdir()
        self.env.update(RGDS_APP=str(ROOT), RGDS_DATA=str(root), RGDS_PLAYER_DATA=str(player))

        def draw(world, contrast=0):
            (player / 'ui.ini').write_text(f'schema=1\nworld={world}\nhigh_contrast={contrast}\n')
            result = self.run_app('--frames', '3', '--shot', str(root / 'screen'))
            self.assertEqual(result.returncode, 0, result.stderr)
            return (root / 'screen-bottom.png').read_bytes()

        classic = draw('')
        worlds = ('crystal', 'room', 'zerotrace', 'violet', 'tactile', 'shell')
        screens = {draw(name) for name in worlds}
        self.assertEqual(len(screens), len(worlds))
        self.assertNotIn(classic, screens)
        self.assertEqual(classic, draw('missing'))
        self.assertEqual(draw('missing', 1), draw('', 1))
        for name in worlds:
            self.assertEqual(draw(name, 1), draw(name))

    def test_screenshots(self):
        shot = Path(self.temp.name) / 'shot'
        result = self.run_app('--keys', '1/(2+X', '--frames', '3', '--press', 'Y', '--shot', str(shot))
        self.assertEqual(result.returncode, 0, result.stderr)
        for side in ('top', 'bottom'):
            data = (shot.parent / ('shot-%s.png' % side)).read_bytes()
            self.assertEqual(data[:8], b'\x89PNG\r\n\x1a\n')
            width, height = struct.unpack('>II', data[16:24])
            self.assertEqual((width, height), (640, 480))


@unittest.skipUnless(shutil.which('zig') and shutil.which('sdl2-config'), 'zig is needed for the device build')
class CalculatorPackageTest(unittest.TestCase):
    def test_device_zip(self):
        build('device')
        with zipfile.ZipFile(ZIP) as archive:
            # its translations (locales/<lang>.tsv) ride along; the rest is exactly the app
            names = sorted(n for n in archive.namelist() if not n.startswith('calculator/locales/'))
            self.assertEqual(names, ['calculator/app.ini', 'calculator/calculator', 'calculator/icon.png'])
            self.assertTrue((archive.getinfo('calculator/calculator').external_attr >> 16) & 0o111)
            self.assertEqual(archive.read('calculator/calculator')[:4], b'\x7fELF')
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
                 str(Path(root) / 'calculator')],
                cwd=ROOT,
                capture_output=True,
                text=True
            )
            self.assertEqual(check.returncode, 0, check.stdout)
            fields = dict(
                line.split('=', 1) for line in (Path(root) / 'calculator/app.ini').read_text().splitlines()
                if '=' in line
            )
            self.assertEqual(fields['screens'], 'both')
            self.assertEqual(fields['rating'], 'PEGI 3')


PROBE_SOURCE = ROOT / 'sdk/appkit/tests/probe.cpp'
PROBE = ROOT / 'build/appkit-probe/probe'


def build_probe():
    """sdk/appkit/tests/probe.cpp with the kit, the way tools/build_apps.py builds a host app."""
    sys.path.insert(0, str(ROOT / 'tools'))
    import build_apps
    inputs = [PROBE_SOURCE] + build_apps.kit_inputs()
    if PROBE.exists() and PROBE.stat().st_mtime >= build_apps.newest(inputs):
        return
    command, env = build_apps.compiler('host')
    PROBE.parent.mkdir(parents=True, exist_ok=True)
    candidate = PROBE.with_name('.probe.tmp')
    subprocess.run(
        command + build_apps.sdl_includes() + list(build_apps.KIT_INCLUDES) + [str(PROBE_SOURCE.relative_to(ROOT))] +
        list(build_apps.KIT_SOURCES) + ['-o', str(candidate)],
        cwd=ROOT,
        env=env,
        check=True
    )
    candidate.replace(PROBE)


@unittest.skipUnless(shutil.which('sdl2-config'), 'SDL2 headers are needed for the host build')
class AppkitNewPiecesTest(unittest.TestCase):
    """The 2026-11-30 additions: every button and the sticks, fingers, the raw hook, the test scripts, the keyboard,
    the scroller, the stage, linear flights, present times, haptic labels, tr() and sound."""
    @classmethod
    def setUpClass(cls):
        build_probe()

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name)
        self.data = self.root / 'data'
        self.env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', RGDS_APP_DATA=str(self.data))
        for name in ('RGDS_DATA', 'RGDS_APPKIT_LANGUAGE', 'RGDS_APPKIT_THEME', 'RGDS_LOCALE_DIR'):
            self.env.pop(name, None)

    def tearDown(self):
        self.temp.cleanup()

    def probe(self, *args, timeout=30):
        result = subprocess.run(
            [str(PROBE), *args], env=self.env, capture_output=True, text=True, timeout=timeout, cwd=self.temp.name
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        out = {}
        for line in result.stdout.splitlines():
            if ': ' in line:
                key, value = line.split(': ', 1)
                out[key] = value
        return out

    def state(self):
        return dict(line.split('=', 1) for line in (self.data / 'state.ini').read_text().splitlines() if '=' in line)

    def test_every_button_holds_chords_and_the_stick(self):
        out = self.probe(
            '--frames', '3', '--hold', 'L2,4', '--chord', 'L+R,2', '--stick', '1,-0.5,3', '--press', 'A R2', '--hold',
            'GUIDE,1', '--hold', 'VOL+,1', '--chord', 'L3+R3'
        )
        self.assertEqual(out['pad'], '+L2 -L2 +L +R -L -R +A -A +R2 -R2 +GUIDE -GUIDE +VOL+ -VOL+ +L3 +R3 -L3 -R3')
        self.assertEqual(out['held L2'], '4')
        self.assertEqual(out['held L'], '2')
        self.assertEqual(out['held R'], '2')
        # The stick is kept raw, and it still moves the D-pad Buttons (up and right here); --press keeps working.
        self.assertIn('1.00,-0.50', out['sticks'].split())
        self.assertEqual(out['buttons'], 'L R UP RIGHT A')
        self.assertGreater(int(out['raw injected']), 10)

    def test_fingers_and_their_samples(self):
        out = self.probe(
            '--frames', '2', '--fingers', '100,100 300,300 500,200,3', '--pinch', '320,240,100,300,4', '--touch-hold',
            '200,200,5', '--tap', '40,40'
        )
        self.assertEqual(out['max fingers'], '3')
        self.assertEqual(out['touch downs'], '7')  # three, two, one and the tap
        self.assertEqual(out['touch ups'], '7')
        self.assertEqual(out['ordered'], '1')

    def test_top_panel_touch_is_its_own(self):
        # 2026-12-01: the RG DS's top touchscreen. Its fingers land in top_touch/top_fingers/top_touches only, and the
        # bottom panel's fields keep only the bottom panel's.
        out = self.probe(
            '--frames', '2', '--top-tap', '40,40', '--top-drag', '100,100,300,300,5', '--top-fingers',
            '100,100 300,300,3', '--tap', '50,50', '--fingers', '200,200,2'
        )
        self.assertEqual(out['top downs'], '4')
        self.assertEqual(out['top ups'], '4')
        self.assertEqual(out['top max fingers'], '2')
        self.assertEqual(out['touch downs'], '2')
        self.assertEqual(out['max fingers'], '1')
        self.assertEqual(out['wrong panel'], '0')
        self.assertEqual(out['taps'], '2')  # the tap and the still finger
        self.assertEqual(out['top taps'], '2')
        self.assertGreater(int(out['top moves']), 0)
        # A drag on the top panel scrolls no bottom list.
        self.assertEqual(out['scroll'], '0')

    def test_unplugged_pad_lets_go(self):
        # A pad pulled out while the D-pad is down: everything it held is released, no repeat goes on.
        held = self.probe('--frames', '2', '--down', 'DOWN', '--wait', '100')
        self.assertGreater(held['buttons'].split().count('DOWN'), 10)
        out = self.probe('--frames', '2', '--down', 'DOWN+A', '--wait', '40', '--unplug', '--wait', '60')
        self.assertIn('+DOWN', out['pad'])
        self.assertIn('-DOWN', out['pad'])
        self.assertIn('-A', out['pad'])
        self.assertLessEqual(out['buttons'].split().count('DOWN'), 6)

    def test_redraw_in_every_update_does_not_spin(self):
        # The probe asks for a redraw in every update without animate(): drawn when a step happens, never more often
        # than the panels' 60 Hz, and an idle app steps only on its timers.
        process = subprocess.Popen(
            [str(PROBE)], env=self.env, cwd=self.temp.name, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL
        )
        time.sleep(1.5)
        process.send_signal(signal.SIGTERM)
        process.wait(timeout=5)
        state = self.state()
        rate = int(state['presents_top']) / (float(state['clock']) / 1000)
        self.assertLess(rate, 70)

    def test_profile_and_durable_state(self):
        self.env['RGDS_APPKIT_PROFILE'] = '1'
        result = subprocess.run(
            [str(PROBE), '--frames', '2'], env=self.env, capture_output=True, text=True, timeout=30, cwd=self.temp.name
        )
        line = next(l for l in result.stderr.splitlines() if 'rgds-launch-profile' in l)
        import json
        stages = [m['stage'] for m in json.loads(line)['milestones']]
        for stage in ('fonts-found', 'words-loaded', 'sdl-init-done', 'panels-open', 'first-present'):
            self.assertIn(stage, stages)
        # A second save keeps the first as state.ini.bak (Hardware test's tests read it back after a power cut).
        del self.env['RGDS_APPKIT_PROFILE']
        self.probe('--frames', '1')
        self.assertTrue((self.data / 'state.ini.bak').exists())
        self.assertFalse((self.data / 'state.ini.tmp').exists())

    def test_drag_scrolls_and_coasts(self):
        out = self.probe('--frames', '2', '--drag', '100,400,100,100,6')
        # Dragged 300 up: the list follows the finger, then the flick carries it on.
        self.assertGreater(int(out['scroll']), 300)
        self.assertLessEqual(int(out['scroll']), 2000)
        # A tap or a finger held still is no drag.
        out = self.probe('--frames', '2', '--tap', '100,300', '--touch-hold', '100,300,20')
        self.assertEqual(out['scroll'], '0')

    def test_keyboard_typing_by_touch_and_pad(self):
        shot = self.root / 'kb'
        h, e, l, o, space = '315,298', '177,252', '441,298', '429,252', '250,390'
        out = self.probe(
            '--keyboard', '--frames', '2', '--tap', h, '--tap', e, '--tap', l, '--tap', l, '--tap', o, '--tap', space,
            '--press', 'DOWN A X L START', '--shot', str(shot)
        )
        self.assertEqual(out['text'], 'hello ')
        self.assertEqual(out['cursor'], '5')
        self.assertEqual(out['done'], '1')
        self.assertEqual(out['typed'], '8')
        data = (self.root / 'kb-bottom.png').read_bytes()
        self.assertEqual(struct.unpack('>II', data[16:24]), (640, 480))
        # Shift (a one-shot capital) and B to cancel; Enter is a new line when multiline.
        shift = '50,344'
        out = self.probe(
            '--keyboard', '--multiline', '--frames', '2', '--tap', shift, '--tap', h, '--tap', o, '--tap', '590,298',
            '--tap', o, '--press', 'B'
        )
        self.assertEqual(out['text'], 'Ho\\no')
        self.assertEqual(out['cancelled'], '1')

    def test_keyboard_two_thumbs_and_held_keys(self):
        h, o, backspace = '315,298', '429,252', '593,206'
        # The second thumb lands before the first lifts: both letters count, in the order they came down.
        out = self.probe('--keyboard', '--frames', '2', '--fingers', h + ' ' + o + ' 6')
        self.assertEqual(out['text'], 'ho')
        # Backspace repeats under a finger that stays, and its lift erases nothing more; a short tap erases one.
        taps = [value for _ in range(8) for value in ('--tap', h)]
        out = self.probe('--keyboard', '--frames', '2', *taps, '--tap', backspace)
        self.assertEqual(out['text'], 'h' * 7)
        out = self.probe('--keyboard', '--frames', '2', *taps, '--touch-hold', backspace + ',45')
        self.assertIn(len(out['text']), (3, 4, 5))
        # A letter held does not repeat; X held on the pad erases on.
        out = self.probe('--keyboard', '--frames', '2', '--touch-hold', h + ',60')
        self.assertEqual(out['text'], 'h')
        out = self.probe('--keyboard', '--frames', '2', *taps, '--hold', 'X,45')
        self.assertIn(len(out['text']), (2, 3, 4))

    def test_a_failed_save_is_said_once_and_tried_again(self):
        self.data.mkdir()
        (self.data / 'state.ini.tmp').mkdir()  # nothing can be written there
        shot = self.root / 'full'
        self.probe('--save-early', '--frames', '1', '--wait', '170', '--shot-step', '160', '--shot', str(shot))
        failed = (self.root / 'full-step-bottom.png').read_bytes()
        (self.data / 'state.ini.tmp').rmdir()
        self.probe('--save-early', '--frames', '1', '--wait', '170', '--shot-step', '160', '--shot', str(shot))
        self.assertNotEqual(failed, (self.root / 'full-step-bottom.png').read_bytes())  # the toast
        self.assertTrue((self.data / 'state.ini').is_file())

    def test_stage_linear_flight_and_present_times(self):
        shot = self.root / 'fly'
        self.probe('--fly-linear', '--frames', '40', '--shot-step', '9', '--shot', str(shot))

        def pixel(path, x, y):
            # The kit's PNGs are stored (uncompressed) deflate: find the row directly.
            import zlib
            data = path.read_bytes()
            width, height = struct.unpack('>II', data[16:24])
            at, idat = 8, b''
            while at < len(data):
                size, kind = struct.unpack('>I4s', data[at:at + 8])
                if kind == b'IDAT': idat += data[at + 8:at + 8 + size]
                at += 12 + size
            raw = zlib.decompress(idat)
            row = raw[y * (width * 3 + 1) + 1:(y + 1) * (width * 3 + 1)]
            return tuple(row[x * 3:x * 3 + 3])

        red = (255, 0, 0)
        # The stage bar spans stage y 400-600: the top panel's 400-479 and, past the hinge, the lower one's 0-55.
        self.assertEqual(pixel(Path('%s-top.png' % shot), 120, 450), red)
        self.assertEqual(pixel(Path('%s-bottom.png' % shot), 120, 30), red)
        self.assertNotEqual(pixel(Path('%s-bottom.png' % shot), 120, 70), red)
        # A linear flight a quarter of the way at step 9: on the lower panel near y 190 (eased it would be near 363).
        step = Path('%s-step-bottom.png' % shot)
        self.assertNotEqual(pixel(step, 320, 189), pixel(step, 320, 363))
        self.assertNotEqual(pixel(step, 320, 189), pixel(step, 600, 189))
        state = self.state()
        self.assertGreaterEqual(int(state['presents_top']), 40)
        self.assertGreaterEqual(int(state['presents_bottom']), 40)
        self.assertGreater(float(state['presented_top']), 0)
        self.assertLessEqual(float(state['presented_bottom']), float(state['clock']))

    def test_haptic_table_and_rumble(self):
        self.probe('--frames', '6')
        state = self.state()
        labels = state['haptics'].split('|')
        self.assertEqual(len(labels), 20)
        self.assertEqual(
            labels[:7], ['Browse', 'Keyboard', 'Select', 'Go back', 'Try again', 'End of a list', 'Long press']
        )
        self.assertEqual(labels[-1], 'Notification')
        self.assertEqual(state['rumbled'], '1')

    def test_tr_reads_the_launcher_catalogue(self):
        self.probe('--frames', '1')
        state = self.state()
        self.assertEqual((state['language'], state['tr_cancel'], state['tr_free']), ('en-US', 'Cancel', 'Done'))
        self.env['RGDS_APPKIT_LANGUAGE'] = 'de-DE'
        self.probe('--frames', '1')
        state = self.state()
        self.assertEqual(state['language'], 'de-DE')
        self.assertEqual(state['tr_cancel'], 'Abbrechen')
        self.assertEqual(state['tr_free'], 'Fertig')
        self.assertEqual(state['tr_unknown'], 'No such words here')
        # The language from the owner's ui.ini.
        del self.env['RGDS_APPKIT_LANGUAGE']
        userdata = self.root / 'userdata'
        userdata.mkdir()
        (userdata / 'ui.ini').write_text('language=nb-NO\n')
        self.env['RGDS_DATA'] = str(userdata)
        self.probe('--frames', '1')
        self.assertEqual(self.state()['language'], 'nb-NO')

    def test_sound_plays_ends_and_the_device_closes(self):
        out = self.probe('--audio', timeout=30)
        self.assertEqual(out['was open'], '1')
        finished, after = out['finished'].split(' after ')
        self.assertEqual(finished, '1')
        self.assertLess(float(after.split()[0]), 1500)  # a 150 ms tone
        closed = float(out['closed after'].split()[0])
        self.assertGreater(closed, 1500)  # audio_idle_ms after the end
        self.assertLess(closed, 4000)

    def test_wav_and_recording(self):
        import math
        import wave
        path = self.root / 'two.wav'
        with wave.open(str(path), 'wb') as w:
            w.setnchannels(2)
            w.setsampwidth(2)
            w.setframerate(22050)
            w.writeframes(b''.join(struct.pack('<hh', int(8000 * math.sin(i / 10)), 0) for i in range(4410)))
        out = self.probe('--audio', '--wav', str(path))
        self.assertTrue(out['sound'].startswith('channels 2 seconds 0.2'), out['sound'])
        self.assertTrue(out['finished'].startswith('1 after'))
        out = self.probe('--record')
        if out['record'].startswith('error'):
            self.skipTest('this SDL has no capture device: ' + out['record'])
        self.assertEqual(out['record'], 'on stopped')
        self.assertGreater(int(out['recorded']), 48000 // 4)


if __name__ == '__main__':
    unittest.main()
