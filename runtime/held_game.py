"""A game held behind Home: kept running, stopped, until it is launched again.

Flash games have no save states (Ruffle cannot write one) and many keep no saves of their own (Swords and Sandals 1
has no SharedObject at all), so Return home used to end the game and the next launch started at its title. Instead
RG DS Play parks: the bridge's `park` command has it write the game's own saves, pause its sound and let go of the
panels (SDL_KMSDRM_PARK, os/buildroot/patches/sdl2/0003) and of its log, and the supervisor stops it outside the
shared mixer and records it here (session/held.json). Launching the same game again continues the process
(`unpark:LOG`, LOG a FIFO in memory the new supervisor reads; plain `unpark` when none can be made) right where it was. Any other launch ends it first, the way a quit
would (it has nothing left to write). A power off or reboot ends it with everything else.
"""
import json
import os
from pathlib import Path
import signal
import subprocess
import time

from records import process_identity

# Systems whose games are parked behind Home rather than ended (RG DS Play only).
SYSTEMS = ('flash',)
RECORD = 'session/held.json'
# The held game's log FIFO lives in memory: the data partition is exFAT on RG DS OS, where mkfifo is refused (EPERM),
# which on 2026-11-29 made every launch of the held game fail. RGDS_HELD_FIFO_DIR overrides (tests).
FIFO_DIRS = ('/run/rgds', '/dev/shm', '/tmp')
LOG_FIFO = 'rgds-held-log.fifo'


def holdable(core, rom):
    """RG DS Play on Linux parks a game of a system with no checkpoints; RGDS_NO_PARK=1 never does."""
    if core != 'rgds-play' or os.environ.get('RGDS_NO_PARK') == '1' or not hasattr(os, 'mkfifo'):
        return False
    from play_options import system_of
    return system_of(Path(rom)) in SYSTEMS


def record(data, process, core, rom, env, started):
    """The parked process, so the next launch of the same game finds it."""
    path = Path(data) / RECORD
    path.parent.mkdir(parents=True, exist_ok=True)
    text = json.dumps(
        dict(
            pid=process.pid,
            start=process_identity(process.pid),
            core=core,
            rom=str(rom),
            started=started,
            env={
                k: v
                for k, v in env.items() if k.startswith(('RGDS_', 'SDL_'))
            }
        )
    )
    pending = path.with_suffix('.pending')
    pending.write_text(text)
    pending.replace(path)


def find(data):
    """The held game's record while its process still runs, else None (a stale record is removed)."""
    path = Path(data) / RECORD
    held = None
    try:
        held = json.loads(path.read_text())
        alive = held['start'] and process_identity(int(held['pid'])) == held['start']
    except FileNotFoundError:
        return None
    except (OSError, ValueError, KeyError, TypeError):
        alive = False
    if alive: return held
    path.unlink(missing_ok=True)
    if isinstance(held, dict): forget_files(held)
    return None


def end(data, timeout=5):
    """Ends the held game, if any: it is asked to stop (SIGTERM, then let run), killed if it doesn't."""
    held = find(data)
    if held is None: return False
    process = Held(held)
    process.terminate()
    try:
        process.wait(timeout)
    except subprocess.TimeoutExpired:
        process.kill()
        try:
            process.wait(2)
        except subprocess.TimeoutExpired:
            pass
    (Path(data) / RECORD).unlink(missing_ok=True)
    forget_files(held)
    print('Ended the game held behind Home: ' + held.get('rom', '?'), flush=True)
    return True


def forget_files(held):
    """The menu files a held game kept (its overlay and frame statistics in /dev/shm), once it has ended."""
    env = held.get('env') or {}
    for key in ('RGDS_OVERLAY_FILE', 'RGDS_FRAME_STATS'):
        if env.get(key, '').startswith('/dev/shm/'): Path(env[key]).unlink(missing_ok=True)


def forget(data):
    (Path(data) / RECORD).unlink(missing_ok=True)


def fifo_dir():
    """A memory file system's folder that takes a FIFO (never the data partition: exFAT has none)."""
    chosen = os.environ.get('RGDS_HELD_FIFO_DIR')
    if chosen: return Path(chosen)
    for folder in FIFO_DIRS:
        if os.path.isdir(folder) and os.access(folder, os.W_OK): return Path(folder)
    import tempfile
    return Path(tempfile.gettempdir())


def log_fifo(data):
    """A FIFO for the held game's log, opened for reading (and writing, so it never reads as ended). Raises OSError
    when none can be made (the caller continues the game without its log)."""
    path = fifo_dir() / LOG_FIFO
    path.parent.mkdir(parents=True, exist_ok=True)
    path.unlink(missing_ok=True)
    os.mkfifo(path, 0o600)
    descriptor = os.open(path, os.O_RDWR | os.O_CLOEXEC)
    return path, os.fdopen(descriptor, 'rb', buffering=0)


class Held:
    """A held game as the game menu supervises a child (subprocess.Popen's poll/wait/signals): it is not our child,
    so its exit code is unknown and reads as 0."""
    def __init__(self, held):
        self.pid = int(held['pid'])
        self.start = held['start']
        self.returncode = None
        self.stdout = None

    def poll(self):
        if self.returncode is None and process_identity(self.pid) != self.start:
            self.returncode = 0
        return self.returncode

    def wait(self, timeout=None):
        deadline = None if timeout is None else time.monotonic() + timeout
        while self.poll() is None:
            if deadline is not None and time.monotonic() >= deadline:
                raise subprocess.TimeoutExpired(f'held game {self.pid}', timeout)
            time.sleep(.02)
        return self.returncode

    def send_signal(self, number):
        if self.poll() is None:
            try:
                os.kill(self.pid, number)
            except ProcessLookupError:
                self.returncode = 0

    def terminate(self):
        # A stopped process takes SIGTERM only once it runs again.
        self.send_signal(signal.SIGTERM)
        self.send_signal(signal.SIGCONT)

    def kill(self):
        self.send_signal(signal.SIGKILL)
