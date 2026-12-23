"""Clock (apps/clock): the host build run headless through every page in light and dark with the kit's --frames/
--press/--tap/--drag/--wait/--shot, the state round trip (cities, alarms, timer, stopwatch laps), the dial turned by
a finger, a timer and an alarm that ring, the sun's position (the day/night terminator's maths), idle CPU, SIGTERM
saving, and the device zip passing apps.py check."""
import calendar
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
HOST = ROOT / 'build/apps/host/clock/clock'
ZIP = ROOT / 'build/apps/clock.zip'
STAGED = ROOT / 'build/apps/device/clock'
PAGES = ('Clock', 'World', 'Timer', 'Stopwatch', 'Alarms')
# Monday 30 November 2026, 14:32:45 in Oslo (13:32:45 UTC).
NOW = calendar.timegm((2026, 11, 30, 13, 32, 45))


def build(target):
    subprocess.run(
        [sys.executable, str(ROOT / 'tools/build_apps.py'), target, '--app', 'clock'],
        cwd=ROOT,
        check=True,
        capture_output=True,
        text=True
    )


@unittest.skipUnless(shutil.which('sdl2-config'), 'SDL2 headers are needed for the host build')
class ClockApp(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        build('host')

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name)
        self.data = self.root / 'data'
        self.env = dict(
            os.environ,
            SDL_VIDEODRIVER='dummy',
            SDL_AUDIODRIVER='dummy',
            RGDS_APP_DATA=str(self.data),
            TZ='Europe/Oslo'
        )
        for name in ('RGDS_DATA', 'RGDS_APPKIT_THEME', 'TZDIR'):
            self.env.pop(name, None)

    def tearDown(self):
        self.temp.cleanup()

    def run_app(self, *args, now=NOW, theme=None, timeout=90):
        env = dict(self.env)
        if theme: env['RGDS_APPKIT_THEME'] = theme
        result = subprocess.run(
            [str(HOST), '--now', str(now), *args],
            env=env,
            capture_output=True,
            text=True,
            timeout=timeout,
            cwd=self.temp.name
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        return result

    def state(self):
        return dict(line.split('=', 1) for line in (self.data / 'state.ini').read_text().splitlines() if '=' in line)

    def items(self, key):
        s = self.state()
        return [s['%s.%d' % (key, i)] for i in range(int(s.get(key + '.count', '0')))]

    def assert_shots(self, prefix):
        for side in ('top', 'bottom'):
            data = Path('%s-%s.png' % (prefix, side)).read_bytes()
            self.assertEqual(data[:8], b'\x89PNG\r\n\x1a\n')
            self.assertEqual(struct.unpack('>II', data[16:24]), (640, 480))

    # ---- the sun --------------------------------------------------------------------------------------------------

    def sun(self, t):
        out = subprocess.run([str(HOST), '--sun', str(t)], capture_output=True, text=True, check=True).stdout.split()
        return float(out[2]), float(out[4]), float(out[6])

    def test_sun_over_the_equator_at_the_march_equinox(self):
        # 2026-03-20 12:00 UTC: the equinox is at 14:46 UTC, so the sun is a hair south of the equator, and the
        # equation of time (about -7.5 minutes) puts it just under 2 degrees east of Greenwich.
        lat, lon, eot = self.sun(calendar.timegm((2026, 3, 20, 12, 0, 0)))
        self.assertLess(abs(lat), .2)
        self.assertLess(abs(lon), 3)
        self.assertGreater(lon, 0)
        self.assertAlmostEqual(eot, -7.5, delta=.6)

    def test_sun_at_the_solstices_and_through_the_day(self):
        lat, _, _ = self.sun(calendar.timegm((2026, 6, 21, 12, 0, 0)))
        self.assertAlmostEqual(lat, 23.44, delta=.1)
        lat, _, _ = self.sun(calendar.timegm((2026, 12, 21, 12, 0, 0)))
        self.assertAlmostEqual(lat, -23.44, delta=.1)
        # Six hours later the sun stands a quarter of the world further west.
        _, lon0, _ = self.sun(calendar.timegm((2026, 3, 20, 12, 0, 0)))
        _, lon6, _ = self.sun(calendar.timegm((2026, 3, 20, 18, 0, 0)))
        self.assertAlmostEqual(lon0 - lon6, 90, delta=.2)
        # Early November the equation of time is at its largest, about +16.4 minutes.
        _, _, eot = self.sun(calendar.timegm((2026, 11, 3, 12, 0, 0)))
        self.assertAlmostEqual(eot, 16.4, delta=.6)

    @unittest.skipUnless(Path('/usr/share/zoneinfo/zone.tab').exists(), 'no zone.tab on this system')
    def test_every_system_zone_loads(self):
        out = subprocess.run([str(HOST), '--zones'], capture_output=True, text=True, check=True).stdout
        self.assertGreater(int(out.split()[1]), 300)

    # ---- pages ----------------------------------------------------------------------------------------------------

    def test_every_page_draws_in_light_and_dark(self):
        for theme in ('light', 'dark'):
            for page in range(len(PAGES)):
                with self.subTest(page=PAGES[page], theme=theme):
                    shot = self.root / ('%s-%d' % (theme, page))
                    self.run_app('--page', str(page), '--frames', '6', '--shot', str(shot), theme=theme)
                    self.assert_shots(shot)
                    self.assertEqual(self.state()['page'], str(page))

    def test_tabs_and_shoulder_buttons_change_pages(self):
        self.run_app('--frames', '4', '--press', 'R R')
        self.assertEqual(self.state()['page'], '2')
        self.run_app('--frames', '4', '--tap', '560,32')  # the Alarms tab
        self.assertEqual(self.state()['page'], '4')
        self.run_app('--frames', '4', '--press', 'L')
        self.assertEqual(self.state()['page'], '3')

    def test_first_start_pins_three_cities_and_world_pins_more(self):
        self.run_app('--page', '1', '--frames', '6')
        self.assertEqual(self.items('cities'), ['America/New_York', 'Europe/London', 'Asia/Tokyo'])
        # Europe, the first city (Amsterdam with zone.tab, else the fallback's first), pinned with A.
        self.run_app('--page', '1', '--frames', '6', '--press', 'RIGHT DOWN A')
        cities = self.items('cities')
        self.assertEqual(len(cities), 4)
        self.assertTrue(cities[3].startswith('Europe/'), cities)
        self.assertEqual(self.state()['world.region'], '1')
        # Pinned again: the list of pinned cities, and A on the first removes New York.
        self.run_app('--page', '1', '--frames', '6', '--press', 'LEFT DOWN A')
        self.assertEqual(self.items('cities')[0], 'Europe/London')
        self.assertEqual(len(self.items('cities')), 3)

    def test_the_dial_turns_with_a_finger_and_the_pad(self):
        # A quarter turn clockwise on the timer's dial, from 12 o'clock to 3 o'clock: 15 detents of a minute.
        self.run_app('--page', '2', '--frames', '6', '--drag', '206,94,376,264')
        self.assertEqual(self.state()['timer.min'], '20')
        # Seconds: Right picks them, Down from 0 borrows a minute.
        self.run_app('--page', '2', '--frames', '6', '--press', 'RIGHT DOWN DOWN')
        s = self.state()
        self.assertEqual((s['timer.min'], s['timer.sec']), ('19', '58'))
        # A tap on the scale sets the value at that angle: half way round is 30 seconds.
        self.run_app('--page', '2', '--frames', '6', '--press', 'RIGHT', '--tap', '206,436')
        self.assertEqual(self.state()['timer.sec'], '30')

    def test_timer_runs_survives_a_restart_and_rings(self):
        # 5:00 by default, started: running, and its end is kept as wall time.
        self.run_app('--page', '2', '--frames', '6', '--press', 'A')
        s = self.state()
        self.assertEqual(s['timer.state'], '1')
        end = int(s['timer.end'])
        self.assertAlmostEqual(end, NOW * 1000 + 300000, delta=500)
        # Opened again two minutes later: still running towards the same end.
        self.run_app('--page', '0', '--frames', '4', now=NOW + 120)
        self.assertEqual(self.state()['timer.state'], '1')
        self.assertEqual(int(self.state()['timer.end']), end)
        # Opened just after the end (within the minute's grace): it rings at once.
        out = self.run_app('--page', '2', '--frames', '6', '--press', 'A', now=NOW + 330).stdout
        self.assertIn('ring: timer', out)
        self.assertEqual(self.state()['timer.state'], '0')

    def test_a_timer_that_ended_long_ago_does_not_ring(self):
        self.run_app('--page', '2', '--frames', '6', '--press', 'A')
        self.assertEqual(self.state()['timer.state'], '1')
        # Opened three hours after it ended: no ringing, it says when it ended (14:37 in Oslo) and is idle.
        out = self.run_app('--page', '0', '--frames', '6', now=NOW + 3 * 3600).stdout
        self.assertNotIn('ring:', out)
        self.assertIn('timer ended: 14:37', out)
        self.assertEqual(self.state()['timer.state'], '0')

    def test_a_one_second_timer_rings_and_stops(self):
        out = self.run_app(
            '--page', '2', '--frames', '6', '--press', 'DOWN DOWN DOWN DOWN DOWN RIGHT UP A', '--wait', '100',
            '--press', 'A'
        ).stdout
        self.assertIn('ring: timer', out)
        self.assertEqual(self.state()['timer.state'], '0')

    def test_stopwatch_laps_and_reset(self):
        self.run_app(
            '--page', '3', '--frames', '6', '--press', 'A', '--wait', '40', '--press', 'Y', '--wait', '60', '--press',
            'Y', '--wait', '50', '--press', 'A', '--wait', '40'
        )
        s = self.state()
        laps = [int(v) for v in self.items('laps')]
        self.assertEqual(len(laps), 2)
        self.assertLess(laps[0], laps[1])
        self.assertEqual(s['sw.running'], '0')
        self.assertGreaterEqual(int(s['sw.acc']), laps[1])
        # The laps and the time are there after a restart; X resets them while stopped.
        self.run_app('--page', '3', '--frames', '4')
        self.assertEqual(len(self.items('laps')), 2)
        self.run_app('--page', '3', '--frames', '4', '--press', 'X')
        self.assertEqual(self.items('laps'), [])
        self.assertEqual(self.state()['sw.acc'], '0')

    def test_alarms_add_edit_toggle_and_keep_order(self):
        # X: a new alarm at the next whole hour (15:00), saved with A.
        self.run_app('--page', '4', '--frames', '6', '--press', 'X A')
        self.assertEqual(self.items('alarms'), ['15:0:0:1:0'])
        # Another, two hours earlier, on weekdays (Y), sorted before the first.
        self.run_app('--page', '4', '--frames', '6', '--press', 'X DOWN DOWN DOWN Y A')
        self.assertEqual(self.items('alarms'), ['12:0:31:1:0', '15:0:0:1:0'])
        # Y on the focused (just saved) one turns it off; B leaves the editor without keeping changes.
        self.run_app('--page', '4', '--frames', '6', '--press', 'Y A UP B')
        self.assertEqual(self.items('alarms'), ['12:0:31:0:0', '15:0:0:1:0'])
        # X in the editor deletes.
        self.run_app('--page', '4', '--frames', '6', '--press', 'DOWN A X')
        self.assertEqual(self.items('alarms'), ['12:0:31:0:0'])

    def test_an_alarm_rings_while_the_app_is_open(self):
        # 14:33 (the editor starts at 15:00: Down to 14, then a tap on the minute scale at 33), rung once.
        out = self.run_app(
            '--page', '4', '--frames', '1200', '--press', 'X DOWN RIGHT', '--tap', '141,379', '--press', 'A'
        ).stdout
        self.assertIn('ring: alarm', out)
        # Once: off now, and the day it rang is kept (once a day, also when autumn repeats an hour).
        self.assertEqual(self.items('alarms'), ['14:33:0:0:0:20261130'])

    def test_snooze_brings_the_alarm_back(self):
        self.run_app(
            '--page', '4', '--frames', '1200', '--press', 'X DOWN RIGHT', '--tap', '141,379', '--press', 'A', '--wait',
            '1050', '--press', 'X'
        )
        snooze = int(self.items('alarms')[0].split(':')[4])
        self.assertAlmostEqual(snooze, NOW + 15 + 9 * 60, delta=20)
        # Opened again after the snooze: it rings.
        out = self.run_app('--page', '0', '--frames', '8', now=snooze + 2).stdout
        self.assertIn('ring: alarm', out)

    def test_missed_alarms_do_not_ring_late(self):
        self.run_app('--page', '4', '--frames', '6', '--press', 'X DOWN RIGHT', '--tap', '141,379', '--press', 'A')
        out = self.run_app('--page', '0', '--frames', '8', now=NOW + 3600).stdout
        self.assertNotIn('ring:', out)

    # ---- alarms against the clock ---------------------------------------------------------------------------------

    def write_alarms(self, alarms, **extra):
        """A state.ini with these alarm items (and other keys), as a run of the app would leave it."""
        self.run_app('--page', '4', '--frames', '2')
        lines = [
            line for line in (self.data / 'state.ini').read_text().splitlines()
            if not line.startswith('alarms.') and not any(line.startswith(k + '=') for k in extra)
        ]
        lines += ['alarms.%d=%s' % (i, a) for i, a in enumerate(alarms)] + ['alarms.count=%d' % len(alarms)]
        lines += ['%s=%s' % (k, v) for k, v in extra.items()]
        (self.data / 'state.ini').write_text('\n'.join(lines) + '\n')

    def test_a_minute_saved_from_a_clock_that_was_ahead_does_not_hold_alarms_back(self):
        # alarm.minute from a clock set a week ahead, then put right: the 14:33 alarm still rings.
        self.write_alarms(['14:33:0:1:0'], **{'alarm.minute': str(NOW // 60 + 7 * 24 * 60)})
        out = self.run_app('--page', '0', '--frames', '1200').stdout
        self.assertIn('ring: alarm', out)

    def test_a_clock_set_back_rings_the_minute_again_reached(self):
        # 14:32:45, the clock is set back eight minutes at step 5: 14:25 comes round and rings.
        self.write_alarms(['14:25:127:1:0'])
        out = self.run_app('--page', '0', '--frames', '1200', '--set-clock-at', '5,-480').stdout
        self.assertIn('ring: alarm', out)

    def test_minutes_slept_through_ring_late_or_are_reported_missed(self):
        # A five-minute sleep over 14:33: it rings on waking.
        self.write_alarms(['14:33:0:1:0'])
        out = self.run_app('--page', '0', '--frames', '20', '--sleep-at', '5,300').stdout
        self.assertIn('ring: alarm', out)
        self.assertNotIn('missed:', out)
        # Half an hour: too late to ring, it is reported as missed instead (and off, being a once).
        self.write_alarms(['14:33:0:1:0'])
        out = self.run_app('--page', '0', '--frames', '20', '--sleep-at', '5,1800').stdout
        self.assertNotIn('ring:', out)
        self.assertIn('missed: 14:33', out)
        self.assertTrue(self.items('alarms')[0].startswith('14:33:0:0:'))

    def test_an_alarm_due_while_another_rings_waits_its_turn(self):
        # Two alarms at 14:33: the first rings, the second follows when it is stopped (A).
        self.write_alarms(['14:33:0:1:0', '14:33:127:1:0'])
        out = self.run_app('--page', '0', '--frames', '1100', '--wait', '1050', '--press', 'A').stdout
        self.assertEqual(out.count('ring: alarm'), 2, out)

    def test_an_alarm_in_the_spring_forward_gap_rings_as_it_ends(self):
        # Oslo, 29 March 2026: 02:00-02:59 do not exist. A daily 02:30 alarm rings at 03:00, once.
        start = calendar.timegm((2026, 3, 29, 0, 59, 50))  # 01:59:50 in Oslo
        self.write_alarms(['2:30:127:1:0'])
        out = self.run_app('--page', '0', '--frames', '1000', now=start).stdout
        self.assertEqual(out.count('ring: alarm'), 1, out)
        self.assertTrue(self.items('alarms')[0].endswith(':20260329'), self.items('alarms'))

    def test_the_hour_autumn_repeats_rings_once(self):
        # Oslo, 25 October 2026: 02:00-02:59 come twice. 02:30 rang in the first (summer) hour: not again at the second.
        second = calendar.timegm((2026, 10, 25, 1, 29, 50))  # 02:29:50 winter time
        self.write_alarms(['2:30:127:1:0:20261025'])
        out = self.run_app('--page', '0', '--frames', '1000', now=second).stdout
        self.assertNotIn('ring:', out)
        # Without that, it rings.
        self.write_alarms(['2:30:127:1:0'])
        out = self.run_app('--page', '0', '--frames', '1000', now=second).stdout
        self.assertIn('ring: alarm', out)

    def test_a_one_time_alarm_missed_while_closed_is_reported_and_over(self):
        minute = {'alarm.minute': str(NOW // 60 - 120)}
        self.write_alarms(['13:00:0:1:0', '14:00:127:1:0', '15:00:0:1:0'], **minute)
        out = self.run_app('--page', '0', '--frames', '8').stdout
        self.assertNotIn('ring:', out)
        self.assertIn('missed: 14:00', out)  # the newest
        alarms = self.items('alarms')
        self.assertTrue(alarms[0].startswith('13:0:0:0:'), alarms)
        self.assertTrue(alarms[1].startswith('14:0:127:1:'), alarms)
        self.assertEqual(alarms[2], '15:0:0:1:0')
        # Told until the Alarms page was seen and left, and not a second time.
        self.assertEqual(self.state()['missed'], '14:00')
        self.assertNotIn('missed:', self.run_app('--page', '4', '--frames', '6', '--press', 'L').stdout)
        self.assertEqual(self.state()['missed'], '')

    def test_an_old_snooze_does_not_ring(self):
        self.write_alarms(['14:00:0:0:%d' % (NOW - 3 * 86400)])
        out = self.run_app('--page', '0', '--frames', '8').stdout
        self.assertNotIn('ring:', out)
        self.assertIn('missed: 14:00', out)
        self.assertTrue(self.items('alarms')[0].startswith('14:0:0:0:0'), self.items('alarms'))

    def test_y_turns_a_snoozed_one_time_alarm_off(self):
        self.write_alarms(['14:30:0:0:%d' % (NOW + 300)])
        self.run_app('--page', '4', '--frames', '6', '--press', 'Y')
        self.assertEqual(self.items('alarms'), ['14:30:0:0:0'])

    def test_a_timer_slept_through_does_not_ring(self):
        out = self.run_app('--page', '2', '--frames', '30', '--press', 'A', '--sleep-at', '10,10800').stdout
        self.assertNotIn('ring:', out)
        self.assertIn('timer ended: 14:37', out)
        self.assertEqual(self.state()['timer.state'], '0')

    def test_an_alarm_nobody_answers_leaves_a_word(self):
        # It rings at 14:33 (about step 940); ten minutes later it gives up.
        self.write_alarms(['14:33:0:1:0'])
        out = self.run_app('--page', '0', '--frames', '1100', '--sleep-at', '1050,660').stdout
        self.assertIn('ring: alarm', out)
        self.assertIn('missed: 14:33', out)
        self.assertEqual(self.state()['missed'], '14:33')

    def test_undo_after_a_delete_and_the_resets(self):
        self.write_alarms(['7:0:31:1:0', '9:0:0:1:0'])
        self.run_app('--page', '4', '--frames', '6', '--press', 'A X')
        self.assertEqual(len(self.items('alarms')), 1)
        self.write_alarms(['7:0:31:1:0', '9:0:0:1:0'])
        self.run_app('--page', '4', '--frames', '6', '--press', 'A X SELECT')
        self.assertEqual(self.items('alarms'), ['7:0:31:1:0', '9:0:0:1:0'])
        # The stopwatch: X resets, X again brings time and laps back.
        self.run_app('--page', '3', '--frames', '6', '--press', 'A', '--wait', '40', '--press', 'Y A X X')
        self.assertEqual(len(self.items('laps')), 1)
        self.assertGreater(int(self.state()['sw.acc']), 0)
        # The timer: running again towards the same end.
        self.run_app('--page', '2', '--frames', '6', '--press', 'A X X')
        self.assertEqual(self.state()['timer.state'], '1')
        self.assertAlmostEqual(int(self.state()['timer.end']), NOW * 1000 + 300000, delta=1500)
        # Seven seconds later it is too late: X on an idle timer has nothing to bring back.
        self.run_app('--page', '2', '--frames', '6', '--press', 'X', '--wait', '440', '--press', 'X')
        self.assertEqual(self.state()['timer.state'], '0')

    def test_alarm_days_with_the_pad(self):
        # Right from the hour over the minute to Monday (on), Tuesday, Wednesday (on, then off again).
        self.run_app('--page', '4', '--frames', '6', '--press', 'X RIGHT RIGHT UP RIGHT RIGHT UP A')
        self.assertEqual(self.items('alarms'), ['15:0:5:1:0'])
        self.run_app('--page', '4', '--frames', '6', '--press', 'A RIGHT RIGHT RIGHT RIGHT DOWN A')
        self.assertEqual(self.items('alarms'), ['15:0:1:1:0'])

    def test_twelve_hour_editor_switches_am_and_pm(self):
        userdata = self.root / 'userdata'
        userdata.mkdir()
        (userdata / 'system.ini').write_text('schema=1\npower=2\nbrightness=80\nidle=2\nlid=1\ntime_format=1\n')
        (userdata / 'preferences.ini').write_text('')
        self.env['RGDS_DATA'] = str(userdata)
        # X: a new alarm at 3 PM; Down turns the twelve-step hour dial to 2; SELECT makes it AM; A saves.
        self.run_app('--page', '4', '--frames', '6', '--press', 'X DOWN SELECT A')
        self.assertEqual(self.items('alarms'), ['2:0:0:1:0'])
        # A tap on PM puts it back in the afternoon.
        self.run_app('--page', '4', '--frames', '6', '--press', 'A', '--tap', '554,213', '--press', 'A')
        self.assertEqual(self.items('alarms'), ['14:0:0:1:0'])

    def test_nightstand_opens_and_closes(self):
        self.run_app('--page', '0', '--frames', '6', '--press', 'Y', '--shot', str(self.root / 'night'))
        self.assertEqual(self.state()['night'], '1')
        self.assert_shots(self.root / 'night')
        self.run_app('--page', '0', '--frames', '6', '--press', 'B')
        self.assertEqual(self.state()['night'], '0')
        self.run_app('--page', '0', '--frames', '6', '--tap', '544,374')  # the Nightstand button
        self.assertEqual(self.state()['night'], '1')

    def test_alarm_list_scrolls_by_touch(self):
        alarms = ['%d:0:0:0:0' % h for h in range(6, 14)]
        self.write_alarms(alarms)
        # A drag up the list, then a tap on the last row's switch turns the 13:00 alarm on.
        self.run_app('--page', '4', '--frames', '40', '--drag', '300,380,300,80,20', '--wait', '30', '--tap', '560,360')
        self.assertTrue(self.items('alarms')[-1].startswith('13:0:0:1'), self.items('alarms'))

    def test_sigterm_saves_and_idle_is_quiet(self):
        before = resource.getrusage(resource.RUSAGE_CHILDREN)
        env = dict(self.env)
        process = subprocess.Popen([str(HOST), '--page', '1'], env=env, cwd=self.temp.name, stdout=subprocess.DEVNULL)
        time.sleep(5)
        process.send_signal(signal.SIGTERM)
        self.assertEqual(process.wait(timeout=10), 0)
        after = resource.getrusage(resource.RUSAGE_CHILDREN)
        cpu = (after.ru_utime + after.ru_stime) - (before.ru_utime + before.ru_stime)
        self.assertEqual(self.state()['page'], '1')
        # Start-up (fonts, zones, the map) and a redraw a minute at most: well under a tenth of the time.
        self.assertLess(cpu, .5)


@unittest.skipUnless(shutil.which('zig') and shutil.which('sdl2-config'), 'zig and SDL2 headers are needed')
class ClockDevice(unittest.TestCase):
    def test_device_zip_passes_the_check(self):
        build('device')
        check = subprocess.run(
            [sys.executable, str(ROOT / 'runtime/apps.py'), 'check',
             str(STAGED)],
            cwd=ROOT,
            capture_output=True,
            text=True
        )
        self.assertEqual(check.returncode, 0, check.stdout + check.stderr)
        with zipfile.ZipFile(ZIP) as z:
            names = set(z.namelist())
            self.assertTrue({'clock/app.ini', 'clock/clock', 'clock/icon.png'} <= names, names)
            manifest = z.read('clock/app.ini').decode()
        for line in (
            'name=Clock', 'exec=clock', 'screens=both', 'rating=PEGI 3', 'category=tools', 'network=0', 'version=1.0.2'
        ):
            self.assertIn(line, manifest)


if __name__ == '__main__':
    unittest.main()
