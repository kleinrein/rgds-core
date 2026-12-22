#!/usr/bin/env python3
"""Build rgds-run, the C++ runtime that starts and watches games (docs/ARCHITECTURE.md#game-runner).

  python3 tools/build_runtime.py host     # build/host/rgds-run, for the tests
  python3 tools/build_runtime.py device   # build/device/rgds-run, AArch64 / glibc 2.17 like the launcher

One translation unit (src/runtime/run_main.cpp) with no SDL and no libraries beyond libc and libc++: seconds to build,
not the launcher's minutes. The record beside it (rgds-run.json) names the sources' digests; package.py checks it.
"""
import fcntl
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
SOURCE = "src/runtime/run_main.cpp"


def digest(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def source_snapshot():
    paths = [ROOT / "tools/build_runtime.py", ROOT / "src/platform/tanuki_scale.hpp",
             ROOT / "src/launcher/pocket_native.hpp"]
    paths += [path for path in (ROOT / "src/runtime").rglob("*") if path.suffix in (".cpp", ".hpp", ".h")]
    return {path.relative_to(ROOT).as_posix(): digest(path) for path in sorted(paths) if path.is_file()}


def command(target, output):
    flags = ["-std=c++17", "-Wall", "-Wextra", "-Werror", "-Isrc/runtime", SOURCE, "-o", str(output)]
    if target == "device":
        if not shutil.which("zig"): raise SystemExit("Zig is required for the AArch64 build.")
        return [
            "zig", "c++", "-target", "aarch64-linux-gnu.2.17", "-mcpu=cortex_a55", "-O2", "-Wl,--strip-all", "-ldl"
        ] + flags
    cmd = [os.environ.get("CXX", "clang++"), "-O1", "-g"] + flags
    if sys.platform != "darwin": cmd.append("-ldl")
    return cmd


def build(target, force=False):
    folder = ROOT / "build" / target
    folder.mkdir(parents=True, exist_ok=True)
    output, record_path = folder / "rgds-run", folder / "rgds-run.json"
    sources = source_snapshot()
    expected = command(target, "rgds-run")
    try:
        record = json.loads(record_path.read_text())
        if not force and record.get("sources") == sources and record.get("command") == expected and record.get(
            "sha256"
        ) == digest(output):
            print(f"{output.relative_to(ROOT)} is up to date.", flush=True)
            return output
    except (OSError, ValueError):
        pass
    env = os.environ.copy()
    env["ZIG_GLOBAL_CACHE_DIR"] = str(ROOT / ".cache" / "zig")
    env["ZIG_LOCAL_CACHE_DIR"] = str(ROOT / ".cache" / "zig-local")
    fd, candidate = tempfile.mkstemp(prefix=".rgds-run-", dir=folder)
    os.close(fd)
    try:
        print(f"Building {target}: {output.relative_to(ROOT)}", flush=True)
        subprocess.run(command(target, candidate), cwd=ROOT, env=env, check=True)
        if source_snapshot() != sources: raise SystemExit("Sources changed during compilation; build again.")
        os.chmod(candidate, 0o755)
        os.replace(candidate, output)
    finally:
        Path(candidate).unlink(missing_ok=True)
    record = {"schema": 1, "target": target, "sources": sources, "command": expected, "sha256": digest(output)}
    record_path.write_text(json.dumps(record, indent=1) + "\n")
    return output


def validate(folder):
    """For package.py: the device rgds-run matches today's sources."""
    folder = Path(folder)
    record = json.loads((folder / "rgds-run.json").read_text())
    if record.get("target") != "device" or record.get("sources") != source_snapshot():
        raise ValueError("rgds-run sources changed since the device build; run tools/build_runtime.py device")
    if digest(folder / "rgds-run") != record.get("sha256"):
        raise ValueError("rgds-run changed after it was built")
    return record


def main():
    args = [a for a in sys.argv[1:] if a != "--force"]
    if len(args) != 1 or args[0] not in ("host", "device"):
        raise SystemExit("Usage: tools/build_runtime.py host|device")
    lock = ROOT / ".cache/build-runtime.lock"
    lock.parent.mkdir(parents=True, exist_ok=True)
    with lock.open("a") as stream:
        fcntl.flock(stream.fileno(), fcntl.LOCK_EX)
        build(args[0], force="--force" in sys.argv)


if __name__ == "__main__":
    main()
