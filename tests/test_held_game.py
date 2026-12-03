"""A Flash game held behind Home (runtime/held_game.py) and the game menu's Return home that parks it."""
import os
from pathlib import Path
import signal
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'runtime'))
sys.path.insert(0, str(Path(__file__).resolve().parent / 'reference'))
import game_runner

import held_game  # noqa: E402


class Alive:
    """process_identity for the tests: a pid is alive (identity 'x') until it is ended."""
    def __init__(self):
        self.ended = set()

    def __call__(self, pid):
        return None if pid in self.ended else 'x'


class Child:
    pid = 4242


class HeldGameTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.data = Path(temp.name)
        self.alive = Alive()
        for target in ('held_game.process_identity',):
            patcher = patch(target, side_effect=self.alive)
            patcher.start()
            self.addCleanup(patcher.stop)

    def test_only_rg_ds_play_flash_games_are_held(self):
        self.assertTrue(held_game.holdable('rgds-play', '/data/roms/flash/Swords And Sandals.swf'))
        self.assertFalse(held_game.holdable('rgds-play', '/data/roms/gba/Metroid.gba'))
        self.assertFalse(held_game.holdable('rgds-experimental', '/data/roms/flash/a.swf'))
        with patch.dict(os.environ, {'RGDS_NO_PARK': '1'}):
            self.assertFalse(held_game.holdable('rgds-play', '/data/roms/flash/a.swf'))

    def test_a_record_is_found_while_its_process_runs(self):
        held_game.record(
            self.data, Child(), 'rgds-play', '/roms/flash/a.swf', {
                'RGDS_OVERLAY_FILE': '/dev/shm/x',
                'HOME': '/root'
            }, 'now'
        )
        held = held_game.find(self.data)
        self.assertEqual((held['pid'], held['rom'], held['core']), (4242, '/roms/flash/a.swf', 'rgds-play'))
        # Only the player's own variables come back to the next supervisor.
        self.assertEqual(held['env'], {'RGDS_OVERLAY_FILE': '/dev/shm/x'})
        self.alive.ended.add(4242)
        self.assertIsNone(held_game.find(self.data))
        self.assertFalse((self.data / held_game.RECORD).exists())

    def test_ending_continues_and_terminates_it(self):
        held_game.record(self.data, Child(), 'rgds-play', '/roms/flash/a.swf', {}, 'now')
        sent = []

        def kill(pid, number):
            sent.append(number)
            if number == signal.SIGCONT and signal.SIGTERM in sent: self.alive.ended.add(pid)

        with patch('held_game.os.kill', side_effect=kill):
            self.assertTrue(held_game.end(self.data))
        self.assertEqual(sent, [signal.SIGTERM, signal.SIGCONT])
        self.assertIsNone(held_game.find(self.data))
        self.assertFalse(held_game.end(self.data))

    def test_an_ended_game_takes_its_menu_files_with_it(self):
        shm = Path('/dev/shm')
        if not shm.is_dir(): self.skipTest('no /dev/shm')
        overlay = shm / f'rgds-test-held-{os.getpid()}.frame'
        overlay.write_bytes(b'x')
        self.addCleanup(overlay.unlink, missing_ok=True)
        held_game.record(
            self.data, Child(), 'rgds-play', '/roms/flash/a.swf', {'RGDS_OVERLAY_FILE': str(overlay)}, 'now'
        )
        self.alive.ended.add(4242)  # it went: the record is stale, and so are its files
        self.assertIsNone(held_game.find(self.data))
        self.assertFalse(overlay.exists())

    def test_waiting_on_a_held_game_times_out_like_a_child(self):
        process = held_game.Held(dict(pid=4242, start='x'))
        self.assertIsNone(process.poll())
        with self.assertRaises(subprocess.TimeoutExpired):
            process.wait(0)
        self.alive.ended.add(4242)
        self.assertEqual(process.wait(1), 0)

    @unittest.skipUnless(hasattr(os, 'mkfifo'), 'FIFOs')
    def test_the_log_fifo_never_reads_as_ended(self):
        with patch.dict(os.environ, {'RGDS_HELD_FIFO_DIR': str(self.data / 'run')}):
            path, stream = held_game.log_fifo(self.data)
        # In memory, never on the data partition (exFAT on RG DS OS refuses FIFOs).
        self.assertEqual(path.parent, self.data / 'run')
        self.addCleanup(stream.close)
        writer = os.open(path, os.O_WRONLY)
        os.write(writer, b'rgds-play: back from Home\n')
        os.close(writer)
        self.assertEqual(stream.read(64), b'rgds-play: back from Home\n')


class AttachHeldTests(unittest.TestCase):
    """emulators.attach_held: a FIFO that can't be made (exFAT, 2026-11-29) still brings the game back."""
    def test_no_fifo_still_unparks(self):
        import emulators
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        data = Path(temp.name)
        (data / 'session').mkdir()
        alive = Alive()
        sent = []

        class Log:
            started = None

            def start(self, stream):
                Log.started = stream

        def kill(pid, number):
            sent.append(number)
            if number == signal.SIGCONT:
                # The player answers the control line it was given.
                line = (data / 'session/emulator.control').read_text().split()
                (data / 'session/emulator.control.result').write_text(f'token={line[0]}\nstate=unparked\n')
                sent.append(line[1])

        with patch('held_game.process_identity', side_effect=alive), \
             patch('held_game.os.mkfifo', side_effect=PermissionError(1, 'Operation not permitted')), \
             patch('held_game.os.kill', side_effect=kill):
            process = game_runner.attach_held(dict(pid=4242, start='x'), data, Log())
        self.assertIsNotNone(process)
        self.assertEqual(sent, [signal.SIGCONT, 'unpark'])
        self.assertIsNone(Log.started)


if __name__ == '__main__':
    unittest.main()
