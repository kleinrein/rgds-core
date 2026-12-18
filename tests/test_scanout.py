import unittest

from tools.tanuki3ds.compare_scanout import measure


class ScanoutTest(unittest.TestCase):
    def test_repeat_and_return(self):
        lines = ['R 1 0 0 1']
        for i, value in enumerate([1, 1, 2, 1, 1]):
            lines += [f'H {i} {value:016x} 3', 'G 2 1', f'F {i} {i * 0.25} {i}']
        result = measure(lines, 0, 4)
        self.assertEqual((result['flips'], result['distinct'], result['changes']), (4, 2, 2))
        self.assertEqual(result['max_change_gap_ms'], 250)
        self.assertEqual(result['repeat_pct'], 50)
        self.assertEqual(measure(lines, 0, 1)['change_hz'], 0)
        self.assertEqual(measure(lines, 1, 4)['changes'], 2)

    def test_fail_closed(self):
        records = ['H 1 0000000000000001 3', 'F 1 1 1', 'H 2 0000000000000002 4', 'F 2 2 2']
        for bad in [
            records[:-1], records[1:], records + ['FAIL 4'], records[:-1] + ['F 2 2 3'], records[:-1] + ['F 2 1 2'],
            records[:-1] + ['F 2 inf 2']
        ]:
            with self.assertRaises(ValueError):
                measure(bad, 1, 2)
        with self.assertRaises(ValueError):
            measure(records, 1, 4)
