#!/usr/bin/env python3
"""Android on RG DS OS (docs/ANDROID_PLAN.md): a real Android in a container beside RG DS Core, started from its shelf.

  android.py play --app APP --data DATA ROM   what rgds-run starts for an .apk, or for the shelf's own Android entry
  android.py stop                             stop Android and give its memory back (before any other game)
  android.py get                              only download and unpack it, saying how far it is

Android itself is not in the image: the first start offers to download it to /data/android. src/android/view.c draws both
panels and reads the touch screen; android_files/container.py holds Android's fences.
"""
import argparse
import ctypes
import gzip
import hashlib
import json
import os
from pathlib import Path
import re
import select
import shutil
import signal
import subprocess
import sys
import threading
import time
import urllib.error
import urllib.request
import zipfile

sys.dont_write_bytecode = True
sys.path[:0] = [str(Path(__file__).resolve().parent), str(Path(__file__).resolve().parent / 'android_files')]

import android_apk  # noqa: E402
import container  # noqa: E402
import network  # noqa: E402

HERE = Path(__file__).resolve().parent / 'android_files'
RUN = Path('/run/android')
GROUP = RUN / 'cg/android'
ROOT = Path(os.environ.get('RGDS_ANDROID_ROOT') or '/data/android')
MEMORY_MB = 700  # of the RG DS Plus's 1 GB; the RG DS has three
SPARE_MB = 90  # Android's idle memory goes to swap when less than this is left below its limit
LEAST_FREE_MB = 160  # below this, a kept Android makes way
KEEP_SECONDS = 300  # a closed game leaves Android frozen this long, so the next one starts at once
KEEP_SECONDS_ROOMY = 1800  # on the RG DS
IMAGE = 'redroid/redroid'  # Android 12 for arm64, this very build
LAYER = 'sha256:fe7545716e4357822cac8ae9cb8b4db5c59c71dd4f04d83d5545b587ac78a4e1'
LAYER_SIZE = 729131906
SYSTEM_MB, DATA_MB = 1900, 2048
NEEDS_MB = SYSTEM_MB + DATA_MB + 200

SETTLED = '6\n'  # raise it when the settings change


class Stopped(Exception):
    """What went wrong, in words for the screen."""


# ---- an app's file


def install_problem(answer):
    """Android's reason for refusing an .apk, in words."""
    for reason, words in (
        ('NO_MATCHING_ABIS', 'This app is made for another kind of processor.'),
        ('OLDER_SDK', 'This app needs a newer Android than 12.'),
        ('INSUFFICIENT_STORAGE', 'There is no room left inside Android.'),
        ('not enough space', 'There is no room left inside Android.'),
        ('MISSING_SPLIT', 'This is only a part of an app. Use a complete APK.'),
        ('NO_CERTIFICATES', 'This APK is not signed, so Android refuses it.'),
        ('UPDATE_INCOMPATIBLE', 'Another version of this app is installed already.'),
        ('VERSION_DOWNGRADE', 'A newer version of this app is installed already.'),
    ):
        if reason in answer:
            return words
    return 'Android could not install this app.'


# ---- the two panels: src/android/view.c


class View:
    def __init__(self, app, data, name):
        self.lines, self.ready = [], threading.Condition()
        name_here = 'rgds-android-view' + ('-480' if panel_size()[1] == 480 else '')
        program = next(
            (
                path
                for path in (app / 'bin' / name_here, Path('/usr/bin', name_here), HERE / name_here) if path.is_file()
            ), None
        )
        if program is None:
            raise Stopped('Android is not part of this version of RG DS OS.')
        touch, above = touch_screens()
        buttons = event_node('retrogame_joypad')
        self.child = subprocess.Popen(
            [str(program), touch, buttons or '', str(app),
             str(data), name, above],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            text=True,
            env={
                key: value
                for key, value in os.environ.items() if key != 'LD_PRELOAD'
            } | {'RGDS_APP': str(app)}
        )
        threading.Thread(target=self._read, daemon=True).start()

    def _read(self):
        for line in self.child.stdout:
            with self.ready:
                self.lines.append(line.strip())
                self.ready.notify()
        with self.ready:
            self.lines.append('gone')
            self.ready.notify()

    def send(self, *fields):
        try:
            self.child.stdin.write('\t'.join(' '.join(str(field).split()) for field in fields) + '\n')
            self.child.stdin.flush()
        except OSError:
            pass

    def say(self, title, text='', percent=-1, yes='', no='Cancel'):
        self.send('say', title, text, int(percent), yes, no)

    def answer(self, timeout=None):
        """The next word from the panels, or None."""
        with self.ready:
            if not self.lines:
                self.ready.wait(timeout)
            return self.lines.pop(0) if self.lines else None

    def cancelled(self):
        return self.answer(0) in ('no', 'gone')

    def close(self):
        try:
            self.child.stdin.close()
            self.child.wait(3)
        except (OSError, subprocess.TimeoutExpired):
            self.child.kill()
            self.child.wait()


class Words:
    """In place of the panels: `get` on a terminal."""
    def say(self, title, text='', percent=-1, yes='', no=''):
        print(title, text, f'{int(percent)}%' if percent >= 0 else '', flush=True)

    def cancelled(self):
        return False


def touch_screens():
    """The lower panel's touch screen and the upper one's, '' where there is none: only the RG DS has two."""
    lower = upper = ''
    for folder in sorted(Path('/sys/class/input').glob('event*')):
        try:
            if 'Goodix' in (folder / 'device/name').read_text():
                if 'fe5c0000' in str(folder.resolve()):  # docs/BOARD.md
                    upper = '/dev/input/' + folder.name
                else:
                    lower = '/dev/input/' + folder.name
        except OSError:
            continue
    return lower or upper, upper if lower else ''


def panel_size():
    for modes in Path('/sys/class/drm').glob('card*-DSI-*/modes'):
        found = re.match(r'(\d+)x(\d+)', modes.read_text())
        if found:
            return int(found[1]), int(found[2])
    return 1024, 768


def event_node(name):
    for folder in Path('/sys/class/input').glob('event*'):
        try:
            if (folder / 'device/name').read_text().strip() == name:
                return '/dev/input/' + folder.name
        except OSError:
            continue
    return None


# ---- getting Android


def installed():
    return (ROOT / 'ready.json').is_file()


def _request(url, token=None, start=0):
    headers = {'Authorization': 'Bearer ' + token} if token else {}
    if start:
        headers['Range'] = f'bytes={start}-'
    return urllib.request.urlopen(urllib.request.Request(url, headers=headers), timeout=20)


def _open_layer(start):
    scope = f'service=registry.docker.io&scope=repository:{IMAGE}:pull'
    with _request('https://auth.docker.io/token?' + scope) as answer:
        token = json.load(answer)['token']
    stream = _request(f'https://registry-1.docker.io/v2/{IMAGE}/blobs/{LAYER}', token, start)
    if start and stream.status != 206:
        stream.close()
        raise OSError('the server does not resume')
    return stream


def layer_chunks():
    """The download, piece by piece; a dropped connection goes on where it was."""
    done, failures, stream = 0, 0, None
    while done < LAYER_SIZE:
        try:
            stream = stream or _open_layer(done)
            chunk = stream.read(1 << 18)
            if not chunk:
                raise OSError('the connection ended early')
        except (OSError, ValueError, KeyError) as error:
            print('Android download:', error, file=sys.stderr, flush=True)
            if stream:
                stream.close()
            stream, failures = None, failures + 1
            if failures > 8:
                raise Stopped('The download stopped. Check the Wi-Fi, then try again.') from error
            time.sleep(min(failures * 2, 10))
            continue
        failures, done = 0, done + len(chunk)
        yield chunk, done


def make_disk(path, megabytes):
    """An empty ext4 disk in a file (/data is exFAT): its first part from tools/android_container/disks.sh, then zeros."""
    with gzip.open(HERE / (path.name + '.gz')) as start, open(path, 'wb') as disk:
        shutil.copyfileobj(start, disk)
        disk.truncate(megabytes << 20)


def get(view):
    ROOT.mkdir(parents=True, exist_ok=True)
    if shutil.disk_usage(ROOT).free < NEEDS_MB << 20:
        raise Stopped(f'Android needs {NEEDS_MB / 1000:.1f} GB free on the card.')
    system, target = ROOT / 'system.ext4', RUN / 'new'
    unpack = None
    try:
        view.say('Getting Android', 'Connecting', 0)
        make_disk(system, SYSTEM_MB)
        make_disk(ROOT / 'data.ext4', DATA_MB)
        target.mkdir(parents=True, exist_ok=True)
        subprocess.run(['mount', '-t', 'ext4', '-o', 'loop,noatime', str(system), str(target)], check=True)
        unzip = subprocess.Popen(['gzip', '-dc'], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        unpack = subprocess.Popen(['tar', '-xf', '-', '--numeric-owner', '-C', str(target)], stdin=unzip.stdout)
        unzip.stdout.close()
        digest, said = hashlib.sha256(), 0
        for chunk, done in layer_chunks():
            digest.update(chunk)
            unzip.stdin.write(chunk)
            if time.monotonic() - said > .5:
                said = time.monotonic()
                view.say('Getting Android', f'{done // 1000000} of {LAYER_SIZE // 1000000} MB', done * 97 / LAYER_SIZE)
                if view.cancelled():
                    raise Stopped('')
        unzip.stdin.close()
        view.say('Getting Android', 'Finishing', 98, no='')
        if unpack.wait() or unzip.wait():
            raise Stopped('Android could not be unpacked. Try again.')
        if 'sha256:' + digest.hexdigest() != LAYER:
            raise Stopped('The download was damaged. Try again.')
        subprocess.run(['umount', str(target)], check=True)
        os.sync()
        (ROOT / 'ready.json').write_text(json.dumps({'layer': LAYER, 'time': int(time.time())}))
    except BrokenPipeError as error:
        raise Stopped('Android could not be unpacked. Is the card full?') from error
    except subprocess.CalledProcessError as error:
        raise Stopped('Android could not be written to the card.') from error
    finally:
        if not installed():
            if unpack and unpack.poll() is None:
                unpack.kill()
                unpack.wait()
            if os.path.ismount(target):
                subprocess.run(['umount', str(target)], check=False)
            for name in ('system.ext4', 'data.ext4'):
                (ROOT / name).unlink(missing_ok=True)


# ---- the container


def host_mounts():
    """rgds-run gives a port mounts of its own; Android's must outlive this one."""
    libc = ctypes.CDLL(None, use_errno=True)
    own = os.open('/proc/1/ns/mnt', os.O_RDONLY)
    if libc.setns(own, 0x20000):
        raise OSError(ctypes.get_errno(), 'setns')
    os.close(own)


def leave_port():
    """In a child: out of the port's cgroup, which rgds-run empties when the game closes."""
    os.setsid()
    with open(RUN / 'cg/cgroup.procs', 'w') as stream:
        stream.write('0')


def running():
    try:
        return 'populated 1' in (GROUP / 'cgroup.events').read_text()
    except OSError:
        return False


def freeze(on):
    try:
        (GROUP / 'cgroup.freeze').write_text('1' if on else '0')
    except OSError:
        pass


def android(command, timeout=60):
    """Run a command in Android; (its exit status, what it said)."""
    done = subprocess.run(
        [sys.executable, '-B', str(HERE / 'inside.py'), command],
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        stdin=subprocess.DEVNULL,
        text=True,
        errors='replace',
        timeout=timeout,
        check=False
    )
    return done.returncode, done.stdout.strip()


def end_keeper():
    """End the process that keeps a closed game's Android, with whatever it is running, unless it is this one."""
    try:
        keeper = int((RUN / 'keeper.pid').read_text())
        if keeper != os.getpid():
            os.killpg(keeper, signal.SIGTERM)
    except (OSError, ValueError):
        pass
    (RUN / 'keeper.pid').unlink(missing_ok=True)


def stop():
    end_keeper()
    if GROUP.is_dir():
        freeze(False)
        subprocess.run([sys.executable, '-B', str(HERE / 'inside.py'), '--stop'], check=False)


# One shell inside Android that ends when apps can open: asking anew each time took processor time from the start itself.
WAIT = (
    'until [ "$(getprop sys.boot_completed)" = 1 ]; do sleep .3; done;'
    'until am get-started-user-state 0 | grep -q RUNNING_UNLOCKED; do sleep .3; done'
)


def booted():
    """Ready for apps: sys.boot_completed comes while the user's storage is still locked and nothing opens."""
    try:
        said = android('getprop sys.boot_completed; am get-started-user-state 0', 10)[1]
        return said.startswith('1') and 'RUNNING_UNLOCKED' in said
    except subprocess.TimeoutExpired:
        return False


def open_command(package):
    """Find an app's first screen, or Android's home screen, say its name and open it."""
    what = f'-a android.intent.action.MAIN -c android.intent.category.{"LAUNCHER" if package else "HOME"}'
    return (
        f'a=$(cmd package resolve-activity --brief {what} {package or ""} | tail -n 1); echo "$a";'
        f'case $a in */*) am start {what} -n "$a";; esac'
    )


def open_app(package):
    """Open an app, or Android's home screen; just after a start Android can still be too busy for the first try."""
    said = ''
    for _ in range(5):
        said = android(open_command(package))[1]
        if 'Starting: Intent' in said and 'Error' not in said:
            return
        print('Android start:', said[-400:], flush=True)
        time.sleep(2)
    raise Stopped('This app has nothing to open.' if 'No activity' in said else 'Android could not open this app.')


def memory_mb():
    try:
        total = int(re.search(r'MemTotal:\s+(\d+)', Path('/proc/meminfo').read_text())[1]) >> 10
    except (OSError, TypeError):
        return MEMORY_MB
    return max(MEMORY_MB, min(1800, total - 900))


def display():
    width, height = panel_size()
    dpi = 200 if width > 640 else 160
    return [
        f'androidboot.redroid_{name}={value}' for name, value in (('width', width), ('height', height), ('dpi', dpi))
    ]


def start(view):
    """Start Android, or wake the one a game left; the pipe that tells its keeper what to do when this process ends."""
    end_keeper()
    if running():
        subprocess.run([sys.executable, '-B', str(HERE / 'inside.py'), '--network'], check=False)
        freeze(False)
        if booted():
            return start_keeper()
    stop()
    RUN.mkdir(parents=True, exist_ok=True)
    for name in ('ipc/hwcomposer.sock', 'init.pid'):
        (RUN / name).unlink(missing_ok=True)
    (RUN / 'cg').mkdir(exist_ok=True)
    if not os.path.ismount(RUN / 'cg'):
        subprocess.run(['mount', '-t', 'cgroup2', 'none', str(RUN / 'cg')], check=True)
    kept = start_keeper()
    with open(RUN / 'run.log', 'w') as log:
        child = subprocess.Popen(
            [
                sys.executable, '-B',
                str(HERE / 'container.py'),
                str(ROOT),
                str(memory_mb()), 'androidboot.use_redroid_stream=1', *display()
            ],
            stdin=subprocess.DEVNULL,
            stdout=log,
            stderr=subprocess.STDOUT,
            preexec_fn=leave_port
        )
    began, usual, waiter = time.monotonic(), 30, None
    try:
        usual = max(5, json.loads((ROOT / 'boot.json').read_text())['seconds'])
    except (OSError, ValueError, KeyError):
        pass
    while True:
        passed = time.monotonic() - began
        view.say('Starting Android', 'This takes about half a minute.', min(97, passed * 95 / usual))
        if view.cancelled():
            raise Stopped('')
        if child.poll() is not None or passed > 180:
            raise Stopped('Android did not start.')
        if waiter is None or waiter.poll():  # it cannot get in before Android has its own root
            if (RUN / 'init.pid').exists():
                waiter = subprocess.Popen(
                    [sys.executable, '-B', str(HERE / 'inside.py'), WAIT],
                    stdin=subprocess.DEVNULL,
                    stdout=subprocess.DEVNULL,
                    stderr=subprocess.DEVNULL
                )
        elif waiter.poll() == 0:
            break
        time.sleep(.5)
    (ROOT / 'boot.json').write_text(json.dumps({'seconds': round(time.monotonic() - began)}))
    settle()
    return kept


def settle():
    """Once: what a phone asks and a game console need not (container.py hides the apps it has no use for)."""
    try:
        if (ROOT / 'settled').read_text() == SETTLED:
            return
    except OSError:
        pass
    # no lock screen, no hints over a game, no slow fades
    android(
        'settings put secure immersive_mode_confirmations confirmed; locksettings set-disabled true;'
        'settings put global window_animation_scale 0; settings put global transition_animation_scale 0;'
        'settings put global animator_duration_scale 0; settings put global stay_on_while_plugged_in 7;'
        # a game made for an upright phone stands upright in the middle, instead of lying on its side
        'cmd window set-ignore-orientation-request true;'
        # full: how loud it is, the handheld's own volume says
        'cmd media_session volume --stream 3 --set 15',
        120
    )
    (ROOT / 'settled').write_text(SETTLED)


def connect_inputs():
    """Give Android view.c's touch screen and its game pad: open the fence for them, then make their nodes."""
    group = os.open(GROUP, os.O_RDONLY)
    try:
        container.fence(group)
    finally:
        os.close(group)
    make = ''
    for name in ('RG DS touch', 'RG DS pad'):
        node = event_node(name)
        if node:
            numbers = Path('/sys/class/input', Path(node).name, 'dev').read_text().strip().replace(':', ' ')
            make += f'mknod -m 666 {node} c {numbers};'
    android('umask 0; rm -f /dev/input/event*;' + make + 'input keyevent 224')


def read_app(rom):
    """The app in a file, or why it cannot run here: said before Android starts, not after."""
    try:
        return android_apk.App(rom)
    except ValueError as error:
        print('Android app:', error, file=sys.stderr, flush=True)
        raise Stopped(
            'This app is made for another kind of processor.' if 'processor' in
            str(error) else 'This file is not a complete Android app.'
        ) from error


def install(view, rom, app):
    """Install an app unless this very file is installed; its package name."""
    stat, known = rom.stat(), {}
    try:
        known = json.loads((ROOT / 'apps.json').read_text())
    except (OSError, ValueError):
        pass
    package, mark = app.package, [stat.st_size, int(stat.st_mtime)]
    if known.get(package) == mark and 'package:' in android(f'pm path {package}')[1]:
        return package
    view.say('Installing', rom.stem, 5, no='')
    root = Path('/proc', (RUN / 'init.pid').read_text().strip(), 'root')
    names, done, size = [], 0, sum(part.size for part in app.parts) + sum(info.file_size for info in app.data)

    def copy(source, target):
        nonlocal done
        with source, open(target, 'wb') as stream:
            while chunk := source.read(1 << 20):
                stream.write(chunk)
                done += len(chunk)
                view.say('Installing', rom.stem, 5 + 50 * done / max(1, size), no='')
        target.chmod(0o666)

    try:
        for i, part in enumerate(app.parts):
            names.append(root / f'data/local/tmp/rgds{i}.apk')
            copy(app.open(part), names[-1])
        view.say('Installing', rom.stem, 60, no='')
        code, said = android(install_command([(name.name, name.stat().st_size) for name in names]), 600)
        print('Android install:', said, flush=True)
        if code or 'Success' not in said:
            raise Stopped(install_problem(said))
        copy_data(app, rom, root / 'data/media/0/Android/obb' / package, copy)
    except OSError as error:
        raise Stopped('There is no room left inside Android.') from error
    finally:
        for name in names:
            name.unlink(missing_ok=True)
    known[package] = mark
    (ROOT / 'apps.json').write_text(json.dumps(known))
    return package


def install_command(files):
    """One .apk at once, or an app's parts in one session."""
    if len(files) == 1:
        return f'pm install -r -g /data/local/tmp/{files[0][0]}'
    writes = ''.join(f' && pm install-write -S {size} $id {name} /data/local/tmp/{name}' for name, size in files)
    return (
        'id=$(pm install-create -r -g); id=${id#*[}; id=${id%]*}; echo session $id; (true' + writes +
        ') && pm install-commit $id || { pm install-abandon $id; false; }'
    )


def copy_data(app, rom, folder, copy):
    """A big game's data (main.VERSION.PACKAGE.obb): from the archive, or from beside the .apk."""
    beside = [path for path in rom.parent.glob(f'*.{app.package}.obb') if not path.name.startswith('.')]
    if not app.data and not beside:
        return
    folder.mkdir(parents=True, exist_ok=True)
    folder.chmod(0o777)
    if app.data:
        with zipfile.ZipFile(rom) as archive:
            for info in app.data:
                copy(archive.open(info), folder / info.filename.rsplit('/', 1)[-1])
    for path in beside:
        copy(open(path, 'rb'), folder / path.name)
    for path in (folder, *folder.iterdir()):
        os.chown(path, 1023, 1023)  # Android's media_rw


def is_entry(rom):
    return rom.name == 'Android.apk' and rom.parent.name == 'entry'


def start_keeper():
    """A process that outlives the game, however rgds-run ends it, and then sees to Android; the pipe to tell it an app."""
    ended, told = os.pipe()  # the other end is open for as long as this process lives
    keeper = subprocess.Popen(
        [sys.executable, '-B', str(Path(__file__).resolve()), 'keep'],
        stdin=ended,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
        preexec_fn=leave_port
    )
    os.close(ended)
    (RUN / 'keeper.pid').write_text(str(keeper.pid))
    return told


def make_room():
    """Near its limit, move Android's idle memory to compressed swap. The system never swaps by itself (vm.swappiness 0),
    and without this Android closed bigger games on the RG DS Plus (Cut the Rope: Time Travel, 2026-12-28)."""
    try:
        limit = int((GROUP / 'memory.max').read_text())
        if int((GROUP / 'memory.current').read_text()) > limit - (SPARE_MB << 20):
            (GROUP / 'memory.reclaim').write_text('32M swappiness=200')
    except (OSError, ValueError):
        pass  # swap is full, there was less to move, or Android is not up yet


def keep_room(closed):
    while not closed.wait(.3):
        make_room()


def keep():
    """Keep Android on the handheld's network during the game. After it: end the app, freeze Android, and stop it later
    unless a game wants it first.

    Closed before an app was open (nothing came through the pipe), Android is half started: stop it at once."""
    said, on, closed = b'', None, threading.Event()
    threading.Thread(target=keep_room, args=(closed,), daemon=True).start()
    while True:
        if select.select([sys.stdin], [], [], 3)[0]:
            some = os.read(sys.stdin.fileno(), 4096)
            if not some:
                break
            said += some
        else:
            try:
                on = network.follow(on)
            except OSError as error:
                print('Android network:', error, file=sys.stderr, flush=True)
    closed.set()
    said = said.decode()
    if not said:
        return stop()
    package = said.strip()
    if package:
        try:
            android(f'am force-stop {package}', 20)
        except subprocess.TimeoutExpired:
            pass
    freeze(True)
    # Frozen it still holds some 500 MB: whoever else needs memory gets it at once.
    until = time.monotonic() + (KEEP_SECONDS_ROOMY if memory_mb() > MEMORY_MB else KEEP_SECONDS)
    while time.monotonic() < until and available_mb() > LEAST_FREE_MB:
        time.sleep(.5)
    stop()


def available_mb():
    try:
        return int(re.search(r'MemAvailable:\s+(\d+)', Path('/proc/meminfo').read_text())[1]) >> 10
    except (OSError, TypeError):
        return LEAST_FREE_MB + 1


def play(app, data, rom):
    host_mounts()
    signal.signal(signal.SIGTERM, lambda *_: (_ for _ in ()).throw(SystemExit(0)))
    view, package, good = View(app, data, rom.stem), None, False
    try:
        if not Path('/sys/module/binder_linux').exists() and 'binder' not in Path('/proc/filesystems').read_text():
            raise Stopped('Android is not part of this version of RG DS OS.')
        if installed():
            view.say('Starting Android', '', 0)  # at once: reading a big app or waking Android takes a moment
        app_file = None if is_entry(rom) else read_app(rom)
        if not installed():
            view.say(
                'Get Android?',
                f'{LAYER_SIZE // 1000000} MB to download, {(SYSTEM_MB + DATA_MB) / 1000:.0f} GB on the card. '
                'Then your APK files play from here.',
                yes='Download'
            )
            if view.answer() != 'yes':
                return
            get(view)
        kept = start(view)
        if not is_entry(rom):
            package = install(view, rom, app_file)
        connect_inputs()
        os.write(kept, f'{package or ""}\n'.encode())
        good = True
        open_app(package)
        view.send('stream', RUN / 'ipc/hwcomposer.sock')
        while (word := view.answer()) not in ('close', 'ended', 'gone'):
            pass
        print('Android closed:', word, flush=True)
    except (Stopped, OSError, subprocess.SubprocessError) as error:
        print('Android:', repr(error), file=sys.stderr, flush=True)
        words = str(error) if isinstance(error, Stopped) else 'Android could not be started.'
        if words:
            view.say('Android', words, no='Back')
            view.answer(60)
    finally:
        signal.signal(signal.SIGTERM, signal.SIG_IGN)
        view.close()
        if not good and running():
            stop()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('what', choices=('play', 'stop', 'get', 'keep'))
    parser.add_argument('--app', type=Path, default=HERE.parent.parent)
    parser.add_argument('--data', type=Path)
    parser.add_argument('rom', type=Path, nargs='?')
    chosen = parser.parse_args()
    if chosen.what == 'play':
        play(chosen.app, chosen.data, chosen.rom.resolve())
    elif chosen.what == 'stop':
        stop()
    elif chosen.what == 'keep':
        keep()
    else:
        try:
            get(Words())
        except Stopped as error:
            sys.exit(str(error))


if __name__ == '__main__':
    main()
