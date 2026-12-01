#!/usr/bin/env python3
"""RGDS engine adapters with isolated legacy compatibility where still needed."""
import argparse
import errno
from contextlib import contextmanager
import fcntl
import hashlib
import json
import os
from pathlib import Path
import shutil
import signal
import socket
import stat
import subprocess
import sys
import time
from datetime import datetime, timezone
import zipfile

sys.dont_write_bytecode = True
from library import playtime, record_playtime
from records import process_identity, read_record, write_record
from emulator_profiles import RGDS_SCALES, section_config, flat_config, policy, game_options, display_filter, FILTERS, dsperate_input_profile
from library import read_fields, game_key
from audio import VolumeWatch, capture_device, microphone_levels
from game_menu import GameMenu, MenuInput, SwitchGame
from shaders import supported, SHADERS
from integration import select_hooks, engine_libraries
from engine_log import EngineLog
import dsiware
from profiles import check_plan, device_root, is_owner, player_root
from hud_theme import hud_theme, hud_words
from controls import paths as control_paths, load_profile as control_profile

from engines import CORES, DSPERATE_CORES, RETIRED


def local_wireless(data):
    """Local wireless is held back from players until the two-console session plays a race through (2026-11-26,
    docs/NETPLAY_PLAN.md): only a development handheld with dev/local-wireless in its data folder starts one. The
    launcher hides the setting the same way (g_local_wireless)."""
    return (Path(data) / 'dev' / 'local-wireless').exists()


# DSCore's video.integer_scale for game.ini integer_scale 0, 1 and 2 (Graphics > Whole pixels).
INTEGER_SCALES = ('off', 'under', 'over')


def play_together_ticket(data, rom, take=True):
    """A one-off two-console session for this launch, from Nearby's Play or Join (session/play-together.ini, written
    by the launcher just before it starts the game): the setting is not kept, so the next launch plays alone. Fresh
    for two minutes, for this ROM only; taken when used."""
    ticket = Path(data) / 'session' / 'play-together.ini'
    try:
        fields = dict(line.split('=', 1) for line in ticket.read_text().splitlines() if '=' in line)
        fresh = 0 <= time.time() - float(fields.get('at', '0')) < 120
        same = Path(fields.get('rom', '')).resolve() == Path(rom).resolve()
    except (OSError, ValueError):
        return False
    if take and same:
        try:
            ticket.unlink()
        except OSError:
            pass
    return fresh and same


def timezone_value(fields, now=None):
    """The TZ for system.ini's timezone and dst (0 automatic, 1 forced on, 2 forced off), as the launcher sets it."""
    zone = fields.get("timezone", "Europe/Oslo")
    if fields.get("dst") not in ("1", "2") or zone == "UTC":
        return zone
    try:
        from zoneinfo import ZoneInfo
        local = (now or datetime.now(timezone.utc)).astimezone(ZoneInfo(zone))
        seconds = int(local.utcoffset().total_seconds()) - int(local.dst().total_seconds())
    except Exception:
        return zone
    seconds += 3600 if fields["dst"] == "1" else 0
    magnitude = abs(seconds)
    hours, minutes = magnitude // 3600, magnitude // 60 % 60
    rule = f"{hours}:{minutes:02d}" if minutes else str(hours)
    return f"<{'-' if seconds < 0 else '+'}{hours:02d}{minutes:02d}>{'+' if seconds < 0 else '-'}{rule}"


def aarch64_binary(path):
    """Reject stock ARM32 binaries before preloading the AArch64 integration."""
    with path.open("rb") as stream:
        header = stream.read(20)
    if not header.startswith(b"\x7fELF"):
        return True  # Host script fixtures and explicit development adapters.
    return len(header) == 20 and header[4:6] == b"\x02\x01" and header[18:20] == b"\xb7\x00"


@contextmanager
def activity_lock(data):
    directory = data / "session"
    directory.mkdir(parents=True, exist_ok=True)
    with (directory / "activity.lock").open("a") as stream:
        fcntl.flock(stream.fileno(), fcntl.LOCK_EX)
        try:
            yield
        finally:
            fcntl.flock(stream.fileno(), fcntl.LOCK_UN)


def find_binary(core, app):
    from linux_platform import independent
    if independent():
        # Each engine is an explicit application payload. Never fall back to a
        # mounted vendor OS or a stale environment override on independent Linux.
        candidate = app / "emulators" / core / core
        if candidate.is_symlink():
            raise ValueError("Independent engine binaries must be regular packaged files")
        return candidate.resolve(
        ) if candidate.is_file() and os.access(candidate, os.X_OK) and aarch64_binary(candidate) else None
    override = os.environ.get(core.upper() + "_BIN")
    candidates = [Path(override)] if override else []
    candidates += [app / "emulators" / core / core]
    return next((p.resolve() for p in candidates if p.is_file() and os.access(p, os.X_OK) and aarch64_binary(p)), None)


def copy_missing(source, destination):
    if not source or (destination.is_file() and destination.stat().st_size):
        return
    destination.parent.mkdir(parents=True, exist_ok=True)
    pending = destination.with_name(destination.name + ".partial")
    try:
        shutil.copyfile(source, pending)
        pending.replace(destination)
    finally:
        pending.unlink(missing_ok=True)


def dscore_cheat_database(data, rom, prepare=True, app=None):
    """The Action Replay database DSCore reads for this game, or None.

    A usrcheat.dat beside the game wins (the user's own). Otherwise the
    engine's cheats folder, seeded once from the database the release carries
    (emulators/cheats/usrcheat.dat) so cheats work out of the box; a file
    dropped there later is kept as is.
    """
    beside = Path(rom).parent / "usrcheat.dat"
    if beside.is_file() and beside.stat().st_size:
        return beside
    own = data / "emulators/rgds-experimental/cheats/usrcheat.dat"
    if prepare and not own.is_file():
        source = Path(app) / "emulators/cheats/usrcheat.dat" if app else None
        copy_missing(source if source and source.is_file() and source.stat().st_size else None, own)
    return own if own.is_file() and own.stat().st_size else None


def same_file_content(source, destination):
    """Compare code/state bytes with bounded memory, even on a 1 GB handheld."""
    if not destination.is_file() or source.stat().st_size != destination.stat().st_size:
        return False
    with source.open("rb") as original, destination.open("rb") as installed:
        while True:
            chunk = original.read(256 * 1024)
            if chunk != installed.read(256 * 1024): return False
            if not chunk: return True


# OLDEST_READABLE_VERSION and FORMAT_VERSION in dscore/src/core/state/state.h: a resume point skipped here is overwritten
# on quit, so an update must go on accepting every format its engine can read.
DS_STATE_FORMATS = (4, 4)


def achievements_signed_in(data, player):
    """What an engine needs for RetroAchievements: the player switched it on (ui.ini achievements=1, Settings >
    Library > RetroAchievements) and the launcher's sign-in is there. None otherwise."""
    if read_fields(Path(player) / "ui.ini").get("achievements") != "1":
        return None
    from achievements import ACCOUNT, TOKEN, private_root, read_account, version
    folder = private_root(data)
    if not read_account(data, folder):
        return None
    return {
        "account": folder / ACCOUNT,
        "token": folder / TOKEN,
        "helper": Path(__file__).resolve().with_name("achievements.py"),
        "badges": Path(data) / "achievements/badges",
        "env": {
            "RGDS_RA_PYTHON": sys.executable or "python3",
            "RGDS_VERSION": version()
        },
    }


def dsperate_resume_state(data, rom, identity=None, core="dsperate"):
    """Choose the latest automatic state without rolling back a newer battery save."""
    root = data / 'emulators' / core
    candidates = [data / 'library' / game_key(identity or rom) / ('auto-' + core + '.dss')]
    if not rom.is_file():
        return None
    # DSiWare in a .cia: the engine names and hashes the game (the SRL) inside it, not the wrapper.
    with dsiware.open_srl(rom) as found:
        if found is None: raise ValueError('DSperate game header has no valid game code')
        stream, offset, rom_size = found
        stream.seek(offset)
        header = stream.read(0x160)
    code = header[12:16].decode('ascii', errors='replace')
    if len(code) != 4 or not all(32 < ord(c) < 127 and c not in '/\\' for c in code):
        raise ValueError('DSperate game header has no valid game code')
    # Match pinned core nds.cpp::rom_identity without hashing the whole ROM.
    rom_identity = 1469598103934665603
    for byte in header:
        rom_identity = ((rom_identity ^ byte) * 1099511628211) & 0xffffffffffffffff
    rom_identity ^= rom_size
    candidates.append(root / 'states' / (code + '.auto.dss'))

    def matches(path):
        try:
            if not path.is_file():
                return False
            with path.open('rb') as stream:
                size = os.fstat(stream.fileno()).st_size
                state = stream.read(64)
            if len(state) != 64 or not 64 <= size <= 128 * 1024 * 1024:
                return False
            word = lambda offset: int.from_bytes(state[offset:offset + 4], 'little')
            # The reviewed writer/reader uses v4 and a 128x96 HEAD thumbnail.
            # This verifies identity and header bounds, not full state loading.
            head_size = 52 + 128 * 96 * 2
            return (
                state[:4] == b'DSST' and DS_STATE_FORMATS[0] <= word(4) <= DS_STATE_FORMATS[1]
                and state[8:12] == b'HEAD' and word(12) == head_size and size >= 16 + head_size
                and (word(56), word(60)) == (128, 96) and state[16:20] == header[12:16]
                and int.from_bytes(state[20:28], 'little') == rom_identity
            )
        except OSError:
            return False

    candidates = [path for path in candidates if matches(path)]
    if not candidates:
        return None
    # Canonical wins ties; a newer native autosave may include later game progress.
    state = max(candidates, key=lambda path: path.stat().st_mtime_ns)
    batteries = [root / 'saves' / (rom.stem + '.sav')]
    if dsiware.kind(rom): batteries = dsiware.save_files(root / 'saves', code)  # DSiWare saves by game code
    if any(b.is_file() and b.stat().st_mtime_ns > state.stat().st_mtime_ns for b in batteries):
        return None
    return state


def copy_component(source, destination):
    """Refresh code files in a core's writable root without touching its saves."""
    if same_file_content(source, destination):
        return
    destination.parent.mkdir(parents=True, exist_ok=True)
    temporary = destination.with_name(destination.name + ".partial")
    try:
        shutil.copyfile(source, temporary)
        temporary.chmod(source.stat().st_mode & 0o777)
        temporary.replace(destination)
    finally:
        temporary.unlink(missing_ok=True)


def link_component(source, destination):
    """Reuse verified release libraries, with a copy fallback on FAT/exFAT homes.

    The engine verifier checks release bytes before preparation. Only code in
    the owned lib directory is linked; saves/configuration remain writable.
    """
    source, destination = Path(source), Path(destination)
    if source.is_symlink() or not source.is_file():
        raise ValueError("Engine library source must be a regular release file")
    if destination.parent.is_symlink():
        raise ValueError("Engine library directory must not redirect outside its owned home")
    destination.parent.mkdir(parents=True, exist_ok=True)
    # The release verifier already rejects links inside the release. Keep its
    # versioned absolute path without resolving every ancestor for every library.
    target = str(source.absolute())
    if destination.is_symlink() and os.readlink(destination) == target:
        return
    pending = destination.with_name(destination.name + ".link-pending")
    try:
        if pending.is_symlink() and os.readlink(pending) == target: pending.unlink()
        try:
            pending.symlink_to(target)
        except OSError as error:
            if error.errno not in (errno.EPERM, errno.ENOSYS, errno.EOPNOTSUPP, errno.ENOTSUP):
                raise
            copy_component(source, destination)
            return
        pending.replace(destination)
    finally:
        pending.unlink(missing_ok=True)


def unpacked_7z(rom, data):
    """A DS game in a .7z, unpacked by RG DS Play (rgds-play --unpack: the image has no other 7z reader) into the
    same cache as a zipped one's, one game kept at a time."""
    player = Path(__file__).resolve().parent.parent / "emulators/rgds-play/rgds-play"
    if not player.is_file(): raise ValueError("This build cannot open .7z games: unpack it or zip it instead.")
    env = dict(os.environ)
    env["LD_LIBRARY_PATH"] = os.pathsep.join(filter(None, (str(player.parent / "lib"), env.get("LD_LIBRARY_PATH"))))
    try:
        result = subprocess.run(
            [str(player), "--unpack",
             str(rom), str(data / "cache/roms-7z"), ",".join(dsiware.SUFFIXES)],
            capture_output=True,
            text=True,
            timeout=300,
            env=env
        )
    except (OSError, subprocess.SubprocessError) as error:
        raise ValueError("The .7z game could not be unpacked.") from error
    game = Path(result.stdout.strip()) if result.returncode == 0 else None
    if not game or not game.is_file():
        message = result.stderr.strip().rpartition("rgds-play: ")[2]
        raise ValueError(message or "The .7z game could not be unpacked.")
    return game


def dsiware_arguments(rom, root, env, prepare):
    """What DSiWare that needs a DSi adds to DSCore's command: the four BIOS dumps from the owner's BIOS folder (later
    flags win, so they replace the empty DS pair above) and an SD card folder of the player's own. DSiWare that also
    runs on a DS (BlocksDS homebrew) is left a DS game, as it always played; a DS game gets nothing."""
    if dsiware.kind(rom) != 'dsi': return []
    with dsiware.open_srl(rom):  # an encrypted or broken .cia says so before anything else
        pass
    files = dsiware.console_files(dsiware.bios_folder(env))
    if any(key not in files for key in dsiware.BIOS_FILES):
        print(
            'DSiWare: missing ' + ', '.join(dsiware.missing_files(dsiware.bios_folder(env))) + ' in ' +
            str(dsiware.bios_folder(env)),
            file=sys.stderr
        )
        raise dsiware.Unreadable(dsiware.NEEDS_BIOS)
    sd = root / "dsi-sd"
    if prepare: sd.mkdir(parents=True, exist_ok=True)
    arguments = []
    for key in dsiware.BIOS_FILES:
        arguments += ['--' + key, str(files[key])]
    return arguments + ['--dsi-sd', str(sd)]


def launch_message(data, message):
    """The words the launcher shows instead of "LAUNCH ERROR 1" (src/launcher/game_launch.hpp reads this file)."""
    try:
        target = player_root(Path(data).resolve()) / "emulators/rgds-play/launch-message.txt"
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text(message[:90] + "\n", encoding="utf-8")
    except (OSError, ValueError):
        pass


def resolve_rom(rom, data, core=None):
    rom = rom.resolve(strict=True)
    from play_options import PLAY_CORE, PORT_CORE, system_of, unpacked_disks
    if core == PORT_CORE:
        return rom  # a port's script, or the PortMaster entry
    if core == PLAY_CORE:
        if system_of(rom) == "nds": raise ValueError("RG DS Play opens Game Boy and Game Boy Advance games.")
        # it opens other .zip archives itself; a C64 game writes high scores to its unpacked disks, so they are the player's
        return unpacked_disks(rom, player_root(data))
    if system_of(rom) != "nds": raise ValueError("This game is played with RG DS Play, not a DS engine.")
    if rom.suffix.lower() in dsiware.SUFFIXES:
        return rom
    if rom.suffix.lower() == ".7z":
        return unpacked_7z(rom, data)
    if rom.suffix.lower() != ".zip":
        raise ValueError("Choose an .nds, .dsi, .srl, .cia, .zip or .7z game.")
    digest = hashlib.sha256()
    # Hash, validate and extract the same open file. Renaming/replacing the ZIP
    # cannot make the cache identity come from one file and its ROM from another.
    with rom.open("rb") as source_archive:
        before = os.fstat(source_archive.fileno())
        identity = lambda info: (info.st_dev, info.st_ino, info.st_size, info.st_mtime_ns, info.st_ctime_ns)

        def unchanged():
            if identity(os.fstat(source_archive.fileno())) != identity(before):
                raise ValueError("The game archive changed while being read. Try launching it again.")

        for chunk in iter(lambda: source_archive.read(1024 * 1024), b""):
            digest.update(chunk)
        unchanged()
        source_archive.seek(0)
        with zipfile.ZipFile(source_archive) as archive:
            games = []
            for info in archive.infolist():
                name = Path(info.filename)
                mode = info.external_attr >> 16
                if name.is_absolute() or ".." in name.parts or "\\" in info.filename or stat.S_ISLNK(mode):
                    raise ValueError("Archive contains an unsafe path or symlink.")
                if not info.is_dir() and name.suffix.lower() in dsiware.SUFFIXES:
                    games.append(info)
            if len(games) != 1:
                raise ValueError("A ZIP must contain exactly one DS game.")
            member = games[0]
            if member.file_size > 1024 * 1024 * 1024:
                raise ValueError("Archived game exceeds the 1 GiB development limit.")
            output = data / "cache" / "roms" / digest.hexdigest() / Path(member.filename).name
            if output.is_file() and output.stat().st_size == member.file_size:
                unchanged()
                return output
            output.parent.mkdir(parents=True, exist_ok=True)
            temporary = output.with_suffix(output.suffix + ".partial")
            try:
                with archive.open(member) as source, temporary.open("wb") as target:
                    shutil.copyfileobj(source, target)
                    target.flush()
                    os.fsync(target.fileno())
                unchanged()
                temporary.replace(output)
            finally:
                if temporary.exists():
                    temporary.unlink()
            return output


def ds_firmware_user(player):
    """The rest of the DS profile for the firmware DSCore generates: the birthday (ds.ini birthday=MM-DD) and the
    favourite colour, which is the launcher's accent (ui.ini accent=0-15; -1, the classic blue, keeps DSCore's)."""
    user = {}
    try:
        month, day = (int(part) for part in read_fields(Path(player) / 'ds.ini').get('birthday', '').split('-'))
        if 1 <= month <= 12 and 1 <= day <= (31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31)[month - 1]:
            user.update(birthday_month=month, birthday_day=day)
    except ValueError:
        pass
    # ui.ini may hold accent= more than once (appended); the last one is the one in force.
    accent = ''
    try:
        for line in (Path(player) / 'ui.ini').read_text(errors='replace').splitlines():
            if line.startswith('accent='): accent = line[7:].strip()
    except OSError:
        pass
    if accent.isdigit() and int(accent) <= 15: user['colour'] = int(accent)
    return user


# The DS firmware's languages, in its own order (0-5).
DS_LANGUAGES = ('ja', 'en', 'fr', 'de', 'it', 'es')


def ds_profile_language(player):
    """The DS language every game of this profile starts in (ds.ini language=0-5). Unset, or "menu", it follows the
    profile's menu language (ui.ini language=, e.g. de-DE) where the DS has it, else English."""
    chosen = read_fields(Path(player) / 'ds.ini').get('language', '')
    if chosen.isdigit() and int(chosen) <= 5: return int(chosen)
    menu = ''
    try:
        for line in (Path(player) / 'ui.ini').read_text(errors='replace').splitlines():
            if line.startswith('language='): menu = line[9:].strip()  # appended lines: the last one holds
    except OSError:
        pass
    code = menu.split('-')[0].lower()
    return DS_LANGUAGES.index(code) if code in DS_LANGUAGES else 1


def ds_game_language(player, ds_input):
    """A game's own DS language (ds-input.ini language=0-5) wins over the profile's."""
    own = ds_input.get('language', '')
    return min(5, int(own)) if own.isdigit() else ds_profile_language(player)


def rumble_setting(data):
    """Game rumble (Settings -> Sound -> Vibration) as RGDS_RUMBLE: its strength, "0" when off.

    DSCore puts a Rumble Pak in the GBA slot only when it is on; the bridge drives the motor."""
    ui = read_fields(data / 'ui.ini')
    try:
        strength = max(10, min(100, int(ui.get('rumble_strength', '80'))))
    except ValueError:
        strength = 80
    return str(strength if ui.get('game_rumble', '1') != '0' else 0)


def base_environment():
    env = os.environ.copy()
    env.pop('RGDS_STATE_ATOMIC_REPLACE', None)
    # Each engine gets its own preload and HOME; never inherit another engine's hook.
    for key in tuple(env):
        if key.startswith(("DSFLIP_", "DSHOOK_", "RAST", "RGDS_SD_")) or key in (
            "LD_PRELOAD", "LD_LIBRARY_PATH", "SDL_VIDEO_DOUBLE_BUFFER", "RGDS_TOUCH_LIBRARY", "RGDS_CORE",
            "RGDS_CONTROL_FILE", "RGDS_STATE_DIR", "RGDS_STATE_SLOT", "RGDS_AUTOSTATE_FILE", "RGDS_AUTOLOAD",
            "RGDS_NATIVE_AUTOLOAD", "RGDS_THREADED_3D", "RGDS_AUTOSAVE", "RGDS_SHARED_MENU", "RGDS_MENU_LIVE",
            "RGDS_MENU_EXTERNAL", "RGDS_OVERLAY_FILE", "RGDS_MANUAL_ROM", "RGDS_MANUAL_ART", "RGDS_MANUAL_FONTS",
            "RGDS_MANUAL_PREFERENCES", "RGDS_MANUAL_SETTINGS", "RGDS_NO_CHECKPOINTS", "RGDS_ENGINE_3DS"
        ):
            env.pop(key, None)
    env["PATH"] = "/usr/sbin:/usr/bin:/sbin:/bin"
    env["SDL_TOUCH_MOUSE_EVENTS"] = "0"
    env["SDL_MOUSE_TOUCH_EVENTS"] = "0"
    env['SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS'] = '1'
    if env.get("WAYLAND_DISPLAY"):
        env["SDL_VIDEODRIVER"] = "wayland"
    return env


RGDS_OS_PANVK = Path('/usr/lib/rgds-panvk/libvulkan_panfrost.so')  # tools/build_panvk_rgds_os.py


def top_display(env):
    """The connector of the top panel (stock RG DS: DSI-1, see device_profile)."""
    return env.get('RGDS_TOP_DISPLAY', 'DSI-1')


# Tanuki3DS with its own Mesa (tools/tanuki3ds): in the OS image since 0.9.1 (tools/tanuki3ds/stage_engine.py,
# own_os_build.py), read-only. A copy on the data partition goes first: that is where a development build is installed.
TANUKI_ENGINES = (Path('/data/rgds/engines/tanuki3ds'), Path('/usr/share/rgds/engines/tanuki3ds'))


def tanuki_engine(engines=TANUKI_ENGINES):
    """The 3DS engine folder to run, or None when the handheld has none."""
    return next((engine for engine in engines if (engine / 'run.sh').is_file()), None)


def seed_tanuki(owner_home, home):
    """What a new profile's 3DS games need that is not a save: the per-game shader and block lists that keep them at
    speed, and the DSP firmware. Copied, because the engine adds to its lists as it plays; only what is missing."""
    share = '.local/share/Tanuki3DS'
    for folder in (share + '/shaders', share + '/jit'):
        for item in sorted((owner_home / folder).glob('*.list')):
            copy_missing(item, home / folder / item.name)
    firmware = share + '/3ds/sdmc/3ds/dspfirm.cdc'
    if (owner_home / firmware).is_file(): copy_missing(owner_home / firmware, home / firmware)


def tanuki_plan(data, rom, prepare=True, engine=None, identity=None, fresh_start=False, app=None):
    """Nintendo 3DS games. Tanuki3DS is SDL3, so not on the bridge; it speaks the shared menu's files itself.

    Its settings and the games' saves stay under userdata, as the home folder /root is RAM on RG DS OS."""
    engine = engine or tanuki_engine()
    if engine is None or not (engine / 'run.sh').is_file():
        raise ValueError('No emulator for 3DS games is installed on this handheld.')
    player = player_root(data)
    home = player / 'emulators/rgds-play/3ds'
    settings = home / '.local/share/Tanuki3DS'
    if prepare:
        settings.mkdir(parents=True, exist_ok=True)
        if not is_owner(player): seed_tanuki(device_root(player) / 'emulators/rgds-play/3ds', home)
        if not (settings / 'ctremu.ini').is_file() and (engine / 'ctremu.ini').is_file():
            shutil.copyfile(engine / 'ctremu.ini', settings / 'ctremu.ini')
    env = base_environment()
    for key in ('XDG_DATA_HOME', 'SDL_VIDEODRIVER', 'SDL_RENDER_DRIVER', 'SDL_KMSDRM_FIRST'):
        env.pop(key, None)
    # the renderer on its own thread, each screen on its panel, the patched Mesa; main thread CPU 3, renderer CPU 2
    env.update(HOME=str(home), SPIKE_NOGUI='1', SPIKE_PANELS='1', SPIKE_PIN='1', MESA_NEW='1')
    auto_load, auto_save = policy(player)
    if os.environ.get('RGDS_FORCE_AUTOLOAD') == '1': auto_load = True
    if fresh_start: auto_load = False
    auto = player / 'library' / game_key(identity or rom) / 'auto-rgds-play.dss'
    env.update(
        RGDS_CORE='rgds-play',
        RGDS_CONTROL_FILE=str(Path(data) / 'session/emulator.control'),
        RGDS_AUTOSTATE_FILE=str(auto),
        RGDS_AUTOSAVE='1' if auto_save else '0',
        RGDS_SHARED_MENU='1',
        RGDS_MENU_LIVE='1'
    )
    if auto_load and auto.is_file(): env['RGDS_NATIVE_AUTOLOAD'] = '1'
    # the game's Graphics page, the volume bar and the FPS counter
    from play_options import FITS, SECONDS, shader_for, system_defaults, view
    shown = view(player, identity or rom)
    own = read_fields(player / 'library' / game_key(identity or rom) / 'game.ini').get('filter', '-1').strip()
    shader = shader_for(
        identity or rom,
        int(own) if own.lstrip('-').isdigit() else -1, 0,
        system_defaults(player, '3ds').get('filter', -1)
    )
    if app: env['RGDS_SHADER_DIR'] = str(Path(app) / 'emulators/shaders')
    env.update(
        RGDS_VOLUME_DATA=str(data),
        RGDS_UI_FILE=str(player / 'ui.ini'),
        RGDS_FPS='1' if read_fields(Path(data) / 'performance.ini').get('fps') == '1' else '0',
        RGDS_3DS_VIEW=' '.join(
            str(n) for n in (FITS.index(shown['fit']), SECONDS.index(shown['second']), shader, shown['frame'])
        ),
        RGDS_3DS_SCALE=str(shown.get('scale', 1))
    )
    return {'command': ['nice', '-n', '-5', 'sh', str(engine / 'run.sh'), str(rom)], 'cwd': str(home), 'env': env}


def launch_plan(core, app, data, rom, prepare=True, identity=None, fresh_start=False):
    if core not in CORES:
        raise ValueError("Unknown emulator: " + core)
    if core == 'rgds-play':
        from play_options import system_of
        if system_of(identity or rom) == '3ds':
            # a game the owner built with Pocket Native plays that build (docs/POCKET_NATIVE_PLAN.md)
            from pocket_native import native_plan
            native = native_plan(data, rom, identity=identity, prepare=prepare, env=base_environment())
            if native is not None: return native
            return tanuki_plan(data, rom, prepare=prepare, identity=identity, fresh_start=fresh_start, app=app)
    if core in RETIRED:
        # DraStic, DSperate, NNDDSS and melonDS are retired: DSCore plays every DS game.
        raise ValueError(core + " is retired; DSCore plays DS games.")
    if core == 'portmaster':
        # A PortMaster port: a script and its process tree, run by port_runner (no engine, no bridge).
        from portmaster import launch_plan as port_plan
        return port_plan(app, data, rom, base_environment(), prepare=prepare)
    if prepare and (app / "manifest.json").is_file():
        from activate import verify_engine
        verify_engine(app, core)
    binary = find_binary(core, app)
    if not binary:
        from linux_platform import independent
        raise ValueError(
            core + " is missing. Install its verified application payload." if independent() else core +
            " is missing. Copy the supplied local emulator payload."
        )
    env = base_environment()
    player = player_root(data)
    filter_choice = display_filter(player, identity or rom)
    if core == 'rgds-play':
        # A game on Default gets its system's screen (GBA screen for the GBA), and never a DS screen.
        from play_options import shader_for, system_defaults, system_of
        own = read_fields(player / 'library' / game_key(identity or rom) / 'game.ini').get('filter', '-1').strip()
        filter_choice = shader_for(
            rom,
            int(own) if own.lstrip('-').isdigit() else -1, filter_choice,
            system_defaults(player, system_of(identity or rom)).get('filter', -1)
        )
    tuning = game_options(player, identity or rom)
    display = 'wayland'
    if core == 'rgds-experimental':
        # Direct display: DSCore presents on KMS itself while Weston is stopped
        # (direct_display), skipping Weston's GL composite of every frame.
        from linux_platform import rgds_os
        if rgds_os():
            # RG DS OS has no compositor at all: the engine always owns both panels, and the menu is the bridge's
            # overlay (a menu helper window has nowhere to go).
            display = 'kms'
        elif tuning['rgds_direct'] and env.get('WAYLAND_DISPLAY'):
            from direct_display import available
            if available(): display = 'kms'
        try:
            scale = int(env.get('RGDS_VK_SCALE', tuning['rgds_scale']))
        except ValueError:
            scale = 1
        if scale not in RGDS_SCALES: scale = max(1, min(5, scale))
        # A two-console session runs native: the hidden copy of this console draws in software, and the Vulkan
        # renderer's 3D differs from it in what a game reads back (display capture), so the two would part.
        if local_wireless(data) and play_together_ticket(data, rom, take=False):
            scale = 1
        env['RGDS_3D_SMOOTH'] = str(tuning['rgds_smooth'])
        env['RGDS_2D_FILTER'] = str(tuning['rgds_2d'])
        env['RGDS_ACTIVE_SCALE'] = str(scale)
        candidate = binary.with_name('rgds-experimental-vulkan')
        driver = binary.parent / 'lib/libvulkan_panfrost.so'
        from linux_platform import rgds_os
        if rgds_os() and RGDS_OS_PANVK.is_file():
            # The release's PanVK only drives the stock kernel's kbase; RG DS OS runs panfrost, with upstream PanVK,
            # which lists Bifrost only on request (not a conformant target there).
            driver = RGDS_OS_PANVK
            env['PAN_I_WANT_A_BROKEN_VULKAN_DRIVER'] = '1'
        live_graphics = scale > 1 and candidate.is_file() and driver.is_file()
        if scale > 1 and not live_graphics:
            raise ValueError(
                'DSCore high-resolution renderer is missing. Install the verified Vulkan payload or select Native.'
            )
        if live_graphics:
            # Native resolution runs the lean GCC + PGO binary: the Vulkan
            # build costs ~2.6 ms more per frame even with GPU 3D off (Mario
            # Kart race, 9.7 vs 7.1 ms). Crossing between native and 2x-5x
            # during play saves a checkpoint and restarts (game_menu).
            binary = candidate
            icd = data / 'emulators/rgds-experimental/panvk.json'
            if prepare:
                icd.parent.mkdir(parents=True, exist_ok=True)
                content = json.dumps(
                    {
                        'file_format_version': '1.0.0',
                        'ICD': {
                            'library_path': str(driver),
                            'api_version': '1.3.0'
                        }
                    }
                ) + '\n'
                pending = icd.with_suffix('.pending')
                pending.write_text(content)
                pending.replace(icd)
            # Tested on the standard RG DS (Mali-G52, kbase JM 11.47): 56-byte
            # atoms, and no context warmup. The driver's default 2 s sleep is
            # for a Mali-G57; here the first job completes without it, and
            # skipping it shortens every 2x-5x start and switch by seconds.
            env.update(
                RGDS_VK_SCALE=str(scale),
                DS_GPU3D='1' if scale > 1 else '0',
                VK_ICD_FILENAMES=str(icd),
                PANVK_ATOM_STRIDE='56',
                PANVK_KBASE_DVFS='none',
                PANVK_KBASE_WARMUP_MS='0'
            )
            # Adaptive 2x drops heavy 3D stretches to native to hold 60 fps;
            # "Always sharp" turns it off. DSCore reads it once per launch. An
            # explicit DS_ADAPTIVE (benchmark A/B runs) wins, like RGDS_VK_SCALE.
            env['DS_ADAPTIVE'] = env.get('DS_ADAPTIVE', str(tuning['rgds_adaptive']))
        # DSCore paces itself (config vsync = false). Stock APPS exports
        # SDL_RENDER_VSYNC=1, which overrides that and makes every panel's
        # swap wait for the display, on Weston and on KMS alike.
        env['SDL_RENDER_VSYNC'] = '0'

    ds_input = read_fields(player / 'library' / game_key(identity or rom) / 'ds-input.ini')
    ds_language = ds_game_language(player, ds_input)
    ds_microphone = ds_input.get('microphone', '1') != '0'
    # Local wireless is DSCore's net.mode twin, each handheld running both consoles with only inputs between them
    # (docs/NETPLAY_PLAN.md). Only a Nearby Play or Join starts one, through its one-launch ticket: the per-game
    # Local wireless switch is gone (1 Dec 2026), and a game's old wireless=1 no longer waits for a partner.
    together = local_wireless(data) and play_together_ticket(data, rom, take=prepare)
    ds_wireless = 'twin' if together else 'off'
    # A Kid profile is on no one's network unless the owner said so.
    limits = read_fields(player / 'profile.ini')
    # Online play (DS controls → Online play): Nintendo WFC through a fan-run service, DSCore's net.mode = internet
    # with net.dns naming it. Exclusive with local wireless in the engine, so it wins when both are set.
    ds_online = {'1': 'wiimmfi', '2': 'wiilink'}.get(ds_input.get('online', '0'), '')
    if ds_online and together: ds_online = ''  # a session someone asked for now wins over the game's setting
    if ds_online: ds_wireless = 'internet'
    if limits.get('restricted') == '1' and limits.get('wireless') != '1': ds_wireless, ds_online = 'off', ''
    # While the engine looks for the other handheld it keeps this file; the launcher's Nearby reads it, so friends
    # see Join only while a partner can still come.
    twin_waiting = Path(data) / 'session' / 'twin-waiting'
    if prepare:  # one left by an engine that ended mid-wait
        try:
            twin_waiting.unlink()
        except OSError:
            pass
    if ds_wireless == 'twin': env['DS_TWIN_WAITING_FILE'] = str(twin_waiting)
    ds_nickname = ''.join(
        c for c in ds_input.get('nickname') or read_fields(player / 'ds.ini').get('nickname') or
        ('RG DS Core' if core == 'rgds-experimental' else 'DSperate') if c.isprintable()
    )
    ds_nickname = ds_nickname.encode('utf-16-le')[:20].decode('utf-16-le', errors='ignore') or 'RG DS Core'
    ds_user = ds_firmware_user(player)
    env['RGDS_DS_LANGUAGE'] = str(ds_language)
    env['RGDS_MICROPHONE'] = '1' if ds_microphone else '0'

    if not supported(core, filter_choice):
        print(f"{SHADERS[filter_choice]['name']} is unavailable in {core}; using Off.", file=sys.stderr)
        filter_choice = 0
    env.update(RGDS_VOLUME_HELPER=str(app / "runtime/audio.py"), RGDS_VOLUME_DATA=str(data), RGDS_VOLUME_KEYS="1")
    env['RGDS_UI_FILE'] = str(player / 'ui.ini')
    env['RGDS_SHADER'] = str(filter_choice)
    env['RGDS_FPS'] = '1' if env.get('RGDS_FPS') == '1' or read_fields(data /
                                                                       'performance.ini').get('fps') == '1' else '0'
    env['RGDS_SHADER_DIR'] = str(app / 'emulators/shaders')
    env['RGDS_RUMBLE'] = rumble_setting(player)
    global_controls, game_controls = control_paths(data, identity or rom)
    env['RGDS_CONTROLS_GLOBAL'] = str(global_controls)
    env['RGDS_CONTROLS_FILE'] = str(game_controls)
    # The triggers this system's games use: the bridge hands a fast-forward button among them to the game (the menu
    # helper fast-forwards on Menu + that button instead).
    from controls import GAME_TRIGGERS
    from play_options import system_of
    env['RGDS_GAME_TRIGGERS'] = ','.join(GAME_TRIGGERS.get(system_of(identity or rom), ()))
    env['RGDS_ENGINE_BINARY'] = str(binary)
    env['RGDS_OWN_FF_HUD'] = '1' if core == 'rgds-experimental' else '0'
    env["TZ"] = timezone_value(read_fields(data / "system.ini"))
    command = [str(binary)]
    cwd = binary.parent
    hooks = app / "emulators/hooks"
    selected_hooks = select_hooks(core, hooks)
    if core in DSPERATE_CORES:
        root = player / "emulators" / core
        home = root / "home"
        config = root / "config.ini"
        if prepare:
            (home / ".config/dsperate/games").mkdir(parents=True, exist_ok=True)
            profile = app / "assets/emulator-profiles/dsperate.ini"
            if not profile.is_file(): profile = app / "emulators/dsperate.ini"
            copy_missing(profile if profile.is_file() else None, config)
            auto_load, auto_save = policy(player)
            if os.environ.get("RGDS_FORCE_AUTOLOAD") == "1": auto_load = True
            if fresh_start: auto_load = False
            # An empty cheats path leaves DSCore its own lookup (beside the game, then its config folder).
            cheats = dscore_cheat_database(data, rom, app=app) if core == 'rgds-experimental' else None
            section_config(
                config, {
                    "emu": {
                        "autoload": str(auto_load).lower(),
                        "autosave": str(auto_save).lower(),
                        "frameskip": tuning['frameskip']
                    },
                    "paths": {
                        "saves": str(root / "saves"),
                        "states": str(root / "states"),
                        "cheats": str(cheats) if cheats else ""
                    },
                    "hotkeys": {
                        "pause": "none",
                        "pause.alt": "none",
                        "save_state": "F5",
                        "load_state": "F7",
                        "volume_up": "none",
                        "volume_down": "none",
                        "mute": "none",
                        "fast_forward": "none",
                        "fast_forward_toggle": "Tab"
                    },
                    "padhotkeys": {
                        "modifier": "none",
                        "pause": "none",
                        "quit": "none",
                        "save_state": "none",
                        "load_state": "none",
                        "volume_up": "none",
                        "volume_down": "none",
                        "fast_forward": "none",
                        "fast_forward_toggle": "none"
                    },
                    "keys": {
                        name: "none"
                        for name in ("a", "b", "x", "y", "l", "r", "start", "select", "up", "down", "left", "right")
                    },
                    "pad": {
                        "a": "a",
                        "b": "b",
                        "x": "x",
                        "y": "y",
                        "l": "leftshoulder",
                        "r": "rightshoulder",
                        "start": "start",
                        "select": "back",
                        "face_fix": "off"
                    },
                    "audio": {
                        "volume": 100,
                        "driver": "alsa"
                    },
                    "video": {
                        "sink": "renderer",
                        "linear": "false",
                        "lcd_grid": "0",
                        "integer_scale": INTEGER_SCALES[tuning.get('integer_scale', 0)]
                    }
                }
            )
            for folder in ("saves", "states"):
                (root / folder).mkdir(parents=True, exist_ok=True)
            if ds_microphone:
                microphone_levels()
            dsperate_input_profile(
                home,
                config,
                rom,
                {
                    "user": {
                        "language": ds_language,
                        "nickname": ds_nickname,
                        **ds_user
                    },
                    "net": {
                        "mode": ds_wireless,
                        "dns": ds_online or 'wiimmfi'
                    },
                    "audio": {
                        "mic": str(ds_microphone).lower(),
                        "mic_dev": capture_device(),
                        "mic_gain": "1.0",
                        "mic_gate": "2.0"
                    }
                },
                # The right stick is the pen until Controls gives one of its directions a button.
                pen_stick=all(
                    value == "none" for key, value in control_profile(data, identity or rom).items()
                    if key.startswith("stick_right_")
                )
            )
        env["HOME"] = str(home)
        cwd = root
        env["XDG_CONFIG_HOME"] = str(home / ".config")
        engine_libraries(env, private=(binary.parent / "lib", binary.parent / "libs"), stock_independent=True)
        env["SDL_RENDER_DRIVER"] = "opengles2"
        env[
            "SDL_GAMECONTROLLERCONFIG"
        ] = "1900b655010000000100000000010000,ANBERNIC-rk3568-keys,a:b0,b:b1,x:b3,y:b2,back:b6,guide:b8,start:b7,leftstick:b9,rightstick:b12,leftshoulder:b4,rightshoulder:b5,dpup:h0.1,dpleft:h0.8,dpdown:h0.4,dpright:h0.2,leftx:a0,lefty:a1,rightx:a2,righty:a3,lefttrigger:b10,righttrigger:b11,platform:Linux,"
        command += [str(rom), "--dual-window", "--fullscreen", "--config", str(config)]
        # The native automatic slot is named GAMECODE.auto.dss, whereas RGDS
        # checkpoints are keyed by game identity. Select explicitly so a stale
        # native slot cannot override disabled autoload or a newer battery save.
        command.append('--no-autoload')
        # A two-console session boots fresh on both handhelds (the other runs a copy of this console from boot).
        if prepare and auto_load and ds_wireless != 'twin':
            resume = dsperate_resume_state(player, rom, identity, core)
            if resume is not None: command += ['--load-state', str(resume)]
        from linux_platform import independent
        if independent():
            top = env.get('RGDS_TOP_DISPLAY')
            bottom = env.get('RGDS_BOTTOM_DISPLAY')
            if top is not None and bottom is not None and top.isdigit() and bottom.isdigit() and top != bottom:
                env['DS_DUAL_SCREENS'] = 'upper=' + top + ',lower=' + bottom
        # The source-built engine contains FreeBIOS and generates firmware.
        # Explicit empty CLI values also override stale native configuration
        # paths left by earlier releases that searched the stock installation.
        command += ["--bios7", "", "--bios9", "", "--firmware", ""]
        command += dsiware_arguments(rom, root, env, prepare)
        # RetroAchievements (dscore/src/cheevos): the launcher's token, rcheevos's requests through achievements.py.
        signed_in = achievements_signed_in(data, player)
        if signed_in:
            command += [
                "--cheevos-token",
                str(signed_in["token"]), "--cheevos-helper",
                str(signed_in["helper"]), "--cheevos-badges",
                str(signed_in["badges"]), "--cheevos-list",
                str(player / "library" / game_key(identity or rom) / "achievements.tsv")
            ]
            env.update(signed_in["env"])
    elif core == "rgds-play":
        # RG DS Play: every system but the DS. Its saves, states and backups
        # live under userdata/emulators/rgds-play; the view is per game (play.ini).
        from play_options import view, frames_folder
        from linux_platform import rgds_os
        # RG DS OS has no compositor for a paused menu window: as for DSCore, the player holds its game while the
        # menu is up and the bridge draws the menu (and the switcher) over the player's own frames.
        if rgds_os(): display = 'kms'
        root = player / "emulators/rgds-play"
        if prepare:
            for folder in ("home", "states"):
                (root / folder).mkdir(parents=True, exist_ok=True)
        env["HOME"] = str(root / "home")
        cwd = root
        engine_libraries(env, private=(binary.parent / "lib",), stock_independent=True)
        env["SDL_RENDER_DRIVER"] = "opengles2"
        env[
            "SDL_GAMECONTROLLERCONFIG"
        ] = "1900b655010000000100000000010000,ANBERNIC-rk3568-keys,a:b0,b:b1,x:b3,y:b2,back:b6,guide:b8,start:b7,leftstick:b9,rightstick:b12,leftshoulder:b4,rightshoulder:b5,dpup:h0.1,dpleft:h0.8,dpdown:h0.4,dpright:h0.2,leftx:a0,lefty:a1,rightx:a2,righty:a3,lefttrigger:b10,righttrigger:b11,platform:Linux,"
        # RG DS OS's ROCKNIX pad too, sticks included (the N64's control stick and C buttons)
        from portmaster import RGDS_OS_PAD
        env["SDL_GAMECONTROLLERCONFIG"] += "\n" + RGDS_OS_PAD
        shown = view(player, identity or rom)
        command += ["--rom", str(rom), "--data", str(root), "--fonts", str(app / "assets/fonts")]
        # A save beside the game is the owner's: another profile's first start of it is a new game.
        if not is_owner(player): command += ["--no-save-import", "--shared-cheats", str(data / "emulators/rgds-play")]
        from linux_platform import rgds_os
        from play_options import system_of, libretro_core, provide_system_files, LIBRETRO_SYSTEM_DIRS, MGBA_SYSTEMS
        system = system_of(identity or rom)
        # PPSSPP starts its emulation and GPU threads after the pin below and they would share its one core: the frame
        # read-back alone went from 5.3 to 11.6 ms. Mupen64Plus's threaded renderer starts its emulation thread after it
        # too: Mario Kart 64's first 300 frames had 42 over budget pinned, 4 not. Flycast's SH4 thread starts there too.
        if rgds_os() and system not in ("psp", "n64", "dc"):
            # The emulation core: the session keeps itself on CPUs 0-2, Play's main loop goes to CPU 3, real-time.
            env.setdefault("RGDS_PLAY_CPU", "3")
        if system not in MGBA_SYSTEMS:
            # Another system: a libretro core, installed by RG DS OS (its BIOS files under /data/rgds/bios).
            library = libretro_core(system, identity or rom)
            if library is None:
                raise ValueError(f"No emulator for {system} games is installed on this handheld.")
            command += ["--core", str(library), "--system", system]
            bios = LIBRETRO_SYSTEM_DIRS.get(system, "/data/rgds/bios")
            if prepare: provide_system_files(system, bios)
            command += ["--system-dir", bios]
        # The launcher's Theme & display (and language, time format) for the second screen.
        command += ["--preferences", str(player / "preferences.ini")]
        for system in ("gba", "gb", "nes", "snes", "sms", "md", "n64", "zx", "c64", "gw", "scummvm", "arcade"):
            command += ["--profiles", str(binary.parent / "profiles" / system)]
        command += ["--fit", shown["fit"], "--second", shown["second"], "--frame", shown["frame"]]
        command += ["--palette", shown["palette"], "--colour", shown["colour"]]
        command += ["--frames", str(frames_folder(data, rom))]
        # The game's box art from the library, for the second screen's info controls.
        command += ["--art", str(data / "library" / game_key(identity or rom))]
        # RetroAchievements, when this player has it on and the launcher has signed in (runtime/achievements.py).
        signed_in = achievements_signed_in(data, player)
        if signed_in:
            command += [
                "--achievements",
                str(signed_in["account"]), "--achievements-helper",
                str(signed_in["helper"]), "--achievements-badges",
                str(signed_in["badges"]), "--achievements-list",
                str(player / "library" / game_key(identity or rom) / "achievements.tsv")
            ]
            env.update(signed_in["env"])
    if selected_hooks.bridge:
        preload = [str(selected_hooks.bridge)]
        env["SDL_VIDEO_MINIMIZE_ON_FOCUS_LOSS"] = "0"
        env["LD_PRELOAD"] = ":".join(preload)
        auto_load, auto_save = policy(player)
        if os.environ.get("RGDS_FORCE_AUTOLOAD") == "1": auto_load = True
        if fresh_start: auto_load = False
        state_dir = player / "emulators" / core / "states"
        auto = player / "library" / game_key(identity or rom) / ("auto-" + core + ".dss")
        env.update(
            RGDS_CORE="dsperate" if core in DSPERATE_CORES else core,
            RGDS_CONTROL_FILE=str(data / "session/emulator.control"),
            RGDS_STATE_DIR=str(state_dir),
            RGDS_AUTOSTATE_FILE=str(auto),
            RGDS_AUTOSAVE="1" if auto_save else "0",
            RGDS_AUTOLOAD="0",
            RGDS_SHARED_MENU="1",
            RGDS_MENU_LIVE="0"
        )
        slot_name = rom.stem + "_8.dss"
        if core in DSPERATE_CORES and prepare:
            with rom.open("rb") as stream:
                stream.seek(12)
                code = stream.read(4).decode("ascii", errors="replace")
            if len(code) != 4 or not all(32 < ord(c) < 127 and c not in "/\\" for c in code):
                raise ValueError("DSperate game header has no valid game code")
            slot_name = code + ".0.dss"
        env["RGDS_STATE_SLOT"] = str(state_dir / slot_name)
        if core == "rgds-experimental":
            # DS reading mode (docs/MANUALS_PLAN.md): the bridge finds the game's manual where the launcher's book
            # badge does, beside the game or in its library folder, and reads it on the lower panel.
            env.update(
                RGDS_MANUAL_ROM=str(identity or rom),
                RGDS_MANUAL_ART=str(data / "library" / game_key(identity or rom)),
                RGDS_MANUAL_FONTS=str(app / "assets/fonts"),
                RGDS_MANUAL_PREFERENCES=str(player / "preferences.ini"),
                RGDS_MANUAL_SETTINGS=str(player / "manual.ini")
            )
        if prepare and core not in DSPERATE_CORES and auto_load and auto.is_file():
            destination = state_dir / slot_name
            destination.parent.mkdir(parents=True, exist_ok=True)
            if destination.is_file() and not same_file_content(destination, auto):
                # Loading the independent automatic snapshot uses an engine slot.
                # Preserve the previous manual state before placing it there.
                hasher = hashlib.sha256()
                with destination.open('rb') as stream:
                    for chunk in iter(lambda: stream.read(256 * 1024), b''):
                        hasher.update(chunk)
                digest = hasher.hexdigest()[:16]
                backup = auto.parent / "manual-state-backups" / core / (
                    destination.stem + "-" + digest + destination.suffix
                )
                copy_missing(destination, backup)
            shutil.copy2(auto, destination)
            # RG DS Play loads it before its first frame.
            env["RGDS_NATIVE_AUTOLOAD"] = "1"
    if core in DSPERATE_CORES:
        # A host sleep freezes the engine (SIGSTOP) and the game carries on where
        # it was on wake, like the pause menu. DSCore's own hinge pulse on resume
        # closed the emulated lid for five frames: a game that had not reached its
        # sleep by the open edge stayed asleep (panels off, saves refused).
        env['DS_LID_PULSE'] = '0'
        # DSCore ends each frame where VBlank begins, not at line 0: games read the buttons and the touchscreen in
        # VBlank, so the next poll lands just before that read and the frame handed over answers it, a refresh sooner
        # (NSMB pause menu at 2x, HD smooth: press to the answering flip 74 -> 52 ms, 30 October 2026). Same picture.
        # In a two-console session both consoles cut every frame there, drawn or not (Gpu::set_edge_always), so the
        # hidden copy that never draws ends its frames on the same line.
        env.setdefault('DS_FRAME_EDGE', 'vblank')
    plan = {"command": command, "cwd": str(cwd), "env": env}
    if display == 'kms' and selected_hooks.bridge:
        # No compositor is left for a paused-menu window: the engine keeps
        # presenting (held still) and the bridge draws the shared menu frame.
        plan['display'] = 'kms'
        plan['wayland'] = {key: env.get(key) for key in ('WAYLAND_DISPLAY', 'SDL_VIDEODRIVER', 'RGDS_MENU_LIVE')}
        plan['wayland_command'] = list(command)
        env.pop('WAYLAND_DISPLAY', None)
        env.update(SDL_VIDEODRIVER='KMSDRM', RGDS_MENU_LIVE='1')
    if display == 'kms' and selected_hooks.bridge and core in DSPERATE_CORES:
        # RG DS OS's session puts the top panel first in SDL (SDL_KMSDRM_FIRST) for RG DS Core's own windows. DSCore
        # counts panels in the kernel's order in its direct present, so its SDL windows (a screen filter's renderer
        # path) must too, or a filter swaps the screens.
        env.pop('SDL_KMSDRM_FIRST', None)
        from linux_platform import rgds_os
        if rgds_os(): env['RGDS_DSCORE_UNSWAPPED'] = '1'  # the bridge's menu overlay: no --screen bottom swap
        if rgds_os():
            # RG DS OS's panels keep a clean 60.00 Hz grid, so DSCore's display phase lock (video.pace) pays off there:
            # press-to-flip in Mario Kart 2x fell from 37 to 25 ms on the renderer sink and from 38 to 20 ms on the
            # direct one (docs/OWN_OS_PLAN.md). Stock's grid wanders and keeps DSCore's own default, free pacing.
            env.setdefault('DS_PACE', 'display')
        # Direct KMS scanout for DSCore: its frames (the 2x compose included)
        # are copied into dma-buf buffers and page-flipped, with no GL job in
        # the frame's path; the bridge blends the menu/HUD, captures and times
        # frames through the engine's present hook. The renderer sink stays
        # for Weston (DS_RGDS_SINK overrides, for measurement; an RGDS_ key
        # would be dropped by the guardian's clean environment).
        # A screen filter is the bridge's GL pass over the renderer's game
        # draw (its SDL_RenderCopy hook); the direct present has no GPU
        # stage, so a chosen filter keeps the renderer sink on KMS. HD 2D
        # (rgds_2d=4, HD smooth 5) is a GPU pass in the same draw.
        gpu_pass = bool(filter_choice) or env.get('RGDS_2D_FILTER') in ('4', '5')
        if core in DSPERATE_CORES and prepare:
            sink = os.environ.get('DS_RGDS_SINK') or ('renderer' if gpu_pass else 'auto')
            section_config(config, {"video": {"sink": sink, "gpu_present": "false"}})
        if core in DSPERATE_CORES and gpu_pass:
            env['DS_DIRECT_PRESENT'] = '0'
        # SDL's KMSDRM display 0 is DSI-1, the stock top panel, but DSCore's
        # KMSDRM order opens the upper window on display 1 first. Opening the
        # display-0 window first coincided with a Mali GPU reset at start (5 of
        # 7 launches), so keep DSCore's order and swap the windows' contents:
        # the display-1 (bottom) window shows the DS bottom screen.
        # RG DS OS's SDL lists the top panel first itself (SDL_KMSDRM_FIRST, os/buildroot's session).
        from linux_platform import rgds_os
        if top_display(env) == 'DSI-1' and not rgds_os():
            plan['command'] = command + ['--screen', 'bottom']
    return plan


def core_running(data):
    marker = data / "session/core.json"
    if not marker.is_file():
        return False
    try:
        record = read_record(marker)
        if record is None: return False
        return bool(record["start"] and process_identity(int(record["pid"])) == record["start"])
    except (ValueError, KeyError, TypeError):
        # An unreadable marker is not permission to terminate a game.
        raise ValueError("Unreadable core activity record; inspect it before deploying.")


def release_launcher_display(channel):
    """Keep preparation visible; open the engine only after SDL releases both panels."""
    if channel is None:
        return
    channel.settimeout(10)
    channel.sendall(b"R")
    if channel.recv(1) != b"C":
        raise OSError("Launcher closed before display handoff")


def keep_resume_note(plan):
    """The launcher's "Where you left off" note (RGDS_RESUME_NOTE, drawn by the bridge once the game is up) belongs to
    a launch that lands on the automatic checkpoint; a fresh start or a game without one says nothing."""
    env = plan['env']
    resumes = env.get('RGDS_NATIVE_AUTOLOAD') == '1' or '--load-state' in plan['command']
    if not resumes: env.pop('RGDS_RESUME_NOTE', None)


def keep_last_frame(data, player, rom, since, core=None):
    """The frame a game was left on, kept beside its checkpoint as last-frame.bmp for the launcher's resume card.

    In order: the engine's own (RG DS Play writes it as it quits), the shared menu's capture as it opened for
    Return home (session/menu-background.bmp), then the top-screen picture a DSCore checkpoint carries. Anything
    older than this session belongs to an earlier one and is left alone.
    """
    folder = Path(player) / 'library' / game_key(rom)
    target = folder / 'last-frame.bmp'
    try:
        if target.is_file() and target.stat().st_mtime >= since: return target
        folder.mkdir(parents=True, exist_ok=True)
        pending = target.with_name('.last-frame.pending')
        source = Path(data) / 'session/menu-background.bmp'
        if source.is_file() and source.stat().st_mtime >= since:
            shutil.copyfile(source, pending)
        else:
            checkpoint = folder / ('auto-' + core + '.dss') if core else None
            if not checkpoint or not checkpoint.is_file() or checkpoint.stat().st_mtime < since: return None
            from save_library import state_thumbnail
            picture = state_thumbnail(checkpoint)
            if picture is None: return None
            pending.write_bytes(picture)
        pending.replace(target)
        return target
    except (OSError, ValueError):
        return None


def refused_resume(result, plan, engine_log):
    return result == 1 and '--load-state' in plan['command'] and engine_log.state_refused > 0


def attach_held(held, data, engine_log):
    """The game held behind Home (held_game.py) back on the panels: continued, told to take them again with its log
    into a FIFO read here. None when it doesn't answer (it is ended; the game starts afresh)."""
    import held_game
    process = held_game.Held(held)
    held_game.forget(data)
    try:
        fifo, stream = held_game.log_fifo(data)
    except OSError as error:
        # No FIFO: the game still comes back, its log left off (never a failed launch over a log).
        print(f'No log for the game held behind Home ({error})', file=sys.stderr, flush=True)
        fifo, stream = None, None
    control = data / 'session/emulator.control'
    token = f'{os.getpid()}-unpark-{time.monotonic_ns()}'
    pending = control.with_suffix('.pending')
    pending.write_text(f'{token} unpark:{fifo}\n' if fifo else f'{token} unpark\n')
    pending.replace(control)
    process.send_signal(signal.SIGCONT)
    deadline = time.monotonic() + 5
    while time.monotonic() < deadline and process.poll() is None:
        result = read_fields(Path(str(control) + '.result'))
        if result.get('token') == token:
            if result.get('state') == 'unparked':
                if stream: engine_log.start(stream)
                print('Back to the game held behind Home', flush=True)
                return process
            break
        time.sleep(.02)
    print('The game held behind Home did not come back; starting it again', file=sys.stderr, flush=True)
    if stream: stream.close()
    process.terminate()
    try:
        process.wait(3)
    except subprocess.TimeoutExpired:
        process.kill()
    return None


def _run_once(core, app, data, rom, display_handoff=None, fresh_start=False, display=None):
    data.mkdir(parents=True, exist_ok=True)
    player = player_root(data)
    marker = data / "session/core.json"
    child = None
    parked = False
    volume = VolumeWatch(data)
    menu = None
    inputs = None
    engine_log = EngineLog(data, core, [], app)
    original_rom = Path(rom).resolve()
    # PortMaster itself is a tool, not a game: no playtime, so it never shows in Recents or Last played.
    counted = core != 'portmaster' or not original_rom.match('*/entry/PortMaster.sh')
    accumulated, sessions = playtime(player, original_rom)
    began = None
    started = datetime.now(timezone.utc).isoformat()

    def stop(_signum, _frame):
        raise KeyboardInterrupt

    signal.signal(signal.SIGTERM, stop)
    try:
        if os.statvfs(data).f_flag & os.ST_RDONLY:
            raise OSError(
                errno.EROFS,
                "Game storage is read-only. Start the writable internal RGDS installation; your saves were preserved."
            )
        # Serialize the launch marker with deployment's check+stop operation.
        # A newly requested launch cannot slip between that check and shutdown.
        with activity_lock(data):
            record = {"pid": os.getpid(), "start": process_identity(os.getpid()), "core": core}
            write_record(marker, record)
        from quick_resume import invalidate
        invalidate(player)
        # A game held behind Home comes back if it is this one; anything else ends it first (its RAM and GPU).
        import held_game
        held = held_game.find(data)
        if held and (fresh_start or held.get('core') != core or held.get('rom') != str(original_rom)):
            held_game.end(data)
            held = None
        rom = resolve_rom(rom, data, core)
        from save_guard import protect
        protect(player, core, rom, original_rom, build=app.name)
        plan = launch_plan(core, app, data, rom, identity=original_rom, fresh_start=fresh_start)
        check_plan(plan, data, player, core)
        engine_log.command, engine_log.cwd = list(plan["command"]), plan["cwd"]
        plan['env']['RGDS_OVERLAY_FILE'] = f'/dev/shm/rgds-menu-{os.getpid()}-{time.monotonic_ns()}.frame'
        plan['env']['RGDS_FRAME_STATS'] = plan['env']['RGDS_OVERLAY_FILE'] + '.stats'
        if (app / 'assets/fonts/rounded-20.rgf').is_file():
            plan['env']['RGDS_FONT_DIR'] = str(app / 'assets/fonts')
        hud_colours = hud_theme(app, player)
        if hud_colours:
            plan['env']['RGDS_HUD_THEME'] = hud_colours
        plan['env'].update(hud_words(app, player))
        keep_resume_note(plan)
        print("Launching " + core + ": " + str(rom), flush=True)
        (data / "session/emulator.control").unlink(missing_ok=True)
        (data / "session/emulator.control.result").unlink(missing_ok=True)
        for suffix in ('.speed-request', '.speed-state'):
            Path(str(data / 'session/emulator.control') + suffix).unlink(missing_ok=True)
        # Fail before opening audio if the mixer cannot be controlled.
        volume.start()
        plan["env"]["RGDS_VOLUME_KEYS"] = "1" if volume.descriptors else "0"
        inputs = MenuInput(data, original_rom)
        plan['env']['RGDS_MENU_EXTERNAL'] = '1' if inputs.descriptors else '0'
        release_launcher_display(display_handoff)
        if display is not None:
            wanted = plan.get('display', 'wayland')
            # Twice a GPU reset under a starting KMS engine: this game goes back to Weston.
            if wanted == 'kms' and display.gpu_resets >= 2: wanted = 'wayland'
            if display.prepare(wanted) != plan.get('display', 'wayland'):
                from direct_display import use_wayland
                use_wayland(plan['env'], plan['wayland'])
                plan['command'] = plan['wayland_command']
        preexec, inherited = None, ()
        if core == 'portmaster':
            # The menu helper maps its windows before the port, so the port keeps keyboard focus.
            from port_runner import PortMenu, enter_port, prepare_binds
            menu = PortMenu(None, app, data, core, original_rom, plan['env'], inputs=inputs)
            inputs = None
            menu.start_companion()
            inherited = menu.port_leases(plan['env'])  # RG DS OS: the top panel's DRM lease
            prepare_binds()
            preexec = enter_port
        from linux_platform import all_cpus
        # RG DS Play with its main loop pinned to the emulation core keeps its other threads off it, on the session's
        # CPUs. Every other game places its own threads and needs all of them.
        if held:
            child = attach_held(held, data, engine_log)
            # Its menu files (the overlay, the frame statistics) are the ones it was started with.
            if child: plan['env'].update(held['env'])
        if child is None:
            with all_cpus('RGDS_PLAY_CPU' not in plan['env']):
                child = subprocess.Popen(
                    plan["command"],
                    cwd=plan["cwd"],
                    env=plan["env"],
                    stdout=subprocess.PIPE,
                    stderr=subprocess.STDOUT,
                    bufsize=0,
                    preexec_fn=preexec,
                    pass_fds=inherited
                )
            engine_log.start(child.stdout)
        began = time.monotonic()
        if core == 'portmaster':
            menu.attach(child)
        else:
            menu = GameMenu(
                child,
                app,
                data,
                core,
                original_rom,
                plan["env"],
                inputs=inputs,
                park=held_game.holdable(core, original_rom)
            )
        inputs = None
        checkpoint_at = began
        gpu_reset = False
        while child.poll() is None and not getattr(menu, 'parked', False):
            menu.poll()
            # The Mali driver can reset the GPU under an engine starting on KMS
            # ("Job has been on the GPU for too long"); PanVK's 3D then stays
            # broken for the whole process. Start the engine again instead.
            if (
                display is not None and plan['env'].get('SDL_VIDEODRIVER') == 'KMSDRM' and engine_log.gpu_faults
                and time.monotonic() - began < 30
            ):
                print('Direct display: GPU jobs failed while the engine started; restarting it', flush=True)
                display.gpu_resets += 1
                gpu_reset = True
                child.terminate()
                try:
                    child.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    child.kill()
                    child.wait()
                break
            if counted and time.monotonic() - checkpoint_at >= 30:
                record_playtime(
                    player, original_rom, accumulated + menu.played_seconds(), sessions + 1, started,
                    menu.played_seconds()
                )
                checkpoint_at = time.monotonic()
            time.sleep(.02)
        if getattr(menu, 'parked', False):
            # Return home kept the game: stopped where it is (never inside the shared mixer) until launched again.
            from shared_audio import stop_outside_mixer
            stop_outside_mixer(child)
            held_game.record(data, child, core, original_rom, plan['env'], started)
            parked = True
            print('Holding ' + str(original_rom) + ' behind Home', flush=True)
            result = 0
        else:
            # Deliver the completed exit to the pause UI before closing its process.
            menu.poll()
            result = child.wait()
        if core == 'portmaster': result = menu.port_result(result)
        if gpu_reset: return 76  # the same engine again (run() keeps the display state)
        if refused_resume(result, plan, engine_log):
            # DSCore stops on a --load-state it cannot read. The game must still start; the file is in the save history.
            print(f'{core} refused the resume point; starting the game without it', file=sys.stderr, flush=True)
            return 77
        if result:
            print(f"{core} exited with code {result}. Diagnostics: {engine_log.path}", file=sys.stderr, flush=True)
        if result == 0 and core != 'portmaster':  # quick resume reopens engines, not ports
            keep_last_frame(data, player, original_rom, datetime.fromisoformat(started).timestamp(), core)
            from quick_resume import record_exit
            try:
                record_exit(player, original_rom, core, datetime.fromisoformat(started).timestamp())
            except OSError as error:
                print('Quick resume was not armed: ' + str(error), file=sys.stderr)
        switch = menu.completed_switch() if result == 0 else None
        if switch:
            print('Switching to ' + switch.core + ': ' + str(switch.rom), flush=True)
            return switch
        if result == 0 and menu.restart and getattr(menu, "restart_same_core", False): return 76
        return (
            77 if getattr(menu, "reset_state", False) else 75
        ) if result == 0 and menu.restart else result if result >= 0 else 128 - result
    except KeyboardInterrupt:
        if menu: menu.close()
        if child and child.poll() is None:
            child.terminate()
            try:
                child.wait(timeout=5)
            except subprocess.TimeoutExpired:
                child.kill()
                child.wait()
        return 143
    finally:
        if inputs: inputs.close()
        seconds = menu.played_seconds() if menu else int(time.monotonic() - began) if began is not None else 0
        if menu:
            try:
                menu.close()
            except OSError as error:
                print("Game-menu cleanup: " + str(error), file=sys.stderr)
        # A failed menu/IPC helper must not leave a live engine behind while the
        # launcher reopens and the activity marker is cleared (a game held behind Home stays).
        if child and not parked and child.poll() is None:
            child.terminate()
            try:
                child.wait(timeout=5)
            except subprocess.TimeoutExpired:
                child.kill()
                child.wait()
        if engine_log:
            try:
                engine_log.finish(child.poll() if child else None, sys.exc_info()[1])
            except OSError as error:
                print("Could not save engine diagnostics: " + str(error), file=sys.stderr)
        try:
            volume.close()
        except OSError as error:
            print("Volume cleanup: " + str(error), file=sys.stderr)
        try:
            if began is not None and counted:
                record_playtime(player, original_rom, accumulated + seconds, sessions + 1, started, seconds)
        except OSError:
            print("Could not save playtime.", file=sys.stderr)
        finally:
            try:
                marker.unlink(missing_ok=True)
            except OSError as error:
                print("Could not clear game activity: " + str(error), file=sys.stderr)


def run(core, app, data, rom, display_handoff=None):
    from direct_display import DirectDisplay
    # Weston stays stopped across restarts and switches between KMS engines,
    # and is back before the launcher reopens, whichever way the game ends.
    display = DirectDisplay(data)
    try:
        return _run_games(core, app, data, rom, display_handoff, display)
    finally:
        display.restore()


def _run_games(core, app, data, rom, display_handoff, display):
    from play_options import engine_for
    # The launcher's Starting games said From the start (or Start over when it asked): this launch only, so a
    # restart or a switch inside the session goes by its own rules again.
    fresh_start = os.environ.pop('RGDS_START_FRESH', None) == '1'
    switching = False
    while True:
        previous_autoload = os.environ.get('RGDS_FORCE_AUTOLOAD')
        try:
            if switching: os.environ['RGDS_FORCE_AUTOLOAD'] = '1'
            result = _run_once(core, app, data, rom, display_handoff, fresh_start=fresh_start, display=display)
        finally:
            if previous_autoload is None: os.environ.pop('RGDS_FORCE_AUTOLOAD', None)
            else: os.environ['RGDS_FORCE_AUTOLOAD'] = previous_autoload
        display_handoff = None
        if isinstance(result, SwitchGame):
            core, rom = result.core, result.rom
            fresh_start = False
            switching = True
            continue
        if result not in (75, 76, 77): return result
        fresh_start = result == 77
        # 75/76 saved a checkpoint to come back to: resume it whatever Auto load says.
        switching = result in (75, 76)
        # 76: the same engine with another renderer (3D resolution change).
        if fresh_start or result == 76: continue
        options = game_options(player_root(data), rom)
        defaults = read_fields(player_root(data) / 'preferences.ini')
        selection = options['core'] if options['core'] >= 0 else int(defaults.get('core', '4'))
        core = CORES[selection] if 0 <= selection < len(CORES) else core
        core = engine_for(rom, core)  # DSCore for DS games, RG DS Play for other systems


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("catalog", "launch", "plan"))
    parser.add_argument("--app", type=Path, required=True)
    parser.add_argument("--data", type=Path, default=Path("userdata"))
    parser.add_argument("--core", choices=CORES, default="rgds-experimental")
    parser.add_argument("--rom", type=Path)
    parser.add_argument("--display-handoff-fd", type=int, default=-1, help=argparse.SUPPRESS)
    args = parser.parse_args()
    try:
        if args.action == "catalog":
            print(json.dumps({core: str(find_binary(core, args.app) or "") for core in CORES}, indent=2))
            return 0
        if args.rom is None:
            parser.error("--rom is required for launch/plan")
        if args.action == "plan":
            plan = launch_plan(args.core, args.app.resolve(), args.data.resolve(), args.rom.resolve(), prepare=False)
            # A dry run must not print private inherited environment variables.
            print(json.dumps({"command": plan["command"], "cwd": plan["cwd"]}, indent=2))
            return 0
        if args.display_handoff_fd >= 0:
            with socket.socket(fileno=args.display_handoff_fd) as channel:
                return run(args.core, args.app.resolve(), args.data.resolve(), args.rom, channel)
        return run(args.core, args.app.resolve(), args.data.resolve(), args.rom)
    except (OSError, ValueError, zipfile.BadZipFile, subprocess.SubprocessError) as error:
        print("RGDS emulator: " + str(error), file=sys.stderr)
        if isinstance(error, dsiware.Unreadable) and args.action == "launch": launch_message(args.data, str(error))
        return 78 if isinstance(error, OSError) and error.errno == errno.EROFS else 1


if __name__ == "__main__":
    sys.exit(main())
