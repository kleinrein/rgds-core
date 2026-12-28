"""The Switch engine (Eden) in the OS image: tools/eden/stage_engine.py stages it with its source and nothing private,
tools/own_os_build.py ships exactly that or stops, and the menu finds it."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tarfile
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / 'tools')]
import importlib.util  # noqa: E402
import own_os_build  # noqa: E402

# by path: tools/armsx2 has a stage_engine.py too
spec = importlib.util.spec_from_file_location('eden_stage_engine', ROOT / 'tools/eden/stage_engine.py')
stage_engine = importlib.util.module_from_spec(spec)
spec.loader.exec_module(stage_engine)


class SwitchEngineStageTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.work, self.target = Path(temp.name) / 'work', Path(temp.name) / 'out/eden'
        self.program = b'\x7fELF ' + str(Path.home()).encode() + b'/work/a.cpp\0rest'
        for name, data in {
            'engine/eden-panels': self.program,
            'engine/lib/libvulkan.so.1': b'loader',
            'engine/lib/libzstd.so.1': b'zstd',
            'engine/prod.keys': b'mine',
            'engine/Game.nsp': b'mine',
            'src/LICENSE.txt': b'GPL',
            'src/LICENSES/MIT.txt': b'MIT',
            'src/main.cpp': b'code',
            'src/.gitignore': b'.cache\nprivate\n',
            'src/private': b'mine',
            'src/.cache/cpm/sdl3/1/LICENSE.txt': b'zlib terms',
            'src/.cache/cpm/sdl3/1/sdl.c': b'sdl',
            'src/.cache/cpm/sdl3/1/.git/config': b'mine',
        }.items():
            path = self.work / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
        git = ['git', '-C', str(self.work / 'src'), '-c', 'user.name=t', '-c', 'user.email=t@localhost']
        subprocess.run([*git, 'init', '-q'], check=True)
        subprocess.run([*git, 'add', '.'], check=True)
        subprocess.run([*git, 'commit', '-qm', 'x'], check=True)
        stage_engine.stage(self.work, self.target)

    def test_only_the_engine_its_licences_and_its_whole_source(self):
        names = {p.relative_to(self.target).as_posix() for p in self.target.rglob('*') if p.is_file()}
        self.assertEqual(
            names, {
                'eden-panels', 'run.sh', 'base.ini', 'panfrost.json', 'lib/libvulkan.so.1', 'lib/libzstd.so.1',
                'licenses/LICENSE.txt', 'licenses/MIT.txt', 'licenses/NOTICE', 'source.tar.gz', 'engine.json'
            }
        )
        self.assertIn('zlib terms', (self.target / 'licenses/NOTICE').read_text())
        with tarfile.open(self.target / 'source.tar.gz') as tar:
            inside = set(tar.getnames())
            self.assertEqual({(i.uname, i.uid) for i in tar.getmembers()}, {('', 0)})
        self.assertLessEqual({'README', 'eden/main.cpp', 'eden/.cache/cpm/sdl3/1/sdl.c', 'recipe/build.sh'}, inside)
        self.assertFalse([n for n in inside if '/.git/' in n or 'private' in n])

    def test_the_program_does_not_name_the_builder(self):
        data = (self.target / 'eden-panels').read_bytes()
        self.assertNotIn(str(Path.home()).encode(), data)
        self.assertEqual(len(data), len(self.program))

    def test_the_image_takes_exactly_that_or_stops(self):
        out = self.work / 'stage'
        with patch.object(own_os_build, 'EDEN', self.target):
            own_os_build.stage_switch(out, True)  # --no-switch
            self.assertFalse(out.exists())
            own_os_build.stage_switch(out, False)
            self.assertTrue(os.access(out / 'engines/eden/eden-panels', os.X_OK))
            record = self.target / 'engine.json'
            files = json.loads(record.read_text())['files']
            record.write_text(json.dumps(dict(files={**files, 'prod.keys': files['run.sh']})))
            (self.target / 'prod.keys').write_bytes((self.target / 'run.sh').read_bytes())
            with self.assertRaisesRegex(SystemExit, 'Keys, firmware'): own_os_build.stage_switch(out, False)
            record.write_text(json.dumps(dict(files=files)))
            (self.target / 'eden-panels').write_bytes(b'another')
            with self.assertRaisesRegex(SystemExit, 'does not match'): own_os_build.stage_switch(out, False)

    def test_the_menu_and_the_runner_look_in_the_image(self):
        for name in ('src/runtime/plan_impl.hpp', 'runtime/switch_game.py', 'os/buildroot/rootfs/usr/libexec/rgds/session'):
            self.assertIn('/usr/share/rgds/engines/eden', (ROOT / name).read_text(), name)


if __name__ == '__main__':
    unittest.main()
