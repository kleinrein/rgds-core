"""Updates, extra content and mods in the 3DS engine: rgds-content.patch, against games the test makes itself.

TANUKI_BASE_CHECKOUT is an engine checkout from just before that patch (build/ctr/base when it is there). The patches
that build-tanuki.sh applies from there on go on a copy of it, so what is tested is what ships. TANUKI_CONTENT_CHECKOUT
tests the working source of a checkout instead. With neither the engine is NOT tested: run it before a release. tools/tanuki3ds/test_content_states.sh does the
same for save points with whole engines, on Linux.
"""
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
PATCH = ROOT / 'tools/tanuki3ds/rgds-content.patch'


def checkout(name, folder):
    path = Path(os.environ.get(name) or ROOT / 'build/ctr' / folder)
    return path if (path / 'src/3ds.c').is_file() else None


ENGINE = Path(os.environ['TANUKI_CONTENT_CHECKOUT']) if 'TANUKI_CONTENT_CHECKOUT' in os.environ else None
BASE = checkout('TANUKI_BASE_CHECKOUT', 'base')


def shipped(folder):
    """The engine's source as build-tanuki.sh leaves it, from BASE."""
    shutil.copytree(BASE / 'src', folder / 'src')
    for name in ('rgds_ext.h', 'rgds_ext_stubs.c'):  # stood in for the parts while they were written apart
        (folder / 'src' / name).unlink(missing_ok=True)
    line = next(l for l in (ROOT / 'tools/tanuki3ds/build-tanuki.sh').read_text().splitlines() if '  git apply ' in l)
    names = re.findall(r'/(rgds-[a-z0-9]+\.patch)', line)
    for name in names[names.index(PATCH.name):]:
        subprocess.run(['patch', '-s', '-p1', '-F0', '-i', PATCH.parent / name], cwd=folder, check=True)
    return folder


class ContentTest(unittest.TestCase):
    @unittest.skipUnless(shutil.which('clang') and (ENGINE or BASE), 'clang and an engine checkout required')
    def test_engine(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        run = subprocess.run(
            ['sh', ROOT / 'tools/tanuki3ds/test_content.sh', ENGINE or shipped(Path(temp.name))] +
            ([BASE] if BASE else []),
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            errors='replace'
        )
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        self.assertRegex(run.stdout, r'\d+ checks, \d+ broken files')
        self.assertIn("the runtime's content file is understood", run.stdout)
        if BASE:
            self.assertEqual(run.stdout.count('answers as before'), 3)

    def test_patch_form(self):
        text = PATCH.read_text()
        self.assertNotRegex(text, r'(?m)^(---|\+\+\+) \S+[ \t]')  # no timestamps
        for name in re.findall(r'(?m)^(?:---|\+\+\+) (\S+)', text):
            self.assertRegex(name, r'^([ab]/src/|/dev/null$)')

    @unittest.skipUnless(BASE and shutil.which('patch'), 'a checkout from before the patch required')
    def test_patch_applies(self):
        with tempfile.TemporaryDirectory() as temp:
            shutil.copytree(BASE / 'src', Path(temp) / 'src')
            run = subprocess.run(
                ['patch', '-p1', '-F0', '-i', PATCH],
                cwd=temp,
                stdout=subprocess.PIPE,
                stderr=subprocess.STDOUT,
                text=True
            )
            self.assertEqual(run.returncode, 0, run.stdout)
            self.assertNotIn('offset', run.stdout)


if __name__ == '__main__':
    unittest.main()
