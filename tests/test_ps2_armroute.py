import importlib.util
import subprocess
import tempfile
import unittest
from pathlib import Path


def benchmark(name):
    source = Path(__file__).resolve().parents[1] / "os" / "device-bench" / (name + ".py")
    spec = importlib.util.spec_from_file_location(name, source)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


route = benchmark("ps2_armroute")
pbo = benchmark("ps2_arm_pbo")
ee = benchmark("ps2_ee_samples")


class VicePaceTest(unittest.TestCase):
    def patch(self, vblanks, *draw):
        script = Path(__file__).resolve().parents[1] / "os/device-bench/ps2_vice_pace.sh"
        with tempfile.TemporaryDirectory() as tmp:
            done = subprocess.run(["sh", str(script), vblanks, tmp, *draw], capture_output=True, text=True)
            made = Path(tmp) / "SLUS-20552_248E6126.pnach"
            return done.returncode, made.read_text().split() if made.exists() else None

    def test_limiter_uses_v1_and_keeps_the_loop_target(self):
        for vblanks in ("2", "3", "4"):
            code, lines = self.patch(vblanks)
            self.assertEqual(code, 0)
            self.assertEqual(lines[0], "patch=1,EE,20277B8C,extended,2843000" + vblanks)
            self.assertEqual(lines[1], "patch=1,EE,20277B9C,extended,1460FFFA")
            # Only a 66.7 ms picture needs the longer simulation step.
            self.assertEqual(len(lines), 4 if vblanks == "4" else 2)

    def test_rejects_other_targets_without_writing(self):
        for vblanks in ("1", "5", "x"):
            self.assertEqual(self.patch(vblanks), (2, None))

    def test_draw_distance_replaces_only_the_camera_scale(self):
        code, lines = self.patch("3", "80")
        self.assertEqual(code, 0)
        self.assertEqual(lines[2:], ["patch=1,EE,20248800,extended,3C033F4D", "patch=1,EE,20248804,extended,44830800"])
        self.assertEqual(self.patch("3", "game"), self.patch("3"))
        self.assertEqual(self.patch("3", "0"), (2, None))


class ArmRouteTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.folder = Path(tmp.name)
        self.front = self.folder / "front.log"
        self.log = [
            "play: core: Game changed: Grand Theft Auto - Vice City (serial SLUS-20552, CRC 248E6126)",
            "rgds-play: sound queue 0 bytes, game 48000 Hz, peak 0, device 1",
            "armstate load 360 ok",
        ]
        # 60 callbacks every 2 seconds in the alley, then every 4 seconds.
        # Each window produces one second of stereo sound.
        for i in range(13):
            seconds = 2 * min(i, 6) + 4 * max(i - 6, 0)
            self.log.append(f"armtime {360 + i * 60} {seconds} {48000 * i}")
        self.log.append("rgds-play: quit: RGDS_PLAY_QUIT_AT")
        self.front.write_text("\n".join(self.log))

    def test_excludes_settling_and_weights_windows_by_elapsed_time(self):
        data = route.measure(self.folder)
        self.assertEqual(data[420, 720], (10, 5))
        self.assertEqual(data[720, 1080], (24, 6))
        self.assertEqual(data[420, 1080], (34, 11))

    def test_rejects_unverified_or_incomplete_replays(self):
        for old, new in (
            ("248E6126", "00000000"),
            ("48000 Hz", "44100 Hz"),
            ("360 ok", "360 failed"),
            ("armtime 720", "missing 720"),
            ("armtime 720 12", "armtime 720 nan"),
            ("armtime 720 12", "armtime 720 10"),
            ("armtime 720 12 288000", "armtime 720 12 240000"),
            ("RGDS_PLAY_QUIT_AT", "early shutdown"),
        ):
            with self.subTest(change=new):
                self.front.write_text("\n".join(self.log).replace(old, new))
                with self.assertRaises(ValueError):
                    route.measure(self.folder)

    def test_other_disc_and_pal_timing_require_explicit_selection(self):
        import contextlib
        import io

        disc = ("SLES-12345", "ABCDEF01")
        self.log[0] = "Game changed: fixture (serial SLES-12345, CRC ABCDEF01)"
        for i, line in enumerate(self.log):
            if line.startswith("armtime "):
                row = line.split()
                row[-1] = str(int(row[-1]) * 6 // 5)
                self.log[i] = " ".join(row)
        self.front.write_text("\n".join(self.log))
        with self.assertRaisesRegex(ValueError, "expected disc"):
            route.measure(self.folder)
        with self.assertRaisesRegex(ValueError, "expected disc"):
            route.measure(self.folder, disc=(disc[0], "ABCDEF02"))
        errors = io.StringIO()
        with contextlib.redirect_stderr(errors), contextlib.redirect_stdout(io.StringIO()):
            route.analyze(self.folder, disc=disc, field_rate=50)
            self.assertEqual(errors.getvalue(), "")
            route.analyze(self.folder, disc=disc)
        self.assertIn("got 13.20s", errors.getvalue())

    def test_short_route_warns_even_with_normal_exit(self):
        import contextlib
        import io

        errors = io.StringIO()
        with contextlib.redirect_stderr(errors), contextlib.redirect_stdout(io.StringIO()):
            route.analyze(self.folder)
            self.assertEqual(errors.getvalue(), "")
            self.front.write_text("\n".join(self.log).replace("576000", "552000"))
            route.analyze(self.folder)
        self.assertIn("420-1080 expected about 11.01s of audio, got 10.50s", errors.getvalue())

    def test_presents_count_batches_repeats_and_panels_independently(self):
        self.assertEqual(list(route.presents(self.folder, 420, 1080)), [])
        self.front.write_text(
            "\n".join(
                f"armpresent {panel} {frame} {count} {t}.0 {t}.1"
                for t, (frame, count) in enumerate([(419, 7), (421, 9), (423, 11), (423, 11), (424, 12), (426, 14)])
                for panel in (0, 1)
            )
        )
        for panel, row in enumerate(route.presents(self.folder, 420, 425)):
            self.assertEqual(row[:3], (panel, 421, 424))
            self.assertAlmostEqual(row[3], 3)
            self.assertEqual(row[4:], (3, 3, 2))
        self.assertEqual(len(list(route.presents(self.folder, 420, 425))), 2)
        with self.front.open("a") as f:
            f.write("\narmpresent 0 427 13 6.0 6.1\n")
        with self.assertRaisesRegex(ValueError, "backwards"):
            list(route.presents(self.folder, 420, 425))

    def test_suppressed_swaps_must_repeat_the_previous_picture(self):
        self.front.write_text(
            "armpresent 0 420 210 1.0 1.1\n"
            "armrepeat 0 421 210 1.2 1.3\n"
            "armpresent 0 422 211 1.4 1.5\n"
        )
        self.assertEqual(list(route.presents(self.folder, 420, 422))[0][4:], (1, 1, 1))
        with self.front.open("a") as f:
            f.write("armrepeat 0 423 212 1.6 1.7\n")
        with self.assertRaisesRegex(ValueError, "skipped unpresented video"):
            list(route.presents(self.folder, 420, 423))

    def test_event_trials_require_the_threaded_control(self):
        for options in (
            dict(event_gap=3840), dict(omit_reply_stats=True), dict(iop4=True, event_gap=3840, min_slice=2048),
            dict(iop4=True, event_gap=3840, omit_reply_stats=True)
        ):
            with self.assertRaisesRegex(ValueError, "requires"):
                pbo.make_trial(b"", **options)

    def test_dispatch_preserves_aliases_zero_and_repeats(self):
        prefix = self.folder / "perf"
        prefix.with_suffix(".threads").write_text("1 CPU Thread\n2 IOP\n")
        prefix.with_suffix(".dispatch").write_text(
            "2000 1 00000000\n2001 1 a0010000\n2002 2 00000008\n"
            "2003 1 a0010000\n3000 1 00000004\n"
        )
        self.assertEqual(list(ee.dispatch_addresses(prefix, 2, 3)), [0, 0xa0010000, 0xa0010000])

    def test_ee_deadlines_filter_by_thread_and_window(self):
        prefix = self.folder / "perf"
        prefix.with_suffix(".threads").write_text("1 CPU Thread\n2 GS\n")
        prefix.with_suffix(".events").write_text("2000 1 10 3082\n2001 1 3082 3100\n2002 2 0 8\n3000 1 3100 3200\n")
        self.assertEqual(ee.event_intervals(prefix, 2, 3), {3072: 1, 18: 1})

    def test_fast_forward_markers_are_optional_and_separate(self):
        self.front.write_text("armiop 420 2 3 4 5 6 7\narmiop 720 3 5 7 9 11 13\n")
        self.assertIsNone(route.iop_delta(self.folder, 420, 720, fast_forward=True))
        with self.front.open("a") as f:
            f.write("armff 420 9 2 3\narmff 720 11 2 4\n")
        self.assertEqual(route.iop_delta(self.folder, 420, 720, fast_forward=True), (2, 0, 1))
        self.assertEqual(route.iop_delta(self.folder, 420, 720), (1, 2, 3, 4, 5, 6))

    def test_iop_delta_detects_intermediate_reset(self):
        self.assertIsNone(route.iop_delta(self.folder, 420, 720))
        self.front.write_text("armiop 420 2 3 4 5 6 7\narmiop 720 3 5 7 9 11 13\n")
        self.assertEqual(route.iop_delta(self.folder, 420, 720), (1, 2, 3, 4, 5, 6))
        with self.front.open("a") as f:
            f.write("armiop 480 1 3 4 5 6 7\n")
        with self.assertRaisesRegex(ValueError, "reset"):
            route.iop_delta(self.folder, 420, 720)

    def test_thread_delta_uses_kernel_tick_rate_and_stable_tid(self):
        self.assertEqual(route.thread_seconds(self.folder, 420, 720), {})
        lines = [
            "armhz 250", "armcpu 360 9 0 CPU Thread", "armcpu 420 9 100 CPU Thread", "armcpu 420 12 15 GS",
            "armcpu 720 9 2100 CPU Thread", "armcpu 720 12 640 GS"
        ]
        self.front.write_text("\n".join(lines))
        self.assertEqual(route.thread_seconds(self.folder, 420, 720), {"CPU Thread": 8, "GS": 2.5})
        for last in ("armcpu 720 13 640 GS", "armcpu 720 12 5 GS", ""):
            self.front.write_text("\n".join(lines[:-1] + [last]))
            with self.assertRaises(ValueError):
                route.thread_seconds(self.folder, 420, 720)

    def test_video_gaps_exclude_repeats_and_crossing_endpoints(self):
        self.front.write_text(
            "\n".join(
                f"armpresent 0 {step} {count} {i}.0 {i}.1"
                for i, (step, count) in enumerate([(419, 7), (420, 8), (421, 8), (422, 9), (424, 11), (426, 12)])
            )
        )
        gaps = {}
        list(route.presents(self.folder, 420, 424, video_gaps=gaps))
        self.assertEqual([(a, b, round(ms)) for a, b, ms in gaps[0]], [(420, 422, 2000), (422, 424, 1000)])

    def test_worker_scheduling_tracks_masks_and_checks_continuity(self):
        self.assertEqual(route.scheduling(self.folder, 420, 540), {})
        rows = [
            "armsched 420 77 8 3 5 CPU Thread", "armsched 480 77 15 4 7 CPU Thread", "armsched 540 77 8 5 9 CPU Thread"
        ]
        self.front.write_text("\n".join(rows))
        self.assertEqual(route.scheduling(self.folder, 420, 540), {"CPU Thread": ({8, 15}, 2, 4)})
        for middle in ("", rows[1].replace("77", "78"), rows[1].replace("4 7", "2 7")):
            self.front.write_text("\n".join((rows[0], middle, rows[2])))
            with self.assertRaisesRegex(ValueError, "scheduling"):
                route.scheduling(self.folder, 420, 540)

    def test_memory_samples_filter_boot_exit_and_incomplete_rows(self):
        self.assertEqual(route.memory_samples(self.folder, 420, 1080), [])
        (self.folder /
         "memory.log").write_text("1.9 1 2 3 4 5\n2.1 320000 310000 290000 180000 0\n"
                                  "3.0 123 456\n36.1 1 2 3 4 5\n")
        self.assertEqual(route.memory_samples(self.folder, 420, 1080), [(320000, 310000, 290000, 180000, 0)])

    def test_cpu_samples_exclude_boot_shutdown_and_incomplete_readings(self):
        self.assertEqual(route.cpu_samples(self.folder, 420, 1080), [])
        (self.folder / "counters.log").write_text(
            "1.90 0.00\n1416000\n50000\n2.00 0.00\n1992000\n53000\n"
            "drm-client-id: 12\n35.99 0.00\n1800000\n68000\n"
            "36.01 0.00\n1608000\n65000\n38.00 0.00\n1608000\n"
        )
        self.assertEqual(route.cpu_samples(self.folder, 420, 1080), [(1992000, 53000), (1800000, 68000)])

    def test_iop_requires_active_worker_during_route(self):
        with self.assertRaisesRegex(ValueError, "IOP worker inactive"):
            route.measure(self.folder, require_iop=True)
        self.log.insert(1, "play: core: IOP thread: started in Threaded mode.")
        self.front.write_text("\n".join(self.log))
        route.measure(self.folder, require_iop=True)
        self.log.insert(-3, "play: core: IOP thread: stopped.")
        self.front.write_text("\n".join(self.log))
        with self.assertRaisesRegex(ValueError, "IOP worker inactive"):
            route.measure(self.folder, require_iop=True)

    def test_fails_on_crash_after_last_marker(self):
        (self.folder / "session.log").write_text("exit=139\n")
        with self.assertRaises(ValueError):
            route.measure(self.folder)

    def test_menu_interval_excludes_pause_and_resume(self):
        original = self.log[:3] + self.log[3:12]
        # Resume at 900 and then take three seconds per 60 callbacks.
        original.extend(f"armtime {900 + i * 60} {100 + i * 3} {48000 * (i + 50)}" for i in range(13))
        self.front.write_text("\n".join(original + self.log[-1:]))
        data = route.measure(self.folder, display_menu=True)
        self.assertEqual(data[960, 1620], (33, 11))
        self.assertEqual(data[960, 1260], (15, 5))

    def test_instruction_samples_require_expected_mapping_thread_and_window(self):
        prefix = self.folder / "perf"
        prefix.with_suffix(".threads").write_text("20 CPU Thread\n30 IOP\n")
        prefix.with_suffix(".ee").write_text(
            "999 20 111d006e4 b8a94a7d f1000bbf\n"
            "1000 20 111d006e4 b8a94a7d f1000bbf\n"
            "1100 30 115d00048 f9400231 d61f0220\n"
            "2000 20 111d006ec 9a9fa7fd b400013d\n"
        )
        prefix.with_suffix(".maps").write_text("111d00000-117d00000 rwxp 00000000 00:00 0\n")
        self.assertEqual(ee.read_samples(prefix, 1, 2), [(0x111d006e4, 0xb8a94a7d, 0xf1000bbf)])
        prefix.with_suffix(".maps").write_text("")
        with self.assertRaisesRegex(ValueError, "mapping"):
            ee.read_samples(prefix, 1, 2)

    def test_pbo_trial_rejects_other_builds_even_with_matching_constants(self):
        with self.assertRaises(ValueError):
            pbo.make_trial(bytes.fromhex("801d9152 0100a152 fbe5ff97"))
