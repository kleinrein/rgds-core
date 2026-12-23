"""tools/tanuki3ds/state-diff.py on made-up states, plain ones and ones made with an update or mod."""
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest

TOOL = Path(__file__).resolve().parents[1] / 'tools/tanuki3ds/state-diff.py'


@unittest.skipUnless(shutil.which('zstd'), 'zstd required')
class StateDiffTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)

    def state(self, name, memory=b'memory', content=b''):
        chunks = b''.join(
            tag + struct.pack('<Q', len(data)) + data for tag, data in ((b'CPU ', b'cpu'), (b'FCRM', memory))
        )
        packed = subprocess.run(['zstd', '-qc'], input=chunks, capture_output=True, check=True).stdout
        trailer = content + struct.pack('<I', len(content)) + b'T3DSCONT' if content else b''
        (self.root / name).write_bytes(bytes(20) + packed + trailer)
        return self.root / name

    def diff(self, *states):
        run = subprocess.run([sys.executable, TOOL, *states], capture_output=True, text=True)
        self.assertEqual(run.stderr, '')
        return run.returncode, sorted(run.stdout.splitlines())

    def test_plain_states(self):
        first = self.state('a')
        same = ['CPU : same (3 bytes)', 'FCRM: same (6 bytes)']
        self.assertEqual(self.diff(first, self.state('b')), (0, same))
        code, lines = self.diff(first, self.state('c', memory=b'memorx'))
        self.assertEqual((code, lines[1]), (1, 'FCRM: differs, 6 and 6 bytes, first at 5'))

    def test_states_with_content_compare_its_text_too(self):
        first = self.state('a', content=b'rgds-content\t1\n')
        code, lines = self.diff(first, self.state('b', content=b'rgds-content\t1\n'))
        self.assertEqual((code, len(lines), lines[2]), (0, 3, 'content file: same (15 bytes)'))
        self.assertEqual(self.diff(first, self.state('c', content=b'rgds-content\t2\n'))[0], 1)
        self.assertEqual(self.diff(first, self.state('d'))[0], 1)


if __name__ == '__main__':
    unittest.main()
