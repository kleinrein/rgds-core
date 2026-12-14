#!/usr/bin/env python3
"""The Python game runner rgds-run replaced (src/runtime, docs/ARCHITECTURE.md#game-runner). It is not shipped: the
tests compare rgds-run with it, and hold the save, sleep and switch rules both must follow."""
import argparse
from datetime import datetime, timezone
import errno
import os
from pathlib import Path
import shutil
import signal
import socket
import subprocess
import sys
import time
import zipfile

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'runtime'))
import emulators
from audio import VolumeWatch
from engine_log import EngineLog
from game_menu import GameMenu, MenuInput, SwitchGame
from hud_theme import hud_theme, hud_words
from library import playtime, record_playtime
from profiles import check_plan
from records import write_record


def launch_message(data, message):
    """The words the launcher shows instead of "LAUNCH ERROR 1" (src/launcher/game_launch.hpp reads this file)."""
    try:
        target = emulators.player_root(Path(data).resolve()) / "emulators/rgds-play/launch-message.txt"
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text(message[:90] + "\n", encoding="utf-8")
    except (OSError, ValueError):
        pass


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
    folder = Path(player) / 'library' / emulators.game_key(rom)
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
        result = emulators.read_fields(Path(str(control) + '.result'))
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
    player = emulators.player_root(data)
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
        with emulators.activity_lock(data):
            record = {"pid": os.getpid(), "start": emulators.process_identity(os.getpid()), "core": core}
            write_record(marker, record)
        from quick_resume import invalidate
        invalidate(player)
        # A game held behind Home comes back if it is this one; anything else ends it first (its RAM and GPU).
        import held_game
        held = held_game.find(data)
        if held and (fresh_start or held.get('core') != core or held.get('rom') != str(original_rom)):
            held_game.end(data)
            held = None
        rom = emulators.resolve_rom(rom, data, core)
        from save_guard import protect
        protect(player, core, rom, original_rom, build=app.name)
        plan = emulators.launch_plan(core, app, data, rom, identity=original_rom, fresh_start=fresh_start)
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
        options = emulators.game_options(emulators.player_root(data), rom)
        defaults = emulators.read_fields(emulators.player_root(data) / 'preferences.ini')
        selection = options['core'] if options['core'] >= 0 else int(defaults.get('core', '4'))
        core = emulators.CORES[selection] if 0 <= selection < len(emulators.CORES) else core
        core = engine_for(rom, core)  # DSCore for DS games, RG DS Play for other systems


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("launch",))
    parser.add_argument("--app", type=Path, required=True)
    parser.add_argument("--data", type=Path, default=Path("userdata"))
    parser.add_argument("--core", choices=emulators.CORES, default="rgds-experimental")
    parser.add_argument("--rom", type=Path, required=True)
    parser.add_argument("--display-handoff-fd", type=int, default=-1)
    args = parser.parse_args()
    try:
        if args.display_handoff_fd >= 0:
            with socket.socket(fileno=args.display_handoff_fd) as channel:
                return run(args.core, args.app.resolve(), args.data.resolve(), args.rom, channel)
        return run(args.core, args.app.resolve(), args.data.resolve(), args.rom)
    except (OSError, ValueError, zipfile.BadZipFile, subprocess.SubprocessError) as error:
        print("RGDS emulator: " + str(error), file=sys.stderr)
        if isinstance(error, (emulators.dsiware.Unreadable, emulators.BadGameFile)):
            launch_message(args.data, str(error))
        return 78 if isinstance(error, OSError) and error.errno == errno.EROFS else 1


if __name__ == "__main__":
    sys.exit(main())
