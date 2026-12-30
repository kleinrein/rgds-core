"""Keep every World, including future packs, in sync with the launcher."""
from pathlib import Path
import re
import tempfile
import unittest

from tools import world_icons

ROOT = Path(__file__).resolve().parents[1]


class WorldIcons(unittest.TestCase):
    def test_all_packs_have_complete_independent_artwork(self):
        packs = sorted(p.parent for p in (ROOT / 'themes/worlds').glob('*/world.ini'))
        self.assertTrue(packs)
        for pack, problems in world_icons.audit(packs).items():
            with self.subTest(pack=pack.name):
                self.assertGreaterEqual(len(world_icons.required(pack)), 49)
                self.assertEqual(problems, [])

    def test_screen_art_and_breeze_shortcuts_are_required(self):
        with tempfile.TemporaryDirectory() as folder:
            pack = Path(folder)
            common = world_icons.required(pack)
            (pack / 'world.ini').write_text('home=breeze\n')
            (pack / 'screens.txt').write_text('Settings ticket custom bottom left 72 80 0 48 -10\n')
            self.assertEqual(world_icons.required(pack) - common, {'custom'})
            home = (ROOT / 'src/launcher/home_screen.hpp').read_text()
            shortcuts = home.split('App::breeze_shortcuts()')[1].split('return items;')[0]
            names = set(re.findall(r'add\(\d+, "(\w+)"', shortcuts))
            self.assertGreaterEqual(len(names), 8)
            self.assertLessEqual(names, common)

    def test_audit_reports_missing_invalid_and_borrowed_art_without_writing(self):
        art = (ROOT / 'themes/worlds/room/icons/games.bmp').read_bytes()
        with tempfile.TemporaryDirectory() as folder:
            first, second = (Path(folder) / name for name in ('first', 'second'))
            for pack in (first, second):
                (pack / 'icons').mkdir(parents=True)
            (first / 'icons/games.bmp').write_bytes(art)
            (second / 'icons/home.bmp').write_bytes(art)
            invalid = second / 'icons/book.bmp'
            invalid.write_bytes(b'bad')
            issues = world_icons.audit([first, second])
            self.assertIn('games: same artwork as second', issues[first])
            self.assertIn('home: same artwork as first', issues[second])
            self.assertIn('book: invalid BMP', issues[second])
            self.assertIn('games: missing artwork', issues[second])
            self.assertEqual(invalid.read_bytes(), b'bad')
            self.assertFalse((second / 'icons/games.bmp').exists())

    def test_all_settings_symbols_have_an_explicit_policy(self):
        launcher = ROOT / 'src/launcher'
        visual = (launcher / 'settings_visual.hpp').read_text()
        enum = visual.split('enum class SettingsIcon {')[1].split('};')[0]
        symbols = set(re.findall(r'^\s*(\w+)', enum, re.M))
        scene = (launcher / 'world_scene.hpp').read_text()
        mapping = scene.split('App::world_symbol(')[1].split('bool App::world_icon(')[0]
        self.assertEqual(symbols, set(re.findall(r'case I::(\w+):', mapping)))
        with tempfile.TemporaryDirectory() as folder:
            shared = world_icons.required(Path(folder))
        self.assertLessEqual(set(re.findall(r'"(\w+)"', mapping)), shared)
