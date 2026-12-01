#!/usr/bin/env python3
"""Stage Pocket Native for the OS image: build/engines/pocket-native, which tools/own_os_build.py puts in the image as
/usr/share/rgds/engines/pocket-native (runtime/pocket_native.py engine()).

  stage_engine.py                 the engine build.sh made ($PN, ~/dev/pocket-native-rgds by default)
  stage_engine.py --from FOLDER   a folder holding pocket-native (and titles/), such as a handheld's engine copied out

What goes in: the pocket-native program, power.sh (tools/pocket_native/power.sh: the power mode decides the clocks),
each title's profile.toml (game settings the engine reads, no game data), and the licences. What stays out on
purpose: the titles' shader lists (shaders.txt) and code overrides, which only the kit uses when it builds a game,
and anything built from a game. Pocket Native's README forbids bundling game-derived files, and the same rule kept
Tanuki3DS's shader lists out of the public image. engine.json lists every file with its SHA-256; own_os_build.py
refuses files that do not match it.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
TARGET = ROOT / 'build/engines/pocket-native'
PN = Path(os.environ.get('PN', Path.home() / 'dev/pocket-native-rgds'))
BINARY = 'target/aarch64-unknown-linux-gnu/release/pocket-native'
LICENCES = ('LICENSE', 'CREDITS.md', 'assets/fonts/OFL.txt')
# the OS update is limited to 512 MiB (runtime/ota.py): the engine has to stay small
MAX_BYTES = 64 << 20


def aarch64_elf(path):
    head = path.read_bytes()[:20]
    return head[:4] == b'\x7fELF' and head[4] == 2 and int.from_bytes(head[18:20], 'little') == 183


def collect(source):
    """{name in the engine folder: the file to copy}"""
    binary = source / 'pocket-native'
    if not binary.is_file(): binary = source / BINARY
    if not binary.is_file(): raise SystemExit(f'No pocket-native in {source}: run tools/pocket_native/build.sh first.')
    if not aarch64_elf(binary): raise SystemExit(f'{binary} is not an aarch64 Linux program.')
    files = {'pocket-native': binary, 'power.sh': ROOT / 'tools/pocket_native/power.sh'}
    for profile in sorted((source / 'titles').glob('*/profile.toml')):
        files[f'titles/{profile.parent.name}/profile.toml'] = profile
    for licence in LICENCES:
        path = source / licence
        if path.is_file(): files[Path(licence).name] = path
    third = source / 'bin/aarch64/THIRD_PARTY_LICENSES.txt'
    if third.is_file(): files['THIRD_PARTY_LICENSES.txt'] = third
    return files


def stage(source, target=TARGET):
    files = collect(source)
    size = sum(path.stat().st_size for path in files.values())
    if size > MAX_BYTES:
        raise SystemExit(f'The engine is {size >> 20} MB: build it stripped (build.sh), the OS update has to fit.')
    if any(name.endswith('shaders.txt') for name in files): raise SystemExit('A shader list would be staged.')
    target.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=target.parent) as tmp:
        fresh = Path(tmp) / 'engine'
        record = {}
        for name, path in files.items():
            (fresh / name).parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(path, fresh / name)
            record[name] = hashlib.sha256((fresh / name).read_bytes()).hexdigest()
        for name in ('pocket-native', 'power.sh'):
            (fresh / name).chmod(0o755)
        revision = ''
        if (source / '.git').exists():
            run = subprocess.run(
                ['git', '-C', str(source), 'rev-parse', '--short', 'HEAD'], capture_output=True, text=True
            )
            revision = run.stdout.strip()
        (fresh / 'engine.json').write_text(json.dumps({'files': record, 'revision': revision}, indent=1) + '\n')
        if target.exists():
            old = target.with_name(target.name + '.previous')
            if old.exists(): shutil.rmtree(old)
            target.rename(old)
        fresh.rename(target)
    print(f'Pocket Native staged in {target} ({len(files)} files, {size >> 20} MB)')
    return target


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--from', dest='source', type=Path, default=PN)
    stage(parser.parse_args().source.resolve())


if __name__ == '__main__':
    main()
