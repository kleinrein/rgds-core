"""A 3DS game's text prompt: `rgds-launcher --game-keyboard` opens the keyboard at once and hands the text to the
engine through a reply file, under the prompt's own length and empty-text rules (issue 13)."""
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BINARY = ROOT / 'build/host/rgds-launcher'


@unittest.skipUnless(BINARY.exists(), 'Build host launcher first')
class GameKeyboardTests(unittest.TestCase):
    def setUp(self):
        self.root = Path(tempfile.mkdtemp(prefix='rgkb'))
        self.addCleanup(shutil.rmtree, self.root, True)
        (self.root / 'data').mkdir()
        self.reply = self.root / 'reply'

    def ask(self, script, limit=16, rule=0, parent=None, seconds=2):
        # as the engine does before each prompt: no answer and no draft left from the last one
        self.reply.unlink(missing_ok=True)
        Path(f'{self.reply}.draft').unlink(missing_ok=True)
        (self.root / 'input.txt').write_text(script)
        result = subprocess.run(
            [
                str(BINARY), '--preview', '--game-keyboard',
                str(self.root / 'frame'),
                str(self.reply),
                str(limit),
                str(rule), '0',
                str(parent or os.getpid()), '--game-core', 'rgds-play', '--game-system', '3ds', '--data',
                str(self.root / 'data'), '--input-script',
                str(self.root / 'input.txt'), '--seconds',
                str(seconds)
            ],
            cwd=ROOT,
            env=dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy'),
            capture_output=True,
            text=True,
            timeout=60
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        return self.reply.read_bytes().decode() if self.reply.exists() else None

    def test_the_text_goes_back_to_the_game(self):
        self.assertEqual(self.ask('300 text Link\n500 key Return\n'), 'Link')

    def test_leaving_answers_nothing(self):
        self.assertIsNone(self.ask('300 text Link\n500 key Escape\n'))

    def test_the_prompt_sets_the_length(self):
        # counted as the 3DS does, in UTF-16 units: the last letter no longer fits
        script = ''.join(f'{300 + 40 * i} text {c}\n' for i, c in enumerate('abcdé')) + '700 key Return\n'
        self.assertEqual(self.ask(script, limit=4), 'abcd')
        self.assertEqual(self.ask(script, limit=5), 'abcdé')

    def test_a_prompt_that_needs_text_refuses_an_empty_answer(self):
        self.assertIsNone(self.ask('300 key Return\n', rule=1, seconds=1))
        self.assertEqual(self.ask('300 key Return\n', rule=0), '')
        self.assertEqual(self.ask('300 key Return\n400 text a\n600 key Return\n', rule=1), 'a')

    def test_a_fixed_length_prompt_waits_for_every_character(self):
        self.assertIsNone(self.ask('300 text 123\n400 key Return\n', limit=4, rule=4, seconds=1))
        self.assertEqual(self.ask('300 text 1234\n400 key Return\n', limit=4, rule=4), '1234')

    def test_it_goes_when_the_game_is_gone(self):
        self.assertIsNone(self.ask('300 text Link\n1500 key Return\n', parent=999999))


if __name__ == '__main__':
    unittest.main()
