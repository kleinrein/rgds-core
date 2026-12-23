"""A 3DS start with updates and mods through rgds-run launch, with a shell script as the engine: what is pinned, what
the engine is told, and what the next start finds. No game data."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time
import unittest
import unittest.mock

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / 'runtime'), str(ROOT / 'tests')]

import ctr_content
from ctr_fixture import MK7, cartridge, cia, extra_of, mod, state
from library import game_key
import save_guard
from test_rgds_run_launch import RUNNER, Fixture, build_runner

PROBE = ROOT / 'build/host/ctr-launch-probe'
ENGINE = '''#!/bin/sh
echo "load=${RGDS_NATIVE_AUTOLOAD:-0} content=$([ -n "$RGDS_CTR_CONTENT" ] && grep -c '^mod' "$RGDS_CTR_CONTENT")" \
"plain=${RGDS_CTR_PLAIN:-0} trying=$(cat "%(trying)s" 2>/dev/null)" >> "%(runs)s"
'''


class CtrLaunchTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        build_runner()
        command = [
            os.environ.get('CXX', 'clang++'), '-std=c++17', '-O0', '-Wall', '-Wextra', '-Werror',
            'tests/ctr_launch_probe.cpp', '-o',
            str(PROBE)
        ]
        if sys.platform != 'darwin': command += ['-pthread', '-ldl']
        subprocess.run(command, cwd=ROOT, check=True)

    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.f = Fixture(Path(temporary.name).resolve())
        self.card = self.f.root / 'roms/3ds'
        self.engine = self.f.root / 'engine'
        self.runs = self.f.root / 'runs.txt'
        for folder in (self.card, self.engine):
            folder.mkdir(parents=True)
        self.rom = self.card / 'Mario.3ds'
        self.rom.write_bytes(cartridge(MK7))
        self.library = self.f.data / 'library' / game_key(self.rom)
        self.library.mkdir(parents=True)
        self.point = self.library / 'auto-rgds-play.dss'
        self.trying = self.library / 'addons.trying'
        (self.engine / 'features').write_text('content 1\n')
        self.script('exit 0\n')

    def script(self, end):
        run = self.engine / 'run.sh'
        run.write_text(ENGINE % dict(trying=self.trying, runs=self.runs) + end)
        run.chmod(0o755)

    def mods(self, *names, on=None):
        for name in names:
            mod(self.card / 'mods/0004000000030700', {name + '/romfs/a': name.encode()})
        lines = ['schema=1'] + ['mod_on_%d=%s' % row for row in enumerate(names if on is None else on)]
        (self.library / 'addons.ini').write_text('\n'.join(lines) + '\n')

    def chosen(self):
        with unittest.mock.patch.dict(os.environ, RGDS_3DS_CONTENT_ROOT=str(self.f.root / 'none')):
            return ctr_content.choose(ctr_content.find(self.rom), ctr_content.read_choices(self.library / 'addons.ini'))

    def launch(self, code=0, **env):
        """The engine's own words about each start it saw."""
        self.runs.unlink(missing_ok=True)
        everything = {k: v for k, v in os.environ.items() if not k.startswith('RGDS_')}
        everything.update(
            PATH=str(self.f.bin) + os.pathsep + os.environ['PATH'],
            RGDS_3DS_ENGINE=str(self.engine),
            RGDS_3DS_CONTENT_ROOT=str(self.f.root / 'none'),
            **env
        )
        done = subprocess.run(
            [
                str(RUNNER), 'launch', '--app',
                str(self.f.app), '--data',
                str(self.f.data), '--core', 'rgds-play', '--rom',
                str(self.rom)
            ],
            env=everything,
            capture_output=True,
            text=True,
            timeout=60
        )
        self.assertEqual(done.returncode, code, done.stdout + done.stderr)
        return self.runs.read_text().splitlines() if self.runs.exists() else []

    def pins(self, kind):
        folder = self.f.data / 'save-history' / game_key(self.rom) / 'resume'
        return sorted(path.name for path in folder.glob(kind + '-*'))

    def test_a_start_that_fails_with_a_mod_leaves_its_mark(self):
        self.mods('HD')
        made = self.chosen().id()
        self.script('exit 3\n')
        self.assertEqual(self.launch(code=3), ['load=0 content=1 plain=0 trying=' + made])
        self.assertEqual(self.trying.read_text(), made + '\n')
        self.script('exit 0\n')
        self.launch()
        self.assertFalse(self.trying.exists())  # the player closed it
        self.mods(on=())
        self.script('exit 3\n')
        self.launch(code=3)
        self.assertFalse(self.trying.exists())  # nothing to suspect

    def test_missing_files_refuse_the_start_and_leave_the_point_alone(self):
        self.mods('HD')
        state(self.point, ctr_content.text(self.chosen(), MK7))
        before = self.point.read_bytes()
        (self.card / 'mods/0004000000030700/HD/romfs/a').write_bytes(b'another')
        self.assertEqual(self.launch(code=1), [])
        self.assertEqual(self.point.read_bytes(), before)
        self.assertFalse(self.trying.exists())
        message = self.f.data / 'emulators/rgds-play/launch-message.txt'
        self.assertIn("This game's update or mods are missing.", message.read_text())

    def test_a_mod_that_cannot_be_applied_is_named_as_the_cause(self):
        self.mods('HD')
        message = self.f.data / 'emulators/rgds-play/launch-message.txt'
        self.script('exit 4\n')
        self.launch(code=4)
        self.assertIn('does not fit this game', message.read_text())
        self.assertTrue(self.trying.exists())  # the next start offers one without
        message.unlink()
        self.mods(on=())
        self.launch(code=4)
        self.assertFalse(message.exists())  # nothing of the player's was on

    def little_kid(self):
        """The same game on a Little kid's profile, which is asked nothing."""
        player = self.f.data / 'profiles/p1'
        player.mkdir(parents=True)
        (self.f.data / 'profiles/active').write_text('p1\n')
        (player / 'profile.ini').write_text('schema=1\nname=Ola\nrestricted=1\nsimple=1\n')
        self.library = player / 'library' / game_key(self.rom)
        self.library.mkdir(parents=True)
        self.point, self.trying = self.library / 'auto-rgds-play.dss', self.library / 'addons.trying'
        self.script('exit 0\n')
        return player

    def test_a_little_kid_is_never_locked_out_by_files_that_are_gone(self):
        player = self.little_kid()
        self.mods('HD')
        state(self.point, ctr_content.text(self.chosen(), MK7))
        before = self.point.read_bytes()
        (self.card / 'mods/0004000000030700/HD/romfs/a').write_bytes(b'another')
        self.assertEqual(self.launch(RGDS_FORCE_AUTOLOAD='1')[0].split(' trying')[0], 'load=0 content=1 plain=0')
        kept = list((player / 'save-history' / game_key(self.rom) / 'resume').rglob('*.dss'))
        self.assertEqual([path.read_bytes() for path in kept], [before])

    def test_a_little_kid_starts_without_the_mod_that_stopped_the_game(self):
        self.little_kid()
        self.mods('HD')
        self.script('[ -z "$RGDS_CTR_CONTENT" ] || exit 3\n')
        self.launch(code=3)
        self.assertEqual(self.launch()[0].split(' trying')[0], 'load=0 content= plain=0')
        self.assertFalse(self.trying.exists())
        self.assertIn('mod_on_0=HD', (self.library / 'addons.ini').read_text())

    def test_the_first_change_pins_the_point_it_found(self):
        self.launch()  # leaves the first point; there was none to copy when it started
        self.point.write_bytes(b'before any mod')
        self.mods('HD')
        for number in range(4):
            self.launch(RGDS_START_FRESH='1')
            state(self.point, b'%d' % number)
        pins = self.f.data / 'save-history' / game_key(self.rom) / 'resume'
        self.assertEqual([path.read_bytes() for path in pins.glob('content-*/*/library/*/*.dss')], [b'before any mod'])

    def test_plain_is_for_one_start_only(self):
        # The menu asks for a restart; the engine saves a plain point and ends. The next start sees no RGDS_CTR_PLAIN
        # and goes on from that point: still without the mod, with the extra content again.
        self.mods('HD')
        mod(self.card, {'dlc.cia': cia(extra_of(MK7))})
        session = self.f.data / 'session'
        launcher = self.f.app / 'bin/rgds-launcher'
        launcher.parent.mkdir()
        launcher.write_text(
            '#!/bin/sh\necho $$ > "$RGDS_MENU_READY_FILE"\n'
            'printf "token=1\\naction=restart\\n" > "%s"\nexec sleep 9\n' % (session / 'game-menu.request')
        )
        launcher.chmod(0o755)
        control = session / 'emulator.control'
        self.script(
            'if [ "$(wc -l < "%(runs)s")" -gt 1 ]; then exit 0; fi\n'
            'sleep 0.3; : > "%(control)s.menu"\n'
            'while ! [ -s "%(control)s" ]; do sleep 0.05; done\n'
            'read token action < "%(control)s"\necho machine > "%(point)s"\n'
            'printf "token=%%s\\nstate=saved\\n" "$token" > "%(control)s.result"\nexit 0\n' %
            dict(runs=self.runs, control=control, point=self.point)
        )
        self.assertEqual(
            self.launch(RGDS_CTR_PLAIN='1'), ['load=0 content= plain=0 trying=', 'load=1 content=0 plain=0 trying=']
        )
        self.point.unlink()
        self.assertEqual(self.launch()[0], 'load=0 content=1 plain=0 trying=' + self.chosen().id())

    def test_mods_never_push_out_what_a_system_update_found(self):
        names = ['A', 'B', 'C', 'D', 'E', 'F']
        self.mods(*names, on=())
        app = self.f.app
        for build in ('one', 'two', 'three', 'four', 'five'):  # four system updates
            self.f.app = app.rename(app.with_name(build))
            app = self.f.app
            self.point.write_bytes(b'the machine on ' + build.encode())
            self.launch()
        before = self.pins('before')
        self.assertEqual(before, ['before-five', 'before-four', 'before-three', 'before-two'])
        made = []
        for name in names:
            self.mods(on=(name,))
            state(self.point, b'')
            self.launch(RGDS_START_FRESH='1')
            made.append('content-five-' + self.chosen().id())
        self.assertEqual(self.pins('before'), before)
        self.assertEqual(self.pins('content'), sorted(made[-save_guard.KEEP_CONTENTS:]))
        # the pinned point is the one from before the change
        pinned = next((self.f.data / 'save-history' / game_key(self.rom) / 'resume/before-five').rglob('*.dss'))
        self.assertEqual(pinned.read_bytes(), b'the machine on five')

        # save_guard.py makes the same choice
        history = self.f.data / 'save-history' / game_key(self.rom) / 'resume'
        for build in ('five', 'five-0123456789abcdef', 'six'):
            save_guard.keep_resume_point(self.f.data, self.point, history, build)
        self.assertEqual(self.pins('before'), ['before-five', 'before-four', 'before-six', 'before-three'])
        self.assertEqual(self.pins('content'), sorted(made[-2:] + ['content-five', 'content-five-0123456789abcdef']))

    def probe(self, *args, **env):
        done = subprocess.run(
            [str(PROBE), *map(str, args)], capture_output=True, text=True, check=True, env=dict(os.environ, **env)
        )
        return done.stdout

    def test_after_playing_together_an_older_point_is_not_loaded(self):
        self.point.write_bytes(b'before we played')
        now = time.time()
        os.utime(self.point, (now - 600, now - 600))
        self.assertEqual(self.launch(), ['load=1 content= plain=0 trying='])
        self.probe('remember', self.f.data, 'rgds-play', self.rom, now - 300, now)
        session = self.library / 'session.ini'
        self.assertEqual(session.read_text(), 'schema=1\nended=%d\n' % now)
        self.assertEqual(self.launch(), ['load=0 content= plain=0 trying='])
        self.assertEqual(self.launch(RGDS_FORCE_AUTOLOAD='1'), ['load=1 content= plain=0 trying='])
        self.assertTrue(session.exists())
        os.utime(self.point, (now + 5, now + 5))  # the next save point
        self.assertEqual(self.launch(), ['load=1 content= plain=0 trying='])
        self.assertFalse(session.exists())
        # a point the game saved during the session is no older one
        self.probe('remember', self.f.data, 'rgds-play', self.rom, now - 300, now)
        self.assertFalse(session.exists())

    def menu_asks(self, *actions):
        """The menu of each start asks for the next of these; the engine saves its point and ends. After the last one
        the engines end by themselves."""
        session = self.f.data / 'session'
        launcher = self.f.app / 'bin/rgds-launcher'
        launcher.parent.mkdir(exist_ok=True)
        (self.f.root / 'actions').write_text(''.join(action + '\n' for action in actions))
        launcher.write_text(
            '#!/bin/sh\necho $$ > "$RGDS_MENU_READY_FILE"\n'
            'n=$(wc -l < "%(runs)s")\nprintf "token=$n\\naction=$(sed -n "$((n))p" "%(actions)s")\\n" > "%(ask)s"\n'
            'exec sleep 9\n' % dict(runs=self.runs, actions=self.f.root / 'actions', ask=session / 'game-menu.request')
        )
        launcher.chmod(0o755)
        self.script(
            'if [ "$(wc -l < "%(runs)s")" -gt %(last)d ]; then exit 0; fi\n'
            'sleep 0.3; : > "%(control)s.menu"\n'
            'while ! [ -s "%(control)s" ]; do sleep 0.05; done\n'
            'read token action < "%(control)s"\necho "$action" >> "%(root)s/asked"\n'
            '[ "$action" = quit-discard ] || echo machine > "$RGDS_AUTOSTATE_FILE"\n'
            'printf "token=%%s\\nstate=saved\\n" "$token" > "%(control)s.result"\nexit 0\n' %
            dict(runs=self.runs, control=session / 'emulator.control', last=len(actions), root=self.f.root)
        )

    def played_together(self):
        """A save point from before a session that ended just now."""
        self.point.write_bytes(b'before we played')
        now = time.time()
        os.utime(self.point, (now - 600, now - 600))
        self.probe('remember', self.f.data, 'rgds-play', self.rom, now - 300, now - 1)

    def test_the_game_switcher_does_not_undo_a_session(self):
        self.played_together()
        other = self.card / 'Other.3ds'
        other.write_bytes(cartridge(0x0004000000055d00))
        (self.f.data / 'session').mkdir(exist_ok=True)
        (self.f.data / 'session/switcher-library.ini').write_text('game_0_rom=%s\n' % self.rom)
        self.menu_asks('switch:1')
        played, self.rom = self.rom, other
        starts = self.launch(RGDS_FORCE_AUTOLOAD='1')
        self.rom = played
        self.assertEqual([start.split()[0] for start in starts], ['load=0', 'load=0'])
        self.assertEqual(self.point.read_bytes(), b'before we played')
        # the player's own answer still counts
        self.script('exit 0\n')
        self.assertEqual(self.launch(RGDS_FORCE_AUTOLOAD='1')[0].split()[0], 'load=1')

    def test_a_restart_that_saved_nothing_is_no_reason_to_load_a_point(self):
        self.point.write_bytes(b'before we played')
        (self.f.data / 'preferences.ini').write_text('auto_load=0\n')
        game = self.library / 'game.ini'
        self.menu_asks('restart')
        self.assertEqual([start.split()[0] for start in self.launch()], ['load=0', 'load=1'])  # it saved one
        self.assertFalse(game.exists())
        rom, session = self.rom, self.f.data / 'session'
        rom.write_bytes(cartridge(MK7, services=['nwm::UDS']))
        (session / 'play-together.ini').write_text('rom=%s\nat=%f\nfriend=%s\n' % (rom, time.time(), 'ab' * 32))
        (self.f.app / 'runtime').unlink()
        (self.f.app / 'runtime').mkdir()
        (self.f.app / 'runtime/play_link.py'
         ).write_text("import sys, pathlib, time\npathlib.Path(sys.argv[-1]).write_text('up\\n')\ntime.sleep(60)\n")
        self.assertEqual([start.split()[0] for start in self.launch()], ['load=0', 'load=0'])
        self.assertEqual((self.f.root / 'asked').read_text().split(), ['save-quit', 'quit-discard'])

    def test_played_games_are_listed_once(self):
        for game, at in (('CTR00030700', 5), ('CTR00055D00-1470', 6), ('CTR00030700', 7)):
            self.probe('played', self.f.data, game, at)
        self.assertEqual((self.f.data / 'nearby/played.tsv').read_text(), 'CTR00030700\t5\nCTR00055D00-1470\t6\n')

    def test_waiting_alone_is_no_session(self):
        self.point.write_bytes(b'before we played')
        now = time.time()
        os.utime(self.point, (now - 600, now - 600))
        net, session = self.f.root / 'net', self.library / 'session.ini'
        played = self.f.data / 'nearby/played.tsv'

        def finish(lines, wireless='CTR00030700'):
            net.write_text(lines)
            self.probe('finish', self.f.data, 'rgds-play', self.rom, wireless, net, now - 300, now)
            found = session.exists(), played.exists()
            session.unlink(missing_ok=True)
            played.unlink(missing_ok=True)
            return found

        alone = 'live=1\nlinked=%d\nrole=host\nplayer=Ada\t0\t1\n'
        self.assertEqual(finish(alone % 0), (False, False))
        self.assertEqual(finish(alone % 59), (False, False))
        self.assertEqual(finish(alone % 60), (True, True))
        # nothing known: the older point is not loaded over what may have been won, but the game is not called working
        self.assertEqual(finish(''), (True, False))
        self.assertEqual(finish('live=1\nrole=host\n', wireless=''), (True, False))  # a DS game

    def test_gpu_load_is_counted_only_while_the_game_runs(self):
        file = self.f.root / 'driver/fde60000.gpu/profiling'
        file.parent.mkdir(parents=True)
        (self.f.root / 'driver/module').mkdir()
        file.write_text('0\n')
        self.assertEqual(self.probe('gpu', self.f.root / 'driver', file), '1')
        self.assertEqual(file.read_text(), '0')


if __name__ == '__main__':
    unittest.main()
