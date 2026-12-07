"""Apps (docs/APPS.md): app.ini checks, zip installs, covers, removal and the launch plan, and the Apps shelf listing
them."""
import json
import os
import shutil
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest import mock
import zipfile

ROOT = Path(__file__).resolve().parents[1]
BINARY = ROOT / 'build/host/rgds-launcher'
sys.path.insert(0, str(ROOT / 'runtime'))
import apps
from fields import read_fields, write_fields
from library import game_key
import play_options
import portmaster


def make_app(folder, **fields):
    folder.mkdir(parents=True, exist_ok=True)
    values = dict(schema='1', name='Hello', exec='hello.sh')
    values.update(fields)
    (folder / 'app.ini').write_text(''.join('%s=%s\n' % item for item in values.items() if item[1] is not None))
    (folder / 'hello.sh').write_text('#!/bin/bash\necho hello\n')
    return folder


class AppsTest(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name)
        self.apps = self.root / 'apps'
        self.data = self.root / 'userdata'

    def tearDown(self):
        self.temp.cleanup()

    def test_check_accepts_a_minimal_app_and_names_each_problem(self):
        self.assertEqual(apps.check(make_app(self.apps / 'hello')), [])
        problems = apps.check(make_app(self.apps / 'bad', exec='../escape.sh', arch='x86', colour='red', gl='vulkan'))
        self.assertTrue(any('exec=../escape.sh' in p for p in problems))
        self.assertTrue(any('arch=' in p for p in problems))
        self.assertTrue(any('colour=' in p for p in problems))
        self.assertTrue(any('gl=' in p for p in problems))
        self.assertIn('exec= is missing', ' '.join(apps.check(make_app(self.apps / 'none', exec=None))))
        self.assertIn('There is no app.ini', apps.check(self.apps / 'missing')[0])

    def test_only_blockers_stop_a_launch_and_a_bom_or_spaces_are_read_like_the_launcher_does(self):
        folder = make_app(self.apps / 'My App', screenshot='shot.png', icon='missing.png')
        self.assertTrue(any('screenshot=' in p for p in apps.check(folder)))
        self.assertEqual(apps.blockers(folder), [])
        (folder / 'app.ini').write_text('\ufeffschema = 1\nname = Hello World \nexec = hello.sh\n', encoding='utf-8')
        self.assertEqual(apps.check(folder), [p for p in apps.check(folder) if 'folder name' in p])
        self.assertEqual(apps.manifest(folder)['name'], 'Hello World')
        with mock.patch('linux_platform.rgds_os', return_value=True), \
                mock.patch.object(portmaster, 'panel_size', return_value=(640, 480)):
            plan = apps.launch_plan(ROOT, self.data, folder / 'app.ini', {})
        self.assertEqual(plan['port'], 'Hello World')
        self.assertEqual(plan['env']['RGDS_APP_DATA'], str(self.data / 'apps/My App'))

    def test_a_failed_swap_keeps_the_old_copy_and_a_cut_short_install_is_put_back(self):
        manifest = 'exec=hello.sh\n'
        apps.install(self.zip('a.zip', {'hello/app.ini': manifest, 'hello/hello.sh': 'echo 1\n'}), self.apps)
        real = Path.rename

        def failing(path, target):
            if path.name.startswith('.install-'): raise OSError('card removed')
            return real(path, target)

        with mock.patch.object(Path, 'rename', failing), self.assertRaises(OSError):
            apps.install(self.zip('b.zip', {'hello/app.ini': manifest, 'hello/hello.sh': 'echo 2\n'}), self.apps)
        self.assertEqual((self.apps / 'hello/hello.sh').read_text(), 'echo 1\n')
        self.assertEqual(sorted(p.name for p in self.apps.iterdir()), ['hello'])
        # Power lost between the renames: only the hidden previous copy is there.
        (self.apps / 'hello').rename(self.apps / '.old-my-hello-4242')
        (self.apps / '.install-other-17').mkdir()
        self.assertEqual(apps.recover(self.apps), ['my-hello'])
        self.assertEqual(sorted(p.name for p in self.apps.iterdir()), ['my-hello'])

    def test_only_an_icon_is_cropped_for_the_cover(self):
        cover = make_app(self.apps / 'cover')
        (cover / 'cover.png').write_bytes(b'png')
        icon = make_app(self.apps / 'icon')
        (icon / 'icon.png').write_bytes(b'png')
        with mock.patch.object(portmaster, 'icon_bmp', return_value=True) as cropped, \
                mock.patch('scraper.image_to_bmp') as whole:
            self.assertEqual(apps.artwork(self.data, self.apps), 2)
        self.assertEqual([call.args[0].name for call in cropped.call_args_list], ['icon.png'])
        self.assertEqual(whole.call_count, 1)

    def test_check_refuses_a_newer_core_and_a_program_that_cannot_run(self):
        app = self.root / 'core'
        app.mkdir()
        (app / 'VERSION').write_text('0.9.1\n')
        self.assertEqual(apps.check(make_app(self.apps / 'old', min_core='0.9.0'), app), [])
        self.assertIn('Needs RG DS Core 1.2', apps.check(make_app(self.apps / 'new', min_core='1.2'), app)[0])
        folder = make_app(self.apps / 'binary', exec='hello')
        (folder / 'hello').write_bytes(b'\x7fELF')
        self.assertIn('not executable', apps.check(folder)[0])
        (folder / 'hello').chmod(0o755)
        self.assertEqual(apps.check(folder), [])

    def zip(self, name, files):
        path = self.root / name
        with zipfile.ZipFile(path, 'w') as archive:
            for member, text in files.items():
                archive.writestr(member, text)
        return path

    def test_install_takes_a_folder_zip_or_a_flat_zip_and_replaces_an_older_copy(self):
        manifest = 'name=Hello\nexec=hello.sh\n'
        self.assertEqual(
            apps.install(self.zip('a.zip', {
                'hello/app.ini': manifest,
                'hello/hello.sh': 'echo 1\n'
            }), self.apps), 'hello'
        )
        self.assertTrue(os.access(self.apps / 'hello/hello.sh', os.X_OK))
        self.assertEqual(
            apps.install(self.zip('flat.zip', {
                'app.ini': manifest,
                'hello.sh': 'echo 2\n'
            }), self.apps), 'flat'
        )
        (self.apps / 'hello/leftover').write_text('old')
        apps.install(self.zip('b.zip', {'hello/app.ini': manifest, 'hello/hello.sh': 'echo 3\n'}), self.apps)
        self.assertEqual((self.apps / 'hello/hello.sh').read_text(), 'echo 3\n')
        self.assertFalse((self.apps / 'hello/leftover').exists())
        self.assertEqual(sorted(p.name for p in self.apps.iterdir()), ['flat', 'hello'])

    def test_install_refuses_escaping_paths_and_zips_without_a_manifest_and_keeps_the_old_copy(self):
        apps.install(self.zip('a.zip', {'hello/app.ini': 'exec=hello.sh\n', 'hello/hello.sh': 'echo 1\n'}), self.apps)
        for files in (
            {
                '../evil/app.ini': 'exec=x.sh\n'
            }, {
                'hello/readme.txt': 'no manifest'
            }, {
                'hello/app.ini': 'exec=missing.sh\n'
            }
        ):
            with self.subTest(files=files), self.assertRaises(ValueError):
                apps.install(self.zip('hello.zip', files), self.apps)
        self.assertEqual((self.apps / 'hello/hello.sh').read_text(), 'echo 1\n')
        self.assertEqual(sorted(p.name for p in self.apps.iterdir()), ['hello'])

    def test_pending_zips_install_once_and_a_failure_says_why(self):
        self.apps.mkdir()
        good = self.zip('apps/good.zip', {'good/app.ini': 'exec=run.sh\n', 'good/run.sh': 'true\n'})
        self.zip('apps/broken.zip', {'readme.txt': 'nothing'})
        self.assertEqual(apps.install_pending(self.apps), ['good'])
        self.assertFalse(good.exists())
        self.assertTrue((self.apps / '.installed/good.zip').is_file())
        self.assertIn('Not installed', (self.apps / 'broken.zip.txt').read_text())
        self.assertEqual([a['id'] for a in apps.installed(self.apps)], ['good'])

    def test_launch_plan_runs_the_script_in_its_folder_with_its_own_data_folder(self):
        folder = make_app(self.apps / 'hello', args='--fullscreen "two words"')
        (folder / 'lib').mkdir()
        with mock.patch('linux_platform.rgds_os', return_value=True), \
                mock.patch.object(portmaster, 'panel_size', return_value=(640, 480)):
            plan = apps.launch_plan(ROOT, self.data, folder / 'app.ini', {'WAYLAND_DISPLAY': 'w'})
        self.assertEqual(plan['command'], ['bash', str(folder / 'hello.sh'), '--fullscreen', 'two words'])
        self.assertEqual(plan['cwd'], str(folder))
        self.assertEqual(plan['port'], 'Hello')
        env = plan['env']
        self.assertEqual(env['HOME'], str(self.data / 'apps/hello'))
        self.assertTrue((self.data / 'apps/hello/config').is_dir())
        self.assertEqual(env['SDL_VIDEODRIVER'], 'kmsdrm')
        self.assertNotIn('WAYLAND_DISPLAY', env)
        self.assertEqual(env['RGDS_PANEL_WIDTH'], '640')
        self.assertTrue(env['LD_LIBRARY_PATH'].startswith(str(folder / 'lib')))
        self.assertEqual(env['SDL_GAMECONTROLLERCONFIG'], portmaster.RGDS_OS_PAD)

    def test_profiles_that_shared_app_data_each_keep_a_copy_once(self):
        folder = make_app(self.apps / 'hello')
        shared = self.data / 'apps/hello'
        (shared / 'cache').mkdir(parents=True)
        (shared / 'book.txt').write_text('made by the kid before profiles had their own')
        (shared / 'cache/big.bin').write_text('a cache')
        kid, own_copy = self.data / 'profiles/p2', self.data / 'profiles/p3/apps/hello'
        kid.mkdir(parents=True)
        own_copy.mkdir(parents=True)
        (own_copy / 'mine.txt').write_text('already its own')
        (self.data / 'profiles/active').write_text('owner\n')
        with mock.patch('linux_platform.rgds_os', return_value=True), \
                mock.patch.object(portmaster, 'panel_size', return_value=(640, 480)):
            apps.launch_plan(ROOT, self.data, folder / 'app.ini', {})
            self.assertEqual((kid / 'apps/hello/book.txt').read_text(), 'made by the kid before profiles had their own')
            self.assertFalse((kid / 'apps/hello/cache').exists())
            self.assertEqual(sorted(p.name for p in own_copy.iterdir()), ['mine.txt'])  # never overwritten
            self.assertTrue((self.data / 'apps' / apps.SPLIT_MARKER).is_file())
            self.assertEqual([p.name for p in (kid / 'apps').iterdir()], ['hello'])  # no temporary folder left
            # Once only: what the owner writes later, and a profile made later, get nothing of the owner's.
            (shared / 'diary.txt').write_text('private')
            later = self.data / 'profiles/p4'
            later.mkdir()
            (self.data / 'profiles/active').write_text('p4\n')
            env = apps.launch_plan(ROOT, self.data, folder / 'app.ini', {})['env']
            self.assertEqual(sorted(p.name for p in Path(env['RGDS_APP_DATA']).iterdir()), ['cache', 'config', 'share'])
            self.assertFalse((kid / 'apps/hello/diary.txt').exists())

    def test_a_copy_that_fails_never_stops_the_app_and_is_tried_again(self):
        folder = make_app(self.apps / 'hello')
        shared = self.data / 'apps/hello'
        shared.mkdir(parents=True)
        (shared / 'book.txt').write_text('notes')
        kid = self.data / 'profiles/p2'
        kid.mkdir(parents=True)
        (self.data / 'profiles/active').write_text('owner\n')
        real_copy = shutil.copyfile

        def full_card(src, dst, *args, **kwargs):
            raise OSError(28, 'No space left on device')

        with mock.patch('linux_platform.rgds_os', return_value=True), \
                mock.patch.object(portmaster, 'panel_size', return_value=(640, 480)):
            with mock.patch('shutil.copyfile', full_card):
                apps.launch_plan(ROOT, self.data, folder / 'app.ini', {})  # starts all the same
            self.assertFalse((self.data / 'apps' / apps.SPLIT_MARKER).exists())
            self.assertEqual(list((kid / 'apps').iterdir()), [])  # no half copy left
            self.assertIs(shutil.copyfile, real_copy)
            apps.launch_plan(ROOT, self.data, folder / 'app.ini', {})
            self.assertEqual((kid / 'apps/hello/book.txt').read_text(), 'notes')
            self.assertTrue((self.data / 'apps' / apps.SPLIT_MARKER).is_file())

    def test_a_kid_profile_gets_no_copy_of_the_owners_app_data(self):
        folder = make_app(self.apps / 'hello')
        shared = self.data / 'apps/hello'
        shared.mkdir(parents=True)
        (shared / 'diary.txt').write_text('the owner\'s')
        kid = self.data / 'profiles/p2'
        kid.mkdir(parents=True)
        (kid / 'profile.ini').write_text('name=Kid\nrestricted=1\n')
        other = self.data / 'profiles/p3'
        other.mkdir(parents=True)
        (self.data / 'profiles/active').write_text('owner\n')
        with mock.patch('linux_platform.rgds_os', return_value=True), \
                mock.patch.object(portmaster, 'panel_size', return_value=(640, 480)):
            apps.launch_plan(ROOT, self.data, folder / 'app.ini', {})
        self.assertFalse((kid / 'apps/hello').exists())
        self.assertEqual((other / 'apps/hello/diary.txt').read_text(), 'the owner\'s')
        self.assertTrue((self.data / 'apps' / apps.SPLIT_MARKER).is_file())

    def test_each_profile_has_its_own_app_data_and_look(self):
        folder = make_app(self.apps / 'hello')
        child = self.data / 'profiles/p2'
        child.mkdir(parents=True)
        (self.data / 'profiles/index.ini').write_text('[p2]\nname=Kid\n')
        (self.data / 'profiles/active').write_text('p2\n')
        with mock.patch('linux_platform.rgds_os', return_value=True), \
                mock.patch.object(portmaster, 'panel_size', return_value=(640, 480)):
            env = apps.launch_plan(ROOT, self.data, folder / 'app.ini', {})['env']
            self.assertEqual(env['RGDS_APP_DATA'], str(child / 'apps/hello'))
            self.assertEqual(env['HOME'], str(child / 'apps/hello'))
            self.assertEqual(env['RGDS_PLAYER_DATA'], str(child))
            self.assertEqual(env['RGDS_DATA'], str(self.data))  # device settings stay the device's
            self.assertFalse((self.data / 'apps/hello').exists())  # nothing written into the owner's
            # The owner: the same folders as before profiles existed.
            (self.data / 'profiles/active').write_text('owner\n')
            env = apps.launch_plan(ROOT, self.data, folder / 'app.ini', {})['env']
            self.assertEqual(env['RGDS_APP_DATA'], str(self.data / 'apps/hello'))
            self.assertEqual(env['RGDS_PLAYER_DATA'], str(self.data))
            # Unclear which profile is playing: the app does not start rather than write into someone else's.
            (self.data / 'profiles/active').unlink()
            with self.assertRaises(Exception):
                apps.launch_plan(ROOT, self.data, folder / 'app.ini', {})
        # Forgetting the data on uninstall forgets every profile's.
        apps.remove('hello', self.apps, self.data, keep_data=False)
        self.assertFalse((child / 'apps/hello').exists())
        self.assertFalse((self.data / 'apps/hello').exists())

    def test_portmaster_launch_plan_hands_apps_over_without_portmaster_installed(self):
        folder = make_app(self.apps / 'hello')
        with mock.patch('linux_platform.rgds_os', return_value=True), \
                mock.patch.object(portmaster, 'panel_size', return_value=(640, 480)):
            plan = portmaster.launch_plan(
                ROOT, self.data, folder / 'app.ini', {}, folders=portmaster.Folders(self.root / 'pm')
            )
        self.assertEqual(plan['port'], 'Hello')
        with self.assertRaises(ValueError):
            apps.launch_plan(ROOT, self.data, make_app(self.apps / 'arm', arch='armhf') / 'app.ini', {})

    def test_new_keys_are_advice_only(self):
        good = make_app(self.apps / 'good', rating='PEGI 12', category='watch-listen', screens='top', network='1')
        self.assertEqual(apps.check(good), [])
        self.assertEqual(apps.check(make_app(self.apps / 'esrb', rating='ESRB E')), [])
        bad = make_app(self.apps / 'bad', rating='PEGI 99', category='games', screens='left', network='yes')
        advice = apps.check(bad)
        for key in ('rating=', 'category=', 'screens=', 'network='):
            self.assertTrue(any(key in p for p in advice), key)
        self.assertEqual(apps.blockers(bad), [])
        # Both screens is a real choice now (RG DS OS leases both panels): nothing to advise.
        self.assertEqual(apps.check(make_app(self.apps / 'both', screens='both')), [])

    def test_artwork_writes_the_rating_and_keeps_other_info(self):
        folder = make_app(self.apps / 'rated', rating='PEGI 7')
        item = self.data / 'library' / game_key((folder / 'app.ini').resolve())
        item.mkdir(parents=True)
        write_fields(item / 'info.ini', {'publisher': 'Someone', 'rating': 'PEGI 3'})
        make_app(self.apps / 'unrated')
        apps.artwork(self.data, self.apps)
        self.assertEqual(read_fields(item / 'info.ini'), {'publisher': 'Someone', 'rating': 'PEGI 7'})
        unrated = self.data / 'library' / game_key((self.apps / 'unrated/app.ini').resolve())
        self.assertFalse((unrated / 'info.ini').exists())
        before = (item / 'info.ini').stat().st_mtime_ns
        apps.artwork(self.data, self.apps)
        self.assertEqual((item / 'info.ini').stat().st_mtime_ns, before)

    def test_remove_keeps_or_forgets_data_and_refuses_a_bad_id(self):
        for keep in (True, False):
            with self.subTest(keep=keep):
                folder = make_app(self.apps / 'hello')
                item = self.data / 'library' / game_key((folder / 'app.ini').resolve())
                item.mkdir(parents=True, exist_ok=True)
                (item / 'stats.ini').write_text('seconds=5\n')
                own = apps.data_folder(self.data, 'hello')
                own.mkdir(parents=True, exist_ok=True)
                self.assertEqual(apps.remove('hello', self.apps, self.data, keep_data=keep), 'hello')
                self.assertEqual(list(self.apps.iterdir()), [])
                self.assertEqual(own.is_dir(), keep)
                self.assertEqual(item.is_dir(), keep)
        for bad in ('../userdata', '.hidden', '', 'missing'):
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                apps.remove(bad, self.apps, self.data)
        # A remove cut short between its rename and its delete: the next start finishes it.
        (self.apps / '.removing-gone').mkdir()
        self.assertEqual(apps.install_pending(self.apps), [])
        self.assertEqual(list(self.apps.iterdir()), [])

    def test_remove_from_the_command_line(self):
        make_app(self.apps / 'hello')
        result = subprocess.run(
            [
                sys.executable,
                str(ROOT / 'runtime/apps.py'), 'remove', 'hello', '--root',
                str(self.apps), '--data',
                str(self.data), '--forget-data'
            ],
            capture_output=True,
            text=True,
            timeout=30
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout.strip(), 'Removed hello, and its data')
        self.assertFalse((self.apps / 'hello').exists())

    def test_an_app_ini_is_the_apps_system_run_by_the_port_core(self):
        folder = make_app(self.apps / 'hello')
        for rom in (folder / 'app.ini', folder / 'APP.INI', self.root / 'roms/scummvm/x/app.ini'):
            with self.subTest(rom=rom):
                self.assertEqual(play_options.system_of(rom), 'apps')
                self.assertEqual(play_options.engine_for(rom), play_options.PORT_CORE)
        self.assertEqual(play_options.system_of(folder / 'hello.sh'), 'ports')
        self.assertEqual(play_options.engine_for(folder / 'hello.sh'), play_options.PORT_CORE)

    @unittest.skipUnless(BINARY.is_file(), 'build the host launcher first')
    def test_apps_shelf_lists_apps_by_their_name(self):
        make_app(self.apps / 'hello', name='Hello World')
        make_app(self.apps / '.hidden')
        (self.apps / 'loose').mkdir()
        (self.apps / 'install.sh').write_text('#!/bin/bash\n')
        spaced = make_app(self.apps / 'spaced')
        (spaced / 'app.ini').write_text('\ufeffname = Spaced Out \nexec=hello.sh\n', encoding='utf-8')
        (self.data / 'ui.ini').parent.mkdir(parents=True)
        (self.data / 'ui.ini').write_text('schema=1\nhome_layout=carousel\nbackground=plain\nshow_systems=1\n')
        (self.root / 'nds').mkdir()
        # ports=<apps folder> is what older session scripts pass: the launcher reads it as the apps folder.
        for system in ('ports', 'apps'):
            with self.subTest(system=system):
                report = self.data / ('report-%s.json' % system)
                result = subprocess.run(
                    [
                        str(BINARY), '--preview', '--data',
                        str(self.data), '--rom-dir',
                        str(self.root / 'nds'), '--system-dir', system + '=' + str(self.apps), '--seconds', '2',
                        '--cache-report',
                        str(report)
                    ],
                    cwd=ROOT,
                    env=dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy'),
                    capture_output=True,
                    text=True,
                    timeout=30
                )
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                listed = json.loads(report.read_text())
                self.assertEqual(listed['app_titles'], ['Hello World', 'Spaced Out'])
                self.assertEqual(listed['port_titles'], [])


class IncludedAppsTest(unittest.TestCase):
    """Apps that come with the system (included=1): zips in the release's apps-included/, installed at the start
    when missing or older (apps.install_included), never brought back once the owner removed one."""
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.release = self.root / 'release'
        self.apps = self.root / 'apps'
        self.data = self.root / 'userdata'
        (self.release / apps.INCLUDED).mkdir(parents=True)

    def bundle(self, app_id, version, text='echo 1\n'):
        path = self.release / apps.INCLUDED / (app_id + '.zip')
        with zipfile.ZipFile(path, 'w') as archive:
            archive.writestr(app_id + '/app.ini', 'name=%s\nexec=run.sh\nversion=%s\nincluded=1\n' % (app_id, version))
            archive.writestr(app_id + '/run.sh', text)
        return path

    def test_missing_apps_are_installed_and_newer_ones_replace_older(self):
        self.bundle('snake', '1.0.0')
        self.bundle('other', '2.0')
        self.assertEqual(apps.install_included(self.release, self.apps), ['other', 'snake'])
        self.assertEqual(apps.manifest(self.apps / 'snake')['version'], '1.0.0')
        # The same zips at the next start: nothing to do.
        self.assertEqual(apps.install_included(self.release, self.apps), [])
        # A system update ships a newer Snake: it replaces the older copy, and its data folder is not touched.
        own = apps.data_folder(self.data, 'snake')
        own.mkdir(parents=True)
        (own / 'state.ini').write_text('best=42\n')
        self.bundle('snake', '1.1.0', 'echo 2\n')
        self.assertEqual(apps.install_included(self.release, self.apps), ['snake'])
        self.assertEqual((self.apps / 'snake/run.sh').read_text(), 'echo 2\n')
        self.assertEqual((own / 'state.ini').read_text(), 'best=42\n')

    def test_a_newer_copy_from_the_store_is_kept(self):
        self.bundle('snake', '1.0.0')
        make_app(self.apps / 'snake', exec='hello.sh', version='1.2.0', included='1')
        self.assertEqual(apps.install_included(self.release, self.apps), [])
        self.assertEqual(apps.manifest(self.apps / 'snake')['version'], '1.2.0')

    def test_an_app_the_owner_removed_stays_removed_until_installed_again(self):
        self.bundle('snake', '1.0.0')
        apps.install_included(self.release, self.apps)
        apps.remove('snake', self.apps, self.data)
        self.assertEqual(apps.removed_included(self.apps), {'snake'})
        self.assertEqual(apps.install_included(self.release, self.apps), [])
        self.assertFalse((self.apps / 'snake').exists())
        # Not even when a newer one ships.
        self.bundle('snake', '9.0')
        self.assertEqual(apps.install_included(self.release, self.apps), [])
        # Installed again from the Store (the same install a Store download goes through): the mark goes.
        apps.install(self.release / apps.INCLUDED / 'snake.zip', self.apps)
        self.assertEqual(apps.removed_included(self.apps), set())
        self.assertFalse((self.apps / apps.REMOVED_INCLUDED).exists())

    def test_removing_an_app_that_is_not_included_leaves_no_mark(self):
        make_app(self.apps / 'hello')
        apps.remove('hello', self.apps, self.data)
        self.assertEqual(apps.removed_included(self.apps), set())

    def test_a_broken_zip_is_reported_and_the_others_still_install(self):
        (self.release / apps.INCLUDED / 'broken.zip').write_bytes(b'not a zip')
        self.bundle('snake', '1.0.0')
        self.assertEqual(apps.install_included(self.release, self.apps), ['snake'])

    def test_no_included_folder_is_nothing_to_do(self):
        self.assertEqual(apps.install_included(self.root / 'elsewhere', self.apps), [])
        self.assertEqual(apps.check(make_app(self.root / 'x' / 'hello', included='1')), [])
        self.assertIn('included= should be 0 or 1.', apps.check(make_app(self.root / 'y' / 'hello', included='yes')))

    def test_the_boot_artwork_step_installs_them_before_waiting_zips(self):
        self.bundle('snake', '1.0.0')
        with mock.patch.object(apps, 'root', return_value=self.apps), \
                mock.patch.object(portmaster, 'artwork', return_value=0), \
                mock.patch.object(portmaster, 'notes'), \
                mock.patch.object(sys, 'argv', ['portmaster.py', 'artwork', '--app', str(self.release), '--data',
                                                str(self.data)]):
            self.assertEqual(portmaster.main(), 0)
        self.assertTrue((self.apps / 'snake/app.ini').is_file())


if __name__ == '__main__':
    unittest.main()
