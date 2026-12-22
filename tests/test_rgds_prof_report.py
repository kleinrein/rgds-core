import importlib.util
from pathlib import Path
import struct
import tempfile
import unittest

path = Path(__file__).resolve().parents[1] / 'os/device-bench/rgds_prof_report.py'
spec = importlib.util.spec_from_file_location('rgds_prof_report', path)
report = importlib.util.module_from_spec(spec)
spec.loader.exec_module(report)


class ProfileTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.folder = Path(temp.name)
        self.prefix = str(self.folder / 'perf')
        self.origin = self.folder / 'perf.origin'
        self.origin.write_text('26875.353082106\n')

    def test_elf64_text_load_bias(self):
        # File mapping starts on a page before the actual executable segment.
        path = self.folder / 'core.so'
        path.write_bytes(b'\x7fELF\x02\x01' + bytes(10) +
                         struct.pack('<HHIQQQIHHHHHH', 3, 183, 1, 0, 64, 0, 0, 64, 56, 1, 0, 0, 0) +
                         struct.pack('<IIQQQQQQ', 1, 5, 0x92b040, 0x93b040, 0, 0xe118a0, 0xe118a0, 65536))
        segments = report.load_segments(path)
        self.assertEqual(report.symbol_address(segments, 0x92b03f), 0x92b03f)
        self.assertEqual(report.symbol_address(segments, 0x92b040), 0x93b040)
        self.assertEqual(report.symbol_address(segments, 0x9feed0), 0xa0eed0)
        self.assertEqual(report.symbol_address(segments, 0x173c8e0), 0x173c8e0)

    def test_elf32_text_non_pie(self):
        path = self.folder / 'runner'
        path.write_bytes(b'\x7fELF\x01\x01' + bytes(10) +
                         struct.pack('<HHIIIIIHHHHHH', 2, 40, 1, 0, 52, 0, 0, 52, 32, 1, 0, 0, 0) +
                         struct.pack('<IIIIIIII', 1, 0, 0x10000, 0, 0x800, 0x800, 5, 4096))
        self.assertEqual(report.symbol_address(report.load_segments(path), 0x100), 0x10100)

    def test_jit_reuse_and_cross_page(self):
        (self.folder / 'perf.jit').write_text(
            '26875.355082106 1ffc 20 EE_old\n26875.357082106 1ffc 20 EE_new\n')
        blocks = report.TimedBlocks(self.prefix)
        self.assertIsNone(blocks.lookup(0x2000, 1))
        self.assertIsNone(blocks.lookup(0x2000, 2))
        self.assertEqual(blocks.lookup(0x2000, 3), 'EE_old')
        self.assertIsNone(blocks.lookup(0x2000, 4))
        self.assertEqual(blocks.lookup(0x1ffc, 5), 'EE_new')
        self.assertIsNone(blocks.lookup(0x201c, 5))

    def test_group_guest_pcs_by_engine(self):
        groups = report.jit_groups({
            '[jit]: EE_000000AB': 5, '[jit]: EE_000000ab': 3,
            '[jit]: VU0_000000AB': 4, '[jit]: VU0StartFunc': 7,
            '[jit]: EE Dispatcher': 6, '[jit]: EE_bad': 2, 'lib: EE_000000AB': 8,
        })
        self.assertEqual(groups, {'EE': {171: 8}, 'VU0': {171: 4}})

    def test_phase_window_and_thread(self):
        marks = self.folder / 'perf.phases'
        samples = self.folder / 'perf.samples'
        marks.write_text('999 2 0\n1000 2 5\n1001 3 5\n1002 2 0\n2000 2 6\n')
        samples.write_text('999 2 f a\n1000 2 f a\n1001 3 f a\n1002 2 f a\n2000 2 f a\n')
        args = (self.prefix, {'2': 'CPU Thread', '3': 'GS'}, 1, 2)
        self.assertEqual(report.event_counts(*args), {5: 1, 0: 1})
        for bad in ('999 2 1\n', '998 2 1\n', marks.read_text().replace('2 5', '2 9'),
                    marks.read_text().replace('2 5', '2 0')):
            marks.write_text(bad)
            with self.assertRaises(ValueError):
                report.event_counts(*args)

    def test_exact_gameplay_window(self):
        log = self.folder / 'front.log'
        log.write_text('armtime 420 26902.715862619 120512\narmtime 1080 26924.714375004 649024\n')
        self.assertEqual(report.route_window(self.origin, log), (27.362780513, 49.361292898))
        log.write_text(log.read_text() * 2)
        with self.assertRaises(ValueError):
            report.route_window(self.origin, log)
