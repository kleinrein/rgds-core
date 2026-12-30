"""An image build must rebuild Mesa when its package changes (tools/own_os_build.py mesa_needs_rebuild): Buildroot keeps
a built package, so a new driver patch or compiler profile would otherwise be left out of the image without a word."""
import shutil, sys, tempfile, types, unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
import own_os_build


class Stop(Exception):
    pass


class MesaRebuildTest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.package = Path(folder.name) / 'package'
        self.home = Path(folder.name) / 'home'
        self.out = self.home / 'own-os/output/rgds-os'
        shutil.copytree(own_os_build.MESA, self.package)
        self.out.mkdir(parents=True)
        (self.out / '.config').write_text('')
        (self.home / 'own-os/buildroot').mkdir()
        (self.home / 'own-os/buildroot/Makefile').write_text('')

    def recipe(self):
        return own_os_build.mesa_recipe(self.package)

    def test_every_input_changes_the_recipe(self):
        patch = next(self.package.glob('0008-*.patch'))
        profile = next(self.package.glob('pgo/profile-*.tar.gz'))
        for path in (patch, profile, self.package / 'mesa3d-panfrost.mk', self.package / 'mesa3d-panfrost.hash'):
            before, content = self.recipe(), path.read_bytes()
            path.write_bytes(content + b'x')
            self.assertNotEqual(self.recipe(), before, path.name)
            path.write_bytes(content)
            self.assertEqual(self.recipe(), before)

    def test_adding_removing_or_renaming_a_patch_changes_the_recipe(self):
        seen = {self.recipe()}
        added = self.package / '9999-new.patch'
        added.write_text('new')
        seen.add(self.recipe())
        added.rename(self.package / '0000-new.patch')
        seen.add(self.recipe())
        (self.package / '0000-new.patch').unlink()
        next(self.package.glob('0009-*.patch')).unlink()
        seen.add(self.recipe())
        self.assertEqual(len(seen), 4)

    def test_tests_and_notes_do_not_change_the_recipe(self):
        before = self.recipe()
        (self.package / 'tests/README.md').write_text('other')
        (self.package / 'pgo/README.md').write_text('other')
        self.assertEqual(self.recipe(), before)

    def build(self, fail=None):
        """Run native() up to its final make and return the make targets it asked for."""
        targets = []

        def run(*args, **kwargs):
            command = [str(a) for a in args]
            if command[0] != 'make':
                return
            wanted = [a for a in command[3:] if not a.startswith('-j')]
            targets.extend(wanted)
            record = own_os_build.mesa_record(self.out)
            if 'mesa3d-panfrost-dirclean' in wanted:
                shutil.rmtree(record.parent, ignore_errors=True)
            if 'mesa3d-panfrost' in wanted:
                if fail == 'mesa':
                    raise Stop
                record.parent.mkdir(parents=True)
            if not wanted:  # the image itself
                raise Stop

        args = types.SimpleNamespace(slot_only=True, reconfigure=False, targets=[], jobs=2)
        real = Path.exists
        with mock.patch.multiple(
            own_os_build,
            run=run,
            kernel_config_drift=lambda out: [],
            kernel_sources_changed=lambda out: False,
            scummvm_needs_rebuild=lambda out: False
        ), mock.patch.object(own_os_build.sys, 'platform', 'linux'), mock.patch.object(
            own_os_build.platform, 'machine', return_value='aarch64'
        ), mock.patch.object(own_os_build.shutil, 'which', return_value='/bin/true'
                             ), mock.patch.object(own_os_build.Path, 'home', return_value=self.home), mock.patch.object(
                                 own_os_build.Path, 'exists',
                                 lambda path: str(path) == '/usr/include/ncurses.h' or real(path)
                             ):
            self.assertRaises(Stop, own_os_build.native, args)
        return [target for target in targets if target.startswith('mesa3d-panfrost')]

    def test_a_mesa_with_no_record_is_built_again_once(self):
        both = ['mesa3d-panfrost-dirclean', 'mesa3d-panfrost']
        self.assertEqual(self.build(), both)
        self.assertEqual(self.build(), [])  # the image build after it failed, and Mesa is still kept
        own_os_build.mesa_record(self.out).write_text('another recipe\n')
        self.assertEqual(self.build(), both)

    def test_a_failed_mesa_build_is_not_recorded(self):
        self.build(fail='mesa')
        self.assertFalse(own_os_build.mesa_record(self.out).exists())
        self.assertIn('mesa3d-panfrost', self.build())


if __name__ == '__main__':
    unittest.main()
