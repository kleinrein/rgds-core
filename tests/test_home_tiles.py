"""Home's own tiles (docs/UI.md#home-tiles): the editor's board, tray and bin by touch and by buttons, undo, and the
list every theme shares."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'runtime'))
from library import game_key

BINARY = ROOT / 'build/host/rgds-launcher'


def drag(at, start, end, hold=230, steps=8):
    """A finger that rests on a tile, takes it along and lets go."""
    lines = [f'{at} tap {start[0]} {start[1]}']
    for i in range(1, steps + 1):
        x, y = (a + (b - a) * i // steps for a, b in zip(start, end))
        lines.append(f'{at + hold + i * 30} drag {x} {y}')
    return '\n'.join(lines + [f'{at + hold + steps * 30 + 120} release', ''])


class HomeCase(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name).resolve()
        self.games = self.root / 'games'
        for system, names in {'nds': ('Advance Wars', 'Zoo Keeper'), 'gba': ('Golden Sun',)}.items():
            (self.games / system).mkdir(parents=True)
            for name in names:
                (self.games / system / f'{name}.{system}').write_bytes(bytes(0x8000))
        self.ui = self.root / 'ui.ini'

    def home(self, ui='', script='', seconds=2.6, state=None):
        if ui is not None:
            self.ui.write_text('schema=1\nmenu_music=0\nshow_systems=1\n' + ui)
        (self.root / 'script.txt').write_text(script)
        start = ['--home']
        if state is not None:
            (self.root / 'state').write_text(state)
            start = ['--state', str(self.root / 'state')]
        result = subprocess.run(
            [
                str(BINARY), '--preview', '--data',
                str(self.root / 'data'), '--preferences',
                str(self.root / 'preferences.ini'), '--rom-dir',
                str(self.games / 'nds'), '--system-dir', f'gba={self.games / "gba"}', *start, '--cache-report',
                str(self.root / 'report.json'), '--input-script',
                str(self.root / 'script.txt'), '--until-idle', '--seconds',
                str(seconds)
            ],
            cwd=ROOT,
            env=dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy'),
            capture_output=True,
            text=True,
            timeout=40
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        report = json.loads((self.root / 'report.json').read_text())
        return report, report['home_list'].split(',')

    def saved(self):
        return [line[10:].split('\t')[0] for line in self.ui.read_text().splitlines() if line.startswith('home_tile=')]


@unittest.skipUnless(BINARY.exists(), 'build/host/rgds-launcher is not built')
class HomeEditorTests(HomeCase):
    def test_a_tile_is_dragged_to_another_place_and_saved(self):
        report, tiles = self.home(script='400 key x\n' + drag(900, (196, 110), (560, 120)))
        self.assertEqual(tiles[:5], ['resume', 'favourites', 'recents', 'settings', 'games'])
        self.assertEqual((report['home_editing'], report['home_undo']), (1, 1))
        self.assertEqual(self.saved()[:5], tiles[:5])

    def test_a_tile_held_on_home_comes_along_into_the_editor(self):
        for look, start, end in (
            ('', (150, 160), (560, 120)), ('home_layout=carousel\n', (320, 260), (450, 120)),
            ('world=sky-breeze\n', (320, 294), (560, 120)), ('world=zerotrace\n', (150, 24), (560, 120))
        ):
            with self.subTest(look=look):
                report, tiles = self.home(look, drag(500, start, end, hold=750), 3)
                self.assertEqual(report['home_editing'], 1)
                self.assertNotEqual(tiles.index('games'), 0 if 'world' in look else 1)

    def test_the_bin_removes_and_undo_brings_back(self):
        bin_it = '400 key x\n' + drag(900, (196, 110), (320, 400))
        _, tiles = self.home(script=bin_it)
        self.assertNotIn('games', tiles)
        report, tiles = self.home(script=bin_it + '1900 click 38 28\n')
        self.assertIn('games', tiles)
        self.assertEqual((report['home_undo'], self.saved()), (0, []))

    def test_settings_cannot_be_removed(self):
        _, tiles = self.home(script='400 key x\n' + drag(900, (560, 110), (320, 400)))
        self.assertIn('settings', tiles)
        self.assertEqual(self.saved(), [])

    def test_the_tray_adds_by_drag_and_by_tap(self):
        game = f'game:{self.games / "nds/Advance Wars.nds"}'
        _, tiles = self.home(script='400 key x\n' + drag(900, (60, 390), (300, 120), hold=0))
        self.assertEqual(tiles[2], game)
        report, tiles = self.home(script='400 key x\n900 click 60 395\n1300 click 60 395\n')
        self.assertEqual(tiles[-1], game)
        self.assertEqual(tiles.count(game), 1)
        self.assertEqual(report['home_undo'], 1)

    def test_buttons_do_everything_too(self):
        _, tiles = self.home(script='400 key x\n600 key Return\n800 key Right\n1000 key Return\n')
        self.assertEqual(tiles[:3], ['resume', 'favourites', 'games'])
        _, tiles = self.home(script='400 key x\n600 key Return\n800 key Right\n1000 key Escape\n')
        self.assertEqual(tiles[:3], ['resume', 'games', 'favourites'])
        _, tiles = self.home(script='400 key x\n700 key x\n')
        self.assertNotIn('games', tiles)

    def test_a_held_button_keeps_the_tile_or_the_tray_moving(self):
        held = '400 key x\n600 key Return\n900 key Right\n1700 key-up Right\n'
        report, tiles = self.home(script=held)
        self.assertEqual(report['home_held'], 1)
        self.assertGreater(tiles.index('games'), 2)
        self.assertEqual(tiles.index('games'), report['home_position'])
        report, _ = self.home(script='400 key x\n600 key Down\n800 key Down\n1000 key Right\n1800 key-up Right\n')
        self.assertEqual(report['home_position'], 6)  # the tray moved, not the tile left on the board

    def test_a_tile_from_the_bottom_row_is_not_dropped_in_the_bin(self):
        report, tiles = self.home(script=drag(500, (400, 360), (490, 362), hold=750))
        self.assertEqual(report['home_editing'], 1)
        self.assertIn('album', tiles)
        self.assertEqual(self.saved(), [])

    def test_a_card_let_go_over_the_tray_changes_nothing(self):
        for x in (160, 480):  # one that is on Home already, one that is not
            with self.subTest(x=x):
                there_and_back = f'1200 tap {x} 395\n1240 drag {x} 370\n1300 drag {x} 330\n1400 drag {x} 200\n'
                there_and_back += f'1500 drag {x} 330\n1600 drag {x} 395\n1800 release\n'
                tab = '435 328' if x == 160 else '310 328'
                report, tiles = self.home(script=f'400 key x\n800 click {tab}\n' + there_and_back)
                self.assertEqual(tiles[:5], ['resume', 'games', 'favourites', 'recents', 'settings'])
                self.assertEqual((report['home_undo'], len(tiles), self.saved()), (0, 9, []))

    def test_the_same_name_again_leaves_the_standard_home(self):
        report, _ = self.home(script='400 key x\n700 key y\n1200 joy-down 7\n1250 joy-up 7\n')
        self.assertEqual((report['home_editing'], report['home_undo'], self.saved()), (1, 0, []))
        self.home(script='400 key x\n700 key y\n1000 text !\n1300 joy-down 7\n1350 joy-up 7\n')
        self.assertIn('home_tile=games\tGames!\t', self.ui.read_text())

    def test_done_leaves_the_editor(self):
        report, _ = self.home(script='400 key x\n900 click 570 28\n')
        self.assertEqual((report['home_editing'], report['home_menu']), (0, 1))


@unittest.skipUnless(BINARY.exists(), 'build/host/rgds-launcher is not built')
class HomeListTests(HomeCase):
    def test_the_same_list_in_every_theme(self):
        pins = ['games', 'system:gba', f'game:{self.games / "gba/Golden Sun.gba"}', 'settings', 'page:3']
        pins += ['resume', 'favourites', 'recents', 'album', 'page:0', 'page:10']
        lines = ''.join(f'home_tile={pin}\t\t{"gba" if pin.startswith("game:") else ""}\t\n' for pin in pins)
        worlds = sorted(path.parent.name for path in (ROOT / 'themes/worlds').glob('*/world.ini'))
        for look in ['home_layout=column\n', 'home_layout=carousel\n'] + [f'world={name}\n' for name in worlds]:
            with self.subTest(look=look.strip()):
                report, tiles = self.home(lines + look, seconds=1.2)
                self.assertEqual(tiles, pins)
                self.assertEqual(report['home_tiles'], len(pins))

    def test_a_game_that_is_gone_keeps_its_place_out_of_sight(self):
        lines = 'home_tile=games\t\t\t\nhome_tile=game:/gone.nds\t\tnds\tGone\nhome_tile=settings\t\t\t\n'
        _, tiles = self.home(lines, '700 key x\n1000 key Return\n1200 key Right\n1400 key Return\n')
        self.assertEqual(tiles, ['settings', 'games'])
        self.assertIn('game:/gone.nds', self.saved())

    def test_back_never_selects_a_tile_that_is_not_there(self):
        lines = ''.join(f'home_tile={pin}\t\t\t\n' for pin in ('settings', 'album', 'recents'))
        for look in ('home_layout=column\n', 'home_layout=carousel\n'):
            with self.subTest(look=look.strip()):
                report, tiles = self.home(
                    'show_systems=0\n' + lines + look, '900 key Escape\n', 1.8, state='1 0 0 ""\n'
                )
                self.assertEqual(report['home_menu'], 1)
                self.assertEqual((report['home_selected'], report['home_position']), (0, tiles.index('settings')))

    def test_settings_opens_from_the_control_center_over_a_page_tile(self):
        lines = ''.join(f'home_tile={pin}\t\t\t\n' for pin in ('page:10', 'settings', 'games'))
        opened = '500 key Up\n800 key Return\n'
        report, _ = self.home(lines, opened + '1500 key Escape\n', 2.4)
        self.assertEqual((report['page'], report['home_menu']), (0, 1))  # Back is Home
        report, _ = self.home(lines, opened + '1500 key n\n2100 click 470 200\n', 3)
        self.assertEqual(report['page'], 1)

    def test_the_switcher_starts_a_game_after_a_system_tile(self):
        folder = self.root / 'data/library' / game_key(self.games / 'nds/Zoo Keeper.nds')
        folder.mkdir(parents=True)
        (folder / 'stats.ini').write_text('schema=1\nsessions=1\nseconds=60\nlast_played=2026-12-24T12:00:00\n')
        lines = 'all_games=1\n' + ''.join(f'home_tile={pin}\t\t\t\n' for pin in ('system:gba', 'settings', 'games'))
        script = '500 key Up\n800 key Return\n1400 key Escape\n2000 joy-down 8\n2030 joy-up 8\n2500 key Return\n'
        report, _ = self.home(lines, script, 4.5)
        self.assertIn('PREVIEW', report['status'])


if __name__ == '__main__':
    unittest.main()
