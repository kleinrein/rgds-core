"""Show all systems: the Systems step, other systems' libraries, and RG DS Play's in-game Graphics."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
BINARY = ROOT / 'build/host/rgds-launcher'
sys.path.insert(0, str(ROOT / 'runtime'))
from library import game_key, read_fields

PAGE_LIBRARY, PAGE_LIBRARY_OPTIONS, PAGE_QUICK_MENU, PAGE_GAME_OPTIONS = 0, 6, 12, 19
PAGE_PLAY_GRAPHICS, PAGE_SHADER_PICKER = 39, 20
PAGE_GAME_SWITCHER = 36
PLAY_CORE = 5

# Twelve more systems for the grid tests, to make 25 with Homebrew.
MORE_SYSTEMS = (
    ('coleco', 'A.col'), ('intellivision', 'B.int'), ('msx', 'C.mx1'), ('atari', 'D.a26'), ('atari7800', 'E.a78'),
    ('atari5200', 'F.a52'), ('ngp', 'G.ngp'), ('vb', 'H.vb'), ('amiga', 'I.adf'), ('pico8', 'J.p8'), ('gw', 'K.mgw'),
    ('zx', 'L.tzx')
)


@unittest.skipUnless(BINARY.exists(), 'Build host launcher first')
class SystemsUITests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.data = self.root / 'data'
        self.data.mkdir()
        self.nds = self.root / 'Roms/NDS'
        self.gba = self.root / 'Roms/GBA'
        self.nds.mkdir(parents=True)
        self.gba.mkdir(parents=True)
        for name in ('Alpha.nds', 'Beta.nds', 'Gamma.nds'):
            (self.nds / name).write_bytes(bytes(512))
        for name in ('Metroid Fusion (USA).gba', 'Mario Kart - Super Circuit (Europe).gba'):
            (self.gba / name).write_bytes(bytes(0xC0))
        # A GBA game dropped in rgds/games/gba stays out of the DS list.
        (self.nds / 'gba').mkdir()
        (self.nds / 'gba/Stray.zip').write_bytes(b'PK')

    def run_ui(self, script='', extra=(), show_systems=None, home=None, seconds=1, all_games=False, keep_ui=False):
        ui = 'schema=1\nhome_layout=carousel\nbackground=plain\n'
        if show_systems is not None: ui += f'show_systems={int(show_systems)}\n'
        if all_games: ui += 'all_games=1\n'
        if not keep_ui: (self.data / 'ui.ini').write_text(ui)
        state = self.data / 'state'
        if home is not None: state.write_text(f'1 0 4 ""\nhome {home}\n')
        (self.data / 'input').write_text(script)
        result = subprocess.run(
            [
                str(BINARY), '--preview', '--data',
                str(self.data), '--rom-dir',
                str(self.nds), '--system-dir', 'gba=' + str(self.gba), '--input-script',
                str(self.data / 'input'), '--state',
                str(state), '--until-idle', '--seconds',
                str(seconds), '--cache-report',
                str(self.data / 'report.json'), *extra
            ],
            cwd=ROOT,
            env=dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy'),
            capture_output=True,
            text=True,
            timeout=20
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.stdout = result.stdout
        return json.loads((self.data / 'report.json').read_text())

    def test_off_by_default_games_opens_the_ds_library_as_before(self):
        report = self.run_ui('100 key A\n', home=1)
        self.assertFalse(report['show_systems'])
        self.assertEqual(report['page'], PAGE_LIBRARY)
        self.assertEqual(report['library_count'], 3)  # the DS games only, nothing from GBA folders
        self.assertEqual(report['listed_systems'], 1)

    def test_games_opens_systems_then_a_system_library_and_back(self):
        report = self.run_ui('100 key A\n', show_systems=True, home=1)
        self.assertEqual(report['page'], PAGE_LIBRARY)
        self.assertTrue(report['systems_menu'])  # the library's carousel, its tiles the systems
        self.assertEqual(report['listed_systems'], 4)  # the DS, Game Boy Advance and the Homebrew shelves
        report = self.run_ui('100 key A\n200 key Right\n300 key A\n', show_systems=True, home=1)
        self.assertEqual(report['page'], PAGE_LIBRARY)
        self.assertEqual(report['shown_system'], 'gba')
        self.assertEqual(report['library_count'], 2)
        report = self.run_ui('100 key A\n200 key A\n', show_systems=True, home=1)
        self.assertEqual(report['shown_system'], 'nds')
        self.assertEqual(report['library_count'], 3)
        # Back from a system's games returns to Systems, Back from Systems to Home.
        report = self.run_ui('100 key A\n200 key Right\n300 key A\n400 key B\n', show_systems=True, home=1)
        self.assertTrue(report['systems_menu'])
        self.assertEqual(report['systems_selected'], 1)  # back on the Game Boy Advance tile

    def test_choosing_a_system_leaves_the_search_behind(self):
        search = '100 key A\n300 key A\n500 click 270 46\n650 text alpha\n800 key Return\n'
        report = self.run_ui(search, show_systems=True, home=1, seconds=2)
        self.assertEqual(report['search_query'], 'alpha')
        self.assertEqual(report['filtered_games'], 1)
        report = self.run_ui(search + '1100 key B\n1300 key Right\n1500 key A\n', show_systems=True, home=1, seconds=3)
        self.assertFalse(report['systems_menu'])
        self.assertEqual(report['shown_system'], 'gba')
        self.assertFalse(report['discovery_active'])
        self.assertEqual(report['filtered_games'], 2)  # the Game Boy Advance games, not the DS search's result

    def test_a_game_from_the_switcher_starts_while_a_search_is_on(self):
        folder = self.data / 'library' / game_key(self.nds / 'Beta.nds')
        folder.mkdir(parents=True)
        (folder / 'stats.ini').write_text('schema=1\nsessions=1\nseconds=60\nlast_played=2026-12-24T12:00:00\n')
        search = '100 key A\n300 key A\n500 click 270 46\n650 text alpha\n800 key Return\n'
        report = self.run_ui(search + '1100 joy-down 8\n1130 joy-up 8\n', show_systems=True, home=1, seconds=2)
        self.assertEqual(report['search_query'], 'alpha')
        self.assertEqual(report['page'], PAGE_GAME_SWITCHER)
        report = self.run_ui(
            search + '1100 joy-down 8\n1130 joy-up 8\n1400 key A\n', show_systems=True, home=1, seconds=3
        )
        self.assertIn('PREVIEW', report['status'])  # Beta, not a stop at the list still showing the search
        self.assertFalse(report['discovery_active'])

    def test_systems_to_games_and_back_travel_with_view_animations(self):
        ui = 'schema=1\nhome_layout=carousel\nbackground=plain\nshow_systems=1\nanimations=1\nview_animations=1\n'
        (self.data / 'ui.ini').write_text(ui)
        state = self.data / 'state'
        state.write_text('1 0 4 ""\nhome 1\n')
        script = '100 key A\n700 key A\n1300 key B\n'
        (self.data / 'input').write_text(script)
        subprocess.run(
            [
                str(BINARY), '--preview', '--data',
                str(self.data), '--rom-dir',
                str(self.nds), '--system-dir', 'gba=' + str(self.gba), '--input-script',
                str(self.data / 'input'), '--state',
                str(state), '--seconds', '3', '--cache-report',
                str(self.data / 'report.json')
            ],
            cwd=ROOT,
            env=dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy'),
            capture_output=True,
            timeout=20,
            check=True
        )
        report = json.loads((self.data / 'report.json').read_text())
        self.assertTrue(report['systems_menu'])
        self.assertEqual(report['view_transitions'], 3)  # Home -> Systems -> games -> Systems
        self.assertEqual(report['back_transitions'], 1)

    def systems_grid_run(self, script, grid=0, screenshot=None, more=()):
        # Twelve systems with games and Homebrew, so the grid has more than one row.
        dirs = []
        for system, name in tuple(more) + (
            ('gb', 'Tetris.gb'), ('gbc', 'Wario.gbc'), ('nes', 'Zelda.nes'), ('snes', 'Mario.sfc'), ('md', 'Sonic.md'),
            ('n64', 'Kart.z64'), ('sms', 'Alex.sms'), ('pce', 'Bonk.pce'), ('lynx', 'Klax.lnx'),
            ('wonderswan', 'Gunpey.ws')
        ):
            folder = self.root / 'Roms' / system
            folder.mkdir(parents=True, exist_ok=True)
            (folder / name).write_bytes(bytes(0x8000))
            dirs += ['--system-dir', f'{system}={folder}']
        ui = 'schema=1\nhome_layout=carousel\nbackground=plain\nshow_systems=1\n'
        if grid: ui += 'systems_layout=' + ('small' if grid == 2 else 'grid') + '\n'
        (self.data / 'ui.ini').write_text(ui)
        extra = tuple(dirs) + (('--screenshot', str(screenshot)) if screenshot else ())
        return self.run_ui(script, extra=extra, home=1, keep_ui=True)

    def test_the_systems_step_can_be_a_grid_from_the_header_button(self):
        # As for the games: the carousel, a grid, a small grid, and round again.
        report = self.systems_grid_run('100 key A\n300 click 590 46\n')
        self.assertTrue(report['systems_menu'])
        self.assertEqual(report['systems_grid'], 1)
        self.assertIn('systems_layout=grid', (self.data / 'ui.ini').read_text())
        report = self.systems_grid_run('100 key A\n300 click 590 46\n', grid=1)
        self.assertEqual(report['systems_grid'], 2)
        self.assertIn('systems_layout=small', (self.data / 'ui.ini').read_text())
        # And back to the carousel: nothing kept.
        report = self.systems_grid_run('100 key A\n300 click 590 46\n', grid=2)
        self.assertEqual(report['systems_grid'], 0)
        self.assertNotIn('systems_layout=', (self.data / 'ui.ini').read_text())

    def test_the_small_systems_grid_shows_every_system_at_once(self):
        # Thirteen fit six across at the grid's own size: two full rows and one more.
        report = self.systems_grid_run('100 key A\n300 key Down\n', grid=2)
        self.assertEqual(report['systems_grid'], 2)
        self.assertEqual(report['systems_selected'], 6)
        # Twenty-five (as many as the owner's handheld) shrink to seven across, four rows, no scrolling.
        report = self.systems_grid_run('100 key A\n300 key Down\n', grid=2, more=MORE_SYSTEMS)
        self.assertEqual(report['systems_selected'], 7)

    def test_the_systems_grids_scrollbar_follows_a_finger(self):
        bar = '100 key A\n400 tap 626 170\n500 drag 626 300\n600 drag 626 500\n'
        report = self.systems_grid_run(bar + '700 release\n', grid=1, more=MORE_SYSTEMS)
        self.assertEqual(report['systems_scroll'], 5 * 98 - 10 - 328 + 8)
        self.assertTrue(report['systems_menu'])  # it opens nothing
        report = self.systems_grid_run(bar + '700 drag 626 100\n800 release\n', grid=1, more=MORE_SYSTEMS)
        self.assertEqual(report['systems_scroll'], 0)

    def test_the_systems_grid_moves_in_rows_and_a_tap_opens(self):
        report = self.systems_grid_run('100 key A\n300 key Down\n400 key Right\n', grid=1)
        self.assertTrue(report['systems_grid'])
        self.assertEqual(report['systems_selected'], 7)
        # On the grid one tap on the second tile opens that system's games at once.
        report = self.systems_grid_run('100 key A\n300 click 173 200\n', grid=1)
        self.assertEqual(report['systems_selected'], 1)
        self.assertFalse(report['systems_menu'])
        self.assertEqual(report['shown_system'], 'gba')
        # On the small grid too.
        report = self.systems_grid_run('100 key A\n300 click 160 200\n', grid=2)
        self.assertEqual(report['systems_selected'], 1)
        self.assertFalse(report['systems_menu'])
        self.assertEqual(report['shown_system'], 'gba')

    def test_y_does_nothing_in_the_systems_carousel_but_opens_the_view_sheet_in_a_library(self):
        report = self.run_ui('100 key A\n200 key Y\n', show_systems=True, home=1)
        self.assertTrue(report['systems_menu'])
        self.assertFalse(report['filter_sheet'])
        report = self.run_ui('100 key A\n200 key A\n300 key Y\n', show_systems=True, home=1)
        self.assertFalse(report['systems_menu'])
        self.assertTrue(report['filter_sheet'])

    def test_ps2_disc_shelf_excludes_tracks_and_archives(self):
        folder = self.root / 'roms/ps2'
        folder.mkdir(parents=True)
        for name in ('Disc.iso', 'Compressed.chd', 'Test.elf', 'Track.bin', 'Packed.zip'):
            (folder / name).touch()
        report = self.run_ui(
            '100 key A\n200 key Right\n300 key Right\n400 key A\n',
            extra=('--system-dir', 'ps2=' + str(folder)),
            show_systems=True,
            home=1
        )
        self.assertEqual(report['shown_system'], 'ps2')
        self.assertEqual(report['library_count'], 3)

    def test_a_gba_game_launches_with_rgds_play(self):
        report = self.run_ui('100 key A\n200 key Right\n300 key A\n400 key A\n', show_systems=True, home=1)
        self.assertEqual(report['launching_core'], PLAY_CORE)

    def test_games_can_open_every_game_in_one_list_by_title(self):
        report = self.run_ui('100 key A\n', show_systems=True, home=1, all_games=True)
        self.assertEqual((report['page'], report['systems_menu']), (PAGE_LIBRARY, 0))
        self.assertEqual(report['library_count'], 5)  # three DS games and two GBA games, together
        self.assertEqual(report['first_game'], 'Alpha')
        # Back from the list goes Home, not through a Systems step it never showed.
        report = self.run_ui('100 key A\n200 key B\n', show_systems=True, home=1, all_games=True)
        self.assertEqual((report['home_menu'], report['systems_menu']), (1, 0))

    def test_the_games_opens_row_appears_with_other_systems_and_is_saved(self):
        script = '100 key Down\n200 key Down\n300 key A\n'  # Scan, Systems, then Games opens
        report = self.run_ui(script, extra=('--settings', '--section', 'library'), show_systems=True)
        self.assertEqual(report['page'], PAGE_LIBRARY_OPTIONS)
        self.assertIn('all_games=1', (self.data / 'ui.ini').read_text())

    def test_library_setting_turns_systems_on_and_is_saved(self):
        script = '100 key Down\n200 key A\n'  # the second row of Settings > Library, under Scan for games
        report = self.run_ui(script, extra=('--settings', '--section', 'library'))
        self.assertEqual(report['page'], PAGE_LIBRARY_OPTIONS)
        self.assertTrue(report['show_systems'])
        self.assertIn('show_systems=1', (self.data / 'ui.ini').read_text())

    def test_gba_game_options_keep_the_shared_rows_and_no_ds_engine(self):
        report = self.run_ui('100 key A\n200 key Right\n300 key A\n400 key X\n', show_systems=True, home=1)
        self.assertEqual(report['page'], PAGE_GAME_OPTIONS)
        self.assertEqual(report['default_core'], 4)  # the DS default stays a DS engine
        # The emulator row is not a picker for other systems.
        report = self.run_ui(
            '100 key A\n200 key Right\n300 key A\n400 key X\n500 key Down\n600 key A\n', show_systems=True, home=1
        )
        self.assertFalse(report.get('picker_open', False))
        self.assertEqual(report['game_core_override'], -1)

    def test_snes_four_three(self):
        rom = self.root / 'Roms/SNES/Game.sfc'
        rom.parent.mkdir()
        rom.write_bytes(bytes(512))
        menu = ('--game-menu', '--game-core', 'rgds-play', '--game-rom', str(rom))
        script = '100 key Down\n150 key Right\n200 key Right\n300 key A\n400 key A\n'
        script += '500 key Down\n600 key Down\n700 key Down\n800 key A\n'
        report = self.run_ui(script, extra=menu)
        self.assertEqual(report['play_fit'], 3)
        self.assertEqual(read_fields(self.data / 'library' / game_key(rom) / 'play.ini')['fit'], '4:3')

    def test_in_game_graphics_for_rgds_play(self):
        rom = self.gba / 'Metroid Fusion (USA).gba'
        menu = ('--game-menu', '--game-core', 'rgds-play', '--game-rom', str(rom))
        report = self.run_ui('100 key Down\n150 key Right\n200 key Right\n300 key A\n', extra=menu)
        self.assertEqual(report['page'], PAGE_PLAY_GRAPHICS)
        # Game screen: Whole pixels; then Second screen: Swap screens, the picker's last row after
        # Companion, Info screen and Off (preview saves play.ini directly).
        script = '100 key Down\n150 key Right\n200 key Right\n300 key A\n400 key A\n500 key Down\n600 key A\n'
        script += '700 key Down\n800 key A\n900 key Down\n950 key Down\n1000 key Down\n1100 key A\n'
        report = self.run_ui(script, extra=menu, seconds=2)
        view = read_fields(self.data / 'library' / game_key(rom) / 'play.ini')
        self.assertEqual(view.get('fit'), 'integer')
        self.assertEqual(view.get('second'), 'swap')
        self.assertEqual((report['play_fit'], report['play_second']), (1, 2))
        # Info screen sits beside Companion in the picker, and is the menu's number 3.
        script = '100 key Down\n150 key Right\n200 key Right\n300 key A\n400 key Down\n500 key A\n'
        script += '600 key Up\n650 key Up\n700 key Up\n750 key Down\n800 key A\n'
        report = self.run_ui(script, extra=menu, seconds=2)
        view = read_fields(self.data / 'library' / game_key(rom) / 'play.ini')
        self.assertEqual(view.get('second'), 'info')
        self.assertEqual(report['play_second'], 3)

    def test_in_game_frame_and_shader_for_rgds_play(self):
        rom = self.gba / 'Metroid Fusion (USA).gba'
        menu = ('--game-menu', '--game-core', 'rgds-play', '--game-rom', str(rom))
        # Graphics > Frame (the third row): Black, the fourth shell.
        script = '100 key Down\n150 key Right\n200 key Right\n300 key A\n400 key Down\n500 key Down\n600 key A\n'
        script += '700 key Down\n750 key Down\n800 key Down\n900 key A\n'
        report = self.run_ui(script, extra=menu, seconds=2)
        self.assertEqual(read_fields(self.data / 'library' / game_key(rom) / 'play.ini').get('frame'), 'black')
        self.assertEqual(report['play_frame'], 'black')
        # Graphics > Shader (the fourth row) opens the same shader carousel as the DS engines.
        script = '100 key Down\n150 key Right\n200 key Right\n300 key A\n400 key Down\n500 key Down\n600 key Down\n'
        script += '700 key A\n'
        (self.data / 'state').unlink(missing_ok=True)
        report = self.run_ui(script, extra=menu, seconds=2)
        self.assertEqual(report['page'], PAGE_SHADER_PICKER)
        (self.data / 'state').unlink(missing_ok=True)  # each menu open starts afresh
        report = self.run_ui(script + '800 key B\n', extra=menu, seconds=2)
        self.assertEqual(report['page'], PAGE_PLAY_GRAPHICS)

    def test_a_game_boy_game_is_offered_only_game_boy_frames(self):
        rom = self.root / 'Roms/GB/Tetris (World).gb'
        rom.parent.mkdir(parents=True)
        rom.write_bytes(bytes(0x150))
        menu = ('--game-menu', '--game-core', 'rgds-play', '--game-rom', str(rom))
        frame = '100 key Down\n150 key Right\n200 key Right\n300 key A\n400 key Down\n500 key Down\n600 key A\n'
        # Off, then the Game Boy and Pocket shells: no Game Boy Advance shells, SPs or black bar.
        from play_options import FRAMES
        offered = [name for name, systems in FRAMES.items() if not systems or 'gb' in systems.split(',')]
        self.assertFalse({'indigo', 'sp-cobalt', 'bar'} & set(offered))
        for downs, chosen in ((1, 'dmg'), (len(offered) - 1, offered[-1])):
            (self.data / 'state').unlink(missing_ok=True)
            script = frame + ''.join(f'{700 + 50 * i} key Down\n' for i in range(downs)) + f'{750 + 50 * downs} key A\n'
            report = self.run_ui(script, extra=menu, seconds=2)
            self.assertEqual(read_fields(self.data / 'library' / game_key(rom) / 'play.ini').get('frame'), chosen)
            self.assertEqual(report['play_frame'], chosen)

    def test_a_zipped_game_is_offered_its_own_systems_bezels(self):
        # The runtime looks inside a .zip and says which system it holds: a zipped SNES game is not a GBA one.
        rom = self.root / 'Roms/SFC/Super Metroid (USA).zip'
        rom.parent.mkdir(parents=True)
        rom.write_bytes(bytes(32))
        menu = ('--game-menu', '--game-core', 'rgds-play', '--game-rom', str(rom), '--game-system', 'snes')
        frame = '100 key Down\n150 key Right\n200 key Right\n300 key A\n400 key Down\n500 key Down\n600 key A\n'
        report = self.run_ui(frame + '700 key Down\n750 key A\n', extra=menu, seconds=2)
        self.assertEqual(read_fields(self.data / 'library' / game_key(rom) / 'play.ini').get('frame'), 'snes')
        self.assertEqual(report['play_frame'], 'snes')

    def test_each_system_is_offered_only_its_own_screen_shaders(self):
        ds_screens, gba_screens = {4, 6, 8, 9, 11, 12, 14, 21, 22}, {29, 30}
        rom = self.gba / 'Metroid Fusion (USA).gba'
        script = '100 key Down\n150 key Right\n200 key Right\n300 key A\n400 key Down\n500 key Down\n600 key Down\n'
        report = self.run_ui(
            script + '700 key A\n',
            extra=('--game-menu', '--game-core', 'rgds-play', '--game-rom', str(rom)),
            seconds=2
        )
        self.assertEqual(report['page'], PAGE_SHADER_PICKER)
        offered = set(report['shader_choices'])
        self.assertTrue(gba_screens <= offered)
        self.assertFalse(ds_screens & offered)
        # A DS game's carousel (its Graphics tile opens it directly) has the DS screens and no GBA ones.
        (self.data / 'state').unlink(missing_ok=True)
        nds = self.nds / 'Alpha.nds'
        report = self.run_ui(
            '100 key Down\n150 key Right\n200 key Right\n300 key A\n',
            extra=('--game-menu', '--game-core', 'melonds', '--game-rom', str(nds)),
            seconds=2
        )
        self.assertEqual(report['page'], PAGE_SHADER_PICKER)
        offered = set(report['shader_choices'])
        self.assertTrue(ds_screens <= offered)
        self.assertFalse(gba_screens & offered)

    def test_a_game_boy_game_is_offered_only_the_original_presets_and_its_own_screen(self):
        # Every look drawn for the DS picture stays off a Game Boy game's carousel: Default (its own
        # screen), Off, Sharp bilinear and the Game Boy screen; a Game Boy Color game gets its own.
        for name, screen in (('Tetris (World).gb', 31), ('Wario Land 3 (World).gbc', 32)):
            rom = self.gba / name
            rom.write_bytes(bytes(0x150))
            (self.data / 'state').unlink(missing_ok=True)
            script = '100 key Down\n150 key Right\n200 key Right\n300 key A\n400 key Down\n500 key Down\n600 key Down\n'
            report = self.run_ui(
                script + '700 key A\n',
                extra=('--game-menu', '--game-core', 'rgds-play', '--game-rom', str(rom)),
                seconds=2
            )
            self.assertEqual(report['page'], PAGE_SHADER_PICKER, name)
            # 35 and 36 fit every system
            self.assertEqual(report['shader_choices'], [-1, 0, 1, 35, 36, screen], name)


if __name__ == '__main__':
    unittest.main()
