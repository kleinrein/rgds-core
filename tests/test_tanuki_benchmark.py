import unittest

from tools.tanuki3ds.benchmark import compare_hashes, summarize

SCALE = "spike internal scale 2\n"
META = SCALE + "rgds bridge: panels 1024x768\n"
WINDOW = """09:41:21 Tanuki3DS spike | Race | 60.00 FPS, 9.1 ms
worker: busy 7.2 present 2.3, drawn 30/30 lutmiss 0 guest 30 draws 120 empty 1 links 0 progwait 2 progs 1/1 pt 17/13/9 gap 56 flips 4/11/2 lit 1
"""


class BenchmarkTest(unittest.TestCase):
    def test_present_rate_dips_are_time_weighted_and_separate_from_draws(self):
        slow = WINDOW.replace("60.00 FPS", "30.00 FPS").replace("drawn 30", "drawn 20")
        row = summarize(META + WINDOW + slow)
        self.assertEqual(row["time_in_windows_below_30_present_pct"], 66.67)
        self.assertEqual(row["draw_hz"], 33.33)
        self.assertEqual(row["present_hz"], 22.67)
        exact = summarize(META + WINDOW.replace("pt 17/", "pt 15/"))
        self.assertEqual(exact["time_in_windows_below_30_present_pct"], 0)

    def test_fractional_windows_distinguish_average_from_sustained_rate(self):
        log = (
            "CORE_WINDOW tick=180 seconds=0.800000\nCORE_WINDOW tick=240 seconds=1.200000\n"
            "CORE_BENCH warm=120 ticks=120 seconds=2.000000 hz=60.000 scale=1.5 "
            "output=1024x768 drawn=120 busy_ms=15.0 wait_ms=4.0 layout=shared-exchange game=Race\n"
        )
        row = summarize(log)
        self.assertEqual((row["windows"], row["windows_at_60"], row["slowest_window_hz"]), (2, 1, 50))
        for bad in (
            log.replace("180", "240"), log.replace("1.200000",
                                                   "1.100000"), log.replace("drawn=120",
                                                                            "drawn=119"), log.split("\n", 1)[1]
        ):
            with self.assertRaises(ValueError):
                summarize(bad)

    def test_offscreen_is_separate_from_panel_rates(self):
        log = (
            "CORE_BENCH warm=120 ticks=840 seconds=12.632240 hz=66.497 scale=2 "
            "output=1024x768 drawn=840 busy_ms=13.458 wait_ms=5.870 game=Race 7\n"
        )
        result = summarize(log)
        self.assertEqual(result["engine"], "Tanuki offscreen")
        self.assertEqual(result["layout"], "single")
        self.assertEqual((result["start"], result["end"], result["drawn"]), (120, 960, 840))
        self.assertEqual(result["emu_hz"], 66.497)
        self.assertNotIn("flip_hz", result)
        self.assertNotIn("present_hz", result)
        for invalid in (
            log * 2, META + log, log[:60], log.replace("66.497", "90.0"), log.replace("drawn=840", "drawn=841")
        ):
            with self.assertRaises(ValueError):
                summarize(invalid)
        for options in (dict(skip=1), dict(count=2), dict(bounds=(1, 2)), dict(assume_plus=True)):
            with self.assertRaises(ValueError):
                summarize(log, **options)

    def test_dual_replay(self):
        log = META + (
            "CORE_BENCH warm=120 ticks=840 seconds=15.026028 hz=55.903 scale=2 "
            "output=1024x768 drawn=840 busy_ms=17.569 wait_ms=8.288 layout=copy game=Race\n"
        )
        for factor in ("1.25", "1.5", "1.75", "2.25", "2.5", "2.75"):
            self.assertEqual(summarize(log.replace("scale=2", "scale=" + factor))["scale"], factor)
        for invalid in (log.replace("scale=2", "scale=1.6"), "spike live scale 1.5 applied=1\n" + log):
            with self.assertRaises(ValueError):
                summarize(invalid)
        for layout in ("copy", "inline", "exchange", "shared-copy", "shared-exchange"):
            result = summarize(log.replace("copy", layout))
            self.assertEqual(result["layout"], layout)
            self.assertNotIn("present_hz", result)
        for invalid in (
            log.replace("copy", "direct"), log.replace("1024x768",
                                                       "640x480"), log.replace("copy", "single"), log + "CORE_CAPTURE"
        ):
            with self.assertRaises(ValueError):
                summarize(invalid)

    def test_hash_comparison_requires_complete_ordered_pairs(self):
        log = "".join(f"PANEL_HASH {i}{panel} {i:016x}\n" for i in range(1, 123) for panel in "tb")
        log += "CORE_CAPTURE ticks=2 drawn=2\nspike clean exit\n"
        self.assertEqual(compare_hashes(log, log), 244)
        for invalid in (
            log.replace("122b", "122t"), log.replace("121b", "120b"), log.split("\n", 1)[1],
            log.replace("drawn=2", "drawn=1"), log.replace("spike clean exit", ""), log + log
        ):
            with self.assertRaises(ValueError):
                compare_hashes(log, invalid)
        with self.assertRaisesRegex(ValueError, "121t, 1 top and 2 bottom differences across 122 ticks"):
            compare_hashes(log, log.replace("121t 0", "121t f").replace("121b 0", "121b f").replace("122b 0", "122b f"))
        with self.assertRaisesRegex(ValueError, "121t"):
            compare_hashes(log, log.replace("121t 0", "121t f"))

    def test_stacked_half_rate_requires_opt_in_and_complete_windows(self):
        windows = "".join(f"CORE_WINDOW tick={tick} seconds=1.000000\n" for tick in range(3660, 4801, 60))
        tanuki = (
            "CORE_BENCH warm=3600 ticks=1200 seconds=20.000000 hz=60.000 scale=2 "
            "output=800x960 drawn=600 busy_ms=9.0 wait_ms=6.0 layout=stacked game=sun\n"
        )
        peel = "LIBRETRO_OFFSCREEN ticks=1200 frames=1200 seconds=20.000000 hz=60.000\n"
        with self.assertRaises(ValueError):
            summarize(windows + tanuki)
        for factor in ("2", "2.25", "2.5", "2.75", "3"):
            self.assertEqual(
                summarize(windows + tanuki.replace("scale=2", "scale=" + factor), half_rate=True)["scale"], factor
            )
        for result in (tanuki, peel):
            row = summarize(windows + result, half_rate=True)
            self.assertEqual((row["windows"], row["windows_at_60"]), (20, 20))
            with self.assertRaises(ValueError):
                summarize(windows.split("\n", 1)[1] + result, half_rate=True)
        with self.assertRaises(ValueError):
            summarize(windows + tanuki.replace("drawn=600", "drawn=599"), half_rate=True)

    def test_stacked_boot_probes(self):
        tanuki = (
            "CORE_BENCH warm=3600 ticks=1200 seconds=20.000000 hz=60.000 scale=2 "
            "output=800x960 drawn=1200 busy_ms=16.0 wait_ms=7.0 layout=stacked game=Race\n"
        )
        peel = "LIBRETRO_OFFSCREEN ticks=1200 frames=1200 seconds=19.780986 hz=60.664\n"
        for log in (tanuki, peel):
            row = summarize(log)
            self.assertEqual((row["start"], row["end"], row["output"]), (3600, 4800, "800x960"))
            self.assertEqual(row["layout"], "stacked")
            self.assertNotIn("flip_hz", row)
        for invalid in (
            tanuki.replace("3600", "120"), tanuki.replace("800x960", "1024x768"),
            tanuki.replace("drawn=1200",
                           "drawn=1150"), "MESA: error:\n" + tanuki, peel.replace("frames=1200",
                                                                                  "frames=900"), peel + tanuki, peel * 2
        ):
            with self.assertRaises(ValueError):
                summarize(invalid)

    def test_elapsed_time_and_counters(self):
        # Two 30-frame windows lasting half a second and one second.
        result = summarize(META + WINDOW + WINDOW.replace("60.00", "30.00"))
        self.assertEqual(result["emu_hz"], 40)
        self.assertEqual(result["present_hz"], 22.67)
        self.assertEqual(result["held"], 18)
        self.assertEqual(result["max_gap_ms"], 56)
        self.assertEqual(result["flips_3plus"], 4)
        self.assertEqual(result["dropped"], 26)

    def test_selection(self):
        log = META + WINDOW.replace("60.00", "0.00") + WINDOW * 2
        self.assertEqual(summarize(log, skip=1, count=1)["presented"], 17)
        for skip, count in [(0, 1), (1, 3)]:
            with self.assertRaises(ValueError):
                summarize(log, skip, count)

    def test_provenance(self):
        self.assertEqual(summarize(META.replace("1024x768", "640x480") + WINDOW)["device"], "RG DS")
        self.assertEqual(summarize(META + WINDOW)["device"], "RG DS Plus")
        self.assertEqual(summarize(SCALE + WINDOW, assume_plus=True)["scale"], "2")
        with self.assertRaises(ValueError):
            summarize(META.replace("1024x768", "640x480") + WINDOW, assume_plus=True)
        for log in (SCALE + WINDOW, META + WINDOW.splitlines()[0], (META + WINDOW) * 2):
            with self.assertRaises(ValueError):
                summarize(log)

    def test_guest_tick_range(self):
        result = summarize(META + WINDOW * 4, bounds=(28, 91))
        self.assertEqual((result["start"], result["end"]), (30, 90))
        self.assertEqual(result["flip_hz"], 34)
        for bounds in ((30, 31), (0, 121), (60, 30)):
            with self.assertRaises(ValueError):
                summarize(META + WINDOW * 4, bounds=bounds)

    def test_peel_completed_flips(self):
        header = """[peel 0] Peel v1: core=core.so game=/games/Race.cci save=/save
[peel 0] DSI-2: 1024x768
[peel 0] DSI-1: 1024x768
[peel 0] geometry 800x960 max 1440x960 fps 60.000 audio 32728 Hz
"""
        segment = "[peel 1] seg 60  emu  30.0 fps  shown  50 drop  10 dupe  0 missvbl  0 flips 49  run avg 1 ms over 1/60  maincpu 10%\n"
        second = segment.replace("seg 60", "seg 120")
        result = summarize(header + segment + second, bounds=(60, 120))
        self.assertEqual(result["flip_hz"], 24.5)
        self.assertEqual(result["queued"], 50)
        crop = "[peel 1] DSI-1: buffer (80,0 640x480) -> panel (0,0 1024x768)\n"
        self.assertEqual(summarize(header + crop + segment)["device"], "RG DS Plus")
        original = header.replace("1024x768", "conn 76 crtc 72 plane 41, 640x480, reflect-y")
        self.assertEqual(summarize(original + segment)["device"], "RG DS")
        with self.assertRaises(ValueError):
            summarize(original + segment, assume_plus=True)
        with self.assertRaises(ValueError):
            summarize(header.replace("1024x768", "640x480", 1) + segment)
        self.assertEqual(result["scale"], "2")
        with self.assertRaises(ValueError):
            summarize(header + second)
        for invalid in [header.replace("DSI-2", "DSI-1"), header.replace("800x960", "800x480")]:
            with self.assertRaises(ValueError):
                summarize(invalid + segment)
