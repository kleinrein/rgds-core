"""The 3DS engine's cheat codes, and the database tools/tanuki3ds/build_cheats.py makes for it."""
import contextlib
import io
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
FOLDER = ROOT / 'tools/tanuki3ds'
sys.path.insert(0, str(FOLDER))
import build_cheats

GAME = '[Coins]\r\n* always 99\r\n08000000 00000063\r\n\r\n[Text]\r\ne8000000 00000005\r\n01020304 05060708\r\n'
BAD = {
    'F codes': 'F0000000 00000001',
    'DF codes': 'DF000000 00000001',
    'C codes other than C0': 'C1000000 00000001',
    'a second register': 'D3000001 00000000',
    'D0 and D2 with a value': 'D2000000 00000001',
    'a line that is no code': '8000000 00000001',
    'a patch without its lines or over 4,096 bytes': 'E8000000 00000001',
    'no code': '# nothing here',
}


def zstd_headers():
    folders = [Path('/usr/include')]
    if shutil.which('brew'):
        folders.append(Path(subprocess.check_output(['brew', '--prefix', 'zstd'], text=True).strip()) / 'include')
    return any((folder / 'zstd.h').is_file() for folder in folders)


@unittest.skipUnless(shutil.which('clang') and shutil.which('zstd') and zstd_headers(), 'clang and zstd required')
class CheatsTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.checkout = Path(temp.name) / 'list'
        (self.checkout / '3ds').mkdir(parents=True)
        (self.checkout / 'LICENSE').write_text('GNU GENERAL PUBLIC LICENSE\nVersion 3, 29 June 2007\n')
        self.output = Path(temp.name) / 'cheats.db'

    def add(self, title, text):
        (self.checkout / '3ds' / f'{title}.txt').write_bytes(text.encode())

    def build(self):
        with contextlib.redirect_stdout(io.StringIO()) as said:
            build_cheats.build(self.checkout, self.output)
        return said.getvalue()

    def test_engine_reads_what_the_tool_writes(self):
        self.add('0004000000030700', GAME)
        self.add('0004000000030600', '\ufeff[A]\n00100000 E1A00000')
        self.add('00040000000EE000', ''.join(f'[{why}]\n{line}\n' for why, line in BAD.items()))
        self.add('0004000E00030700', GAME)
        said = self.build()
        self.assertIn(f'3 titles, {3 + len(BAD)} cheats, {len(BAD)} unusable', said)
        self.assertIn('1 lists left out, not of a game: 0004000E00030700.txt', said)
        for why in BAD:
            self.assertIn(f'1 unusable: {why}\n', said)
        data = self.output.read_bytes()
        self.assertEqual(data[:8], b'RGC1' + struct.pack('<I', 3))
        titles = [struct.unpack_from('<QIII', data, 8 + 20 * i) for i in range(3)]
        self.assertEqual([hex(t[0]) for t in titles], ['0x4000000030600', '0x4000000030700', '0x40000000ee000'])
        self.assertEqual(titles[-1][1] + titles[-1][2], len(data))
        self.assertIn(build_cheats.COMMIT, (self.output.parent / 'cheats.LICENSE').read_text())
        # the reader, the code machine and the files beside it, then this database: both must count the same
        run = subprocess.run(
            ['sh', FOLDER / 'test_cheats.sh', self.output], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True
        )
        self.assertEqual(run.returncode, 0, run.stderr)
        self.assertIn('cheat codes passed', run.stdout)
        found = re.search(r'(\d+) titles, (\d+) cheats of \d+ lines, (\d+) unusable', run.stdout)
        self.assertEqual([int(n) for n in found.groups()], [3, 3 + len(BAD), len(BAD)])

    def test_refuses_another_list(self):
        self.add('0004000000030700', 'no cheat in here')
        with self.assertRaises(SystemExit):
            self.build()
        self.add('0004000000030700', GAME)
        (self.checkout / 'LICENSE').write_text('All rights reserved')
        with self.assertRaises(SystemExit):
            self.build()
        self.assertFalse(self.output.exists())


if __name__ == '__main__':
    unittest.main()
