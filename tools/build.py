#!/usr/bin/env python3
"""Build with installed SDL2 headers; the application loads SDL at runtime."""
import os
import fcntl
import hashlib
import json
from pathlib import Path
import shlex
import shutil
import struct
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

ROOT = Path(__file__).resolve().parents[1]
BRIDGE_EXPORTS = {
    "SDL_Init", "SDL_IsGameController", "SDL_RenderCopy", "SDL_RenderCopyEx", "SDL_RenderPresent", "SDL_GL_SwapWindow",
    "SDL_PollEvent", "SDL_OpenAudioDevice", "SDL_PauseAudioDevice", "SDL_JoystickGetButton",
    "SDL_GameControllerGetButton", "SDL_GetKeyboardState", "SDL_PeepEvents", "read", "ioctl", "kill", "snd_pcm_open",
    "rgds_present_canvas", "rgds_hd_picture", "rgds_shader_live", "rgds_play_screen", "rgds_rumble", "rgds_toast"
}
# The bridge draws a DS game's manual with RG DS Play's reader (src/platform/manual_reading.hpp) and its companion
# with the player's kit (src/platform/ds_companion.hpp). There is no zlib
# to link in this build: the reader inflates with stb_image (PLAY_READER_STB_ZLIB).
READER_SOURCES = (
    "play/src/reader/manual.cpp", "play/src/reader/pages.cpp", "play/src/third_party/stb_image.cpp",
    "play/src/ds/cartridge.cpp", "play/src/ds/pokemon_book.cpp", "play/src/ds/pokemon_screen.cpp",
    "play/src/ds/pokemon_team.cpp", "play/src/ui/canvas.cpp", "play/src/ui/kit.cpp", "play/src/ui/look.cpp", "play/src/ui/words.cpp"
)
READER_FLAGS = ("-DRGDS_MANUAL_READER", "-DPLAY_READER_STB_ZLIB", "-Iplay/src")
# What those include from outside play/src/ui.
READER_HEADERS = (
    "play/src/ds/cartridge.hpp", "play/src/ds/pokemon_book.hpp", "play/src/ds/pokemon_screen.hpp",
    "play/src/ds/pokemon_team.hpp", "play/src/reader/manual.hpp", "play/src/reader/pages.hpp", "play/src/third_party/stb_image.h",
    "play/src/companion/profile.hpp", "play/src/companion/touch.hpp", "play/src/companion/view.hpp",
    "play/src/core/core.hpp"
)


def llvm_objcopy():
    for name in ("llvm-objcopy", "/opt/homebrew/opt/llvm/bin/llvm-objcopy"):
        if shutil.which(name): return name
    return None


def keep_symbols(objcopy, binary, name):
    """Ship it stripped, and keep its symbols under its build id for tools/symbolize_crash.py."""
    data = binary.read_bytes()
    note = data.find(struct.pack("<III", 4, 20, 3) + b"GNU\0")
    if note < 0: raise ValueError("No build id: " + name)
    build_id = data[note + 16:note + 36].hex()
    folder = ROOT / "dist/symbols"
    folder.mkdir(parents=True, exist_ok=True)
    subprocess.run([objcopy, "--only-keep-debug", str(binary), str(folder / f"{name}-{build_id}.debug")], check=True)
    subprocess.run([objcopy, "--strip-all", str(binary)], check=True)


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def source_snapshot():
    paths = [ROOT / "tools/build.py", ROOT / "tools/bridge.exports"]
    # src/runtime is rgds-run's (tools/build_runtime.py): the launcher does not include it.
    paths += [
        path for path in (ROOT / "src").rglob("*")
        if path.suffix in (".cpp", ".hpp", ".h") and not path.relative_to(ROOT).as_posix().startswith("src/runtime/")
    ]
    # The launcher draws with the player's canvas and frames (photo mode, the frame lists): play/src/ui is its source too.
    paths += [path for path in (ROOT / "play/src/ui").glob("*") if path.suffix in (".cpp", ".hpp", ".h")]
    # And the bridge reads manuals with the player's reader.
    paths += [ROOT / name for name in (*READER_SOURCES, *READER_HEADERS) if not name.startswith("play/src/ui/")]
    return {path.relative_to(ROOT).as_posix(): digest(path) for path in sorted(paths) if path.is_file()}


def validate_build(directory):
    directory = Path(directory)
    try:
        record = json.loads((directory / "build.json").read_text())
    except (OSError, ValueError) as error:
        raise ValueError("Missing/invalid RGDS build record; rebuild the device target") from error
    if record.get("schema") != 1 or record.get("target") != "aarch64-linux-gnu.2.17" or record.get(
        "sources"
    ) != source_snapshot():
        raise ValueError("RGDS sources changed since the device build; rebuild before packaging")
    expected = {"rgds-launcher", "librgdsbridge.so"}
    if set(record.get("artifacts", {})) != expected:
        raise ValueError("Incomplete RGDS build record")
    for name, info in record["artifacts"].items():
        if digest(directory / name) != info.get("sha256"):
            raise ValueError("RGDS build changed after compilation: " + name)
    return record


def up_to_date(target, directory, commands, sources):
    """The last build's record names these exact sources and compile commands, and its binaries are untouched."""
    try:
        record = json.loads((directory / "build.json").read_text())
    except (OSError, ValueError):
        return False
    if record.get("sources") != sources or record.get("commands") != commands:
        return False
    if target == "device" and record.get("compiler") != subprocess.check_output(["zig", "version"], text=True).strip():
        return False
    artifacts = record.get("artifacts", {})
    if set(artifacts) != {Path(name).name for name in commands}:
        return False
    return all(
        (directory / name).is_file() and digest(directory / name) == info.get("sha256")
        for name, info in artifacts.items()
    )


def publish(candidates, record, directory):
    """Restore the previous pair if publication fails after the first rename."""
    pending = directory / ".build.json.pending"
    backups = {}
    try:
        pending.write_text(json.dumps(record, indent=2, sort_keys=True) + "\n")
        replacements = dict(candidates)
        replacements[directory / "build.json"] = pending
        for destination in replacements:
            if destination.exists():
                fd, name = tempfile.mkstemp(prefix=".rollback-", dir=directory)
                os.close(fd)
                backup = Path(name)
                backups[destination] = backup
                shutil.copy2(destination, backup)
            else:
                backups[destination] = None
        try:
            for destination, candidate in replacements.items():
                os.replace(candidate, destination)
        except BaseException:
            for destination, backup in backups.items():
                if backup is None: destination.unlink(missing_ok=True)
                else: os.replace(backup, destination)
            raise
    finally:
        pending.unlink(missing_ok=True)
        for backup in backups.values():
            if backup is not None: backup.unlink(missing_ok=True)


def build(target):
    if not shutil.which("sdl2-config"):
        raise SystemExit("SDL2 development headers required. Install SDL2 or provide sdl2-config on PATH.")
    includes = [
        flag for flag in shlex.split(subprocess.check_output(["sdl2-config", "--cflags"], text=True))
        if flag.startswith("-I")
    ]
    output = ROOT / "build" / target / "rgds-launcher"
    output.parent.mkdir(parents=True, exist_ok=True)
    cmd = [os.environ.get("CXX", "clang++"), "-std=c++17", "-O3", "-Wall", "-Wextra", "-Werror"]
    env = os.environ.copy()
    objcopy = llvm_objcopy() if target == "device" else None
    if target == "device":
        if not shutil.which("zig"):
            raise SystemExit("Zig is required for the initial AArch64 cross build.")
        # Zig supplies its static libc++ runtime itself.
        cmd = [
            "zig", "c++", "-target", "aarch64-linux-gnu.2.17", "-mcpu=cortex_a55", "-std=c++17", "-O3", "-flto",
            "-Wall", "-Wextra", "-Werror", "-ldl"
        ]
        # Without llvm-objcopy (brew install llvm) the build still works; its crash records stay bare addresses.
        if objcopy: cmd += ["-g", "-fno-omit-frame-pointer", "-Wl,--build-id=sha1"]
        else:
            cmd += ["-Wl,--strip-all"]
            print("llvm-objcopy not found: this build keeps no crash symbols.", flush=True)
        env["ZIG_GLOBAL_CACHE_DIR"] = str(ROOT / ".cache" / "zig")
        env["ZIG_LOCAL_CACHE_DIR"] = str(ROOT / ".cache" / "zig-local")
    elif sys.platform != "darwin":
        cmd += ["-ldl"]
    # Build the pair before publishing either artifact. A bridge compilation
    # failure cannot replace the launcher with a mismatched new version.
    sources = source_snapshot()
    candidates = {}
    commands = {}
    jobs = [(output, "src/launcher/main.cpp", ["-Iplay/src", "play/src/third_party/stb_image.cpp"])]
    if target == "device":
        jobs.append(
            (
                output.parent / "librgdsbridge.so", "src/platform/emulator_bridge.cpp", [
                    "-shared", "-fPIC", "-Wl,--version-script=" + str(ROOT / "tools/bridge.exports"), *READER_FLAGS,
                    *READER_SOURCES
                ]
            )
        )
    expected = {
        destination.name: cmd + extra + includes + ["-Isrc", source, "-o", destination.name]
        for destination, source, extra in jobs
    }
    # A make image / make push with nothing changed skips the launcher's 3-minute -O3 -flto compile.
    # RGDS_REBUILD=1 compiles anyway.
    if not os.environ.get("RGDS_REBUILD") and up_to_date(target, output.parent, expected, sources):
        print(f"{output.relative_to(ROOT)} is up to date.", flush=True)
        return
    print(f"Building {target}: {output.relative_to(ROOT)}", flush=True)
    try:
        for destination, source, extra in jobs:
            fd, candidate = tempfile.mkstemp(
                prefix=".launcher-" if destination == output else ".bridge-", dir=output.parent
            )
            os.close(fd)
            candidates[destination] = Path(candidate)
        # The launcher and the bridge compile side by side; the pair is published only if both succeed.
        with ThreadPoolExecutor(len(jobs)) as pool:
            futures = [
                pool.submit(
                    subprocess.run,
                    cmd + extra + includes +
                    ["-Isrc", source, "-o", str(candidates[destination])],
                    cwd=ROOT,
                    env=env,
                    check=True
                ) for destination, source, extra in jobs
            ]
        for future in futures:
            future.result()
        for destination, source, extra in jobs:
            candidate = str(candidates[destination])
            # Crash records name the launcher's build id. Zig 0.13 writes no build id into a shared library, so the
            # bridge is only stripped.
            if objcopy and destination == output: keep_symbols(objcopy, Path(candidate), destination.name)
            elif objcopy: subprocess.run([objcopy, "--strip-all", candidate], check=True)
            commands[destination.name] = expected[destination.name]
        if source_snapshot() != sources:
            raise ValueError("Sources changed during compilation; rebuild once edits settle")
        record = {
            "schema": 1,
            "target": "aarch64-linux-gnu.2.17" if target == "device" else "host",
            "sources": sources,
            "commands": commands,
            "artifacts": {}
        }
        if target == "device":
            if __package__: from .elf_abi import inspect_elf
            else: from elf_abi import inspect_elf
            for destination, candidate in candidates.items():
                info = inspect_elf(candidate, source="RGDS source build", symbols=destination.name.endswith(".so"))
                if info["machine"] != "aarch64" or info["glibc_minimum"] != "2.17":
                    raise ValueError("Unexpected device build ABI: " + destination.name)
                if "exports" in info and any(
                    not name.startswith(("SDL_", "gl")) and name not in BRIDGE_EXPORTS for name in info["exports"]
                ):
                    raise ValueError("The bridge exports private runtime symbols")
                if destination.name.endswith(".so") and not BRIDGE_EXPORTS.issubset(info.get("exports", [])):
                    raise ValueError("The bridge is missing required emulator hooks")
                record["artifacts"][destination.name] = info
            record["compiler"] = subprocess.check_output(["zig", "version"], text=True).strip()
        else:
            record["artifacts"] = {path.name: {"sha256": digest(candidate)} for path, candidate in candidates.items()}
        publish(candidates, record, output.parent)
    finally:
        for candidate in candidates.values():
            candidate.unlink(missing_ok=True)
    print(
        "Device ABI target: Linux AArch64 / glibc 2.17; vendor SDL2 compatibility still requires the card." if target ==
        "device" else "Host build ready."
    )


def main():
    target = sys.argv[1] if len(sys.argv) == 2 else ""
    if target not in ("host", "device"):
        raise SystemExit("Usage: tools/build.py host|device")
    lock = ROOT / ".cache/build.lock"
    lock.parent.mkdir(parents=True, exist_ok=True)
    with lock.open("a") as stream:
        fcntl.flock(stream.fileno(), fcntl.LOCK_EX)
        build(target)


if __name__ == "__main__":
    main()
