"""Only an accepted Nearby invitation starts a two-player Tanuki session."""
import shutil
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / 'runtime'), str(ROOT / 'tests')]
import ctr_fixture
import emulators


def openssl_headers():
    folders = [Path('/usr/include')]
    if shutil.which('brew'):
        folders.append(Path(subprocess.check_output(['brew', '--prefix', 'openssl@3'], text=True).strip()) / 'include')
    return any((folder / 'openssl/evp.h').is_file() for folder in folders)


class EngineTest(unittest.TestCase):
    @unittest.skipUnless(shutil.which('clang') and openssl_headers(), 'clang and OpenSSL required')
    def test_two_consoles(self):
        run = subprocess.run(
            ['sh', ROOT / 'tools/tanuki3ds/test_wireless.sh'],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True
        )
        self.assertEqual(run.returncode, 0, run.stderr)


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

    def image(self, low, magic=b'NCSD', services=('nwm::UDS',)):
        make = ctr_fixture.cartridge if magic == b'NCSD' else ctr_fixture.ncch
        self.rom.write_bytes(make(0x4000000000000 | low, services=services))

    def invite(self, age=0, friend='ab' * 32):
        self.ticket.write_text(f'rom={self.rom}\nat={time.time()-age}\nfriend={friend}\n')

    def plan(self, prepare=True):
        return emulators.tanuki_plan(self.data, self.rom, engine=self.engine, prepare=prepare)['env']

    def test_single_use_invite(self):
        for title, magic in [(0x30700, b'NCSD'), (0x7af00, b'NCCH'), (0xee000, b'NCSD')]:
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
        self.image(0x1234, services=('fs:USER',))
        self.invite()
        self.assertNotIn('RGDS_PLAY_LINK', self.plan())
        self.image(0x30700)
        (self.data / 'profile.ini').write_text('restricted=1\nwireless=0\n')
        self.invite()
        self.assertNotIn('RGDS_PLAY_LINK', self.plan())
