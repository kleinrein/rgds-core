"""The PS2 engine (ARMSX2) in the OS image: tools/armsx2/stage_engine.py stages it with its source and without console
files, and tools/own_os_build.py ships exactly that or stops."""
import hashlib
import io
import json
from pathlib import Path
import sys
import tarfile
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / 'tools'), str(ROOT / 'tools/armsx2')]
import own_os_build  # noqa: E402
import stage_engine  # noqa: E402

CORE = b'\x7fELF rgds-30f990c113-pgo\0'


class Ps2EngineStageTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.folder, self.upstream = self.root / 'engine', self.root / 'up'
        self.target = self.root / 'out/armsx2'
        self.profile = self.root / 'ps2.profdata'
        self.profile.write_bytes(b'recording')
        bios = b'open bios'
        for name, data in {
            'core.so': b'adapter',
            'armsx2_libretro.so': CORE,
            'libzstd.so.1': b'zstd',
            'system/armsx2-libretro.ini': b'ini',
            'system/bios/OpenPS2BIOS-0.8.bin': bios,
            'system/bios/OpenPS2BIOS-0.8.nvm': b'defaults',
            'system/bios/SCPH-70004.bin': b'a console dump',
            'system/resources/GameIndex.yaml': b'games',
            'system/resources/arcade/NM00007.conquestcard.gzip': b'card',
            'system/cheats/other.pnach': b'mine',
            'trace.so': b'a test build',
        }.items():
            self.write(self.folder / name, data)
        for name in (
            'COPYING.GPLv3', 'pcsx2-libretro/Main.cpp', 'pcsx2/R5900.cpp', 'bin/docs/ThirdPartyLicenses.html',
            'tests/ctest/core/StubHost.cpp'
        ):
            self.write(self.upstream / name, b'upstream')
        digest = patch.object(stage_engine, 'BIOS_SHA256', hashlib.sha256(bios).hexdigest())
        digest.start()
        self.addCleanup(digest.stop)

    def write(self, path, data):
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)

    def stage(self):
        return stage_engine.stage(self.folder, self.upstream, self.profile, self.target)

    def test_only_what_may_ship_is_staged(self):
        files, left = self.stage()
        self.assertEqual(
            sorted(left), [
                'system/bios/SCPH-70004.bin', 'system/cheats/other.pnach',
                'system/resources/arcade/NM00007.conquestcard.gzip', 'trace.so'
            ]
        )
        for name in ('core.so', 'libzstd.so.1', 'licenses/COPYING.GPLv3', 'licenses/OpenPS2BIOS', 'source.tar.gz'):
            self.assertIn(name, files)
        cheat = (self.target / 'system/cheats/SLUS-20552_248E6126.pnach').read_text()
        self.assertIn('patch=1,EE,20248800,extended,3C033ECD', cheat)

    def test_the_source_archive_can_rebuild_the_core(self):
        self.stage()
        first = (self.target / 'source.tar.gz').read_bytes()
        with tarfile.open(fileobj=io.BytesIO(first)) as tar:
            names = tar.getnames()
            with tarfile.open(fileobj=tar.extractfile('upstream.tar.gz')) as tree:
                self.assertIn('armsx2/pcsx2-libretro/Main.cpp', tree.getnames())
        self.assertIn('ps2.profdata', names)
        recipe = (ROOT / 'os/device-bench/ps2_arm_build.sh').read_text()
        self.assertIn('$here/upstream.tar.gz', recipe)
        for source in (ROOT / 'os/device-bench').glob('ps2_arm_*.patch'):
            self.assertIn('recipe/' + source.name, names)
        self.stage()
        self.assertEqual((self.target / 'source.tar.gz').read_bytes(), first)

    def test_a_source_tree_with_a_part_missing_stops_the_staging(self):
        (self.upstream / 'tests/ctest/core/StubHost.cpp').unlink()
        with self.assertRaisesRegex(SystemExit, 'not a whole ARMSX2 source tree'):
            self.stage()

    def test_the_known_games_programs_are_staged(self):
        files, _ = self.stage()
        lists = list(stage_engine.PROGRAMS.glob('*.txt'))
        self.assertTrue(lists)
        for source in lists:
            self.assertIn('system/resources/gl_programs/' + source.name, files)
            layout, *programs = source.read_text().splitlines()
            self.assertRegex(layout, r'^\S+$')
            for line in programs:
                self.assertRegex(line, r'^[0-9a-f]+ [0-9a-f]+ [0-9a-f]+$')

    def test_wrong_parts_stop_the_staging(self):
        self.write(self.upstream / 'pcsx2/R5900.cpp', b'#ifdef RGDS_EVENT_PHASE')
        with self.assertRaisesRegex(SystemExit, 'patches in it'):
            self.stage()
        self.write(self.folder / 'armsx2_libretro.so', b'\x7fELF nightly')
        with self.assertRaisesRegex(SystemExit, 'not the tuned build'):
            self.stage()
        self.write(self.folder / 'system/bios/OpenPS2BIOS-0.8.bin', b'something else')
        with self.assertRaisesRegex(SystemExit, 'not the OpenPS2BIOS'):
            self.stage()

    def test_the_image_gets_the_recorded_engine_and_the_release_its_source(self):
        self.stage()
        out, app = self.root / 'stage', self.root / 'stage/app'
        app.mkdir(parents=True)
        with patch.object(own_os_build, 'ARMSX2', self.root / 'none'):
            with self.assertRaisesRegex(SystemExit, 'No PS2 engine staged'):
                own_os_build.stage_ps2(out, False)
            own_os_build.stage_ps2(out, True)  # --no-ps2
        self.assertFalse((out / 'engines').exists())
        with patch.object(own_os_build, 'ARMSX2', self.target), \
                patch.object(own_os_build, 'SOURCES', self.root / 'sources'):
            own_os_build.stage_ps2(out, False)
            moved = own_os_build.move_sources(app, out / 'engines')
            self.assertEqual(list(moved), ['engines/armsx2/source.tar.gz'])
            self.assertFalse((out / 'engines/armsx2/source.tar.gz').exists())
            self.assertTrue((out / 'engines/armsx2/core.so').is_file())
            self.assertTrue((self.root / 'sources/engines/armsx2/source.tar.gz').is_file())
            self.assertIn('engines/armsx2/source.tar.gz', (app / 'SOURCES.md').read_text())
            (self.target / 'core.so').write_bytes(b'changed')
            with self.assertRaisesRegex(SystemExit, 'does not match'):
                own_os_build.stage_ps2(out, False)

    def test_the_runner_looks_where_the_image_puts_it(self):
        self.assertIn('"/usr/share/rgds/engines/armsx2"', (ROOT / 'src/runtime/ps2_engine.hpp').read_text())
        self.assertIn("target/usr/share/rgds/engines/armsx2'", (ROOT / 'tools/own_os_build.py').read_text())


if __name__ == '__main__':
    unittest.main()
