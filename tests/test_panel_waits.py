"""The panel tables' wait= is decimal milliseconds (docs/BOARD.md#panels-and-clocks). The driver once read it as hex, so
the Plus's wait=255 slept 597 ms, four times in every wake."""
import re, unittest
from pathlib import Path

BOARD = Path(__file__).resolve().parents[1] / 'os/buildroot/board/rgds'


class PanelWaitsTest(unittest.TestCase):
    def test_driver_reads_wait_as_decimal(self):
        source = (BOARD / 'kernel/panel-generic-dsi.c').read_text()
        bases = re.findall(r'item->wait = simple_strtoul\(val, NULL, (\d+)\)', source)
        self.assertEqual(bases, ['10'])

    def test_waits_are_decimal_and_short(self):
        for tree in (BOARD / 'dts').glob('*.dts'):
            for wait in re.findall(r'"I [^"]*\bwait=([^\s"]+)', tree.read_text()):
                with self.subTest(tree=tree.name, wait=wait):
                    self.assertRegex(wait, r'^[1-9]\d*$')
                    self.assertLessEqual(int(wait), 255)


if __name__ == '__main__':
    unittest.main()
