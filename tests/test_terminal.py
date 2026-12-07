"""Terminal (apps/terminal): the VT screen's own cases (--self-test), a real program on a pseudo-terminal
(--pty-test: output, colours stripped to text, the window size, the exit status), and the host build run headless
with the kit's scripts: the hosts page lists saved hosts, a session's screen draws what a program wrote (--feed), and
every locale has every key the English one has."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
APP = ROOT / 'apps/terminal'
HOST = ROOT / 'build/apps/host/terminal/terminal'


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


if __name__ == '__main__':
    unittest.main()
