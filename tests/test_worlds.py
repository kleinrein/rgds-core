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


class WorldAssets(unittest.TestCase):
    def test_screen_coverage_and_saved_order(self):
        settings = (ROOT / 'src/launcher/settings.hpp').read_text()
        pages = re.findall(r'^    (\w+),', settings.split('enum class Page {')[1].split('};')[0], re.M)
        header = (ROOT / 'src/launcher/worlds.hpp').read_text()
        screens = re.findall(r'"(\w+)"', header.split('screen_names[] = {')[1].split('};')[0])
        self.assertEqual(screens[:len(pages)], pages)
        for name in ('room', 'crystal', 'zerotrace', 'violet', 'tactile', 'shell', 'sunfruit', 'summit'):
            lines = (ROOT / 'themes/worlds' / name / 'screens.txt').read_text().splitlines()
            self.assertCountEqual([line.split()[0] for line in lines if line and not line.startswith('#')], screens)

    def test_packs(self):
        for name in ('room', 'crystal', 'zerotrace', 'violet', 'tactile', 'shell', 'sunfruit', 'summit'):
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

    def preview(self, *options, script=''):
        report, shot = self.data / 'report.json', self.data / 'screen.bmp'
        args = [
            str(BINARY), '--preview', '--data',
            str(self.data), '--cache-report',
            str(report), '--screenshot',
            str(shot), *options
        ]
        if script:
            path = self.data / 'input.txt'
            path.write_text(script)
            args += ['--input-script', str(path), '--seconds', '2']
        else:
            args += ['--frames', '4']
        subprocess.run(
            args,
            cwd=ROOT,
            env=dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy'),
            check=True,
            timeout=12,
            capture_output=True
        )
        return json.loads(report.read_text()), shot.read_bytes()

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

    def test_switch_audio_and_persist(self):
        self.ui.write_text('schema=1\nanimations=0\nmenu_music=1\n')
        report, _ = self.preview(
            '--settings',
            '--section',
            'theme',
            script='500 key Right\n850 key A\n950 key Left\n1050 key Down\n1300 key A\n'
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
        for pack in ('room', 'crystal', 'zerotrace', 'violet', 'tactile', 'shell', 'sunfruit', 'summit'):
            themed = draw(pack)
            self.assertEqual(draw(pack, 1), themed)
            self.assertNotEqual(themed, contrast)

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
        report, _ = self.preview(*section, script='250 key Right\n550 key Down\n800 key A\n')
        self.assertEqual(report['world_id'], 'crystal')
        self.assertEqual(report['world_screen'], 'Motion')
        for saved in ('background=plain', 'icon_style=pixel', 'home_layout=carousel', 'high_contrast=1'):
            self.assertIn(saved, self.ui.read_text())
        report, _ = self.preview(*section, script='300 click 475 118\n')
        self.assertEqual(report['picker_focus'], 1)
        self.assertTrue(report['picker_open'])
        report, _ = self.preview(*section, script='300 key Down\n550 key Down\n800 key Down\n')
        self.assertEqual(report['profile_focus'], 2)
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

    def test_gallery_scroll_preview_and_apply(self):
        # A partial last row, independent of which themes ship with the launcher.
        root = self.data / 'themes'
        shutil.copytree(ROOT / 'themes/default', root / 'default')
        for i in range(8):
            shutil.copytree(ROOT / 'themes/worlds/crystal', root / 'worlds' / f'pack{i}')
        section = ('--themes', str(root / 'default'), '--settings', '--section', 'theme')
        self.ui.write_text('schema=1\nanimations=0\n')
        opened = '250 key A\n'
        down = '400 key Down\n550 key Down\n700 key Down\n850 key Down\n'
        for step in (
            down, '450 click 588 398\n', '450 tap 480 390\n520 drag 480 100\n650 release\n', '450 wheel 0 -6\n'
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
        self.assertEqual(report['world_id'], 'pack6')

    def test_world_open_close_settles_and_keeps_textures_bounded(self):
        for pack in ('crystal', 'tactile', 'room', 'zerotrace', 'violet', 'shell', 'sunfruit', 'summit'):
            with self.subTest(pack=pack):
                self.ui.write_text(f'schema=1\nworld={pack}\nanimations=1\nview_animations=1\nmenu_music=0\n')
                report, _ = self.preview(
                    '--settings', script='280 key A\n720 key Escape\n1050 key A\n1170 key Escape\n'
                )
                self.assertEqual(report['world_screen'], 'Settings')
                self.assertGreaterEqual(report['view_transitions'], 4)
                self.assertGreater(report['view_animation_frames'], 0)
                self.assertEqual(report['evictions'], 0)
                self.assertEqual(report['render_file_reads'], 0)
                self.assertLess(report['texture_bytes'], 9 * 1024 * 1024)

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
        for pack, x, direction in [('crystal', 240, 'Left'), ('room', 455, 'Up')]:
            self.ui.write_text(f'schema=1\nworld={pack}\nanimations=0\nmenu_music=1\n')
            events = f'200 click {x} 115\n500 click 144 110\n800 key {direction}\n'
            report, _ = self.preview('--settings', script=events)
            self.assertTrue(report['picker_open'])
            self.assertEqual(report['picker_focus'], 0)
            report, _ = self.preview('--settings', script=events + '1200 key Escape\n')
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
        for name in ('zerotrace', 'violet', 'tactile', 'shell', 'sunfruit', 'summit'):
            with self.subTest(world=name):
                self.ui.write_text(f'schema=1\nworld={name}\nanimations=0\nmenu_music=1\n')
                report, _ = self.preview('--home')
                self.assertEqual(report['world_id'], name)
                self.assertTrue(report['menu_music_playing'])
                self.assertGreater(report['music_samples'], 1450000)
                script = '350 click 440 444\n600 key A\n850 key Right\n'
                report, _ = self.preview('--home', script=script)
                self.assertTrue(report['world_play'])
                self.assertEqual(report['world_cursor'], 1)
                if name == 'zerotrace':
                    self.assertFalse(report['world_study'])
                else:
                    self.assertEqual(report['world_steps'], 16)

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
