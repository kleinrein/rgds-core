import tempfile
import unittest
from pathlib import Path

from tools.tanuki3ds.mario_route import write_route


class MarioRouteTest(unittest.TestCase):
    def test_mk7_keeps_accelerating_through_capture(self):
        with tempfile.TemporaryDirectory() as tmp:
            dest = Path(tmp) / "route"
            write_route("mk7", dest)
            peel = (dest / "peel.keys").read_text().splitlines()
            self.assertEqual(peel, [f"{i}:A:8" for i in range(600, 2700, 45)] + ["2700:A:4000"])
            self.assertEqual((dest / "tanuki.keys").read_text().splitlines()[-2:], ["2700 A", "6700 -"])

    def test_matched_nonoverlapping_inputs(self):
        for game, first_move, end in (("land", 1800, 3120), ("nsmb2", 4680, 6480), ("dkcr", 3060, 4560)):
            with self.subTest(game=game), tempfile.TemporaryDirectory() as tmp:
                dest = Path(tmp) / "route"
                write_route(game, dest)
                events = []
                last = 0
                for row in (dest / "peel.keys").read_text().splitlines():
                    tick, key, duration = row.split(":")
                    self.assertGreater(int(tick), last)
                    self.assertGreater(int(duration), 0)
                    last = int(tick) + int(duration)
                    events.extend([f"{tick} {key}", f"{last} -"])
                self.assertEqual(next(e for e in events if e.endswith(" SR")), f"{first_move} SR")
                self.assertGreater(last, end)
                self.assertEqual(events, (dest / "tanuki.keys").read_text().splitlines())
