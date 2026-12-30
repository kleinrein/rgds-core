"""Snake (apps/snake), the app that comes with the system: the game under sanitizers (tests/snake_test.cpp), the host
build run headless with the kit's --frames/--press/--drag/--top-drag/--shot and the app's own --seed/--still/
--autopilot/--report, the hinge drop into the score, the switches and best scores kept in state.ini, the launcher's
old snake.ini taken over once, the translations, the device zip, and the launcher's way in: five quick taps on the
battery on Home's upper screen start the app when it is installed."""
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
import zipfile

ROOT = Path(__file__).resolve().parents[1]
HOST = ROOT / 'build/apps/host/snake/snake'
ZIP = ROOT / 'build/apps/snake.zip'
LAUNCHER = Path(os.environ.get('RGDS_TEST_LAUNCHER', ROOT / 'build/host/rgds-launcher'))
sys.path.insert(0, str(ROOT / 'runtime'))
import apps  # noqa: E402


def build(target):
    subprocess.run(
        [sys.executable, str(ROOT / 'tools/build_apps.py'), target, '--app', 'snake'],
        cwd=ROOT,
        check=True,
        capture_output=True,
        text=True
    )


def png_size(path):
    data = Path(path).read_bytes()[:24]
    assert data[:8] == b'\x89PNG\r\n\x1a\n', path
    return struct.unpack('>II', data[16:24])


@unittest.skipUnless(shutil.which('clang++'), 'C++ compiler required')
class SnakeEngineTests(unittest.TestCase):
    def test_the_game(self):
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp) / 'snake_test'
            build_run = subprocess.run(
                [
                    'clang++', '-std=c++17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all', '-I' + str(ROOT / 'apps/snake/src'),
                    str(ROOT / 'tests/snake_test.cpp'), '-o',
                    str(binary)
                ],
                capture_output=True,
                text=True
            )
            self.assertEqual(build_run.returncode, 0, build_run.stderr)
            run = subprocess.run([str(binary)], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('snake: ok', run.stdout)


@unittest.skipUnless(shutil.which('sdl2-config'), 'SDL2 headers required (brew install sdl2)')
class SnakeAppTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        build('host')

    def setUp(self):
        self.root = Path(tempfile.mkdtemp(prefix='rgsnake'))
        self.addCleanup(shutil.rmtree, self.root, True)
        self.data = self.root / 'data'

    def run_app(self, *args, env=None, timeout=90):
        result = subprocess.run(
            [str(HOST), '--report', '--seed', '7', *args],
            cwd=HOST.parent,
            env=dict(
                os.environ,
                SDL_VIDEODRIVER='dummy',
                SDL_AUDIODRIVER='dummy',
                RGDS_APP_DATA=str(self.data),
                RGDS_DATA=str(self.root / 'userdata'),
                RGDS_APPKIT_LANGUAGE='en-US'
            ) | (env or {}),
            capture_output=True,
            text=True,
            timeout=timeout
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        line = next(l for l in result.stdout.splitlines() if l.startswith('snake: '))
        return dict(item.split('=', 1) for item in line[len('snake: '):].split())

    def state(self):
        values = {}
        for line in (self.data / 'state.ini').read_text().splitlines():
            if '=' in line and not line.startswith('#'):
                key, value = line.split('=', 1)
                values[key] = value
        return values

    def test_ready_screen_in_light_and_dark(self):
        for theme in ('light', 'dark'):
            with self.subTest(theme=theme):
                shot = self.root / theme
                report = self.run_app(
                    '--frames', '20', '--still', '--shot', str(shot), env={'RGDS_APPKIT_THEME': theme}
                )
                self.assertEqual((report['state'], report['score'], report['steps']), ('ready', '0', '0'))
                self.assertEqual(png_size(str(shot) + '-top.png'), (640, 480))
                self.assertEqual(png_size(str(shot) + '-bottom.png'), (640, 480))

    def test_the_plus_draws_at_its_own_size(self):
        shot = self.root / 'plus'
        self.run_app(
            '--frames',
            '20',
            '--press',
            'X A',
            '--wait',
            '60',
            '--press',
            'B',
            '--shot',
            str(shot),
            env={
                'RGDS_PANEL_WIDTH': '1024',
                'RGDS_PANEL_HEIGHT': '768'
            }
        )
        self.assertEqual(png_size(str(shot) + '-top.png'), (1024, 768))

    def test_the_switches_and_speed_are_kept(self):
        # Y Walls, X Classic screen, R twice (speed 5 -> 7), then L once: 6.
        report = self.run_app('--frames', '10', '--still', '--press', 'Y X R R L')
        self.assertEqual((report['walls'], report['classic'], report['level']), ('1', '1', '6'))
        self.assertEqual(
            {k: self.state()[k]
             for k in ('speed', 'walls', 'classic')}, {
                 'speed': '6',
                 'walls': '1',
                 'classic': '1'
             }
        )
        # The next start has them, and taps on the lower screen change them too: speed 2, Walls off.
        report = self.run_app('--frames', '10', '--still', '--tap', '128,274', '--tap', '160,350')
        self.assertEqual((report['level'], report['walls'], report['classic']), ('2', '0', '1'))

    def test_with_walls_the_edge_ends_it_and_b_leaves(self):
        # Walls on, start: the snake heads right from the middle and meets the wall in under two seconds. B on the
        # game-over card leaves (the app quits by itself, long before --frames would end it).
        report = self.run_app('--frames', '5', '--press', 'Y A', '--wait', '200', '--press', 'B')
        self.assertEqual((report['state'], report['walls']), ('over', '1'))
        self.assertLessEqual(int(report['steps']), 14)

    def test_b_pauses_a_game_in_play(self):
        report = self.run_app('--frames', '5', '--press', 'A', '--wait', '20', '--press', 'B')
        self.assertEqual(report['state'], 'paused')

    def test_a_direction_still_held_does_not_end_the_pause(self):
        report = self.run_app(
            '--frames', '5', '--press', 'A', '--down', 'UP', '--wait', '40', '--press', 'B', '--wait', '20'
        )
        self.assertEqual((report['state'], report['dir']), ('paused', 'up'))

    def test_a_game_in_play_is_kept_and_counts(self):
        report = self.run_app('--frames', '1200', '--autopilot', '--press', 'A')
        self.assertEqual(report['state'], 'playing')
        score = int(report['score'])
        self.assertGreater(score, 0)
        self.assertGreaterEqual(int(self.state()['best']), score)
        # The next start has it, paused, and A carries on.
        again = self.run_app('--frames', '5')
        self.assertEqual(
            (again['state'], again['score'], again['length'], again['steps']),
            ('paused', report['score'], report['length'], report['steps'])
        )
        on = self.run_app('--frames', '30', '--autopilot', '--press', 'A', '--wait', '30')
        self.assertEqual(on['state'], 'playing')
        self.assertGreater(int(on['steps']), int(report['steps']))
        # A save that makes no sense starts afresh.
        path = self.data / 'state.ini'
        path.write_text(re.sub(r'(?m)^game=.*$', 'game=1 5 0 9 9', path.read_text()))
        self.assertEqual(self.run_app('--frames', '5', '--still')['state'], 'ready')

    def test_changing_the_speed_of_a_paused_game_asks_first(self):
        paused = ('--frames', '5', '--press', 'A', '--wait', '30', '--press', 'B')
        report = self.run_app(*paused, '--press', 'R', '--wait', '10', '--press', 'B', '--wait', '10')
        self.assertEqual((report['state'], report['level']), ('paused', '5'))
        self.assertGreater(int(report['steps']), 0)
        report = self.run_app('--frames', '5', '--still', '--press', 'R', '--wait', '10', '--press', 'A')
        self.assertEqual((report['state'], report['level'], report['steps']), ('ready', '6', '0'))
        self.assertNotIn('game', self.state())

    def test_the_ready_screen_comes_to_rest(self):
        # The kit goes on while anything moves: the attract snake stops by itself after half a minute.
        early = self.run_app('--frames', '1000')
        later = self.run_app('--frames', '2600')
        last = self.run_app('--frames', '3200')
        self.assertEqual(early['state'], 'ready')
        self.assertGreater(int(later['steps']), 0)
        self.assertEqual(later['steps'], last['steps'])

    def test_a_swipe_on_either_screen_steers(self):
        # Heading right at the start: a swipe up on the top screen turns it up, then one left on the lower screen.
        report = self.run_app(
            '--frames', '5', '--press', 'A', '--top-drag', '320,300,320,200,4', '--wait', '20', '--drag',
            '400,300,250,300,4', '--wait', '20', '--press', 'B'
        )
        self.assertEqual((report['state'], report['dir']), ('paused', 'left'))
        # A plain tap on the board starts a game too, and the D-pad steers.
        report = self.run_app(
            '--frames', '5', '--top-tap', '320,240', '--press', 'DOWN', '--wait', '20', '--press', 'B'
        )
        self.assertEqual((report['state'], report['dir']), ('paused', 'down'))

    def test_eaten_apples_drop_into_the_score_below(self):
        # The autopilot plays: every apple it eats flies through the hinge and is counted below when it lands.
        report = self.run_app('--frames', '700', '--autopilot', '--press', 'A')
        self.assertGreater(int(report['landed']), 2, report)
        self.assertGreater(int(report['score']), 0)
        self.assertLessEqual(int(report['shown']), int(report['score']))
        self.assertGreaterEqual(int(report['shown']), int(report['score']) - 2 * int(report['level']) * 10)
        # With Animations off the drop lands at once.
        userdata = self.root / 'userdata'
        userdata.mkdir()
        (userdata / 'preferences.ini').write_text('schema=1\nanimations=0\n')
        report = self.run_app('--frames', '400', '--autopilot', '--press', 'A')
        self.assertGreater(int(report['landed']), 0, report)

    def test_the_launchers_snake_ini_is_taken_over_once(self):
        userdata = self.root / 'userdata'
        userdata.mkdir()
        (userdata / 'snake.ini').write_text('speed=3\nwalls=1\nclassic=1\nbest=42\nbest_walls=17\n')
        report = self.run_app('--frames', '5', '--still')
        self.assertEqual((report['level'], report['walls'], report['classic']), ('3', '1', '1'))
        self.assertEqual((report['best'], report['best_walls']), ('42', '17'))
        self.assertEqual(self.state()['imported'], '1')
        # Taken once: a later change there is not read again.
        (userdata / 'snake.ini').write_text('speed=9\nbest=99\n')
        report = self.run_app('--frames', '5', '--still')
        self.assertEqual((report['level'], report['best']), ('3', '42'))

    def test_another_profile_does_not_take_the_owners_scores(self):
        userdata = self.root / 'userdata'
        (userdata / 'profiles/p2').mkdir(parents=True)
        (userdata / 'snake.ini').write_text('speed=3\nbest=42\n')
        report = self.run_app('--frames', '5', '--still', env={'RGDS_PLAYER_DATA': str(userdata / 'profiles/p2')})
        self.assertEqual(report['best'], '0')
        # The owner (the player folder is userdata itself) still takes them over.
        report = self.run_app(
            '--frames',
            '5',
            '--still',
            env={
                'RGDS_PLAYER_DATA': str(userdata) + '/',
                'RGDS_APP_DATA': str(self.root / 'own')
            }
        )
        self.assertEqual(report['best'], '42')

    def test_every_word_is_translated(self):
        source = (ROOT / 'apps/snake/src/main.cpp').read_text()
        words = set(re.findall(r'\btr\("([^"]+)"\)', source))
        words |= set(re.findall(r'tr\(side \? "([^"]+)" : "([^"]+)"\)', source)[0])
        words |= set(re.findall(r'tr\(i \? "([^"]+)" : "([^"]+)"\)', source)[0])
        self.assertIn('Swipe on either screen to steer', words)
        languages = sorted(p.name for p in (ROOT / 'assets/locales').glob('*-*.tsv'))
        self.assertEqual(sorted(p.name for p in (ROOT / 'apps/snake/locales').glob('*.tsv')), languages)
        for name in languages:
            table = {}
            for line in (ROOT / 'apps/snake/locales' / name).read_text(encoding='utf-8').splitlines():
                if '\t' in line and not line.startswith('#'):
                    key, value = line.split('\t', 1)
                    table[key] = value
            with self.subTest(language=name):
                self.assertEqual(sorted(words - set(table)), [])
                self.assertTrue(all(value.strip() for value in table.values()))
        report = self.run_app('--frames', '5', '--still', env={'RGDS_APPKIT_LANGUAGE': 'de-DE'})
        self.assertEqual(report['state'], 'ready')

    @unittest.skipUnless(shutil.which('zig'), 'zig needed for the device build')
    def test_the_device_zip_comes_with_the_system(self):
        build('device')
        with zipfile.ZipFile(ZIP) as archive:
            names = set(archive.namelist())
            self.assertTrue({'snake/app.ini', 'snake/snake', 'snake/icon.png', 'snake/locales/de-DE.tsv'} <= names)
            manifest = archive.read('snake/app.ini').decode()
        self.assertIn('included=1', manifest)
        self.assertIn('screens=both', manifest)
        sys.path.insert(0, str(ROOT / 'tools'))
        import build_apps
        self.assertIn('snake', [folder.name for folder in build_apps.included_apps()])
        staged = self.root / 'release'
        self.assertIn('snake', build_apps.stage_included(staged / apps.INCLUDED))
        self.assertEqual(apps.install_included(staged, self.root / 'apps'), ['snake'])
        self.assertEqual(apps.blockers(self.root / 'apps/snake'), [])


def battery_taps(start, count, gap=200):
    # The preview's upper half is the top panel's touch screen: the battery sits at its top right.
    return ''.join(
        f'{start + i * gap} finger-down 0.93 0.025\n{start + i * gap + 40} finger-up 0.93 0.025\n'
        for i in range(count)
    )


@unittest.skipUnless(LAUNCHER.exists(), 'Build host launcher first')
class SnakeLauncherTests(unittest.TestCase):
    """The launcher no longer has the game: five quick taps on the battery start the Snake app."""
    def setUp(self):
        self.root = Path(tempfile.mkdtemp(prefix='rgsnl'))
        self.addCleanup(shutil.rmtree, self.root, True)
        self.data = self.root / 'data'
        self.data.mkdir()
        (self.data / 'preferences.ini').write_text('schema=1\nmode=light\nfont=rounded\n')
        (self.data / 'ui.ini').write_text('schema=1\nhome_layout=column\nbackground=plain\nshow_systems=1\n')
        self.apps = self.root / 'apps'
        self.apps.mkdir()
        (self.root / 'nds').mkdir()

    def install(self):
        folder = self.apps / 'snake'
        folder.mkdir()
        (folder / 'app.ini').write_text('schema=1\nname=Snake\nexec=snake.sh\nscreens=both\nincluded=1\n')
        (folder / 'snake.sh').write_text('#!/bin/bash\n')

    def run_ui(self, script, seconds=4):
        (self.root / 'input.txt').write_text(script)
        report = self.root / 'report.json'
        result = subprocess.run(
            [
                str(LAUNCHER), '--preview', '--data',
                str(self.data), '--preferences',
                str(self.data / 'preferences.ini'), '--rom-dir',
                str(self.root / 'nds'), '--system-dir', 'apps=' + str(self.apps), '--input-script',
                str(self.root / 'input.txt'), '--cache-report',
                str(report), '--until-idle', '--seconds',
                str(seconds)
            ],
            cwd=ROOT,
            env=dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy'),
            capture_output=True,
            text=True,
            timeout=60
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        return json.loads(report.read_text())

    def test_five_quick_taps_on_the_battery_start_the_app(self):
        self.install()
        report = self.run_ui(battery_taps(1500, 5))
        self.assertTrue(report['status'].startswith('PREVIEW:'), report['status'])
        self.assertFalse((self.data / 'snake.ini').exists())  # the launcher keeps no game of its own any more

    def test_four_taps_or_slow_taps_do_not(self):
        self.install()
        self.assertFalse(self.run_ui(battery_taps(1500, 4))['status'].startswith('PREVIEW:'))
        self.assertFalse(self.run_ui(battery_taps(1500, 5, gap=800), seconds=6)['status'].startswith('PREVIEW:'))

    def test_without_the_app_they_do_nothing(self):
        report = self.run_ui(battery_taps(1500, 5))
        self.assertFalse(report['status'].startswith('PREVIEW:'), report['status'])
        self.assertTrue(report['home_menu'], report)


if __name__ == '__main__':
    unittest.main()
