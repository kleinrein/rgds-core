"""Run the actual launcher with isolated profile data and SDL's dummy devices."""
import json
import os
import re
import shutil
from pathlib import Path
import subprocess
import tempfile
import unittest
import wave

ROOT = Path(__file__).resolve().parents[1]
BINARY = ROOT / 'build/host/rgds-launcher'

EXTRA_WORLDS = ('film', 'post', 'pit', 'koi', 'stars', 'pals', 'royal', 'yuzu')
BUNDLED = (
    'room', 'crystal', 'zerotrace', 'violet', 'tactile', 'shell', 'sunfruit', 'summit', 'express', 'sideb'
) + EXTRA_WORLDS


class WorldAssets(unittest.TestCase):
    def test_activity_controls_and_motion_names_have_catalog_entries(self):
        launcher = ROOT / 'src/launcher'
        keys = {
            row.split('\t')[0]
            for row in (ROOT / 'assets/locales/en-US.tsv').read_text().splitlines() if row and not row.startswith('#')
        }
        # Catalog parity is checked separately. Pack titles are supplied by the theme.
        for name in ('world_play.hpp', 'world_puzzles.hpp'):
            source = (launcher / name).read_text()
            labels = re.findall(r'"([A-Z][a-z][^"\n]*)"', source)
            self.assertIn('Back', labels)
            self.assertFalse(set(labels) - keys, name)
        motions = (launcher / 'theme_motion.hpp').read_text()
        titles = re.findall(r'"([^"\n]+)", MotionShape::', motions)
        self.assertTrue(titles)
        self.assertFalse(set(titles) - keys)

    def test_screen_coverage_and_saved_order(self):
        settings = (ROOT / 'src/launcher/settings.hpp').read_text()
        pages = re.findall(r'^    (\w+),', settings.split('enum class Page {')[1].split('};')[0], re.M)
        header = (ROOT / 'src/launcher/worlds.hpp').read_text()
        screens = re.findall(r'"(\w+)"', header.split('screen_names[] = {')[1].split('};')[0])
        self.assertEqual(screens[:len(pages)], pages)
        for name in (*BUNDLED, "nds-lite"):
            lines = (ROOT / 'themes/worlds' / name / 'screens.txt').read_text().splitlines()
            self.assertCountEqual([line.split()[0] for line in lines if line and not line.startswith('#')], screens)

    def test_bundled_games_are_distinct(self):
        activities = []
        for name in BUNDLED:
            manifest = (ROOT / 'themes/worlds' / name / 'world.ini').read_text()
            activities.append(re.search(r'^activity=(\w+)$', manifest, re.M).group(1))
        self.assertEqual(len(set(activities)), len(BUNDLED))

    def test_packs(self):
        for name in (*BUNDLED, "nds-lite"):
            pack = ROOT / 'themes/worlds' / name
            self.assertLess((pack / 'scene.bmp').stat().st_size, 3 * 1024 * 1024)
            self.assertGreaterEqual(len(list((pack / 'sounds').glob('*.wav'))), 8)
            for cue in (pack / 'sounds').glob('*.wav'):
                with wave.open(str(cue)) as f:
                    self.assertEqual((f.getnchannels(), f.getsampwidth(), f.getframerate()), (1, 2, 32000))
                    self.assertTrue(100 < f.getnframes() <= 64000)


@unittest.skipUnless(BINARY.exists(), 'Build the host launcher first')
class WorldPreview(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.data = Path(temp.name)
        self.ui = self.data / 'ui.ini'

    def preview(self, *options, script='', replay=False):
        report, shot = self.data / 'report.json', self.data / 'screen.bmp'
        args = [str(BINARY), '--preview', '--data', str(self.data), '--cache-report', str(report), *options]
        env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy')
        if replay:
            env['RGDS_REPLAY_CLOCK'] = '1'
        else:
            args += ['--screenshot', str(shot)]
        if script:
            path = self.data / 'input.txt'
            path.write_text(script)
            args += ['--input-script', str(path), '--until-idle', '--seconds', '2']
        else:
            args += ['--frames', '4']
        subprocess.run(args, cwd=ROOT, env=env, check=True, timeout=30 if replay else 12, capture_output=True)
        return json.loads(report.read_text()), b'' if replay else shot.read_bytes()

    def test_room_settings_keep_world_art_with_classic_pixel_preference(self):
        # Sample the twelve drawer icons, away from labels and focus borders.
        def icons(style):
            self.ui.write_text(f'schema=1\nworld=room\nicon_style={style}\nanimations=0\nmenu_music=0\n')
            report, bmp = self.preview('--settings')
            self.assertEqual(report['world_id'], 'room')
            start = int.from_bytes(bmp[10:14], 'little')
            rows = []
            for cy in range(588, 888, 54):
                for cx in (48, 357):
                    pixels = []
                    for y in range(cy - 12, cy + 12):
                        pos = start + ((959 - y) * 640 + cx - 12) * 4
                        pixels.extend(bmp[i:i + 3] for i in range(pos, pos + 96, 4))
                    self.assertGreater(len(set(pixels)), 20, (style, cx, cy))
                    rows.append(pixels)
            return rows

        self.assertEqual(icons('pixel'), icons('rich'))

    def test_screen_overrides_and_fallback(self):
        root = self.data / 'themes'
        shutil.copytree(ROOT / 'themes/default', root / 'default')
        pack = root / 'worlds/demo'
        shutil.copytree(ROOT / 'themes/worlds/crystal', pack)
        self.ui.write_text('schema=1\nworld=demo\nanimations=0\n')
        options = ('--themes', str(root / 'default'), '--settings', '--section', 'sound')
        screen = pack / 'screens.txt'
        row = 'Sound ledger sound bottom left 92 94 20 -24 16\n'
        screen.write_text(row)
        report, _ = self.preview(*options)
        self.assertEqual((report['world_id'], report['world_screen'], report['world_pitch']), ('demo', 'Sound', 94))
        report, _ = self.preview('--themes', str(root / 'default'), '--settings', '--section', 'controls')
        self.assertEqual(report['world_pitch'], 82)
        for invalid in (row * 2, row.replace('Sound', 'Unknown'), row.replace('94', '65'), row.replace('20', '121')):
            screen.write_text(invalid)
            report, _ = self.preview(*options)
            self.assertEqual(report['world_id'], '')
        screen.unlink()
        report, _ = self.preview(*options)
        self.assertEqual((report['world_id'], report['world_pitch']), ('demo', 82))

    def test_quick_menu_can_override_settings_grid(self):
        root = self.data / 'themes'
        shutil.copytree(ROOT / 'themes/default', root / 'default')
        pack = root / 'worlds/demo'
        shutil.copytree(ROOT / 'themes/worlds/crystal', pack)
        self.ui.write_text('schema=1\nworld=demo\nanimations=0\n')
        (pack / 'screens.txt').write_text('QuickMenu ticket games top left 70 82 0 56 0\n')
        report, _ = self.preview(
            '--themes', str(root / 'default'), '--game-menu', '--game-core', 'dsperate', script='400 key Down\n'
        )
        self.assertEqual((report['world_screen'], report['profile_focus']), ('QuickMenu', 1))

    def test_grids_follow_the_library_style(self):
        # One pack, one palette: only library_view changes, and each grid must change with it.
        root = self.data / 'themes'
        shutil.copytree(ROOT / 'themes/default', root / 'default')
        pack = root / 'worlds/demo'
        shutil.copytree(ROOT / 'themes/worlds/crystal', pack)
        manifest = (pack / 'world.ini').read_text()
        roms, gba = self.data / 'roms', self.data / 'gba'
        roms.mkdir()
        gba.mkdir()
        for i in range(14):
            (roms / f'Game {i:02}.nds').write_bytes(b'fixture')
        (gba / 'Game.gba').write_bytes(bytes(1024))
        options = ('--themes', str(root / 'default'), '--rom-dir', str(roms), '--system-dir', f'gba={gba}')

        def tiles(bmp):
            # A 24-bit or 32-bit bottom-up BMP, two panels tall: the lower panel's first two rows of tiles.
            start, width = int.from_bytes(bmp[10:14], 'little'), int.from_bytes(bmp[18:22], 'little')
            height, depth = abs(int.from_bytes(bmp[22:26], 'little',
                                               signed=True)), int.from_bytes(bmp[28:30], 'little') // 8
            stride = (width * depth + 3) // 4 * 4
            return b''.join(bmp[start + (height - 1 - y) * stride:][:stride] for y in range(630, 820))

        for prefs, page, script in (
            ('library_zoom=1', '--library', '1500 release\n'), ('library_zoom=2', '--library', '1500 release\n'),
            ('show_systems=1\nsystems_layout=grid', '--home', '900 key Return\n')
        ):
            looks = set()
            for style in ('reef', 'timetable', 'contact', 'cabinet'):
                (pack /
                 'world.ini').write_text(re.sub('^library_view=.*$', f'library_view={style}', manifest, flags=re.M))
                self.ui.write_text(f'schema=1\nworld=demo\nanimations=0\n{prefs}\n')
                report, bmp = self.preview(*options, page, script=script)
                self.assertEqual(report['world_id'], 'demo')
                self.assertEqual(report['systems_menu'], page == '--home')
                looks.add(tiles(bmp))
            self.assertEqual(len(looks), 4, prefs)

    def gallery_options(self):
        # Keep Classic, Crystal and Room in fixed positions as more packs ship.
        root = self.data / 'themes'
        for folder in ('default', 'worlds/crystal', 'worlds/room'):
            shutil.copytree(ROOT / 'themes' / folder, root / folder)
        return ('--themes', str(root / 'default'), '--settings')

    def test_switch_audio_and_persist(self):
        self.ui.write_text('schema=1\nanimations=0\nmenu_music=1\n')
        report, _ = self.preview(
            *self.gallery_options(),
            '--section',
            'theme',
            script='500 key Right\n850 key A\n950 key Left\n1050 key Right\n1150 key Right\n1300 key A\n'
        )
        self.assertIn('world=room\n', self.ui.read_text())
        self.assertEqual(report['music_reads'], 3)
        self.assertGreater(report['music_samples'], 1450000)
        self.assertTrue(report['menu_music_playing'])

    def test_fallback_and_accessibility(self):
        def draw(world, contrast=0):
            self.ui.write_text(
                f'schema=1\nanimations=0\nworld={world}\nhigh_contrast={contrast}\nmenu_music=0\n'
                'menu_sounds=0\n'
            )
            report, bmp = self.preview('--home')
            self.assertEqual((report['sound_reads'], report['music_reads']), (0, 0))
            # Exclude the status bar and clock hands. Compare the top left wallpaper.
            return bmp[-640 * 4 * 100:-640 * 4 * 50]

        classic = draw('')
        self.assertEqual(draw('../room'), classic)
        self.assertEqual(draw('missing'), classic)
        self.assertNotEqual(draw('room'), classic)
        self.assertNotEqual(draw('room'), draw('crystal'))
        contrast = draw('', 1)
        self.assertEqual(draw('missing', 1), contrast)
        for pack in BUNDLED:
            themed = draw(pack)
            self.assertEqual(draw(pack, 1), themed)
            self.assertNotEqual(themed, contrast)

    def test_nds_lite_controls(self):
        menu = 'click 320 450'
        alarm = 'click 610 450'
        cases = [
            (['key Down', 'key Right'], 'Home', 2, 0, -1, 0),
            ([menu], 'Settings', 5, 0, -1, 0),
            ([menu, 'click 375 350', 'key Left', 'key Return', 'key b'], 'Settings', 5, 2, 3, 0),
            ([menu, 'click 500 350', 'key b'], 'Settings', 5, 3, -1, 0),
            (['click 220 240'], 'ChatLobby', 1, 0, -1, 0),
            (['click 250 103'], 'Library', 0, 0, -1, 0),
            ([menu, 'key Right', 'key Return', 'key Return'], 'Settings', 5, 1, 0, 1),
            ([menu, 'key y', 'key b', 'key b'], 'Home', 5, 0, -1, 0),
            ([alarm], 'Home', 6, 0, -1, 4),
            ([alarm, 'key Return'], 'Home', 6, 0, -1, 2),
            ([alarm, 'click 320 235', 'key Up', 'key Return', 'key Return'], 'Home', 6, 0, -1, 0),
        ]
        for actions, page, home, group, sub, mode in cases:
            with self.subTest(actions=actions):
                self.ui.write_text('schema=1\nworld=nds-lite\nanimations=0\nmenu_music=0\nmenu_sounds=1\n')
                script = ''.join(f'{200+i*260} {a}\n' for i, a in enumerate(actions))
                r, _ = self.preview('--home', script=script, replay=True)
                self.assertEqual(r['world_id'], 'nds-lite')
                self.assertEqual((r['world_screen'], r['lite_home'], r['lite_group'], r['lite_sub'], r['lite_alarm']),
                                 (page, home, group, sub, mode))
                self.assertGreater(r['sound_plays'], 0)

    def lite_replay(self, actions):
        self.ui.write_text('schema=1\nworld=nds-lite\naccent=3\nanimations=0\nmenu_music=0\nmenu_sounds=1\n')
        script = ''.join(f'{150+i*180} {a}\n' for i, a in enumerate(['click 320 450', *actions]))
        return self.preview('--home', script=script, replay=True)[0]

    def test_nds_lite_editors(self):
        # Centre, above, right, and the extra tile to the left of Nickname.
        for group, editors in enumerate([[1, 2, 3], [0, 4, 5], [6, 7, 8, 9]]):
            x = 135 + group * 120
            for sub, editor in enumerate(editors):
                with self.subTest(group=group, sub=sub):
                    dx, y = [(0, 230), (0, 115), (120, 230), (-120, 230)][sub]
                    actions = [f'click {x} 350', f'click {x+dx} {y}']
                    r = self.lite_replay(actions)
                    self.assertEqual((r['world_screen'], r['lite_group'], r['lite_sub'], r['lite_editor'],
                                      r['lite_alarm']), ('Settings', group, sub, editor, int(editor == 0)))
                    r = self.lite_replay([*actions, 'key b'])
                    self.assertEqual((r['lite_group'], r['lite_sub'], r['lite_editor'], r['lite_alarm']),
                                     (group, sub, 0, 0))

    def test_nds_lite_touch_check(self):
        taps = ['click 500 350', 'click 400 200', 'click 80 80', 'click 560 400', 'click 320 240']
        for i, expected in enumerate([0, 0, 1, 2, 3], 1):
            r = self.lite_replay(taps[:i])
            self.assertEqual((r['lite_editor'], r['lite_cursor']), (10, expected))
        self.assertEqual(self.lite_replay(taps + ['key Return'])['lite_cursor'], 0)
        self.assertEqual(self.lite_replay(taps + ['key b'])['lite_editor'], 0)

    def test_nds_lite_save(self):
        user = 'click 375 350'
        for actions, expected in [
            (['click 135 350', 'click 135 230', 'click 475 130', 'click 460 450'], 'language=1'),
            ([user, 'click 255 230', 'key Up', 'key Right', 'key Up', 'key Return'], 'birthday=02-02'),
            ([user, 'click 495 230', 'key Return', 'key y'], 'message=1'),
            ([user, 'click 375 230', 'key Down', 'key Return', 'click 460 450'], 'nickname=q'),
        ]:
            r = self.lite_replay(actions)
            self.assertEqual(r['lite_editor'], 0)
            self.assertIn(expected, (self.data / 'ds.ini').read_text().splitlines())
        before = (self.data / 'ds.ini').read_bytes()
        self.lite_replay([user, 'click 495 230', 'key Return', 'key b'])
        self.assertEqual((self.data / 'ds.ini').read_bytes(), before)

    def test_nds_lite_colour_and_screen_touch(self):
        for group, tile, choice, expected in [
            (375, '375 115', '250 200', 6),
            (135, '255 230', '180 300', 1),
        ]:
            with self.subTest(group=group):
                r = self.lite_replay([f'click {group} 350', 'click ' + tile, 'click ' + choice, 'click 460 450'])
                self.assertEqual(r['lite_editor'], 0)
                script = f'200 click 320 450\n400 click {group} 350\n600 click {tile}\n'
                reopened, _ = self.preview('--home', script=script, replay=True)
                self.assertEqual(reopened['lite_cursor'], expected)
                self.assertIn('accent=3', self.ui.read_text().splitlines())

    def test_nds_lite_system_defaults(self):
        for group, tile, path, expected in [
            (135, '135 115', 'system-defaults/nds.ini', 'start=continue'),
            (135, '255 230', 'system-defaults/gba.ini', 'second=swap'),
            (255, '255 115', 'system.ini', 'date_format=1'),
            (255, '375 230', 'system.ini', 'time_format=1'),
        ]:
            with self.subTest(path=path, expected=expected):
                actions = [f'click {group} 350', 'click ' + tile, 'key Right', 'key Return']
                r = self.lite_replay(actions)
                self.assertEqual(r['lite_editor'], 0)
                self.assertIn(expected, (self.data / path).read_text().splitlines())
                self.assertEqual(self.lite_replay(actions[:2])['lite_cursor'], 1)

    def test_nds_lite_settings_entrance(self):
        # Run across the intentionally still interval before the row rises.
        # An early direction skips it, and reduced motion never schedules ticks.
        for animations, move_at, expected in [(1, 2600, 8), (1, 400, 2), (0, 2600, 2)]:
            with self.subTest(animations=animations, move_at=move_at):
                self.ui.write_text(f'schema=1\nworld=nds-lite\nanimations={animations}\nmenu_music=0\nmenu_sounds=1\n')
                script = self.data / 'entrance.txt'
                script.write_text(f'200 click 320 450\n{move_at} key Right\n')
                report = self.data / 'entrance.json'
                env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', RGDS_REPLAY_CLOCK='1')
                subprocess.run([str(BINARY), '--preview', '--home', '--data', str(self.data),
                                '--input-script', str(script), '--seconds', '4', '--cache-report', str(report)],
                               cwd=ROOT, env=env, check=True, timeout=30, capture_output=True)
                result = json.loads(report.read_text())
                self.assertEqual((result['world_screen'], result['lite_group']), ('Settings', 1))
                self.assertEqual(result['sound_plays'], expected)

    def test_nds_lite_nearby_sheet(self):
        self.ui.write_text('schema=1\nworld=nds-lite\nanimations=1\nmenu_music=0\n')
        r, _ = self.preview('--home', script='350 click 450 235\n', replay=True)
        self.assertEqual(r['nearby']['sheet'], 1)
        self.assertFalse(r['nearby']['looking'])

    def test_sky_breeze_carousel_and_shortcuts(self):
        for script, selected, focus, screen in [
            ('250 key Left\n', 2, -1, 'Home'),
            ('250 click 320 322\n', 2, -1, 'Home'),
            ('250 click 152 322\n', 3, -1, 'Home'),
            ('250 key Right\n500 click 15 245\n', 1, -1, 'Home'),
            ('250 click 625 245\n', 9, -1, 'Home'),
            ('250 key Up\n500 key Right\n', 1, 5, 'Home'),
            ('250 key Up\n500 key Down\n750 key Right\n', 9, -1, 'Home'),
            ('250 click 96 450\n', 0, -1, 'Settings'),
            ('250 click 450 450\n', 1, -1, 'Library'),
            ('250 key Up\n500 click 450 450\n', 1, -1, 'Display'),
            ('250 key Left\n500 key Left\n750 key Left\n1000 key Right\n', 3, -1, 'Home'),
        ]:
            with self.subTest(script=script):
                self.ui.write_text('schema=1\nworld=sky-breeze\nanimations=0\nmenu_music=0\n')
                report, _ = self.preview('--home', script=script, replay=True)
                self.assertEqual(report['world_id'], 'sky-breeze')
                self.assertEqual(report['home_selected'], selected)
                self.assertEqual(report['home_bar_focus'], focus)
                self.assertEqual(report['world_screen'], screen)

    def test_sky_breeze_game_track_and_reduced_motion(self):
        root = self.data / 'themes'
        shutil.copytree(ROOT / 'themes/default', root / 'default')
        pack = root / 'worlds/demo'
        shutil.copytree(ROOT / 'themes/worlds/sky-breeze', pack)
        games = self.data.resolve() / 'roms'
        games.mkdir()
        game = games / 'Moon Lake.nds'
        game.write_bytes(bytes(32768))

        def render(offset, animated):
            (pack / 'game-motion.txt').write_text(
                ''.join(f'"Moon Lake.nds" {ms} {offset} 0 0 0 100\n' for ms in (0, 800))
            )
            self.ui.write_text(
                f'schema=1\nworld=demo\nmenu_music=0\nanimations={animated}\nhome_tile=game:{game}\t\tnds\tMoon Lake\n'
            )
            report, bmp = self.preview('--themes', str(root / 'default'), '--rom-dir', str(games), '--home')
            self.assertEqual(report['home_list'], f'game:{game}')
            self.assertEqual(report['world_id'], 'demo')
            start = int.from_bytes(bmp[10:14], 'little')
            return b''.join(bmp[pos:pos + 4 * 110] for y in range(120, 230)
                            for pos in [start + ((959 - y) * 640 + 175) * 4])

        self.assertNotEqual(render(-90, 1), render(90, 1))
        self.assertEqual(render(-90, 0), render(90, 0))

    def test_sky_breeze_home_coverage(self):
        for variant in ('', 'midnight'):
            self.ui.write_text(f'schema=1\nworld=sky-breeze\nvariation.sky-breeze={variant}\nmenu_music=0\n')
            report, _ = self.preview('--home', script=''.join(f'{200+i*210} key Right\n' for i in range(6)), replay=True)
            self.assertEqual(report['home_list'], 'recents,favourites,games,resume,settings,chat,media,album,apps')
            self.assertEqual(report['home_selected'], 7)
            self.assertEqual(report['render_file_reads'], 0)

    def test_sky_breeze_midnight(self):
        self.ui.write_text('schema=1\nworld=sky-breeze\nanimations=0\nmenu_music=0\n')
        _, day = self.preview('--home')
        # Variation follows CORE Worlds, Home tiles, Animations and Typeface.
        steps = ''.join(f'{at} key Down\n' for at in (200, 400, 600, 800))
        self.preview(
            '--settings', '--section', 'theme', script=steps + '1000 key A\n1300 key Down\n1600 key A\n', replay=True
        )
        self.assertIn('variation.sky-breeze=midnight', self.ui.read_text())
        report, night = self.preview('--home')
        self.assertEqual(report['world_variation'], 'midnight')
        self.assertEqual(report['render_file_reads'], 0)
        # The board and deeper settings use the same wallpaper and status strip as Home.
        samples = [day, night]
        for options in [('--settings',), ('--settings', '--section', 'display')]:
            report, detail = self.preview(*options)
            self.assertEqual(report['render_file_reads'], 0)
            samples.append(detail)
            wallpaper = 122 + ((959 - 122) * 640 + 42) * 4
            self.assertEqual(detail[wallpaper:wallpaper + 3], night[wallpaper:wallpaper + 3])
        # The connected badge keeps the same two blue bands in either palette.
        for screen in samples:
            for y, rgb in [(13, (58, 182, 246)), (30, (31, 168, 237))]:
                offset = 122 + ((959 - y) * 640 + 53) * 4
                self.assertEqual(tuple(screen[offset:offset + 3][::-1]), rgb)
        # Compare the upper wallpaper and lower toolbar away from icons.
        for x, y in [(42, 122), (10, 510)]:
            offset = 122 + ((959 - y) * 640 + x) * 4
            self.assertGreater(sum(day[offset:offset + 3]) - sum(night[offset:offset + 3]), 300)

    def test_shelf_and_orbit_use_their_own_focus_order(self):
        for pack, target in [('room', 2), ('crystal', 9)]:
            self.ui.write_text(f'schema=1\nworld={pack}\nanimations=0\nmenu_music=0\n')
            report, _ = self.preview('--home', script='300 key Right\n')
            self.assertEqual(report['home_selected'], target)

    def test_bad_timeline_is_skipped_and_does_not_break_other_packs(self):
        import shutil
        root = self.data / 'themes'
        shutil.copytree(ROOT / 'themes/default', root / 'default')
        for name in ('broken', 'room'):
            shutil.copytree(ROOT / 'themes/worlds/room', root / 'worlds' / name)
        (root / 'worlds/broken/layers.txt').write_text('idle glow ffffff 0 0 12 12 12 12 10 10 1 1\n')
        self.ui.write_text('schema=1\nworld=broken\nanimations=0\n')
        self.preview('--themes', str(root / 'default'), '--settings', '--section', 'theme', script='600 key Right\n')
        self.assertIn('world=room\n', self.ui.read_text())

    def test_gallery_first_and_world_settings_preserve_classic(self):
        self.ui.write_text(
            'schema=1\nanimations=0\nbackground=plain\nicon_style=pixel\nhome_layout=carousel\nhigh_contrast=1\n'
        )
        section = ('--settings', '--section', 'theme')
        report, _ = self.preview(*section, script='240 click 210 118\n')
        self.assertTrue(report['picker_open'])
        report, _ = self.preview(*section, script='250 key Right\n550 key Down\n700 key Down\n900 key A\n')
        self.assertEqual(report['world_id'], 'crystal')
        self.assertEqual(report['world_screen'], 'Motion')
        for saved in ('background=plain', 'icon_style=pixel', 'home_layout=carousel', 'high_contrast=1'):
            self.assertIn(saved, self.ui.read_text())
        report, _ = self.preview(*section, script='300 click 475 118\n')
        self.assertEqual(report['picker_focus'], 1)
        self.assertTrue(report['picker_open'])
        report, _ = self.preview(*section, script='300 key Down\n500 key Down\n700 key Down\n900 key Down\n')
        self.assertEqual(report['profile_focus'], 4)  # Variation follows Typeface.
        report, _ = self.preview(*section, script='300 key A\n550 key Left\n800 key A\n')
        self.assertEqual(report['world_id'], '')
        self.assertIn('high_contrast=1', self.ui.read_text())

    def test_gallery_matches_home_without_applying(self):
        self.ui.write_text('schema=1\nanimations=0\nmenu_music=0\n')
        report, preview = self.preview('--settings', '--section', 'theme', script='250 key A\n550 key Right\n')
        self.assertEqual(report['picker_focus'], 1)
        self.assertEqual(report['world_id'], '')
        self.assertEqual(report['world_screen'], 'Appearance')
        self.assertEqual(report['render_file_reads'], 0)
        self.assertNotIn('world=crystal', self.ui.read_text())
        self.ui.write_text('schema=1\nworld=crystal\nanimations=0\nmenu_music=0\n')
        _, home = self.preview('--home')
        # BMP rows run bottom to top. Exclude the live status bar.
        panel = slice(-432 * 640 * 4, -48 * 640 * 4)
        self.assertTrue(preview[panel] == home[panel], 'The gallery should draw the same scene as Home')

    def test_gallery_categories_and_shuffle_only_preview(self):
        self.ui.write_text('schema=1\nanimations=0\nmenu_music=0\n')
        section = ('--settings', '--section', 'theme')
        for step, focus in (
            ('450 key Right\n600 key ]\n800 key [\n', 1),
            ('450 click 205 78\n700 key [\n', 0),
            ('450 key ]\n700 click 95 78\n', 0),
            ('450 key Right\n600 key Right\n750 key Right\n', 3),
            ('450 key Y\n', None),
            ('450 click 548 28\n', None),
        ):
            with self.subTest(step=step):
                report, _ = self.preview(*section, script='250 key A\n' + step, replay=True)
                self.assertTrue(report['picker_open'])
                self.assertEqual(report['world_id'], '')
                self.assertEqual(report['render_file_reads'], 0)
                if focus is None:
                    self.assertGreater(report['picker_focus'], 0)
                else:
                    self.assertEqual(report['picker_focus'], focus)

    def test_gallery_filtered_apply_by_controller_and_touch(self):
        section = (*self.gallery_options(), '--section', 'theme')
        self.ui.write_text('schema=1\nanimations=0\nmenu_music=0\n')
        # All, Nature (Crystal), Playful (Room), Retro (Classic).
        report, _ = self.preview(*section, script='250 key A\n450 key ]\n650 key ]\n850 key A\n')
        self.assertEqual(report['world_id'], 'room')
        report, _ = self.preview(*section, script='250 key A\n450 click 250 75\n650 key A\n')
        self.assertEqual(report['world_id'], 'crystal')

    def test_gallery_scroll_preview_and_apply(self):
        # A partial last row, independent of which themes ship with the launcher.
        root = self.data / 'themes'
        shutil.copytree(ROOT / 'themes/default', root / 'default')
        for suffix in 'abcdefgh':
            shutil.copytree(ROOT / 'themes/worlds/crystal', root / 'worlds' / f'pack{suffix}')
        section = ('--themes', str(root / 'default'), '--settings', '--section', 'theme')
        self.ui.write_text('schema=1\nanimations=0\n')
        opened = '250 key A\n'
        down = '400 key Down\n550 key Down\n700 key Down\n850 key Down\n'
        restored, _ = self.preview(*section, script=opened + '400 wheel 0 -5\n650 key ]\n850 key [\n', replay=True)
        self.assertEqual(restored['picker_scroll'], 200)
        self.assertEqual(restored['picker_focus'], 4)
        for step in (
            down, '450 click 628 398\n', '450 tap 480 410\n520 drag 480 30\n650 release\n', '450 wheel 0 -10\n'
        ):
            with self.subTest(step=step):
                report, _ = self.preview(*section, script=opened + step + '1100 click 160 345\n')
                self.assertTrue(report['picker_open'])
                self.assertGreater(report['picker_scroll'], 0)
                self.assertEqual(report['picker_focus'], 8)
                self.assertEqual(report['world_id'], '')
                self.assertEqual(report['render_file_reads'], 0)
        report, _ = self.preview(*section, script=opened + down + '1050 key Up\n1200 key Right\n1400 click 540 454\n')
        self.assertFalse(report['picker_open'])
        self.assertEqual(report['world_id'], 'packg')

    def test_world_open_close_settles_and_keeps_textures_bounded(self):
        signatures = set()
        for pack in BUNDLED:
            with self.subTest(pack=pack):
                self.ui.write_text(f'schema=1\nworld={pack}\nanimations=1\nview_animations=1\nmenu_music=0\n')
                # Replay every input and measure the renderer without writing a BMP per frame.
                report, _ = self.preview(
                    '--settings', replay=True, script='280 key A\n700 key Escape\n1100 key A\n1500 key Escape\n'
                )
                self.assertEqual(report['world_screen'], 'Settings')
                self.assertEqual(report['view_transition_style'], 'theme')
                signatures.add(report['theme_motion'])
                self.assertGreaterEqual(report['view_transitions'], 4)
                self.assertGreater(report['view_animation_frames'], 0)
                self.assertEqual(report['evictions'], 0)
                self.assertEqual(report['render_file_reads'], 0)
                self.assertLess(report['texture_bytes'], 9 * 1024 * 1024)

        self.assertEqual(len(signatures), len(BUNDLED))

    def test_spatial_pack_rejects_bad_positions(self):
        root = self.data / 'themes'
        shutil.copytree(ROOT / 'themes/default', root / 'default')
        pack = root / 'worlds/demo'
        shutil.copytree(ROOT / 'themes/worlds/express', pack)
        self.ui.write_text('schema=1\nworld=demo\nanimations=0\n')
        positions = pack / 'positions.txt'
        valid = positions.read_text()
        for data in (
            valid, valid.replace('84 65', '308 65'), valid.replace('84 65', '65 65'), valid + '1 1\n',
            valid.replace('84 65', '84 65 -26'), valid.replace('84 65', '84 65 4x')
        ):
            positions.write_text(data)
            report, _ = self.preview('--themes', str(root / 'default'), '--home')
            self.assertEqual(report['world_id'], 'demo' if data == valid else '')

    def test_world_menu_touch_matches_dpad(self):
        # The fourth section is Sound. The initial selection is Theme.
        for pack, x, y, keys in [
            ('film', 116, 200, ['Down', 'Left']),
            ('post', 471, 164, ['Down']),
            ('pit', 116, 200, ['Down', 'Left']),
            ('koi', 545, 132, ['Right', 'Right']),
            ('stars', 545, 132, ['Right', 'Right']),
            ('pals', 545, 132, ['Right', 'Right']),
            ('royal', 116, 200, ['Down', 'Left']),
            ('yuzu', 471, 164, ['Down']),
            ('express', 240, 272, ['Down', 'Down']),
            ('summit', 380, 272, ['Down', 'Down']),
            ('sideb', 547, 127, ['Right', 'Right']),
            ('violet', 370, 155, ['Right', 'Right']),
            ('sunfruit', 557, 165, ['Right', 'Right']),
            ('tactile', 120, 208, ['Down', 'Left']),
            ('zerotrace', 430, 166, ['Down']),
            ('room', 460, 158, ['Down']),
        ]:
            dpad = ''.join(f'{250 + i * 225} key {key}\n' for i, key in enumerate([*keys, 'A']))
            for script in (dpad, f'350 click {x} {y}\n'):
                with self.subTest(pack=pack, script=script):
                    self.ui.write_text(f'schema=1\nworld={pack}\nanimations=0\n')
                    report, _ = self.preview('--settings', script=script)
                    self.assertEqual(report['world_screen'], 'Sound')

    def test_world_board_page_tabs(self):
        for pack in ('summit', 'express'):
            for script in ('250 key Right\n550 key A\n', '250 click 602 330\n550 click 396 162\n'):
                with self.subTest(pack=pack, script=script):
                    self.ui.write_text(f'schema=1\nworld={pack}\nanimations=0\n')
                    report, _ = self.preview('--settings', script=script)
                    self.assertEqual(report['world_screen'], 'Power')

    def test_record_and_cabinet_browsers(self):
        for pack in ('sideb', 'violet'):
            for script in ('250 key Right\n', '250 click 495 182\n'):
                with self.subTest(pack=pack, script=script):
                    self.ui.write_text(f'schema=1\nworld={pack}\nanimations=0\n')
                    report, _ = self.preview('--home', script=script)
                    self.assertEqual((report['world_screen'], report['home_selected']), ('Home', 2))
                    report, _ = self.preview('--home', script=script + '600 click 320 170\n')
                    self.assertNotEqual(report['world_screen'], 'Home')

    def test_world_variations_load_and_change_artwork(self):
        for pack in BUNDLED:
            if pack == 'shell':
                continue
            variants = sorted((ROOT / 'themes/worlds' / pack / 'variants').glob('*/palette.ini'))
            self.assertGreaterEqual(len(variants), 2, pack)
            looks = set()
            for variant in [''] + [path.parent.name for path in variants]:
                with self.subTest(pack=pack, variant=variant):
                    self.ui.write_text(f'schema=1\nworld={pack}\nvariation.{pack}={variant}\nanimations=0\n')
                    report, shot = self.preview('--home')
                    self.assertEqual((report['world_id'], report['world_variation']), (pack, variant))
                    self.assertEqual(report['render_file_reads'], 0)
                    looks.add(shot[-640 * 4 * 100:-640 * 4 * 50])
            self.assertEqual(len(looks), len(variants) + 1, pack)

    def test_variation_replaces_cached_scene_and_remembers_other_worlds(self):
        self.ui.write_text('schema=1\nworld=koi\nvariation.room=mint-studio\nanimations=0\n')
        options = ('--settings', '--section', 'theme')
        pick = '250 click 300 375\n500 key Down\n750 key Down\n1000 key A\n'
        report, changed = self.preview(*options, script=pick)
        self.assertEqual(report['world_variation'], 'moonlit-pond')
        self.assertIn('variation.room=mint-studio', self.ui.read_text())
        report, restored = self.preview(*options, script='250 key Down\n500 key Down\n750 key Down\n')
        self.assertEqual(report['world_variation'], 'moonlit-pond')
        # The previously cached daylight scene should already match a cold start.
        band = slice(-640 * 4 * 100, -640 * 4 * 50)
        self.assertEqual(changed[band], restored[band])

    def test_invalid_grade_keeps_parent_and_sibling(self):
        options = self.gallery_options()
        grade = self.data / 'themes/worlds/crystal/variants/deep-sea/grade.txt'
        grade.write_text('101 123456\n')
        for name, expected in [('deep-sea', ''), ('tropical-lagoon', 'tropical-lagoon')]:
            self.ui.write_text(f'schema=1\nworld=crystal\nvariation.crystal={name}\nanimations=0\n')
            report, _ = self.preview(*options)
            self.assertEqual((report['world_id'], report['world_variation']), ('crystal', expected))

    def test_pearl_variation(self):
        self.ui.write_text('schema=1\nworld=shell\nanimations=0\n')
        options = ('--settings', '--section', 'theme')
        self.preview(*options, script='250 click 300 375\n550 key Down\n850 key A\n')
        self.assertIn('variation.shell=onyx-pink', self.ui.read_text())
        report, shot = self.preview('--home')
        self.assertEqual(report['world_id'], 'shell')
        # The selected page dot is magenta on the lower screen (bottom-up BGRA).
        dot = 122 + ((479 - 287) * 640 + 216) * 4
        self.assertEqual(shot[dot:dot + 3], bytes.fromhex('9539ff'))
        self.preview(*options, script='250 click 300 375\n550 key Up\n850 key A\n')
        self.assertNotIn('variation.shell=', self.ui.read_text())
        _, original = self.preview('--home')
        self.assertNotEqual(shot[dot:dot + 3], original[dot:dot + 3])
        self.ui.write_text('schema=1\nworld=shell\nvariation.shell=missing\nanimations=0\n')
        report, fallback = self.preview('--home')
        self.assertEqual(report['world_id'], 'shell')
        self.assertEqual(fallback[dot:dot + 3], original[dot:dot + 3])

    def test_pearl_strip_focus_and_open(self):
        self.ui.write_text('schema=1\nworld=shell\nanimations=0\n')
        report, _ = self.preview('--home', script='300 click 455 194\n')
        self.assertEqual((report['world_screen'], report['home_selected']), ('Home', 9))
        report, _ = self.preview('--home', script='300 key Right\n600 key Right\n')
        self.assertEqual(report['home_selected'], 2)
        report, _ = self.preview('--home', script='300 click 320 350\n')
        self.assertNotEqual(report['world_screen'], 'Home')

    def test_three_column_sound_tile_matches_dpad(self):
        # From Theme, Down then Left reaches Sound at the start of row two.
        for pack in ('shell', 'tactile'):
            for script in ('250 key Down\n510 key Left\n810 key A\n', '300 click 110 201\n'):
                with self.subTest(pack=pack, script=script):
                    self.ui.write_text(f'schema=1\nworld={pack}\nanimations=0\n')
                    report, _ = self.preview('--settings', script=script)
                    self.assertEqual(report['world_id'], pack)
                    self.assertEqual(report['world_screen'], 'Sound')
                    self.assertEqual(report['view_animation_frames'], 0)

    def test_board_touch_and_picker_cancel(self):
        options = self.gallery_options()
        for pack, x in [('crystal', 240), ('room', 455)]:
            self.ui.write_text(f'schema=1\nworld={pack}\nanimations=0\nmenu_music=1\n')
            events = f'200 click {x} 115\n500 click 144 110\n700 click 455 160\n900 key Left\n'
            report, _ = self.preview(*options, script=events)
            self.assertTrue(report['picker_open'])
            self.assertEqual(report['picker_focus'], 0)
            report, _ = self.preview(*options, script=events + '1200 key Escape\n')
            self.assertFalse(report['picker_open'])
            self.assertEqual(report['music_reads'], 1)
            self.assertIn(f'world={pack}\n', self.ui.read_text())

    def test_custom_home_order_and_overlap_rejection(self):
        import shutil
        root = self.data / 'themes'
        shutil.copytree(ROOT / 'themes/default', root / 'default')
        pack = root / 'worlds/demo'
        shutil.copytree(ROOT / 'themes/worlds/room', pack)
        self.ui.write_text('schema=1\nworld=demo\nanimations=0\n')
        layout = pack / 'home.txt'
        layout.write_text(layout.read_text().replace('favorites recent', 'recent favorites'))
        report, _ = self.preview('--themes', str(root / 'default'), '--home', script='200 key Right\n')
        self.assertEqual(report['home_selected'], 3)
        layout.write_text(layout.read_text().replace('126 134', '20 134'))
        report, _ = self.preview('--themes', str(root / 'default'), '--home', script='200 key Right\n')
        self.assertNotEqual(report['home_selected'], 3)

    def test_new_world_activities_and_menu_music(self):
        for name in (
            'zerotrace', 'violet', 'tactile', 'shell', 'sunfruit', 'summit', 'express', 'sideb'
        ) + EXTRA_WORLDS:
            with self.subTest(world=name):
                self.ui.write_text(f'schema=1\nworld={name}\nanimations=0\nmenu_music=1\n')
                report, _ = self.preview('--home')
                self.assertEqual(report['world_id'], name)
                self.assertTrue(report['menu_music_playing'])
                self.assertGreater(report['music_samples'], 1450000)
                script = '350 click 440 444\n600 key A\n850 key Right\n'
                report, _ = self.preview('--home', script=script)
                self.assertTrue(report['world_play'])
                self.assertTrue(report['menu_music_playing'])
                self.assertEqual(report['world_playing'], name in ('sideb', 'violet'))
                if name == 'zerotrace':
                    self.assertEqual(report['world_progress'], 1)
                    self.assertFalse(report['world_study'])
                if name in ('zerotrace', 'tactile', 'shell', 'summit', 'sunfruit', 'violet'):
                    self.assertEqual(report['world_cursor'], 2 if name == 'violet' else 1)
                    self.assertEqual(report['world_steps'], 17)  # No edits to Pocket Room's pattern.

    def test_tactile_rotated_favorites(self):
        self.ui.write_text('schema=1\nworld=tactile\nanimations=0\n')
        # Just inside the rotated bottom right corner, then outside the top right.
        for x, y, expected in [(359, 112, 2), (362, 13, 1)]:
            report, _ = self.preview('--home', script=f'250 click {x} {y}\n')
            self.assertEqual(report['home_selected'], expected)

    def test_world_library_and_sound(self):
        roms = self.data / 'roms'
        roms.mkdir()
        (roms / 'Apricot Rally.nds').write_bytes(bytes(1600))
        for pack in BUNDLED:
            with self.subTest(world=pack):
                self.ui.write_text(f'schema=1\nworld={pack}\nanimations=0\n')
                for page, args in [
                    ('Library', ('--library', '--rom-dir', str(roms))), ('Sound', ('--settings', '--section', 'sound'))
                ]:
                    report, _ = self.preview(*args)
                    self.assertEqual((report['world_id'], report['world_screen']), (pack, page))
                    self.assertEqual(report['render_file_reads'], 0)

    def test_puzzle_paths(self):
        for pack, points in [
            ('pit', [(161, 160), (477, 312), (477, 160), (161, 312)]),
            ('stars', [(190 + (i % 3) * 128, 126 + (i // 3) * 108) for i in (0, 1, 2, 5, 4, 3, 6, 7, 8)]),
            ('yuzu', [(440, 240), (190, 240)] * 3),
        ]:
            with self.subTest(world=pack):
                self.ui.write_text(f'schema=1\nworld={pack}\nanimations=0\n')
                script = '200 click 440 444\n' + ''.join(
                    f'{400 + i * 150} click {x} {y}\n' for i, (x, y) in enumerate(points)
                )
                report, _ = self.preview('--home', script=script)
                self.assertTrue(report['world_won'])

    def test_signal_box_routes_and_replay(self):
        self.ui.write_text('schema=1\nworld=express\nanimations=0\n')
        script = '200 click 440 444\n350 key A\n500 key Right\n650 key A\n'
        for i, switch in enumerate([0, 1, 1, 2, 0, 1, 2]):
            script += f'{800 + i * 130} click {140 + switch * 120} 214\n'
        report, _ = self.preview('--home', script=script)
        self.assertTrue(report['world_won'])
        self.assertEqual(report['world_progress'], 5)
        report, _ = self.preview('--home', script=script + '1750 key A\n')
        self.assertFalse(report['world_won'])
        self.assertEqual(report['world_progress'], 0)

    def test_needle_drop_with_motion_and_sound_off(self):
        self.ui.write_text('schema=1\nworld=sideb\nanimations=0\nmenu_music=0\nmenu_sounds=0\n')
        for drop in ('key A', 'click 320 212'):
            script = f'200 click 440 444\n350 key A\n1070 {drop}\n'
            report, _ = self.preview('--home', script=script)
            self.assertEqual(report['world_progress'], 1)
            self.assertTrue(report['world_playing'])
        report, _ = self.preview('--home', script=script + '1550 key Escape\n')
        self.assertFalse(report['world_play'])

    def test_beat_box_input_and_audio(self):
        self.ui.write_text('schema=1\nworld=room\nanimations=0\nmenu_music=1\n')
        script = '180 click 440 444\n400 key Right\n600 key A\n800 key X\n'
        report, _ = self.preview('--home', script=script)
        self.assertTrue(report['world_play'])
        self.assertEqual(report['world_cursor'], 1)
        self.assertEqual(report['world_steps'], 19)
        self.assertTrue(report['world_playing'])
        self.assertFalse(report['menu_music_playing'])
        report, _ = self.preview('--home', script=script + '1300 key Escape\n')
        self.assertFalse(report['world_play'])
        self.assertTrue(report['menu_music_playing'])

    def test_ice_drift_can_collect_all_flags(self):
        self.ui.write_text('schema=1\nworld=summit\nanimations=0\n')
        moves = ['Down', 'Right', 'Up', 'Right', 'Down', 'Left', 'Up', 'Right', 'Left', 'Down']
        script = '200 click 425 443\n' + ''.join(f'{400 + i*130} key {key}\n' for i, key in enumerate(moves))
        report, _ = self.preview('--home', script=script)
        self.assertEqual(report['world_progress'], 7)
        self.assertTrue(report['world_won'])

    def test_brass_rings_rejects_larger_ring_on_smaller(self):
        self.ui.write_text('schema=1\nworld=tactile\nanimations=0\n')
        script = '200 click 425 443\n' + ''.join(
            f'{400 + i*200} click {x} 220\n' for i, x in enumerate([120, 320, 120, 320, 520])
        )
        report, _ = self.preview('--home', script=script)
        self.assertEqual(report['world_progress'], 2)

    def test_reef_from_dock_without_motion(self):
        self.ui.write_text('schema=1\nworld=crystal\nanimations=0\nmenu_music=0\nmenu_sounds=0\n')
        script = ''.join(
            f'{i*150} key {key}\n'
            for i, key in enumerate(['Down', 'Down', 'Down', 'Right', 'A', 'A', 'Down', 'Right'], 1)
        )
        report, _ = self.preview('--home', script=script)
        self.assertTrue(report['world_play'])
        self.assertFalse(report['world_study'])
        self.assertEqual(report['world_cursor'], 4)
        self.assertEqual(report['sound_reads'], 0)

    def test_activity_touch_is_isolated_from_home(self):
        self.ui.write_text('schema=1\nworld=room\nanimations=0\n')
        script = '250 click 425 443\n500 click 127 130\n750 click 554 457\n'
        report, _ = self.preview('--home', script=script)
        self.assertEqual(report['world_steps'], 16)
        self.assertTrue(report['world_playing'])
        self.assertEqual(report['home_selected'], 1)

    def test_game_menu_moves_by_visual_column(self):
        for pack, target in [('crystal', 3), ('room', 1)]:
            self.ui.write_text(f'schema=1\nworld={pack}\nanimations=0\n')
            report, _ = self.preview('--game-menu', '--game-core', 'dsperate', script='400 key Down\n')
            self.assertEqual(report['profile_focus'], target)

    def test_game_menu_touch_opens_sound_in_either_layout(self):
        # The host preview has no manual or rewind entry. The sixth item after Resume is Sound.
        for pack, x, y in [
            ('crystal', 395, 202), ('room', 128, 244), ('zerotrace', 128, 244), ('violet', 395, 202),
            ('tactile', 395, 202)
        ]:
            self.ui.write_text(f'schema=1\nworld={pack}\nanimations=0\n')
            report, _ = self.preview('--game-menu', '--game-core', 'dsperate', script=f'400 click {x} {y}\n')
            self.assertEqual(report['page'], 11)  # Page::Sound

    def test_motion_is_optional(self):
        frames = []
        for motion in (0, 1):
            self.ui.write_text(f'schema=1\nworld=crystal\nanimations={motion}\nmenu_music=0\nmenu_sounds=0\n')
            report, _ = self.preview('--home', script='200 key Right\n')
            frames.append(report['frames'])
        self.assertGreater(frames[1], frames[0] + 8)
