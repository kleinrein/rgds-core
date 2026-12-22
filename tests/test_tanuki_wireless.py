"""Only an accepted Nearby invitation starts a two-player Tanuki session."""
import sys
import tempfile
import time
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'runtime'))
import emulators


class Nearby3DSTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.data = Path(temp.name)
        self.engine = self.data / 'engine'
        self.engine.mkdir()
        (self.engine / 'run.sh').touch()
        self.rom = self.data / 'renamed.cci'
        self.ticket = self.data / 'session/play-together.ini'
        self.ticket.parent.mkdir()
        self.image(0x30700)

    def image(self, low, magic=b'NCSD'):
        header = bytearray(0x200)
        header[0x100:0x104] = magic
        start = 0x108 if magic == b'NCSD' else 0x118
        header[start:start+8] = (0x4000000000000 | low).to_bytes(8, 'little')
        self.rom.write_bytes(header)

    def invite(self, age=0, friend='ab' * 32):
        self.ticket.write_text(f'rom={self.rom}\nat={time.time()-age}\nfriend={friend}\n')

    def plan(self, prepare=True):
        return emulators.tanuki_plan(self.data, self.rom, engine=self.engine, prepare=prepare)['env']

    def test_single_use_invite(self):
        for title, magic in [(0x30700, b'NCSD'), (0x7af00, b'NCCH')]:
            self.rom = self.rom.with_suffix(".cxi" if magic == b"NCCH" else ".cci")
            self.image(title, magic)
            self.invite()
            self.assertEqual(self.plan(False)['RGDS_CTR_WIRELESS'], f'CTR{title:08X}')
            self.assertTrue(self.ticket.exists())
            env = self.plan()
            self.assertEqual(env['RGDS_PLAY_LINK'], 'ab' * 32)
            self.assertEqual(env['RGDS_AUTOSAVE'], '0')
            self.assertEqual(env['RGDS_NO_CHECKPOINTS'], '1')
            self.assertNotIn('RGDS_NATIVE_AUTOLOAD', env)
            self.assertFalse(self.ticket.exists())
            self.assertNotIn('RGDS_CTR_WIRELESS', self.plan())

    def test_no_link(self):
        self.invite(age=121)
        self.assertNotIn('RGDS_PLAY_LINK', self.plan())
        self.invite(friend='')
        self.assertNotIn('RGDS_PLAY_LINK', self.plan())
        self.image(0x1234)
        self.invite()
        self.assertNotIn('RGDS_PLAY_LINK', self.plan())
        self.image(0x30700)
        (self.data / 'profile.ini').write_text('restricted=1\nwireless=0\n')
        self.invite()
        self.assertNotIn('RGDS_PLAY_LINK', self.plan())
