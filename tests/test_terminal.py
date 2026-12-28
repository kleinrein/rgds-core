"""Terminal (apps/terminal): the VT screen's own cases (--self-test), a real program on a pseudo-terminal
(--pty-test: output, colours stripped to text, the window size, the exit status), and the host build run headless
with the kit's scripts: the hosts page lists saved hosts, a session's screen draws what a program wrote (--feed), and
every locale has every key the English one has. Sessions run stand-ins (a script as $SHELL, an "ssh" first on PATH: no
network): nothing secret outlives a session, a killed app or a replaced key, touches meant for a session do not reach
the page after it, and the editor asks before it drops edits or forgets a host key."""
import os
from pathlib import Path
import shutil
import signal
import subprocess
import sys
import tempfile
import time
import unittest

ROOT = Path(__file__).resolve().parents[1]
APP = ROOT / 'apps/terminal'
HOST = ROOT / 'build/apps/host/terminal/terminal'
# Steps to let a stand-in program start or answer, and to let one that sleeps for a second end.
# (The kit ends a script 600 steps after --frames, so that says how long a test may take.)
# Steps are not paced: an idle Mac runs over 1000 a second, so LONGER has room for that second there too.
LONG, LONGER = '250', '3000'


def build():
    subprocess.run(
        [sys.executable, str(ROOT / 'tools/build_apps.py'), 'host', '--app', 'terminal'],
        cwd=ROOT,
        check=True,
        capture_output=True,
        text=True
    )


class Locales(unittest.TestCase):
    def keys(self, path):
        return [
            line.split('\t', 1)[0] for line in path.read_text(encoding='utf-8').splitlines()
            if '\t' in line and not line.startswith('#')
        ]

    def test_every_locale_has_every_key(self):
        english = self.keys(APP / 'locales/en-US.tsv')
        self.assertGreater(len(english), 40)
        launcher = sorted(path.name for path in (ROOT / 'assets/locales').glob('*-*.tsv'))
        mine = sorted(path.name for path in (APP / 'locales').glob('*.tsv'))
        self.assertEqual(mine, launcher)
        for name in mine:
            self.assertEqual(self.keys(APP / 'locales' / name), english, name)


@unittest.skipUnless(shutil.which('sdl2-config'), 'SDL2 headers are needed for the host build')
class TerminalApp(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        build()

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name)
        self.data = self.root / 'data'
        self.data.mkdir()
        self.env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', RGDS_APP_DATA=str(self.data))
        for name in ('RGDS_DATA', 'RGDS_APPKIT_THEME', 'RGDS_APPKIT_LANGUAGE', 'RGDS_APP_DIR'):
            self.env.pop(name, None)

    def tearDown(self):
        self.temp.cleanup()

    def run_app(self, *args, timeout=60):
        result = subprocess.run(
            [str(HOST), *args], env=self.env, capture_output=True, text=True, timeout=timeout, cwd=self.temp.name
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        return result

    def test_self_test(self):
        out = self.run_app('--self-test').stdout
        self.assertTrue(out.rstrip().endswith('0 failed'), out)

    def test_program_on_a_pseudo_terminal(self):
        out = self.run_app('--pty-test', 'printf "hi \\033[1;32mgreen\\033[0m\\n"; stty size; exit 3').stdout
        lines = out.splitlines()
        self.assertEqual(lines[0], 'hi green')
        self.assertEqual(lines[1], '10 40')
        self.assertEqual(lines[-1], 'exit: 3')

    def test_hosts_and_a_fed_session_draw(self):
        (self.data / 'state.ini').write_text('hosts.count=1\nhosts.0=Home\tserver.local\tme\t2222\ntext_size=1\n')
        self.run_app('--frames', '4', '--shot', str(self.root / 'hosts'))
        for side in ('top', 'bottom'):
            self.assertGreater((self.root / ('hosts-%s.png' % side)).stat().st_size, 2000)
        demo = self.root / 'demo.txt'
        demo.write_bytes('\x1b[1;32mme@server\x1b[0m:~$ ls\r\n┌──┐ ⣿ 日本\r\n'.encode())
        self.run_app('--feed', str(demo), '--frames', '4', '--shot', str(self.root / 'session'))
        self.assertGreater((self.root / 'session-top.png').stat().st_size, 2000)
        state = (self.data / 'state.ini').read_text()
        self.assertIn('hosts.0=Home\tserver.local\tme\t2222', state)
        self.assertIn('text_size=1', state)

    # ---- sessions with stand-ins ---------------------------------------------------------------------------------
    HOST = 'hosts.count=1\nhosts.0=Home\tserver.local\tme\t22\n'

    def script(self, path, body):
        path.parent.mkdir(exist_ok=True)
        path.write_text('#!/bin/sh\n' + body)
        path.chmod(0o755)
        return path

    def shell(self, body):
        """`body` as the handheld's shell; $RGDS_APP_DATA/starts has a line for each start."""
        self.env['SHELL'] = str(self.script(self.root / 'shell.sh', 'echo started >> "$RGDS_APP_DATA/starts"\n' + body))

    def logged(self):
        """A shell that writes every byte it is sent to $RGDS_APP_DATA/sent."""
        self.shell('stty raw -echo\necho hello\nexec cat > "$RGDS_APP_DATA/sent"\n')

    def sent(self):
        return (self.data / 'sent').read_bytes()

    def starts(self):
        path = self.data / 'starts'
        return len(path.read_text().splitlines()) if path.exists() else 0

    def with_key(self):
        """A made-up key in the app's folder, an ssh that only echoes, and where a session's copy would be."""
        (self.data / 'ssh').mkdir(exist_ok=True)
        (self.data / 'ssh/id_ed25519').write_text('SECRET\n')
        (self.data / 'ssh/id_ed25519.pub').write_text('ssh-ed25519 PUBLIC me\n')
        (self.data / 'state.ini').write_text(self.HOST + 'selected=1\n')
        self.script(self.root / 'bin/ssh', 'echo "$@" > "$RGDS_APP_DATA/args"\necho connected\nexec cat\n')
        self.env['PATH'] = '%s:%s' % (self.root / 'bin', self.env['PATH'])
        self.env['TMPDIR'] = str(self.root / 'tmp')
        (self.root / 'tmp').mkdir(exist_ok=True)
        return self.root / ('tmp/rgds-terminal-%d/id_ed25519' % os.getuid())

    def test_key_copy_goes_when_the_app_is_killed_in_a_session(self):
        copy = self.with_key()
        app = subprocess.Popen(
            [str(HOST), '--frames', '100000', '--press', 'A', '--wait', '90000'],
            env=self.env,
            cwd=self.temp.name,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.PIPE
        )
        try:
            end = time.time() + 60
            while time.time() < end and not (copy.exists() and (self.data / 'args').exists()):
                time.sleep(.05)
            self.assertTrue(copy.exists())
            self.assertEqual(copy.stat().st_mode & 0o777, 0o600)
            self.assertEqual(copy.parent.stat().st_mode & 0o777, 0o700)
            app.send_signal(signal.SIGTERM)
            self.assertEqual(app.wait(60), 0, app.stderr.read())
        finally:
            if app.poll() is None:
                app.kill()
                app.wait()
            app.stderr.close()
        self.assertFalse(copy.exists())
        args = (self.data / 'args').read_text()
        self.assertIn('StrictHostKeyChecking=ask', args)
        self.assertTrue(args.rstrip().endswith('-- me@server.local'), args)

    def test_key_copy_goes_with_the_session_and_at_the_next_start(self):
        copy = self.with_key()
        copy.parent.mkdir(mode=0o700)
        copy.write_text('left by a power cut\n')
        (copy.parent / 'new_key').write_text('SECRET\n')
        self.run_app('--frames', '3')
        self.assertEqual(list(copy.parent.iterdir()), [])
        self.run_app(
            '--frames', '900', '--press', 'A', '--wait', LONG, '--tap', '576,30', '--tap', '576,30', '--wait', '5'
        )
        self.assertTrue((self.data / 'args').exists())
        self.assertEqual(list(copy.parent.iterdir()), [])

    @unittest.skipUnless(shutil.which('ssh-keygen'), 'ssh-keygen makes the key')
    def test_a_replaced_key_leaves_no_copy(self):
        self.env['TMPDIR'] = str(self.root)
        self.run_app('--frames', '3', '--press', 'Y A')
        ssh = self.data / 'ssh'
        first = (ssh / 'id_ed25519').read_text()
        self.assertIn('PRIVATE KEY', first)
        self.run_app('--frames', '3', '--press', 'Y A')  # asks first
        self.assertEqual((ssh / 'id_ed25519').read_text(), first)
        self.run_app('--frames', '3', '--press', 'Y A A')
        second = (ssh / 'id_ed25519').read_text()
        self.assertIn('PRIVATE KEY', second)
        self.assertNotEqual(second, first)
        self.assertEqual(sorted(path.name for path in ssh.iterdir()), ['id_ed25519', 'id_ed25519.pub'])
        for path in self.root.rglob('*'):
            if path.is_file() and path.parent != ssh:
                self.assertNotIn(b'PRIVATE KEY', path.read_bytes(), path)

    def test_older_key_copies_are_cleared_and_a_half_done_replacement_undone(self):
        self.with_key()
        ssh = self.data / 'ssh'
        (ssh / 'id_ed25519.bak').write_text('OLDER\n')
        (ssh / 'id_ed25519.pub.bak').write_text('older\n')
        self.run_app('--frames', '3')
        self.assertEqual(sorted(path.name for path in ssh.iterdir()), ['id_ed25519', 'id_ed25519.pub'])
        self.assertEqual((ssh / 'id_ed25519').read_text(), 'SECRET\n')
        # The power went between the two halves: the old secret half still belongs to the public one on the hosts.
        (ssh / 'id_ed25519').rename(ssh / 'id_ed25519.bak')
        (ssh / 'id_ed25519').write_text('NEW\n')
        self.run_app('--frames', '3')
        self.assertEqual((ssh / 'id_ed25519').read_text(), 'SECRET\n')
        self.assertEqual((ssh / 'id_ed25519.pub').read_text(), 'ssh-ed25519 PUBLIC me\n')
        self.assertFalse((ssh / 'id_ed25519.bak').exists())

    def test_a_finger_down_as_the_shell_ends_does_not_start_another(self):
        self.shell('sleep 1\n')
        self.run_app('--frames', '4000', '--press', 'A', '--touch-hold', '163,315,' + LONGER, '--wait', LONG)
        self.assertEqual(self.starts(), 1)
        self.run_app('--frames', '4000', '--press', 'A', '--wait', LONGER, '--tap', '163,315', '--wait', LONG)
        self.assertEqual(self.starts(), 3)  # a new tap does

    def test_close_on_a_held_finger_does_not_reach_the_hosts_page(self):
        self.logged()
        self.run_app(
            '--frames', '900', '--press', 'A', '--wait', LONG, '--tap', '576,30', '--touch-hold', '576,30,10', '--wait',
            '5', '--shot', str(self.root / 'closed')
        )
        self.run_app('--frames', '3', '--wait', '5', '--shot', str(self.root / 'hosts'))
        for side in ('top', 'bottom'):  # the hosts page, not Your key
            self.assertEqual(
                (self.root / ('closed-%s.png' % side)).read_bytes(), (self.root / ('hosts-%s.png' % side)).read_bytes()
            )

    def test_the_strip_works_after_the_end(self):
        self.shell('exit 0\n')
        self.run_app('--frames', '900', '--press', 'A', '--wait', LONG, '--tap', '484,30', '--wait', '3')
        self.assertIn('text_size=1', (self.data / 'state.ini').read_text())
        self.run_app(
            '--frames', '900', '--press', 'A', '--wait', LONG, '--tap', '576,30', '--press', 'START', '--press', 'A',
            '--wait', LONG
        )  # on the hosts page again: A starts it once more
        self.assertEqual(self.starts(), 3)

    def test_history_cleared_while_scrolled_back(self):
        for clear in ('\\033[H\\033[2J\\033[3J', '\\033c'):
            self.shell(
                'i=0; while [ $i -lt 100 ]; do echo line $i; i=$((i+1)); done\nsleep 3\n'
                'printf "%s"\necho cleared\nexec sleep 30\n' % clear
            )
            shot = str(self.root / 'shot')
            self.run_app(
                '--frames', '9000', '--press', 'A', '--wait', LONG, '--press', 'L', '--wait', '8000', '--shot', shot
            )
            scrolled = (self.root / 'shot-top.png').read_bytes()
            self.run_app('--frames', '9000', '--press', 'A', '--wait', '8250', '--shot', shot)
            self.assertEqual(scrolled, (self.root / 'shot-top.png').read_bytes(), clear)

    def test_held_key_repeats_what_it_sent(self):
        self.logged()
        # Shift, then A held: every one a capital. The keys: Shift at 53,364, a at 38,295.
        self.run_app(
            '--frames', '900', '--press', 'A', '--wait', LONG, '--tap', '53,364', '--touch-hold', '38,295,150',
            '--wait', LONG
        )
        self.assertRegex(self.sent(), rb'^A{3,}$')

    def test_pages_of_a_full_screen_program(self):
        self.shell('stty raw -echo\nprintf "\\033[?1049h"\nexec cat > "$RGDS_APP_DATA/sent"\n')
        self.run_app('--frames', '900', '--press', 'A', '--wait', LONG, '--press', 'L', '--press', 'R', '--wait', LONG)
        self.assertEqual(self.sent(), b'\x1b[5~\x1b[6~')

    def test_the_pad_types_on_the_keyboard(self):
        self.logged()
        # R2, then t (the pad starts mid-row), right and down to h's row, START for Enter; R2 again: arrows.
        self.run_app(
            '--frames', '900', '--press', 'A', '--wait', LONG, '--press', 'R2 A RIGHT A START R2 UP', '--wait', LONG
        )
        self.assertRegex(self.sent(), rb'^[a-z][a-z]\r\x1b\[A$')
        # Up from the top row of keys is the strip: Close, on a second press.
        self.run_app(
            '--frames', '900', '--press', 'A', '--wait', LONG, '--press', 'R2 UP UP UP RIGHT RIGHT A A', '--press', 'A',
            '--wait', LONG
        )
        self.assertEqual(self.starts(), 3)

    def test_shell_that_leaves_a_program_behind_still_ends(self):
        self.shell("(trap '' HUP; sleep 20) &\nsleep 1\nexit 0\n")
        self.run_app(
            '--frames', '4000', '--press', 'A', '--wait', LONGER, '--press', 'B', '--press', 'A', '--wait', LONG
        )
        self.assertEqual(self.starts(), 2)

    # ---- the editor ----------------------------------------------------------------------------------------------
    def state(self):
        return (self.data / 'state.ini').read_text()

    def test_edits_are_asked_about_and_survive_home(self):
        (self.data / 'state.ini').write_text(self.HOST + 'selected=1\n')
        # X the editor, the name's keyboard, one letter, Done; the app ends there.
        self.run_app('--frames', '3', '--press', 'X A A START', '--wait', '5')
        self.assertIn('draft_host=0', self.state())
        self.assertIn('hosts.0=Home\tserver.local\tme\t22\n', self.state())
        draft = [line for line in self.state().splitlines() if line.startswith('draft=')][0]
        self.assertRegex(draft, r'^draft=Home.\tserver\.local\tme\t22$')
        # Back in the editor: B asks, and A is Cancel; START then saves the draft.
        self.run_app('--frames', '3', '--press', 'B A START', '--wait', '5')
        self.assertIn('hosts.0=' + draft[6:] + '\n', self.state())
        self.assertNotIn('draft', self.state())
        # Discard on purpose.
        self.run_app('--frames', '3', '--press', 'X A A START B RIGHT A', '--wait', '5')
        self.assertIn('hosts.0=' + draft[6:] + '\n', self.state())
        self.assertNotIn('draft', self.state())

    def test_forget_host_key(self):
        (self.data / 'state.ini').write_text(self.HOST + 'selected=1\n')
        (self.data / 'ssh').mkdir()
        known = self.data / 'ssh/known_hosts'
        others = 'other.local ssh-ed25519 B\n[server.local]:2222 ssh-ed25519 C\n'
        known.write_text('server.local ssh-ed25519 A\n' + others)
        forget = ['--tap', '470,334']
        self.run_app('--frames', '3', '--press', 'X', *forget, '--press', 'A', '--wait', '3')  # Cancel has the focus
        self.assertIn('server.local ssh-ed25519 A\n', known.read_text())
        self.run_app('--frames', '3', '--press', 'X', *forget, '--press', 'RIGHT A', '--wait', '3')
        self.assertEqual(known.read_text(), others)


if __name__ == '__main__':
    unittest.main()
