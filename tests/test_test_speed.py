"""What keeps the suite quick: split classes, previews that end when idle, and app builds that know their headers."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time
import unittest

ROOT = Path(__file__).resolve().parents[1]
BINARY = ROOT / 'build/host/rgds-launcher'
sys.path.insert(0, str(ROOT / 'tools'))
import build_apps
import importlib.util

spec = importlib.util.spec_from_file_location('suite_runner', ROOT / 'tools/test.py')
runner = importlib.util.module_from_spec(spec)
sys.modules['suite_runner'] = runner
spec.loader.exec_module(runner)


class RunnerTests(unittest.TestCase):
    def test_a_long_class_is_dealt_out_without_losing_a_test(self):
        tests = [f'test_{i}' for i in range(11)]
        units = runner.parts('m.C', 'm', tests, runner.PART_SECONDS * 4)
        self.assertEqual(len(units), 4)
        self.assertEqual(sorted(test for unit in units for test in unit.tests), sorted(tests))

    def test_a_short_class_or_one_that_may_not_be_split_stays_whole(self):
        for tests, seconds in ((['test_a', 'test_b'], 5), ([], 900)):
            unit, = runner.parts('m.C', 'm', tests, seconds)
            self.assertEqual((unit.tests, unit.label), ([], 'm.C'))


class AppInputsTests(unittest.TestCase):
    def test_only_the_headers_an_app_includes_are_noted(self):
        with tempfile.TemporaryDirectory(dir=ROOT / 'build') as folder:
            folder = Path(folder)
            (folder / 'used.hpp').write_text('#pragma once\n')
            (folder / 'other.hpp').write_text('#pragma once\n')
            (folder / 'main.cpp').write_text('#include "used.hpp"\nint main() {}\n')
            record = folder / '.app.inputs'
            command, env = build_apps.compiler('host')
            build_apps.record_inputs(record, command, env, [str((folder / 'main.cpp').relative_to(ROOT))])
            names = {path.name for path in build_apps.recorded_inputs(record)}
            self.assertLessEqual({'main.cpp', 'used.hpp'}, names)
            self.assertNotIn('other.hpp', names)
            (folder / 'used.hpp').unlink()
            self.assertIsNone(build_apps.recorded_inputs(record))  # every header counts again


@unittest.skipUnless(BINARY.exists(), 'Build host launcher first')
class UntilIdleTests(unittest.TestCase):
    def test_a_preview_ends_after_its_script_and_not_before(self):
        with tempfile.TemporaryDirectory() as folder:
            folder = Path(folder)
            (folder / 'ui.ini').write_text('schema=1\nanimations=0\nmenu_music=0\n')
            (folder / 'input').write_text('1500 key Down\n')
            began = time.monotonic()
            subprocess.run(
                [
                    str(BINARY), '--preview', '--settings', '--data',
                    str(folder), '--state',
                    str(folder / 'state'), '--input-script',
                    str(folder / 'input'), '--until-idle', '--seconds', '30'
                ],
                cwd=ROOT,
                env=dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy'),
                capture_output=True,
                check=True,
                timeout=60
            )
            spent = time.monotonic() - began
        self.assertGreaterEqual(spent, 2)  # the key at 1.5 s, then half a second of nothing
        self.assertLess(spent, 25)


if __name__ == '__main__':
    unittest.main()
