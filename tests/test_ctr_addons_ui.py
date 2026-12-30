"""Game options > Updates & mods of a 3DS game, and the questions a start may ask, on the host launcher. The game and its
files are made from nothing (ctr_fixture)."""
import http.client
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import threading
import time
import unittest
import zipfile
from pathlib import Path
from urllib.parse import urlencode, urlsplit

ROOT = Path(__file__).resolve().parents[1]
BINARY = Path(os.environ.get('RGDS_TEST_LAUNCHER', ROOT / 'build/host/rgds-launcher'))
sys.path.insert(0, str(ROOT / 'runtime'))
sys.path.insert(0, str(ROOT / 'tests'))
import ctr_content
import ctr_fixture as fixture
from library import game_key, read_fields

SETTINGS = (ROOT / 'src/launcher/settings.hpp').read_text().split('enum class Page {')[1].split('};')[0]
PAGES = [line.split('//')[0].strip(' ,') for line in SETTINGS.splitlines() if line.split('//')[0].strip()]
LIBRARY, OPTIONS, ADDONS = (PAGES.index(name) for name in ('Library', 'GameOptions', 'GameAddons'))
FEATURES = 'content 1\ncheats 1\nauto-scale 1\nwireless-any 1\n'
# X on the game opens its options; Updates & mods is the seventh row.
TO_OPTIONS = '600 key x\n' + ''.join(f'{900 + 60 * n} key Down\n' for n in range(6))
TO_ADDONS = TO_OPTIONS + '1500 key Return\n'


@unittest.skipUnless(BINARY.exists(), 'Build host launcher first')
class CtrAddonsUITests(unittest.TestCase):
    ONE_PROCESS = True  # Add files has three network ports to choose from (tools/test.py)

    def setUp(self):
        self.root = Path(tempfile.mkdtemp(prefix='rgct')).resolve()
        self.addCleanup(shutil.rmtree, self.root, True)
        self.data, self.games = self.root / 'data', self.root / '3ds'
        for folder in (self.data, self.games / 'updates', self.root / 'roms', self.root / 'engine'):
            folder.mkdir(parents=True)
        (self.root / 'roms/Zoo.nds').write_bytes(b'ds')  # without a DS game the preview adds games of its own
        (self.root / 'engine/run.sh').write_text('')
        (self.root / 'engine/features').write_text(FEATURES)
        self.rom = self.games / 'Mario Kart 7.cci'
        self.rom.write_bytes(fixture.cartridge(fixture.MK7))
        self.settings('')

    def settings(self, more):
        (self.root / 'ui.ini').write_text('schema=1\nshow_systems=1\nall_games=1\nanimations=0\ntoy_moved=1\n' + more)
        (self.root / 'state').write_text('1 0 0 ""\n')

    def add(self, update=True, extra=False, mods=()):
        if update: (self.games / 'updates/update.cia').write_bytes(fixture.cia(fixture.update_of(fixture.MK7), 1040))
        if extra: (self.games / 'updates/extra.cia').write_bytes(fixture.cia(fixture.extra_of(fixture.MK7), 16))
        for name in mods:
            fixture.mod(self.games / 'mods' / self.rom.stem / name, {'romfs/a.bin': b'new'})

    @property
    def folder(self):
        return self.data / 'library' / game_key(self.rom)

    def choices(self):
        file = self.folder / 'addons.ini'
        return read_fields(file) if file.exists() else {}

    def environment(self, scale=None):
        env = dict(
            os.environ,
            SDL_VIDEODRIVER='dummy',
            SDL_AUDIODRIVER='dummy',
            RGDS_3DS_ENGINE=str(self.root / 'engine'),
            RGDS_3DS_CONTENT_ROOT=str(self.root / 'none')
        )
        if scale: env['RGDS_PREVIEW_SCALE'] = scale
        return env

    def run_ui(self, script, seconds=3, scale=None, menu=False, idle=True):
        (self.root / 'input').write_text(script)
        where = ['--game-menu', '--game-core', 'rgds-play', '--game-rom', str(self.rom), '--game-system', '3ds'] if menu \
            else ['--library', '--rom-dir', str(self.root / 'roms'), '--system-dir', f'3ds={self.games}']
        result = subprocess.run(
            [
                str(BINARY), '--preview', *where, '--data',
                str(self.data), '--preferences',
                str(self.root / 'preferences.ini'), '--state',
                str(self.root / 'state'), '--input-script',
                str(self.root / 'input'), '--cache-report',
                str(self.root / 'report.json'), '--screenshot',
                str(self.root / 'screen.bmp'), *(['--until-idle'] if idle else []), '--seconds',
                str(seconds)
            ],
            cwd=ROOT,
            env=self.environment(scale),
            capture_output=True,
            text=True,
            timeout=60
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        return json.loads((self.root / 'report.json').read_text())

    def screen(self):
        return (self.root / 'screen.bmp').read_bytes()

    # ---- the page

    def test_the_page_opens_from_game_options_and_b_goes_back(self):
        self.add()
        self.assertEqual(self.run_ui(TO_ADDONS)['page'], ADDONS)
        self.settings('')
        self.assertEqual(self.run_ui(TO_ADDONS + '1900 key b\n')['page'], OPTIONS)
        # B lands on the row it came from: A opens the page again
        self.settings('')
        self.assertEqual(self.run_ui(TO_ADDONS + '1900 key b\n2200 key Return\n')['page'], ADDONS)

    def test_switches_are_kept_as_differences(self):
        self.add(extra=True, mods=('Night cup', 'Tracks'))
        self.run_ui(TO_ADDONS + '1900 key Return\n2100 key Down\n2300 key Left\n2500 key Down\n2700 key Right\n', 4)
        self.assertEqual(self.choices(), {'schema': '1', 'update': '0', 'extra': '0', 'mod_on_0': 'Night cup'})
        # Each back to where it was: nothing left to remember. The first press only repeats what is.
        self.settings('')
        self.run_ui(
            TO_ADDONS +
            '1900 key Left\n2000 key Right\n2100 key Down\n2300 key Return\n2500 key Down\n2700 key Return\n', 4
        )
        self.assertFalse((self.folder / 'addons.ini').exists(), self.choices())

    def test_other_choices_forget_that_the_game_stopped(self):
        self.add()
        self.folder.mkdir(parents=True)
        mark = self.folder / 'addons.trying'
        mark.write_text('0123456789abcdef\n')
        self.run_ui(TO_ADDONS + '1900 key Right\n')
        self.assertTrue(mark.exists(), 'nothing was changed')
        self.settings('')
        self.run_ui(TO_ADDONS + '1900 key Return\n')
        self.assertFalse(mark.exists())

    def test_touch_switches_a_row_and_the_back_button_leaves(self):
        self.add(mods=('Night cup',))
        report = self.run_ui(TO_ADDONS + '1900 click 300 210\n2300 click 90 455\n')
        self.assertEqual(self.choices(), {'schema': '1', 'mod_on_0': 'Night cup'})
        self.assertEqual(report['page'], OPTIONS)

    def test_a_file_that_cannot_be_used_is_listed_and_stays_off(self):
        (self.games / 'updates/locked.cia').write_bytes(
            fixture.cia(fixture.update_of(fixture.MK7), 1040, contents=[(0, b'\xa5' * 0x800)], encrypted=True)
        )
        fixture.mod(self.games / 'mods' / self.rom.stem / 'Only words', {'readme.txt': b'hello'})
        self.run_ui(TO_ADDONS + '1900 key Return\n2100 key Down\n2300 key Return\n2500 key Right\n')
        self.assertEqual(self.choices(), {})

    def test_an_engine_without_content_has_no_such_row(self):
        (self.root / 'engine/features').unlink()
        self.add()
        self.assertEqual(self.run_ui(TO_ADDONS)['page'], OPTIONS)

    def test_every_language_and_both_panel_sizes_draw_the_page(self):
        self.add(extra=True, mods=[f'{n:02d} A very long mod name with every track retextured' for n in range(32)])
        down = ''.join(f'{1700 + 40 * n} key Down\n' for n in range(36))
        for language in ('en-US', 'nb-NO', 'de-DE', 'ru-RU', 'ja-JP'):
            for scale in (None, '1.6'):
                with self.subTest(language=language, scale=scale):
                    self.settings(f'language={language}\n')
                    # to the bottom of the list and past it: Add files, the last row
                    report = self.run_ui(TO_ADDONS + down, 4, scale)
                    self.assertEqual(report['page'], ADDONS)
                    self.assertEqual(self.choices(), {})

    def ink(self, x, y, width, height):
        """How many colours a part of the lower panel has: one where nothing is drawn."""
        data = self.screen()
        start, columns, rows, bits = (struct.unpack_from('<i', data, at)[0] for at in (10, 18, 22, 28))
        size = (bits & 0xffff) // 8
        line = (columns * size + 3) & ~3
        found = set()
        for row in range(480 + y, 480 + y + height):
            at = start + (abs(rows) - 1 - row if rows > 0 else row) * line
            found |= {data[at + n * size:at + n * size + 3] for n in range(x, x + width)}
        return len(found)

    def test_a_long_word_beside_a_switch_is_whole(self):
        self.add()
        # Russian Off is wider than the 36 pixels before the switch, Spanish Off much wider; English Off is not
        for language, x, there in (('ru-RU', 474, True), ('es-ES', 428, True), ('en-US', 428, False)):
            with self.subTest(language=language):
                self.settings(f'language={language}\n')
                self.run_ui(TO_ADDONS + '1900 key Left\n')
                self.assertEqual(self.ink(x, 118, 6, 22) > 1, there)

    def test_values_of_the_3ds_controls_stand_at_the_right(self):
        self.settings('language=nb-NO\n')
        self.run_ui('600 key x\n900 key Down\n1000 key Down\n1200 key Return\n')
        for row in range(3):
            self.assertGreater(self.ink(450, 98 + 40 * row, 36, 20), 1, row)

    def test_controls_opens_the_3ds_list_for_this_game(self):
        report = self.run_ui(
            '600 key x\n900 key Down\n1000 key Down\n1200 key Return\n1500 key Return\n1700 key Up\n1900 key Return\n'
        )
        self.assertEqual((report['page'], report['picker_title']), (OPTIONS, '3DS controls'))
        self.assertEqual(read_fields(self.folder / 'ctr.ini'), {'gain': '75'})

    # ---- the library

    def test_only_games_are_listed(self):
        self.add(extra=True, mods=('Night cup',))
        (self.games / 'updates/another game.cci').write_bytes(fixture.cartridge(fixture.MK7 + 0x100))
        (self.games / 'mods/a game in a mod.cci').write_bytes(fixture.cartridge(fixture.MK7 + 0x200))
        (self.games / 'loose update.cia').write_bytes(fixture.cia(fixture.update_of(fixture.MK7), 16))
        (self.games / 'A small game.cia').write_bytes(fixture.cia(fixture.MK7 + 0x300))
        report = self.run_ui('', 2)
        # both 3DS games and Zoo.nds
        self.assertEqual((report['first_game'], report['library_count']), ('A small game', 3))

    def send(self, name, content, done, size=None):
        """A phone on the page Add files shows: pairs with the code and sends one file."""
        status, deadline = self.data / 'session/port-files.ini', time.monotonic() + 15
        while not read_fields(status).get('code') if status.exists() else True:
            self.assertLess(time.monotonic(), deadline, 'Add files never opened')
            time.sleep(.05)
        shown = read_fields(status)
        connection = http.client.HTTPConnection('127.0.0.1', urlsplit(shown['address']).port or 80, timeout=10)
        self.addCleanup(connection.close)
        connection.request('POST', '/api/pair', json.dumps(dict(code=shown['code'])))
        paired = connection.getresponse()
        paired.read()
        question = urlencode(dict(path=name, target='3ds', id='1', offset=0, size=size or len(content)))
        connection.request(
            'PUT', '/send?' + question, content, {'Cookie': paired.getheader('Set-Cookie').split(';')[0]}
        )
        answer = connection.getresponse()
        done.append((answer.status, answer.read()))

    def add_files(self, name, content, then='', size=None):
        """The page a while after the file was sent, the notes on it and the answer the phone got."""
        self.settings('')
        done = []
        phone = threading.Thread(target=self.send, args=(name, content, done, size), daemon=True)
        phone.start()
        # Add files is the last row, and here the only one
        report = self.run_ui(TO_ADDONS + '1900 key Down\n2100 key Return\n' + then, 5.4, idle=False)
        phone.join(5)
        self.assertTrue(done)
        self.library_count = report['library_count']
        return report['page'], [note['text'] for note in report['toasts']], done[0][0]

    def test_a_sent_file_lands_here(self):
        update = fixture.cia(fixture.update_of(fixture.MK7), 1040)
        self.assertEqual(
            self.add_files('fix.cia', update, '4300 key b\n'), (ADDONS, ['Update added to Mario Kart 7'], 200)
        )
        self.assertEqual((self.games / 'updates/fix.cia').read_bytes(), update)

    def test_a_file_that_cannot_be_used_says_why(self):
        locked = fixture.cia(fixture.update_of(fixture.MK7), contents=[(0, b'\xa5' * 0x800)], encrypted=True)
        said = ['This file is encrypted. Copy the decrypted file instead.']
        self.assertEqual(self.add_files('locked.cia', locked)[1:], (said, 400))
        self.assertFalse(list((self.games / 'updates').iterdir()))

    def test_a_file_the_card_has_no_room_for_says_so(self):
        update = fixture.cia(fixture.update_of(fixture.MK7), 1040)
        said = ['Not enough space on the card.']
        self.assertEqual(self.add_files('fix.cia', update, size=1 << 50)[1:], (said, 400))

    def test_a_file_for_a_game_that_is_not_here_says_so(self):
        zelda = fixture.cia(fixture.update_of(fixture.MK7 + 0x100), 1040)
        self.assertEqual(self.add_files('a.cia', zelda)[1:], (['This file is for another game.'], 200))

    def test_a_file_for_another_game_says_which(self):
        zelda = fixture.cia(fixture.update_of(fixture.MK7 + 0x100), 1040)
        (self.games / 'Zelda.cci').write_bytes(fixture.cartridge(fixture.MK7 + 0x100))
        self.assertEqual(self.add_files('b.cia', zelda)[1:], (['This file is for another game: Zelda'], 200))

    def test_after_a_mod_arrived_the_button_goes_back_to_its_switch(self):
        with zipfile.ZipFile(self.root / 'mod.zip', 'w') as archive:
            archive.writestr('romfs/a.bin', b'new')
        page, said, status = self.add_files(
            'Night cup.zip', (self.root / 'mod.zip').read_bytes(), '4300 key Down\n4400 key Down\n4600 key Return\n'
        )
        self.assertEqual((page, status), (ADDONS, 200))
        self.assertEqual(said, ['Mod added to Mario Kart 7. Turn it on in Updates & mods.'])

    def test_a_game_sent_there_joins_the_library(self):
        game = fixture.cia(fixture.MK7 + 0x300)
        self.assertEqual(self.add_files('A small game.cia', game, '4300 key b\n')[::2], (ADDONS, 200))
        self.assertEqual(self.library_count, 3)  # with Mario Kart 7 and Zoo.nds

    # ---- how a game starts

    def checkpoint(self, content=None):
        return fixture.state(self.folder / 'auto-rgds-play.dss', content)

    def start(self, script='', seconds=2):
        self.settings('')
        return self.run_ui('700 key Return\n' + script, seconds)

    def asked(self, report):
        return report['picker_open'] == 1

    def test_a_point_that_fits_starts_without_a_question(self):
        self.checkpoint()
        self.assertFalse(self.asked(self.start()))
        self.add(update=False, extra=True, mods=('Night cup',))  # a mod is off until chosen, extra content never asks
        self.assertFalse(self.asked(self.start()))

    def test_a_point_made_with_other_files_asks_once(self):
        self.checkpoint()
        self.add()
        report = self.start()
        self.assertTrue(self.asked(report))
        self.assertEqual(report['picker_title'], 'Mario Kart 7')
        # answered: the game starts, with no second question
        self.assertIn('PREVIEW', self.start('1300 key Return\n')['status'])
        self.settings('')
        (self.root / 'preferences.ini').write_text('schema=1\nmode=light\nfont=rounded\nauto_load=0\n')
        self.assertFalse(self.asked(self.run_ui('700 key Return\n', 2)), 'From the start asks nothing')

    def test_a_point_whose_files_are_gone_can_only_start_over(self):
        self.add()
        made = ctr_content.choose(ctr_content.find(self.rom), ctr_content.Choices())
        self.checkpoint(ctr_content.text(made, fixture.MK7))
        self.assertFalse(self.asked(self.start()))
        (self.games / 'updates/update.cia').write_bytes(fixture.cia(fixture.update_of(fixture.MK7), 1056))
        report = self.start()
        self.assertEqual((self.asked(report), report['picker_rows']), (True, 1))
        self.assertIn('gone', report['picker_note'])

    def test_a_game_that_stopped_at_once_asks_first(self):
        self.checkpoint()
        self.add()
        (self.folder / 'addons.trying').write_text('0123456789abcdef\n')
        with_mark = self.start()
        self.assertTrue(self.asked(with_mark))
        self.assertIn('stopped', with_mark['picker_note'])
        words = self.screen()
        (self.folder / 'addons.trying').unlink()
        self.start()
        self.assertNotEqual(words, self.screen())  # another question
        (self.folder / 'addons.trying').write_text('0123456789abcdef\n')
        self.assertIn('PREVIEW', self.start('1300 key Return\n')['status'])

    def test_a_session_after_the_point_asks(self):
        point = self.checkpoint()
        (self.folder / 'session.ini').write_text(f'schema=1\nended={int(time.time()) + 60}\n')
        self.assertTrue(self.asked(self.start()))
        os.utime(point, (time.time() + 120,) * 2)
        self.assertFalse(self.asked(self.start()))

    def test_a_little_kid_gets_no_question(self):
        profile = self.data / 'profiles/p1'
        profile.mkdir(parents=True)
        (self.data / 'profiles/index.ini').write_text('schema=1\n')
        (self.data / 'profiles/active').write_text('p1\n')
        folder = profile / 'library' / game_key(self.rom)
        fixture.state(folder / 'auto-rgds-play.dss')
        (folder / 'addons.trying').write_text('0123456789abcdef\n')
        (folder / 'session.ini').write_text(f'schema=1\nended={int(time.time()) + 60}\n')
        self.add()
        for simple in (False, True):
            with self.subTest(little_kid=simple):
                (profile / 'profile.ini'
                 ).write_text(f'schema=1\nname=Ola\nrestricted=1\nunrated=show\nage=-1\nsimple={int(simple)}\n')
                report = self.start('', 3)
                self.assertEqual((self.asked(report), 'PREVIEW' in report['status']), (not simple, simple))


# Two panels on the host's SDL, and RGDS_TEST_KEYS ("milliseconds:key ...") pressed on them: scripted input is for
# --preview alone, which starts no game.
DISPLAY = r'''#include <SDL.h>
#include <cstdlib>
#include <dlfcn.h>
#include <sstream>
template <class F> F* real(F*, const char* name) { return reinterpret_cast<F*>(dlsym(RTLD_NEXT, name)); }
extern "C" int SDL_NumJoysticks() { return 0; }
extern "C" int SDL_GetNumVideoDisplays() { return 2; }
extern "C" const char* SDL_GetDisplayName(int index) { return index ? "DSI-2" : "DSI-1"; }
extern "C" int SDL_GetDisplayBounds(int index, SDL_Rect* rect) { *rect = {0, index * 480, 640, 480}; return 0; }
extern "C" SDL_Window* SDL_CreateWindow(const char* name, int, int, int width, int height, Uint32) {
    return real(&SDL_CreateWindow, "SDL_CreateWindow")(name, 0, 0, width, height, SDL_WINDOW_HIDDEN);
}
extern "C" SDL_Renderer* SDL_CreateRenderer(SDL_Window* window, int, Uint32) {
    return real(&SDL_CreateRenderer, "SDL_CreateRenderer")(window, -1, SDL_RENDERER_SOFTWARE);
}
extern "C" int SDL_PollEvent(SDL_Event*) { return 0; }
extern "C" int SDL_WaitEventTimeout(SDL_Event* event, int) {
    static std::istringstream keys(std::getenv("RGDS_TEST_KEYS"));
    static unsigned at = 0;
    static int key = 0;
    char colon;
    if (!key && !(keys >> at >> colon >> key)) key = -1;
    SDL_Delay(5);
    if (key < 0 || SDL_GetTicks() < at) return 0;
    *event = {};
    event->type = SDL_KEYDOWN;
    event->key.keysym.sym = key;
    key = 0;
    return 1;
}
'''


@unittest.skipUnless(
    shutil.which('clang++') and shutil.which('sdl2-config') and BINARY.exists(), 'Host SDL/C++ required'
)
class CtrStartTests(unittest.TestCase):
    """What a start tells the runner: this bin/rgds-run writes it down and starts nothing."""
    @classmethod
    def setUpClass(cls):
        folder = tempfile.TemporaryDirectory()
        cls.addClassCleanup(folder.cleanup)
        source, cls.display = Path(folder.name) / 'display.cpp', Path(folder.name) / 'display.dylib'
        source.write_text(DISPLAY)
        flags = subprocess.check_output(['sdl2-config', '--cflags', '--libs'], text=True).split()
        subprocess.run(
            ['clang++', '-std=c++17', '-shared', '-fPIC',
             str(source), *flags, '-o',
             str(cls.display)], check=True
        )

    def told(self, answer, trying=False, kid=False, gone=False):
        """The start variables after the answer (0 the first, 1 the second) to a point made without the update, or
        (gone) with one that has been replaced. A Little kid is asked nothing."""
        with tempfile.TemporaryDirectory() as name:
            root = Path(name).resolve()
            app, data, games = root / 'app', root / 'data', root / '3ds'
            for folder in (app / 'bin', app / 'runtime', data, games / 'updates', root / 'engine', root / 'roms'):
                folder.mkdir(parents=True)
            for folder in ('assets', 'themes'):
                (app / folder).symlink_to(ROOT / folder, target_is_directory=True)
            program = app / 'bin/rgds-run'
            program.write_text(f'#!/bin/sh\n[ "$1" = launch ] && env | grep "^RGDS_" > "{root}/told"\nexit 1\n')
            program.chmod(0o755)
            (root / 'engine/run.sh').touch()
            (root / 'engine/features').write_text(FEATURES)
            rom = games / 'Mario Kart 7.cci'
            rom.write_bytes(fixture.cartridge(fixture.MK7))
            (games / 'updates/update.cia').write_bytes(fixture.cia(fixture.update_of(fixture.MK7), 1040))
            player = data
            if kid:
                player = data / 'profiles/p1'
                player.mkdir(parents=True)
                (data / 'profiles/index.ini').write_text('schema=1\n')
                (data / 'profiles/active').write_text('p1\n')
                (player /
                 'profile.ini').write_text('schema=1\nname=Ola\nrestricted=1\nunrated=show\nage=-1\nsimple=1\n')
            folder, made = player / 'library' / game_key(rom), None
            if gone:
                made = ctr_content.choose(ctr_content.find(rom), ctr_content.Choices())
                made = ctr_content.text(made, fixture.MK7)
                (games / 'updates/update.cia').write_bytes(fixture.cia(fixture.update_of(fixture.MK7), 1056))
            fixture.state(folder / 'auto-rgds-play.dss', made)
            if trying: (folder / 'addons.trying').touch()
            for where in (root, player):
                (where / 'ui.ini').write_text('schema=1\nshow_systems=1\nall_games=1\nanimations=0\n')
            keys = [(900, ord('a')), *[(1500, 0x40000051)] * answer, (1900, ord('a'))]  # A, Down, A
            result = subprocess.run(
                [
                    str(BINARY), '--library', '--allow-launch', '--app',
                    str(app), '--data',
                    str(data), '--rom-dir',
                    str(root / 'roms'), '--system-dir', f'3ds={games}', '--state',
                    str(root / 'state'), '--seconds', '4'
                ],
                cwd=ROOT,
                env=dict(
                    os.environ,
                    SDL_VIDEODRIVER='dummy',
                    SDL_AUDIODRIVER='dummy',
                    RGDS_SDL_LIBRARY=str(self.display),
                    RGDS_SYSTEM_MANAGED='1',
                    RGDS_VOLUME_EXTERNAL='1',
                    RGDS_3DS_ENGINE=str(root / 'engine'),
                    RGDS_3DS_CONTENT_ROOT=str(root / 'none'),
                    RGDS_TEST_KEYS=' '.join(f'{at}:{key}' for at, key in keys)
                ),
                capture_output=True,
                text=True,
                timeout=60
            )
            self.assertTrue((root / 'told').exists(), result.stdout + result.stderr)
            names = ('RGDS_FORCE_AUTOLOAD', 'RGDS_START_FRESH', 'RGDS_CTR_PLAIN')
            return {line.split('=')[0] for line in (root / 'told').read_text().splitlines()} & set(names)

    def test_other_files(self):
        self.assertEqual(self.told(0), {'RGDS_FORCE_AUTOLOAD'})  # Continue as it was
        self.assertEqual(self.told(1), {'RGDS_START_FRESH'})  # Start with the new files

    def test_a_game_that_stopped_at_once(self):
        self.assertEqual(self.told(0, trying=True), {'RGDS_FORCE_AUTOLOAD'})  # Try again
        # without them the point made without them fits, and is where the player left off
        self.assertEqual(self.told(1, trying=True), {'RGDS_FORCE_AUTOLOAD', 'RGDS_CTR_PLAIN'})

    def test_a_little_kid_is_never_stuck(self):
        self.assertEqual(self.told(0, kid=True), {'RGDS_FORCE_AUTOLOAD'})  # goes on without the new update
        # the update that stopped the game is left out
        self.assertEqual(self.told(0, trying=True, kid=True), {'RGDS_FORCE_AUTOLOAD', 'RGDS_CTR_PLAIN'})
        # the runner would refuse to continue without the files of the point
        self.assertEqual(self.told(0, kid=True, gone=True), {'RGDS_START_FRESH'})

    def test_files_that_are_gone(self):
        self.assertEqual(self.told(0, gone=True), {'RGDS_START_FRESH'})  # Start over, the only answer


if __name__ == '__main__':
    unittest.main()
