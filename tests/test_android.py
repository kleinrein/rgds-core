"""Android on the shelf (runtime/android.py): an .apk's name, Android's refusals in words, a download that resumes, and
the launch plan and system agreeing between the runtime and rgds-run."""
import io
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest import mock
import zipfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'runtime'))
import android
import android_apk
import network
import play_options


def manifest(package, utf8, attribute='package', split=''):
    """A binary AndroidManifest.xml with just <manifest versionCode="1" package="...">."""
    words = ['versionCode', attribute, 'manifest', package] + (['split', split] if split else [])
    body, offsets = b'', []
    for word in words:
        offsets.append(len(body))
        if utf8:
            text = word.encode()
            size = bytes([len(text)]) if len(text) < 128 else bytes([0x80 | len(text) >> 8, len(text) & 255])
            body += size + size + text + b'\0'
        else:
            body += struct.pack('<H', len(word)) + word.encode('utf-16-le') + b'\0\0'
    body += b'\0' * (-len(body) % 4)
    start = 28 + 4 * len(words)
    pool = struct.pack('<HHIIIIII', 1, 28, start + len(body), len(words), 0, 0x100 if utf8 else 0, start, 0)
    pool += struct.pack('<%dI' % len(words), *offsets) + body
    none = 0xffffffff
    element = struct.pack('<IIIIHHHHHH', 0, 0, none, 2, 20, 20, 3 if split else 2, 0, 0, 0)
    element += struct.pack('<IIIHHI', none, 0, none, 8, 0x10000000 >> 16, 1)
    element += struct.pack('<IIIHHI', none, 1, 3, 8, 0x03000000 >> 16, 3)
    if split:
        element += struct.pack('<IIIHHI', none, 4, 5, 8, 0x03000000 >> 16, 5)
    element = struct.pack('<HHI', 0x102, 16, 8 + len(element)) + element
    return struct.pack('<HHI', 3, 8, 8 + len(pool) + len(element)) + pool + element


class AndroidTest(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name)

    def tearDown(self):
        self.temp.cleanup()

    def apk(self, data, name='Game.apk'):
        path = self.root / name
        with zipfile.ZipFile(path, 'w') as archive:
            archive.writestr('AndroidManifest.xml', data)
        return path

    @staticmethod
    def package(path):
        try:
            return android_apk.App(path).package
        except ValueError:
            return None

    def test_an_app_in_parts(self):
        """An archive of splits: the ones for other processors stay out, and its data is found."""
        def part(split, package='com.example.game'):
            return self.apk(manifest(package, True, split=split)).read_bytes()

        path = self.root / 'Game.xapk'
        with zipfile.ZipFile(path, 'w', zipfile.ZIP_DEFLATED) as archive:
            for name in ('', 'config.arm64_v8a', 'config.armeabi_v7a', 'config.x86', 'config.hdpi', 'levels'):
                archive.writestr((name or 'base') + '.apk', part(name))
            archive.writestr('standalones/standalone-x86.apk', part(''))
            archive.writestr('Android/obb/com.example.game/main.3.com.example.game.obb', b'data')
        app = android_apk.App(path)
        self.assertEqual(app.package, 'com.example.game')
        self.assertEqual([part.split for part in app.parts], ['', 'config.hdpi', 'levels', 'config.arm64_v8a'])
        self.assertEqual(len(app.data), 1)
        with app.open(app.parts[0]) as stream:
            self.assertEqual(stream.read(2), b'PK')
        with zipfile.ZipFile(path, 'w') as archive:
            archive.writestr('base.apk', part(''))
            archive.writestr('x.apk', part('config.x86_64'))
        with self.assertRaisesRegex(ValueError, 'processor'):
            android_apk.App(path)
        with zipfile.ZipFile(path, 'w') as archive:
            archive.writestr('part.apk', part('levels'))
        self.assertIsNone(self.package(path))

    def test_install_command(self):
        self.assertEqual(android.install_command([('rgds0.apk', 5)]), 'pm install -r -g /data/local/tmp/rgds0.apk')
        said = android.install_command([('rgds0.apk', 5), ('rgds1.apk', 7)])
        self.assertIn('pm install-write -S 7 $id rgds1.apk /data/local/tmp/rgds1.apk', said)

    def test_the_keeper_stops_a_half_started_android_and_keeps_one_with_an_app(self):
        for said, calls in (('', ['stop']), ('org.example\n', ['am force-stop org.example', 'freeze', 'stop'])):
            done = []
            ended, told = os.pipe()
            os.write(told, said.encode())
            os.close(told)
            with (
                os.fdopen(ended) as pipe,
                mock.patch.object(android.sys, 'stdin', pipe),
                mock.patch.object(android, 'stop', lambda: done.append('stop')),
                mock.patch.object(android, 'android', lambda command, timeout: done.append(command)),
                mock.patch.object(android, 'freeze', lambda on: done.append('freeze')),
                mock.patch.object(android, 'available_mb', lambda: 0),
            ):
                android.keep()
            self.assertEqual(done, calls)

    def test_near_its_limit_idle_memory_goes_to_swap(self):
        with mock.patch.object(android, 'GROUP', self.root):
            android.make_room()  # no Android: nothing happens
            (self.root / 'memory.max').write_text(f'{700 << 20}\n')
            for used, asked in ((500, False), (640, True)):
                (self.root / 'memory.reclaim').write_text('')
                (self.root / 'memory.current').write_text(f'{used << 20}\n')
                android.make_room()
                self.assertEqual((self.root / 'memory.reclaim').read_text() == '32M swappiness=200', asked)
            (self.root / 'memory.max').write_text('max\n')
            android.make_room()

    def test_open_command(self):
        """Run by a real shell, with Android's two programs replaced."""
        def said(answer, package='com.example.game'):
            for name, text in (('cmd', 'echo priority=0; echo "%s"' % answer), ('am', 'echo "Starting: Intent $*"')):
                (self.root / name).write_text('#!/bin/sh\n' + text + '\n')
                (self.root / name).chmod(0o755)
            path = f'{self.root}:{os.environ["PATH"]}'
            return subprocess.run(
                ['sh', '-c', android.open_command(package)],
                env={
                    'PATH': path
                },
                stdout=subprocess.PIPE,
                text=True,
                check=False
            ).stdout

        self.assertIn('LAUNCHER -n com.example.game/.Main', said('com.example.game/.Main'))
        self.assertIn('HOME -n a.b/.Home', said('a.b/.Home', None))
        self.assertNotIn('Starting', said('No activity found'))

    def test_a_wrong_app_is_refused_before_android_starts(self):
        view = mock.Mock()
        with mock.patch.multiple(android, View=mock.Mock(return_value=view), host_mounts=mock.DEFAULT,
                                 start=mock.DEFAULT, running=mock.Mock(return_value=False)) as made, \
                mock.patch.object(android.signal, 'signal'), mock.patch.object(android.Path, 'exists', return_value=True):
            rom = self.root / 'Game.apk'
            rom.write_bytes(b'no app')
            android.play(self.root, self.root, rom)
        made['start'].assert_not_called()
        self.assertIn('not a complete', view.say.call_args.args[1])

    def test_package_name(self):
        long = 'com.example.' + 'a' * 150
        for utf8 in (False, True):
            for name in ('com.example.game', long):
                self.assertEqual(self.package(self.apk(manifest(name, utf8))), name)

    def test_a_name_never_reaches_a_shell_unchecked(self):
        for name in ('com.a;reboot', 'com.a b', '$(id).a', 'nodots'):
            self.assertIsNone(self.package(self.apk(manifest(name, False))))

    def test_what_is_no_app(self):
        self.assertIsNone(self.package(self.apk(manifest('com.example.game', False, 'other'))))
        self.assertIsNone(self.package(self.apk(b'<manifest package="com.example"/>')))
        self.assertIsNone(self.package(self.apk(manifest('com.example.game', True)[:90])))
        self.assertIsNone(self.package(self.root / 'missing.apk'))
        (self.root / 'empty.apk').write_bytes(b'')
        self.assertIsNone(self.package(self.root / 'empty.apk'))

    def test_refusals(self):
        self.assertIn('processor', android.install_problem('Failure [INSTALL_FAILED_NO_MATCHING_ABIS: x]'))
        self.assertIn('room', android.install_problem('Failure [INSTALL_FAILED_INSUFFICIENT_STORAGE]'))
        self.assertIn('could not install', android.install_problem('Failure [SOMETHING_NEW]'))

    def test_download_goes_on_after_a_drop(self):
        whole = bytes(range(256)) * 4096
        asked = []

        class Stream:
            def __init__(self, start, end):
                self.at, self.end = start, end

            def read(self, size):
                if self.at >= self.end:
                    raise OSError('dropped')
                piece = whole[self.at:min(self.at + size, self.end)]
                self.at += len(piece)
                return piece

            def close(self):
                pass

        def opened(start):
            asked.append(start)
            return Stream(start, 600000 if start == 0 else len(whole))

        with mock.patch.multiple(android, _open_layer=opened, LAYER_SIZE=len(whole)), \
                mock.patch.object(android.time, 'sleep'):
            got = b''.join(chunk for chunk, _ in android.layer_chunks())
        self.assertEqual(got, whole)
        self.assertEqual(asked, [0, 600000])

    def test_download_gives_up_in_words(self):
        with mock.patch.object(android, '_open_layer', side_effect=OSError('no network')), \
                mock.patch.object(android.time, 'sleep'), self.assertRaises(android.Stopped) as caught:
            list(android.layer_chunks())
        self.assertIn('Wi-Fi', str(caught.exception))

    def test_a_full_card_is_said_before_anything_is_written(self):
        folder = self.root / 'android'
        with mock.patch.object(android, 'ROOT', folder), \
                mock.patch.object(android.shutil, 'disk_usage', return_value=mock.Mock(free=1 << 30)), \
                self.assertRaises(android.Stopped):
            android.get(android.Words())
        self.assertEqual(os.listdir(folder), [])

    def test_empty_disks(self):
        for name, size in (('system', android.SYSTEM_MB), ('data', android.DATA_MB)):
            disk = self.root / (name + '.ext4')
            android.make_disk(disk, size)
            with open(disk, 'rb') as stream:
                stream.seek(1024)
                block = stream.read(1024)
            blocks, = struct.unpack_from('<I', block, 4)
            self.assertEqual(struct.unpack_from('<H', block, 56)[0], 0xef53)
            self.assertEqual(blocks * (1024 << struct.unpack_from('<I', block, 24)[0]), size << 20)
            self.assertEqual(disk.stat().st_size, size << 20)

    def test_system(self):
        for name in ('roms/android/Game.apk', 'Game.APK', 'roms/nds/Game.apk', 'Game.xapk', 'Game.apks', 'Game.apkm'):
            rom = self.root / name
            self.assertEqual(play_options.system_of(rom), 'android')
            self.assertEqual(play_options.engine_for(rom), play_options.PORT_CORE)

    def test_entry(self):
        entry = ROOT / 'runtime/android_files/entry/Android.apk'
        self.assertTrue(entry.is_file())
        self.assertTrue(android.is_entry(entry))
        self.assertFalse(android.is_entry(self.root / 'Android.apk'))

    def test_the_handhelds_network(self):
        self.assertEqual(
            network.name_server('# x\nnameserver fe80::1\nnameserver 192.168.1.1 # wlan0\n'), '192.168.1.1'
        )
        self.assertIsNone(network.name_server('nameserver 127.0.0.1\nsearch lan\n'))
        head = 'Iface\tDestination\tGateway \tFlags\tRefCnt\tUse\tMetric\tMask\t\tMTU\tWindow\tIRTT\n'
        lan = 'usb0\t0000370A\t00000000\t0001\t0\t0\t0\t00FFFFFF\t0\t0\t0\n'
        far = 'eth0\t00000000\t0101A8C0\t0003\t0\t0\t20\t00000000\t0\t0\t0\n'
        near = 'wlan0\t00000000\t0144A8C0\t0003\t0\t0\t10\t00000000\t0\t0\t0\n'
        self.assertEqual(network.uplink(head + lan + far + near), 'wlan0')
        self.assertIsNone(network.uplink(head + lan))

    def test_nothing_in_android_reaches_the_handheld(self):
        """The tables as the kernel walks them: every offset lands on a rule, and what comes in by the cable is dropped."""
        for name, hooks, count, starts, ends, rules in network.tables('192.168.1.1'):
            places, at = [], 0
            while at < len(rules):
                places.append(at)
                at += struct.unpack_from('<H', rules, at + 90)[0]
            self.assertEqual((at, len(places)), (len(rules), count))
            for hook in range(5):
                if hooks >> hook & 1:
                    self.assertIn(starts[hook], places)
                    self.assertEqual(struct.unpack_from('<i', rules, ends[hook] + 112 + 32)[0], network.ACCEPT)
            if name.startswith(b'filter'):
                first = rules[starts[network.INPUT]:]
                self.assertEqual(first[16:32].rstrip(b'\0').decode(), network.CABLE)
                self.assertEqual(struct.unpack_from('<i', first, 112 + 32)[0], network.DROP)

    def test_it_follows_the_handheld_to_another_network(self):
        files = {'/etc/resolv.conf': 'nameserver 192.168.1.1\n', network.CONF.format('wlan0'): '1\n'}
        done = []
        with (
            mock.patch.object(network, 'read', lambda path: files.get(path, '')),
            mock.patch.object(network, 'uplink', lambda text: 'wlan0'),
            mock.patch.object(network, 'refresh', lambda: done.append('refresh')),
        ):
            known = network.follow()
            self.assertEqual(network.follow(known), known)
            self.assertEqual(len(done), 1)
            files[network.CONF.format('wlan0')] = '0\n'  # the driver came back after a sleep
            network.follow(known)
            files[network.CONF.format('wlan0')] = '1\n'
            files['/etc/resolv.conf'] = 'nameserver 10.0.0.1\n'
            network.follow(known)
        self.assertEqual(len(done), 3)

    def test_sound_driver(self):
        """Android's sound service is a 32-bit ARM program, and loads the driver by the name HMI."""
        driver = (ROOT / 'runtime/android_files/audio.primary.redroid.so').read_bytes()
        self.assertEqual(driver[:6], b'\x7fELF\x01\x01')
        self.assertEqual(struct.unpack_from('<HH', driver, 16), (3, 40))
        for word in (b'HMI', b'/ipc/sound.sock', b'/vendor/lib/hw/audio.primary.default.so'):
            self.assertIn(word + b'\0', driver)
        self.assertNotIn(b'__aeabi_', driver)  # the compiler's helpers are not in Android's libraries


if __name__ == '__main__':
    unittest.main()
