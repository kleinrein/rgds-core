"""The keyboard a 3DS game asks for (rgds-launcher --game-keyboard, started by tools/tanuki3ds/rgds-keyboard.patch):
the answer it leaves, the text it starts with, and that nothing of the game menu's gets in its way."""
import os, struct, subprocess, tempfile, time, unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
LAUNCHER = ROOT / 'build/host/rgds-launcher'
PANEL = 640 * 480 * 4


@unittest.skipUnless(LAUNCHER.is_file(), 'needs the host launcher')
class GameKeyboardTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)

    def start(self, name='data', script=None, limit=16, rule=0, draft=None, extra=(), status=None, simple=None):
        data = Path(self.tmp.name, name)
        (data / 'session').mkdir(parents=True)
        self.reply, self.draft = data / 'reply', data / 'reply.draft'
        if draft is not None:
            self.draft.write_text(draft)
        if status is not None:
            (data / 'session/game-menu.status').write_text(f'state=paused\nview_request={status}\nview=game-menu\n')
        if simple is not None:
            (data / 'profiles/p2').mkdir(parents=True)
            (data / 'profiles/active').write_text('p2\n')
            (data / 'profiles/index.ini').write_text('ask=0\n')
            (data / 'profiles/p2/profile.ini').write_text(f'name=Kid\nrestricted=1\nsimple={simple}\nage=7\n')
        command = [
            LAUNCHER, '--game-keyboard', data / 'frame', self.reply,
            str(limit),
            str(rule), '0',
            str(os.getpid()), '--game-core', 'rgds-play', '--game-system', '3ds', '--app', ROOT, '--data', data, *extra
        ]
        if script:
            (data / 'input').write_text(script)
            command += ['--preview', '--input-script', data / 'input']
        env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy')
        process = subprocess.Popen(command, cwd=ROOT, env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        self.addCleanup(process.wait)
        self.addCleanup(process.kill)
        return process

    def answer(self, script, **options):
        self.assertEqual(self.start(script=script, **options).wait(30), 0)
        return self.reply.read_text() if self.reply.exists() else None

    def stays_open(self, script, **options):
        process = self.start(script=script, **options)
        with self.assertRaises(subprocess.TimeoutExpired):
            process.wait(5)
        return self.reply.exists()

    def lower_panel(self, name, **options):
        self.start(name, **options)
        frame, last, since = Path(self.tmp.name, name, 'frame'), None, time.monotonic()
        while time.monotonic() - since < 20:  # until the picture has been the same for a second
            time.sleep(.25)
            data = frame.read_bytes() if frame.exists() else b''
            if len(data) < 64 + 4 * PANEL or not struct.unpack_from('<I', data, 16)[0]:
                continue
            at = 64 + (struct.unpack_from('<I', data, 20)[0] * 2 + 1) * PANEL
            picture = data[at:at + PANEL]
            if picture != last:
                last, still = picture, time.monotonic()
            elif time.monotonic() - still > 1:
                return picture
        self.fail('the keyboard never stood still')

    def test_done_returns_the_text_and_escape_returns_none(self):
        self.assertEqual(self.answer('1500 text Zo\u00e9\n2200 key Return\n'), 'Zo\u00e9')
        self.assertIsNone(self.answer('1500 text Zo\n2200 key Escape\n', name='cancel'))

    def test_it_goes_on_from_the_games_text_within_the_limit(self):
        self.assertEqual(self.answer('1500 text io\n2200 key Return\n', draft='Mar'), 'Mario')
        self.assertEqual(self.answer('1500 key Return\n', name='cut', draft='Princess', limit=5), 'Princ')

    def test_what_is_typed_is_kept_for_after_the_game_menu(self):
        self.assertFalse(self.stays_open('1500 text Zo\u00e9\n', draft='x'))
        self.assertEqual(self.draft.read_text(), 'xZo\u00e9')

    def test_an_empty_answer_waits_when_the_game_wants_one(self):
        self.assertFalse(self.stays_open('1500 key Return\n', rule=1))

    def test_a_keyboard_without_cancel_waits_for_done(self):
        only = ('--keyboard-must-answer',)
        self.assertFalse(self.stays_open('1500 text Zo\n2200 key Escape\n', extra=only))
        self.assertEqual(self.answer('1500 text Zo\n2200 key Escape\n2900 key Return\n', name='done', extra=only), 'Zo')

    def test_the_game_menus_page_and_a_childs_profile_leave_it_alone(self):
        plain = self.lower_panel('plain')
        self.assertEqual(self.lower_panel('menu', status=1), plain, 'the game menu took its place')
        self.assertIsNotNone(self.answer('1500 text Zo\n2200 key Return\n', name='kid', simple=0))
        self.assertIsNotNone(self.answer('1500 text Zo\n2200 key Return\n', name='little', simple=1))


if __name__ == '__main__':
    unittest.main()
