"""Session-scoped SMB shares using the private Samba bundle shipped with RGDS."""
import argparse
from contextlib import contextmanager
import fcntl
import hashlib
import ipaddress
import json
import os
from pathlib import Path
import re
import secrets
import shutil
import signal
import socket
import subprocess
import struct
import sys
import time

from fields import read_fields, write_fields
from profiles import look_root
from records import process_identity, read_record, write_record

# Bonjour advertisement through the firmware's running avahi-daemon, so the
# handheld appears under Network in Finder while sharing is on. The file is
# owned by RGDS and removed whenever sharing stops.
AVAHI_SERVICE = Path('/etc/avahi/services/rgds-smb.service')
SERVICE_NAME = 'RG DS'
AVAHI_XML = """<?xml version="1.0" standalone='no'?>
<!DOCTYPE service-group SYSTEM "avahi-service.dtd">
<!-- Written by RG DS Core while network file sharing is on. -->
<service-group>
  <name>{name}</name>
  <service><type>_smb._tcp</type><port>445</port></service>
  <service><type>_device-info._tcp</type><port>0</port><txt-record>model=Xserve</txt-record></service>
</service-group>
"""
# macOS writes resource forks and indexes beside every copied file. On the
# FAT card they would otherwise appear as stray "._Game.nds" files.
MAC_CLUTTER = '/._*/.DS_Store/.Trashes/.TemporaryItems/.Spotlight-V100/.fseventsd/.apdisk/'

# The handheld's address on the USB cable (usr/libexec/rgds/usb), there while the gadget is up.
USB_HELPER = Path('/usr/libexec/rgds/usb')
USB_OFF = Path('/data/rgds/usb-off')
USB_INTERFACE = Path('/sys/class/net/usb0')
USB_ADDRESS = '10.55.0.1'


def usb_address():
    return USB_ADDRESS if USB_INTERFACE.exists() else ''


INET6_TABLE = Path('/proc/net/if_inet6')
SIOCGIFADDR = 0x8915


def interface_of(ip):
    """Name of the network interface that holds the IPv4 address ip, or ''."""
    try:
        names = sorted(path.name for path in Path('/sys/class/net').iterdir())
    except OSError:
        return ''
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as probe:
        for name in names:
            try:
                answer = fcntl.ioctl(probe.fileno(), SIOCGIFADDR, struct.pack('256s', name.encode()[:15]))
            except OSError:
                continue
            if socket.inet_ntoa(answer[20:24]) == ip:
                return name
    return ''


def ipv6_interfaces(ip, table=INET6_TABLE):
    """Global IPv6 interface addresses (address/prefix) beside ip on its interface."""
    name = interface_of(ip) if ip else ''
    if not name:
        return []
    try:
        rows = table.read_text().splitlines()
    except OSError:
        return []
    found = []
    for row in rows:
        fields = row.split()
        if len(fields) == 6 and fields[5] == name and fields[3] == '00' and len(fields[0]) == 32:
            try:
                found.append(
                    ipaddress.IPv6Interface((ipaddress.IPv6Address(bytes.fromhex(fields[0])), int(fields[2], 16)))
                )
            except ValueError:
                continue
    return found


def ipv6_addresses(ip, table=INET6_TABLE):
    """Global IPv6 addresses beside ip on its interface.

    Bonjour hands clients these too, and macOS tries IPv6 first: a Samba bound to the IPv4 address only refused
    them, and Finder said "Connection failed" (2026-12-03). Link-local addresses are left out (they need a scope).
    """
    return [str(found.ip) for found in ipv6_interfaces(ip, table)]


def allowed_hosts(ip, table=INET6_TABLE):
    """Samba's hosts allow: any IPv4 peer (as before IPv6 was served), IPv6 only from the local network.

    A global IPv6 address has no NAT in front of it; on a router that lets incoming IPv6 through, open mode (guest,
    files as root) would be reachable from the internet. Only the prefixes on the handheld's own link, unique local
    addresses and loopback are let in.
    """
    nets = ['0.0.0.0/0', '::1', 'fc00::/7']
    for found in ipv6_interfaces(ip, table):
        # A prefix wider than a site's (/48) is not the local link: only the address's own /64 is let in then.
        wide = found.network.prefixlen < 48
        nets.append(str(ipaddress.IPv6Network((found.ip, 64), strict=False) if wide else found.network))
    return ' '.join(dict.fromkeys(nets))


def process_state(pid):
    try:
        return (Path('/proc') / str(pid) / 'stat').read_text().rsplit(')', 1)[1].split()[0]
    except (OSError, IndexError):
        return None


def boot_id():
    return Path('/proc/sys/kernel/random/boot_id').read_text().strip()


class Sharing:
    def __init__(self, data, app=None, runtime_root=None):
        self.data = Path(data)
        if runtime_root is not None:
            self.folder = Path(runtime_root)
        elif sys.platform == 'linux':
            identity = hashlib.sha256(str(self.data.resolve()).encode()).hexdigest()[:16]
            self.folder = Path('/run/rgds-samba') / identity
        else:
            self.folder = self.data / 'device/sharing'
        self.record = self.folder / 'process.json'
        self.app = Path(app) if app is not None else Path(__file__).resolve().parents[1]
        self.bundle = self.app / 'services/samba'
        # Service-only updates preserve the installed launcher. Its original
        # details screen reads this transient file instead of sharing_login.
        try:
            legacy = json.loads((self.app / 'manifest.json').read_text()).get('service_update',
                                                                              {}).get('legacy_sharing_details', False)
        except (OSError, ValueError):
            legacy = False
        self.compat_login = self.data / 'device/sharing/login.ini' if legacy else None
        self._process = None
        self.avahi_service = AVAHI_SERVICE if sys.platform == 'linux' and runtime_root is None else None

    @contextmanager
    def locked(self):
        self.folder.mkdir(parents=True, exist_ok=True, mode=0o700)
        self.folder.chmod(0o700)
        with (self.folder / 'lock').open('a') as stream:
            fcntl.flock(stream, fcntl.LOCK_EX)
            yield

    def supported(self):
        return os.geteuid() == 0 and all(
            (self.bundle / 'bin' / name).is_file()
            for name in ('smbd', 'smbpasswd', 'smbclient', 'samba-dcerpcd', 'rpcd_classic', 'rpcd_winreg', 'rpcd_lsad')
        )

    def environment(self):
        return dict(
            PATH='/usr/sbin:/usr/bin:/sbin:/bin',
            LC_ALL='C',
            LD_LIBRARY_PATH=str(self.bundle / 'lib'),
            RGDS_SAMBA_SAMBA_LIBEXECDIR=str(self.bundle / 'bin'),
            RGDS_SAMBA_LOGFILEBASE=str(self.folder)
        )

    def alive(self, record):
        if not record or record.get('boot') != boot_id() or process_identity(
            record['pid']
        ) != record['start'] or process_state(record['pid']) in (None, 'Z'):
            return False
        try:
            # A PID/start match alone must never authorize signalling another group.
            return os.getpgid(record['pid']) == record['pid']
        except ProcessLookupError:
            return False

    @staticmethod
    def reachable(ip):
        try:
            with socket.create_connection((ip, 445), timeout=.2):
                return True
        except OSError:
            return False

    def status(self, ip):
        with self.locked():
            record = read_record(self.record)
            if self.alive(record) and record.get('ip') != ip:
                self._stop(record)
                record = None
            on = self.alive(record) and self.reachable(ip)
            if not self.alive(record):
                (self.folder / 'login.ini').unlink(missing_ok=True)
                if self.compat_login is not None:
                    self.compat_login.unlink(missing_ok=True)
            elif on and self.compat_login is not None:
                write_fields(self.compat_login, read_fields(self.folder / 'login.ini'))
                self.compat_login.chmod(0o600)
            open_mode = on and bool(record) and record.get('guest') is True
            return dict(
                sharing_supported=int(self.supported()),
                sharing=int(on),
                sharing_address='smb://' + ip if on else '',
                sharing_mode=('open' if open_mode else 'password') if on else '',
                sharing_name=SERVICE_NAME if on and self.avahi_service is not None else '',
                sharing_login=str(self.folder / 'login.ini') if on else ''
            )

    def advertise(self, enabled):
        """Best effort: discovery never blocks sharing or its shutdown."""
        path = self.avahi_service
        if path is None: return
        try:
            if enabled:
                content = AVAHI_XML.format(name=SERVICE_NAME)
                # avahi-daemon reads the file as its own user, and the firmware
                # runs everything under umask 077, so the mode is set explicitly.
                if path.is_file() and path.stat().st_mode & 0o777 == 0o644 and path.read_text() == content: return
                path.parent.mkdir(parents=True, exist_ok=True)
                pending = path.with_name('.' + path.name + '.pending')
                pending.write_text(content)
                pending.chmod(0o644)
                pending.replace(path)
            elif path.exists():
                path.unlink()
            else:
                return
            daemon = shutil.which('avahi-daemon', path='/usr/sbin:/usr/bin:/sbin:/bin')
            if daemon:
                # The daemon also watches the folder; a reload covers a folder
                # that did not exist when it started.
                subprocess.run(
                    [daemon, '--reload'],
                    stdin=subprocess.DEVNULL,
                    stdout=subprocess.DEVNULL,
                    stderr=subprocess.DEVNULL,
                    timeout=3,
                    check=False
                )
        except (OSError, subprocess.SubprocessError):
            pass

    def _stop(self, record):
        self.advertise(False)
        if self.alive(record):
            os.killpg(record['pid'], signal.SIGTERM)
            deadline = time.monotonic() + 5
            while self.alive(record):
                if time.monotonic() >= deadline:
                    raise ValueError('File sharing did not stop. Try again.')
                time.sleep(.05)
        self.record.unlink(missing_ok=True)
        (self.folder / 'login.ini').unlink(missing_ok=True)
        if self.compat_login is not None:
            self.compat_login.unlink(missing_ok=True)
        if self._process is not None:
            self._process.wait(timeout=5)
            self._process = None

    def stop(self):
        with self.locked():
            self._stop(read_record(self.record))

    @staticmethod
    def config_path(path):
        value = str(Path(path).resolve())
        if any(char in value for char in '\r\n\0%') or value != value.strip():
            raise ValueError('The sharing folder path is unsupported.')
        return value

    def configure(self, ip, roots, username, guest=False, systems=(), music=None):
        interfaces = ' '.join(dict.fromkeys(filter(None, (ip, *ipv6_addresses(ip), usb_address()))))
        lines = [
            '[global]', 'server role = standalone server', 'security = user',
            'map to guest = ' + ('Bad User' if guest else 'Never'), 'server min protocol = SMB2', 'smb ports = 445',
            'server string = ' + SERVICE_NAME, 'veto files = ' + MAC_CLUTTER, 'delete veto files = yes',
            'interfaces = ' + interfaces, 'bind interfaces only = yes', 'hosts allow = ' + allowed_hosts(ip),
            'disable netbios = yes', 'load printers = no', 'printing = bsd', 'printcap name = /dev/null',
            'unix extensions = no', 'wide links = no', 'follow symlinks = no', 'rpc start on demand helpers = no',
            'nt acl support = no', 'ea support = no'
        ]
        for key in (
            'private dir', 'state directory', 'cache directory', 'lock directory', 'pid directory', 'ncalrpc dir'
        ):
            folder = self.folder / key.replace(' ', '-')
            folder.mkdir(exist_ok=True, mode=0o700)
            lines.append(key + ' = ' + self.config_path(folder))
        lines.append('passdb backend = tdbsam:' + self.config_path(self.folder / 'private-dir/passdb.tdb'))
        # Finder signs in with the Mac's own user name first. Left unknown, open mode turns that into a guest session,
        # which has no key to sign with, and macOS drops it as "Connection failed" (2026-12-03, smbfs: "No session key
        # for signing"). Every name but guest is the share owner instead: the wrong password is a plain login failure
        # that brings up Finder's Connect As with Guest, and the shown password works under any user name.
        users = self.folder / 'users.map'
        users.write_text('!guest = guest\n' + username + ' = *\n')
        lines.append('username map = ' + self.config_path(users))
        shares = []
        seen = set()
        counts = {}

        def add(base, root):
            root = Path(root)
            if not root.is_dir() or root.is_symlink():
                return
            path = self.config_path(root)
            if path not in seen:
                seen.add(path)
                counts[base] = counts.get(base, 0) + 1
                shares.append((base if counts[base] == 1 else base + str(counts[base]), path))

        # With other systems shared too, "Games" would hide which system it is.
        systems = [(str(system).upper(), root) for system, root in systems]
        for root in roots:
            add('DS' if systems else 'Games', root)
        # A system's second and later folders (Mega Drive's genesis, segacd and pico; PC Engine's pcecd) are named
        # after the folder, so the share list says which is which instead of MD2, MD3.
        named = set()
        for system, root in systems:
            folder = re.sub(r'[^A-Za-z0-9_-]', '', Path(root).name).upper()
            if system in named and folder and folder != system and folder not in counts:
                add(folder, root)
            else:
                add(system, root)
            if Path(root).is_dir() and not Path(root).is_symlink(): named.add(system)
        # The music player's folder (docs/MUSIC.md): the one the session gives the player (RG DS OS: /data/music,
        # made here so songs can be copied in before the player first opens), else beside the data folder.
        if music is not None:
            try:
                Path(music).mkdir(exist_ok=True)
            except OSError:
                pass
            add('Music', music)
            # RG DS Media's films and books live beside the songs (docs/MEDIA_PLAN.md: /data/videos, /data/books).
            for name in ('Videos', 'Books'):
                folder = Path(music).parent / name.lower()
                try:
                    folder.mkdir(exist_ok=True)
                except OSError:
                    pass
                add(name, folder)
        add('Music', self.data.parent / 'music')
        # The Album (docs/SCREENSHOTS.md): the playing profile's pictures, one folder per game. Made here so the
        # share is there before the first picture; the Album re-reads the folder when it opens, so pictures removed
        # or copied in over the network show up there too.
        album = look_root(self.data) / 'screenshots'
        try:
            album.mkdir(parents=True, exist_ok=True)
        except OSError:
            pass
        add('Screenshots', album)
        for name in ('Imports', 'Exports'):
            root = self.data / name.lower()
            if root.is_symlink():
                raise ValueError('The save transfer folder is unsupported.')
            root.mkdir(exist_ok=True)
            shares.append((name, self.config_path(root)))
        for name, path in shares:
            # Open mode: anyone on this network may connect without a password;
            # files are still written as the share owner, like the protected mode.
            access = ['guest ok = yes'] if guest else ['valid users = ' + username, 'guest ok = no']
            lines += [
                '', '[' + name + ']', 'path = ' + path, 'read only = no', 'force user = ' + username, *access,
                'follow symlinks = no', 'wide links = no'
            ]
        config = self.folder / 'smb.conf'
        config.write_text('\n'.join(lines) + '\n')
        return config, ', '.join(name for name, _path in shares)

    def start(self, ip, roots, guest=False, systems=(), music=None):
        ip = str(ipaddress.IPv4Address(ip))
        with self.locked():
            if not self.supported():
                raise ValueError('The RGDS file sharing service is missing or damaged. Reinstall the RGDS update.')
            record = read_record(self.record)
            if self.alive(record) and record.get('ip') == ip and record.get('guest', False
                                                                            ) is bool(guest) and self.reachable(ip):
                self.advertise(True)
                return
            self._stop(record)
            # Never stop or reconfigure a firmware-owned SMB service.
            try:
                with socket.socket() as check:
                    # A client's TIME_WAIT leftover from the previous run is not a firmware listener.
                    check.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
                    check.bind((ip, 445))
            except OSError:
                raise ValueError(
                    'SMB port is already in use or unavailable. Check the firmware sharing service.'
                ) from None
            username = 'root'
            password = secrets.token_hex(6)
            config, shares = self.configure(ip, roots, username, guest, systems, music)
            environment = self.environment()
            result = subprocess.run(
                [str(self.bundle / 'bin/smbpasswd'), '-c',
                 str(config), '-s', '-a', username],
                input=password + '\n' + password + '\n',
                text=True,
                stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL,
                env=environment,
                timeout=10
            )
            if result.returncode:
                raise ValueError('Could not prepare the file sharing login. See the sharing server log.')
            process = None
            try:
                with (self.folder / 'server.log').open('w') as log:
                    process = subprocess.Popen(
                        [
                            sys.executable, '-B',
                            str(Path(__file__).resolve()), 'serve', '--bundle',
                            str(self.bundle), '--config',
                            str(config)
                        ],
                        stdin=subprocess.DEVNULL,
                        stdout=log,
                        stderr=log,
                        env=environment,
                        start_new_session=True
                    )
                identity = process_identity(process.pid)
                if not identity:
                    raise ValueError('Could not start SMB sharing.')
                record = dict(pid=process.pid, start=identity, boot=boot_id(), ip=ip, guest=bool(guest))
                write_record(self.record, record)
                write_fields(
                    self.folder / 'login.ini',
                    dict(
                        username=username,
                        password=password,
                        shares=shares,
                        mode='open' if guest else 'password',
                        name=SERVICE_NAME
                    )
                )
                (self.folder / 'login.ini').chmod(0o600)
                deadline = time.monotonic() + 5
                while process.poll() is None:
                    if self.reachable(ip):
                        # A listening port alone does not prove authentication works.
                        check = subprocess.run(
                            [
                                str(self.bundle / 'bin/smbclient'), '//' + ip + '/Imports', '-s',
                                str(config), '-A',
                                str(self.folder / 'login.ini'), '-c', 'quit'
                            ],
                            env=environment,
                            stdin=subprocess.DEVNULL,
                            stdout=subprocess.DEVNULL,
                            stderr=subprocess.DEVNULL,
                            timeout=3
                        )
                        if check.returncode == 0 and process.poll() is None:
                            self._process = process
                            self.advertise(True)
                            return
                    if time.monotonic() >= deadline:
                        break
                    time.sleep(.1)
                raise ValueError('SMB sharing could not start. See the sharing server log.')
            except BaseException:
                if process is not None:
                    # Also covers cancellation before the ownership record is written.
                    if process.poll() is None:
                        os.killpg(process.pid, signal.SIGTERM)
                    process.wait(timeout=5)
                self._stop(read_record(self.record))
                raise


def preview(data, enabled):
    folder = Path(data) / 'device/sharing'
    folder.mkdir(parents=True, exist_ok=True, mode=0o700)
    if enabled:
        write_fields(
            folder / 'login.ini', dict(username='rgds', password='preview-only', shares='Games, Imports, Exports')
        )
        (folder / 'login.ini').chmod(0o600)
    else:
        (folder / 'login.ini').unlink(missing_ok=True)


def serve(bundle, config):
    """Keep SMB and its RPC workers in one owned group until both have stopped."""
    children = []

    def interrupted(_signum, _frame):
        raise KeyboardInterrupt

    signal.signal(signal.SIGTERM, interrupted)
    signal.signal(signal.SIGINT, interrupted)
    options = [
        '--foreground', '--no-process-group', '--configfile=' + str(config), '--log-basename=' + str(config.parent)
    ]
    try:
        # Explicit workers avoid Samba's build-time libexec directory. This
        # also prevents accidental success through a builder-only fallback.
        workers = [str(bundle / 'bin' / name) for name in ('rpcd_classic', 'rpcd_winreg', 'rpcd_lsad')]
        children.append(
            subprocess.Popen(
                [str(bundle / 'bin/samba-dcerpcd'), *options, '--np-only', *workers], stdin=subprocess.DEVNULL
            )
        )
        children.append(subprocess.Popen([str(bundle / 'bin/smbd'), *options], stdin=subprocess.DEVNULL))
        while all(child.poll() is None for child in children):
            time.sleep(.1)
        return 1
    except KeyboardInterrupt:
        return 0
    finally:
        signal.signal(signal.SIGTERM, signal.SIG_IGN)
        signal.signal(signal.SIGINT, signal.SIG_IGN)
        for child in children:
            if child.poll() is None:
                child.terminate()
        for child in children:
            child.wait(timeout=5)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('action', choices=['serve'])
    parser.add_argument('--bundle', type=Path, required=True)
    parser.add_argument('--config', type=Path, required=True)
    args = parser.parse_args()
    sys.exit(serve(args.bundle, args.config))
