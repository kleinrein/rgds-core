"""A temporary, local-only Wi-Fi network for Beam. See tools/nearby_probe/nearby_probe.sh."""
import os
from pathlib import Path
import secrets
import shutil
import signal
import subprocess
import tempfile
import time

from beam import LinkError, WifiLink
from fields import write_fields
import qr
from wpa_wifi import Control

ADDRESS = '10.77.0.1'


class Hotspot(WifiLink):
    def __init__(self, folder):
        super().__init__(folder)
        self.parent = os.getppid()
        self.stopping = False
        self.children = []
        self.ssid = 'Beam-' + secrets.token_hex(2).upper()
        self.password = ''.join(secrets.choice('abcdefghjkmnpqrstuvwxyz23456789') for _ in range(12))

    def stop(self, *_):
        # SIGTERM may arrive while the chip is still powering up.
        self.stopping = True

    def active(self):
        return not self.stopping and self.parent == os.getppid() and self.parent != 1

    def spawn(self, *command):
        self.children.append(subprocess.Popen(command, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL))

    def check(self):
        if any(child.poll() is not None for child in self.children):
            raise LinkError('Hotspot stopped. Try starting it again.')

    def status(self):
        ctrl = Control('wlan0', self.folder / 'ctrl', self.folder)
        try:
            reply = ctrl.request('STATUS', timeout=.5)
            return dict(line.split('=', 1) for line in reply.splitlines() if '=' in line)
        finally:
            ctrl.close()

    def start_ap(self):
        self.take('hotspot')
        if not self.active(): return
        # Same settings as the successful hardware probe, with fresh credentials for every session.
        conf = self.folder / 'hostapd.conf'
        conf.write_text(
            'interface=wlan0\ndriver=nl80211\nhw_mode=g\nchannel=6\nieee80211n=1\nwmm_enabled=1\n'
            'wpa=2\nwpa_key_mgmt=WPA-PSK\nrsn_pairwise=CCMP\nap_isolate=1\n'
            f'ctrl_interface={self.folder}/ctrl\nssid={self.ssid}\nwpa_passphrase={self.password}\n'
        )
        self.spawn('hostapd', str(conf))
        deadline = time.monotonic() + 10
        while self.active():
            self.check()
            try:
                if self.status().get('state') == 'ENABLED': break
            except ValueError:
                pass  # Control socket not ready yet.
            if time.monotonic() >= deadline: raise LinkError('Hotspot did not start. Try again.')
            time.sleep(.1)
        else:
            return

    def start(self):
        self.start_ap()
        if not self.active(): return
        subprocess.run(['ip', 'addr', 'add', ADDRESS + '/24', 'dev', 'wlan0'], check=True, timeout=5)
        # No default route or DNS. The phone can still use mobile data for internet access.
        leases = self.folder / 'leases'
        leases.touch()
        dhcp = self.folder / 'udhcpd.conf'
        dhcp.write_text(
            f'interface wlan0\nstart 10.77.0.10\nend 10.77.0.20\nlease_file {leases}\n'
            'opt subnet 255.255.255.0\nopt lease 3600\n'
        )
        self.spawn('udhcpd', '-f', str(dhcp))

    def serve(self, server, idle_seconds):
        server.timeout = .35
        joined = False
        poll = 0
        while self.active():
            now = time.monotonic()
            if now - server.seen > idle_seconds: break
            if now >= poll:
                poll = now + 1
                self.check()
                try:
                    connected = int(self.status().get('num_sta[0]', 0)) > 0
                except ValueError:
                    connected = joined  # A manual switch is always available.
                if joined != connected:
                    joined = connected
                    server.status.update(force=True, joined=int(joined))
            server.handle_request()

    def down(self):
        try:
            for child in reversed(self.children):
                if child.poll() is None:
                    child.terminate()
                    try:
                        child.wait(timeout=2)
                    except subprocess.TimeoutExpired:
                        child.kill()
                        child.wait()
        finally:
            super().down()


def run(args, serve):
    session = Path(args.data) / 'session'
    session.mkdir(parents=True, exist_ok=True)
    join = session / 'port-files.join'
    status = session / 'port-files.ini'
    try:
        if not all(shutil.which(cmd) for cmd in ('hostapd', 'udhcpd', 'ip')):
            raise LinkError('Hotspot needs an updated system image.')
        with tempfile.TemporaryDirectory(dir=WifiLink.RUN, prefix='ap-') as tmp:
            ap = Hotspot(tmp)
            signal.signal(signal.SIGTERM, ap.stop)
            try:
                ap.start()
                if not ap.active(): return 0
                join.write_text('\n'.join(qr.text_rows(f'WIFI:T:WPA;S:{ap.ssid};P:{ap.password};;')) + '\n')
                args.ip = ADDRESS
                return serve(ap)
            finally:
                join.unlink(missing_ok=True)
                ap.down()
    except (OSError, subprocess.SubprocessError, LinkError) as exc:
        message = str(exc) if isinstance(exc, LinkError) else 'Could not start the hotspot. Try again.'
        write_fields(status, dict(state='error', error=message, pid=os.getpid()), durable=False)
        return 1
