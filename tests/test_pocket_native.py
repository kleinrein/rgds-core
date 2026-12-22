"""Pocket Native in the runtime: which 3DS games play their recompiled build, and how it is started."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "runtime"))
sys.path.insert(0, str(Path(__file__).resolve().parent / 'reference'))
import emulators
import pocket_native
from game_menu import GameMenu
from library import game_key, write_fields

MK7 = 0x0004000000030700


def card(path, title=MK7, magic=b'NCSD', at=0x108):
    """A 3DS card image's first sector, enough to tell its title."""
    head = bytearray(0x200)
    head[0x100:0x104] = magic
    head[at:at + 8] = title.to_bytes(8, 'little')
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(bytes(head) + b'\0' * 0x200)
    return path


def build(root, title='0004000000030700', folder='Pocket Native/pocket-native/games'):
    game = root / folder / title
    (game / 'vertex').mkdir(parents=True, exist_ok=True)
    (game / 'title.so').write_bytes(b'\x7fELF')
    return game


class PocketNativeTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        root = Path(self.tmp.name)
        self.data, self.games = root / 'userdata', root / 'roms/3ds'
        self.data.mkdir()
        self.engine = root / 'engine'
        self.engine.mkdir()
        (self.engine / 'pocket-native').write_bytes(b'')
        self.rom = card(self.games / 'Mario Kart 7.cci')

    def test_a_card_and_a_program_tell_their_title(self):
        self.assertEqual(pocket_native.title_id(self.rom), '0004000000030700')
        cxi = card(self.games / 'a.cxi', 0x000400000ABCDE00, b'NCCH', 0x118)
        self.assertEqual(pocket_native.title_id(cxi), '000400000ABCDE00')
        other = self.games / 'b.3ds'
        other.write_bytes(b'\0' * 0x400)
        self.assertIsNone(pocket_native.title_id(other))
        self.assertIsNone(pocket_native.title_id(self.games / 'missing.3ds'))

    def test_a_build_is_found_beside_the_games_as_the_kit_makes_it(self):
        self.assertIsNone(pocket_native.build_for(self.rom))
        for folder in pocket_native.BUILD_FOLDERS:
            with self.subTest(folder=folder):
                game = build(self.games, folder=folder)
                self.assertEqual(pocket_native.build_for(self.rom), game)
                (game / 'title.so').unlink()
                self.assertIsNone(pocket_native.build_for(self.rom), 'a folder without the library is no build')
        # a game in a subfolder of the 3DS folder finds the builds one level up
        nested = card(self.games / 'Racing' / 'mk7.cci')
        game = build(self.games, folder='pocket-native/games')
        self.assertEqual(pocket_native.build_for(nested), game)

    def test_whole_kit_and_compiled_folder_drop(self):
        kit = self.games / 'Pocket Native'
        rom = card(kit / 'roms/0004000000030700.3ds')
        game = build(kit, folder='games')
        for path in (rom, self.rom):
            plan = pocket_native.native_plan(self.data, path, engine_folder=self.engine, env={})
            self.assertEqual(plan['env']['ZAKURO_ROOT'], str(kit))
            self.assertEqual(plan['cwd'], str(game))
        loose = build(self.games, folder='')
        self.assertEqual(pocket_native.build_for(self.rom), loose)

    def test_tanuki_plays_a_game_with_no_build_and_a_game_whose_options_say_so(self):
        plan = pocket_native.native_plan(self.data, self.rom, engine_folder=self.engine, env={})
        self.assertIsNone(plan, 'no build: Tanuki3DS as before')
        build(self.games)
        self.assertIsNotNone(pocket_native.native_plan(self.data, self.rom, engine_folder=self.engine, env={}))
        write_fields(self.data / 'library' / game_key(self.rom) / 'game.ini', {'engine_3ds': '0'})
        self.assertIsNone(pocket_native.native_plan(self.data, self.rom, engine_folder=self.engine, env={}))

    def test_a_game_set_to_pocket_native_without_a_build_says_why(self):
        write_fields(self.data / 'library' / game_key(self.rom) / 'game.ini', {'engine_3ds': '1'})
        with self.assertRaisesRegex(ValueError, 'no Pocket Native build'):
            pocket_native.native_plan(self.data, self.rom, engine_folder=self.engine, env={})
        build(self.games)
        with patch.object(pocket_native, 'ENGINES', (Path(self.tmp.name) / 'none',)):
            with self.assertRaisesRegex(ValueError, 'not installed'):
                pocket_native.native_plan(self.data, self.rom, env={})

    def test_the_plan_runs_the_build_on_the_shared_menu_with_the_players_own_saves(self):
        game = build(self.games)
        plan = pocket_native.native_plan(self.data, self.rom, engine_folder=self.engine, env={'LD_PRELOAD': 'x.so'})
        env = plan['env']
        self.assertEqual(plan['command'][-2:], [str(self.engine / 'pocket-native'), str(self.rom)])
        self.assertEqual(plan['cwd'], str(game))
        self.assertEqual(env['ZAKURO_RECOMPILED'], str(game / 'title.so'))
        saves = self.data / 'emulators/pocket-native/0004000000030700'
        self.assertEqual(env['ZAKURO_DATA'], str(saves))
        self.assertTrue(saves.is_dir())
        self.assertEqual(env['XDG_CACHE_HOME'], str(self.data / 'cache/pocket-native'))
        self.assertEqual(env['POCKET_NATIVE_POWER'], str(self.engine / 'power.sh'))
        self.assertEqual(env['RGDS_CONTROL_FILE'], str(self.data / 'session/emulator.control'))
        self.assertEqual((env['RGDS_MENU_LIVE'], env['RGDS_NO_CHECKPOINTS'], env['RGDS_AUTOSAVE']), ('1', '1', '0'))
        self.assertNotIn('LD_PRELOAD', env)
        self.assertEqual(pocket_native.save_folders(self.data, self.rom), [saves])

    def test_the_launcher_plan_for_a_3ds_game_prefers_its_build(self):
        build(self.games)
        app = Path(self.tmp.name) / 'app'
        tanuki = Path(self.tmp.name) / 'tanuki'
        tanuki.mkdir()
        (tanuki / 'run.sh').write_text('')
        with patch.object(pocket_native, 'ENGINES', (self.engine, )), \
                patch.object(emulators, 'tanuki_engine', lambda: tanuki):
            plan = emulators.launch_plan('rgds-play', app, self.data, self.rom)
            self.assertEqual(plan['engine_3ds'], 'pocket-native')
            write_fields(self.data / 'library' / game_key(self.rom) / 'game.ini', {'engine_3ds': '0'})
            plan = emulators.launch_plan('rgds-play', app, self.data, self.rom)
            self.assertEqual(plan['command'][-2:], [str(tanuki / 'run.sh'), str(self.rom)])

    def test_the_game_menu_keeps_no_checkpoints_for_a_build(self):
        class Child:
            pid = 1

            def poll(self):
                return None

        env = {'RGDS_NO_CHECKPOINTS': '1', 'RGDS_TOUCH_DEV': '/dev/input/event3'}
        menu = GameMenu(Child(), Path(self.tmp.name) / 'app', self.data, 'rgds-play', self.rom, env)
        self.assertTrue(menu.keeps_no_checkpoints())
        env.pop('RGDS_NO_CHECKPOINTS')
        menu = GameMenu(Child(), Path(self.tmp.name) / 'app', self.data, 'rgds-play', self.rom, env)
        self.assertFalse(menu.keeps_no_checkpoints())

    def test_the_bottom_touch_screen_is_named_by_its_bus_place(self):
        self.assertEqual(pocket_native.touch_place(''), '')
        with patch.object(
            pocket_native.os.path,
            'realpath',
            return_value='/sys/devices/platform/fe5e0000.i2c/i2c-5/5-0014/input/input2'
        ):
            self.assertEqual(pocket_native.touch_place('/dev/input/event3'), 'fe5e0000.i2c')


class StageEngineTests(unittest.TestCase):
    """tools/pocket_native/stage_engine.py: the engine for the image, with nothing built from a game in it."""
    def test_the_engine_is_staged_with_profiles_and_without_shader_lists(self):
        sys.path.insert(0, str(ROOT / 'tools/pocket_native'))
        import stage_engine
        with tempfile.TemporaryDirectory() as tmp:
            source, target = Path(tmp) / 'pn', Path(tmp) / 'out/pocket-native'
            binary = source / stage_engine.BINARY
            binary.parent.mkdir(parents=True)
            head = bytearray(64)
            head[:6] = b'\x7fELF\x02\x01'
            head[18:20] = (183).to_bytes(2, 'little')  # EM_AARCH64
            binary.write_bytes(bytes(head))
            title = source / 'titles/0004000000030700'
            (title / 'overrides').mkdir(parents=True)
            (title / 'profile.toml').write_text('name = "Mario Kart 7"\n')
            (title / 'shaders.txt').write_text('shader list\n')
            (title / 'overrides/memcpy.c').write_text('int x;\n')
            (source / 'LICENSE').write_text('MIT\n')
            stage_engine.stage(source, target)
            record = json.loads((target / 'engine.json').read_text())['files']
            self.assertEqual(
                sorted(record), ['LICENSE', 'pocket-native', 'power.sh', 'titles/0004000000030700/profile.toml']
            )
            self.assertTrue(os.access(target / 'pocket-native', os.X_OK))
            binary.write_bytes(b'#!/bin/sh\n')
            with self.assertRaisesRegex(SystemExit, 'not an aarch64'):
                stage_engine.stage(source, target)


@unittest.skipUnless(shutil.which('clang++'), 'C++ compiler required')
class LauncherBuildLookupTests(unittest.TestCase):
    """The launcher's side (src/launcher/pocket_native.hpp, model.hpp), tests/pocket_native_test.cpp."""
    def test_the_launcher_finds_builds_and_lists_none_of_their_copies(self):
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp) / 'pocket_native_test'
            build = subprocess.run(
                [
                    'clang++', '-std=c++17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all', '-I' + str(ROOT / 'src'),
                    str(ROOT / 'tests/pocket_native_test.cpp'), '-o',
                    str(binary)
                ],
                capture_output=True,
                text=True
            )
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([str(binary), str(Path(tmp) / 'files')], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('pocket native: ok', run.stdout)


if __name__ == '__main__':
    unittest.main()
