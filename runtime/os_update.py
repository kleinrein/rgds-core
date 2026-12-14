"""RG DS OS updates: a signed image written to the slot that is not running (docs/OTA.md#what-an-update-does).

The feed, the download and its signature are ota.py's; what differs is what an update is. A release is a zip holding
<build>/rootfs.squashfs, Image.lz4, both handhelds' device trees, extlinux.conf (both LABEL blocks) and manifest.json
(their hashes). Staging writes the root filesystem to the other slot's partition and its kernel and device trees to
that slot's folder on the boot partition, and checks every byte back; nothing the running slot uses is touched. The
new slot's label loads the device tree U-Boot picks (FDTDIR) only when that U-Boot picked this handheld's; otherwise
it names this handheld's own (fit_label). Applying
switches extlinux.conf's DEFAULT to the new slot with the running one as FALLBACK and arms U-Boot's boot counter
(/usr/libexec/rgds/trial), then restarts: if the new slot does not come up and commit itself within three boots, U-Boot
boots the old one again and the launcher is told. The trust file and the update guard ship with the image (app/os/).
"""
import hashlib
import os
import re
from pathlib import Path
import shutil
import stat
import subprocess
import zipfile

from fields import read_fields
import ota
from ota import Updater, guard_module

TARGET = 'rgds-os-rk3566'
BASE = 'rgds-os'
# the RG DS's, the RG DS Plus's (one card for both: U-Boot picks, uboot-rgds.fragment)
DTBS = ('rk3568-anbernic-rg-ds.dtb', 'rk3568-anbernic-rg-ds-plus.dtb')
BOARDS = ('rgds', 'rgds-plus')
PAYLOAD = ('rootfs.squashfs', 'Image.lz4', *DTBS, 'extlinux.conf')
PARTITIONS = {'a': 2, 'b': 3}
TRIAL = Path('/usr/libexec/rgds/trial')
BOOT = Path('/boot')
RUN = Path('/run/rgds')
BLOCK = 1024 * 1024


def replace_label(conf, slot, template):
    """extlinux.conf with `slot`'s LABEL block taken from the template (every other line unchanged)."""
    def blocks(text):
        result, current = {}, None
        for line in text.splitlines():
            if line.startswith('LABEL '):
                current = line.split()[1]
                result[current] = [line]
            elif current and line.startswith(' '):
                result[current].append(line)
            else:
                current = None
        return result

    wanted = blocks(template)[slot]
    out, skipping, done = [], False, False
    for line in conf.splitlines():
        if line.startswith('LABEL '):
            skipping = line.split()[1] == slot
            if skipping:
                out.extend(wanted)
                done = True
                continue
        elif skipping and line.startswith(' '):
            continue
        skipping = False
        out.append(line)
    if not done:
        out.extend(wanted)
    return '\n'.join(out) + '\n'


def board(compatible):
    """rgds or rgds-plus from the device tree's compatible strings (/proc/device-tree/compatible)."""
    return BOARDS[1] if b'anbernic,rg-ds-plus' in compatible else BOARDS[0]


def fit_label(template, cmdline, compatible):
    """The LABEL blocks of a release's extlinux.conf for this handheld. They load the device tree U-Boot picked
    (FDTDIR, by the board's ID voltage) only when the running U-Boot picked this handheld's: an older U-Boot sets no
    $fdtfile (rgds.detected= is empty) and FDTDIR would load a file that is not there, and a Plus that boots from
    rgds-os-plus.img may be one whose voltage reads wrong. A U-Boot from before rgds-board.txt (0.9.1 and older,
    which an OTA never replaces) sets rgds.detected= but no rgds.from=, and its guess on a Plus is a coin toss, so
    FDTDIR needs both. Otherwise this handheld's own is named (FDT)."""
    here = board(compatible)
    match = re.search(r'(?:^|\s)rgds\.detected=(\S*)', cmdline)
    source = re.search(r'(?:^|\s)rgds\.from=(adc|file)(?:\s|$)', cmdline)
    if match and match[1] == here and source:
        return template
    dtb = DTBS[BOARDS.index(here)]
    return re.sub(r'^(\s*)FDTDIR (/[ab]/)\s*$', lambda m: f'{m[1]}FDT {m[2]}{dtb}', template, flags=re.M)


def forget_cached(path):
    """Drop the kernel's cached copy of a file or partition that has been written and synced, so that reading it
    again reads the card: a read-back served from the page cache agrees with what was written whatever the card
    stored. (Linux; elsewhere, the tests on a Mac, there is nothing to drop.)"""
    if not hasattr(os, 'posix_fadvise'): return
    fd = os.open(path, os.O_RDONLY)
    try:
        os.posix_fadvise(fd, 0, 0, os.POSIX_FADV_DONTNEED)
    finally:
        os.close(fd)


def hash_file(path, size=None, report=None):
    h = hashlib.sha256()
    done = 0
    with open(path, 'rb') as stream:
        while size is None or done < size:
            block = stream.read(BLOCK if size is None else min(BLOCK, size - done))
            if not block: break
            h.update(block)
            done += len(block)
            if report: report(done)
    return h.hexdigest()


class OsUpdater(Updater):
    target = TARGET
    base = BASE

    def __init__(self, app, data, preview=False, opener=None, boot=BOOT, run_dir=RUN, trial=TRIAL):
        super().__init__(app, data, preview, opener)
        self.boot = Path(boot)
        self.run_dir = Path(run_dir)  # not self.run: that is Updater.run(), the launcher's entry point
        self.trial = Path(trial)

    # -- what ships with the image: the trust file (the owner's copy in state/ wins) and the guard --
    def config(self):
        if (self.root / 'state/update-trust.json').is_file():
            config = super().config()
        else:
            try:
                config = ota.strict_json((self.app / 'os/update-trust.json').read_bytes())
            except FileNotFoundError:
                return {}
            if not isinstance(config, dict) or config.get('schema') != 1:
                raise ValueError('Update configuration is invalid.')
        feed = config.get('feed')
        if feed and not feed.endswith('-os.json'):
            # the OS feed sits beside the application's: stable.json -> stable-os.json. Also for a trust file in
            # state/, which a card set up from a stock rgds/ folder carries with the application's feed in it.
            config = dict(config, feed=feed.rsplit('.json', 1)[0] + '-os.json')
        return config

    def load_guard(self):
        # always the image's: an update_guard.py on the data partition is a stock installation's leftover
        return guard_module(self.app / 'os')

    def staging_space(self, value):
        return 0  # the payload goes to the other slot, not the data partition

    # -- the slot switch on trial, finished here once the launcher asks about updates --
    def commit_trial(self):
        if not self.trial.is_file(): return
        status = subprocess.run([str(self.trial), 'status'], capture_output=True, text=True).stdout.strip()
        if status.startswith('trial'):
            subprocess.run([str(self.trial), 'commit'], check=False)
            # Refused (the release failed verification): the trial stays open for U-Boot's fallback, and the pending
            # record with it, so the previous version can say the update could not start.
            status = subprocess.run([str(self.trial), 'status'], capture_output=True, text=True).stdout.strip()
            if status.startswith('trial'): return
        guard = self.load_guard()
        pending = guard.read(self.root / 'state/update-pending.json')
        if pending.get('phase') != 'trial': return
        result = guard.read(self.root / 'state/update-result.json')
        (self.root / 'state/update-pending.json').unlink(missing_ok=True)
        if result.get('state') == 'rolled-back' and result.get('build') == pending.get('build'):
            self.publish(
                'rolled-back',
                'The previous version could not start. This version was kept.'
                if pending.get('rollback') else 'The update could not start. Your previous version was restored.',
                prepared=0,
                offer=''
            )
        else:
            self.publish(
                'idle',
                'You are up to date.',
                prepared=0,
                offer='',
                version=pending.get('version', ''),
                current=self.app.name
            )

    def info(self):
        self.commit_trial()
        return super().info()

    def auto(self):
        self.commit_trial()
        return super().auto()

    def power_check(self):
        from system_controls import Hardware
        values = Hardware(self.data).status()
        if not values.get('external_power') and (values.get('battery', -1) < 20):
            raise ValueError('Connect the charger before installing an update.')

    # -- the slots --
    def slots(self):
        running = (self.run_dir / 'slot').read_text().strip()
        disk = (self.run_dir / 'disk').read_text().strip()
        if running not in PARTITIONS or not disk.startswith('/dev/'):
            raise ValueError('Update failed. Check Wi-Fi and try again.')
        other = 'b' if running == 'a' else 'a'
        return running, other, Path(f'{disk}p{PARTITIONS[other]}')

    # -- the slot that is not running: Maintenance's "Use previous build" --
    def slot_release(self, slot, device):
        """(build, version) read from a root slot's filesystem, mounted read-only for the moment it takes; None when
        the slot holds no filesystem (empty until the first update) or no release."""
        mount = self.run_dir / f'slot-{slot}'
        mount.mkdir(exist_ok=True)
        if subprocess.run(
            ['mount', '-t', 'squashfs', '-o', 'ro', str(device),
             str(mount)], capture_output=True
        ).returncode:
            return None
        try:
            build = (mount / 'usr/share/rgds/active').read_text().strip()
            version = next(
                (
                    line.partition('=')[2].strip('"')
                    for line in (mount / 'usr/lib/os-release').read_text().splitlines() if line.startswith('VERSION=')
                ), ''
            )
        except OSError:
            return None
        finally:
            subprocess.run(['umount', str(mount)], check=False)
        return build, version

    def previous(self):
        """The build in the other slot and its version, or None: nothing bootable there, this very build, or a slot
        spoken for by a staged update."""
        try:
            running, other, device = self.slots()
            conf = (self.boot / 'extlinux/extlinux.conf').read_text()
        except (OSError, ValueError):
            return None
        if not re.search(rf'^LABEL {other}$', conf, re.M) or not (self.boot / other / 'Image.lz4').is_file():
            return None
        if self.load_guard().read(self.root / 'state/update-pending.json').get('phase') == 'staged': return None
        if read_fields(self.folder / 'status.ini').get('state') in ('staging', 'restarting'): return None
        release = self.slot_release(other, device)
        if not release or not release[0] or release[0] == self.app.name: return None
        return release

    def rollback(self):
        """Boot the other slot: a trial like an update's, with this slot as the fallback should it not come up."""
        from emulators import activity_lock, core_running
        self.guard = self.load_guard()
        release = self.previous()
        if release is None: raise ValueError('No previous build available.')
        build, version = release
        with self.guard.update_lock(self.root), activity_lock(self.data):
            if core_running(self.data): raise ValueError('Exit your game before changing builds.')
            self.power_check()
            running, other, _ = self.slots()
            subprocess.run([str(self.trial), 'arm', other, running, build, version], check=True)
            self.guard.save(
                self.root / 'state/update-pending.json',
                dict(
                    schema=1,
                    phase='trial',
                    build=build,
                    previous=self.app.name,
                    slot=other,
                    running=running,
                    version=version,
                    rollback=1
                )
            )
            self.publish('restarting', 'Restarting into the previous version…', progress=100, offer='')
            self.restart()

    def inventory(self, z, value):
        build = value['build']
        entries = {e.filename: e for e in z.infolist()}
        if len(entries) != len(z.infolist()) or len(entries) > 16 or sum(e.file_size for e in entries.values()
                                                                         ) != value['unpacked_size']:
            raise ValueError('Update archive inventory is invalid.')
        for name, entry in entries.items():
            p = Path(name)
            if p.is_absolute() or '..' in p.parts or '\\' in name or p.as_posix() != name or len(
                p.parts
            ) != 2 or p.parts[0] != build or entry.is_dir() or stat.S_ISLNK(entry.external_attr >> 16):
                raise ValueError('Update contains an unsafe path.')
        manifest = ota.strict_json(z.read(f'{build}/manifest.json'))
        files = manifest.get('files') if isinstance(manifest, dict) else None
        if manifest.get('schema') != 1 or manifest.get('build') != build or manifest.get(
            'target'
        ) != TARGET or not isinstance(files, dict) or set(files) != set(PAYLOAD) or set(entries) != {
            f'{build}/{n}'
            for n in (*PAYLOAD, 'manifest.json')
        }:
            raise ValueError('Update archive inventory is invalid.')
        for name, digest in files.items():
            if not isinstance(digest, str) or len(digest) != 64 or any(c not in '0123456789abcdef' for c in digest):
                raise ValueError('Update archive inventory is invalid.')
        return {name: (entries[f'{build}/{name}'], files[name]) for name in PAYLOAD}

    def cmdline(self):
        try:
            return Path('/proc/cmdline').read_text()
        except OSError:
            return ''

    def compatible(self):
        try:
            return Path('/proc/device-tree/compatible').read_bytes()
        except OSError:
            return b''

    def partition_size(self, device):
        return int(Path('/sys/class/block', device.name, 'size').read_text()) * 512

    def write_partition(self, z, entry, digest, device):
        size = entry.file_size
        if self.partition_size(device) < size: raise ValueError('There is not enough free space for this update.')
        h = hashlib.sha256()
        done = 0
        with z.open(entry) as source, open(device, 'wb', buffering=0) as out:
            for block in iter(lambda: source.read(BLOCK), b''):
                out.write(block)
                h.update(block)
                done += len(block)
                self.publish('staging', 'Writing the new system…', progress=done * 90 // (size * 2))
            out.flush()
            os.fsync(out.fileno())
        if h.hexdigest() != digest: raise ValueError('The downloaded update failed verification. Please retry.')
        forget_cached(device)
        read_back = hash_file(
            device, size,
            lambda n: self.publish('staging', 'Checking the new system…', progress=45 + n * 90 // (size * 2))
        )
        if read_back != digest: raise ValueError('The new system did not write correctly. Please retry.')

    def write_boot_file(self, z, entry, digest, target):
        target.parent.mkdir(parents=True, exist_ok=True)
        new = target.with_name(target.name + '.new')
        with z.open(entry) as source, new.open('wb') as out:
            shutil.copyfileobj(source, out, BLOCK)
            out.flush()
            os.fsync(out.fileno())
        if hash_file(new) != digest:
            new.unlink()
            raise ValueError('The downloaded update failed verification. Please retry.')
        os.replace(new, target)
        forget_cached(target)
        if hash_file(target) != digest: raise ValueError('The new system did not write correctly. Please retry.')

    def remount(self, mode):
        subprocess.run(['sync'], check=False)
        subprocess.run(['mount', '-o', f'remount,{mode}', str(self.boot)], check=True)

    def stage(self, archive, value):
        from emulators import activity_lock, core_running
        running, other, device = self.slots()
        self.publish('staging', 'Preparing update…', progress=0)
        with zipfile.ZipFile(archive) as z:
            payload = self.inventory(z, value)
            with activity_lock(self.data):
                if core_running(self.data): raise ValueError('Exit your game before installing an update.')
                entry, digest = payload['rootfs.squashfs']
                self.write_partition(z, entry, digest, device)
                self.remount('rw')
                try:
                    for name in ('Image.lz4', *DTBS):
                        entry, digest = payload[name]
                        self.write_boot_file(z, entry, digest, self.boot / other / name)
                    template = fit_label(
                        z.read(payload['extlinux.conf'][0]).decode('utf-8'), self.cmdline(), self.compatible()
                    )
                    conf = self.boot / 'extlinux/extlinux.conf'
                    new = replace_label(conf.read_text(), other, template)
                    # Never a boot menu without both slots (a 0-byte extlinux.conf stopped an RG DS Plus at U-Boot,
                    # 2026-11-24): an old one that reads back incomplete stops the update here, nothing renamed.
                    if not all(re.search(rf'^LABEL {slot}$', new, re.M) for slot in ('a', 'b')):
                        raise ValueError('The boot menu could not be read. Restart and try the update again.')
                    # On the card before the rename: on vfat a cut after an unsynced rename can leave extlinux.conf
                    # empty, and neither slot boots.
                    with conf.with_name('extlinux.conf.new').open('w', encoding='utf-8') as out:
                        out.write(new)
                        out.flush()
                        os.fsync(out.fileno())
                    os.replace(conf.with_name('extlinux.conf.new'), conf)
                    subprocess.run(['sync'], check=False)
                finally:
                    self.remount('ro')
                self.publish('staging', 'Preparing update…', progress=100)
                self.guard.save(
                    self.root / 'state/update-pending.json',
                    dict(
                        schema=1,
                        phase='staged',
                        build=value['build'],
                        previous=self.app.name,
                        slot=other,
                        running=running,
                        sequence=value['sequence'],
                        version=value['version']
                    )
                )

    def apply(self):
        self.setup()
        from emulators import activity_lock, core_running
        with self.guard.update_lock(self.root), activity_lock(self.data):
            if core_running(self.data): raise ValueError('Exit your game before installing an update.')
            self.power_check()
            pending = self.guard.read(self.root / 'state/update-pending.json')
            running, other, _ = self.slots()
            if pending.get('phase') != 'staged' or pending.get('previous') != self.app.name or pending.get(
                'slot'
            ) != other or pending.get('running') != running:
                raise ValueError('Check for updates again.')
            subprocess.run(
                [str(self.trial), 'arm', other, running, pending['build'],
                 pending.get('version', '')], check=True
            )
            self.guard.save(self.root / 'state/update-pending.json', dict(pending, phase='trial'))
            self.publish('restarting', 'Restarting into the update…', progress=100, offer='')
            self.restart()

    def restart(self):
        # The launcher fades out on the 'restarting' state; the handheld restarts behind it.
        subprocess.Popen(['sh', '-c', 'sleep 3; exec /sbin/reboot'], start_new_session=True)
