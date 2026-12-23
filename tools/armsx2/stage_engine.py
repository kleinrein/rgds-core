#!/usr/bin/env python3
"""Stage the PS2 engine (ARMSX2) for the OS image: build/engines/armsx2, which tools/own_os_build.py puts in the image as
/usr/share/rgds/engines/armsx2 (src/runtime/ps2_engine.hpp, docs/PLAY_CORES.md "ARMSX2 in the menu").

  stage_engine.py FOLDER --upstream TREE --profile ps2.profdata

FOLDER is an engine folder os/device-bench/ps2_engine.sh put together: the one played on a handheld, copied here. TREE is
ARMSX2 at the recipe's commit without our patches (what os/device-bench/ps2_arm_build.sh unpacks).

The core is GPL-3.0, so its source goes with it: source.tar.gz holds TREE, our patches, the build recipe and the
recording the tuned build uses. own_os_build.py moves that archive to the release's source file. The Namco arcade card
in ARMSX2's resources stays out of the engine. engine.json lists every file with its SHA-256.
"""
import argparse
import gzip
import hashlib
import io
import json
from pathlib import Path
import re
import shutil
import subprocess
import tarfile

ROOT = Path(__file__).resolve().parents[2]
TARGET = ROOT / 'build/engines/armsx2'
BENCH = ROOT / 'os/device-bench'
SOURCE = 'source.tar.gz'
PROGRAMS = Path(__file__).parent / 'gl_programs'  # SERIAL.txt, written with RGDS_PS2_PROGRAMS_OUT
BIOS = 'system/bios/OpenPS2BIOS-0.8.bin'
BIOS_SHA256 = '6d3237c86daf6572d020c26e61d9e4802283b051efee181ba74889b1d83436e4'
NEEDED = ('core.so', 'armsx2_libretro.so', 'system/armsx2-libretro.ini', BIOS, 'system/resources/GameIndex.yaml')
README = """The RG DS OS build of ARMSX2 (GPL-3.0, COPYING.GPLv3 in upstream.tar.gz).

upstream.tar.gz  github.com/ARMSX2/ARMSX2 at {revision}, without the Android, iOS and Qt parts
recipe/          our patches, the build script, and the adapter the player loads (core.so)
ps2.profdata     the recording the tuned build uses

On ARM64 Linux with clang 19:
  mkdir build && cp ps2.profdata build/ && cp upstream.tar.gz recipe/
  bash recipe/ps2_arm_build.sh build pgo
"""


def wanted(name):
    parts = Path(name).parts
    if any(p.startswith('.') for p in parts): return False
    if name.startswith('system/bios/'): return name.startswith('system/bios/OpenPS2BIOS-')  # never a console's own
    if name.startswith('system/resources/'): return parts[2] not in ('arcade', 'gl_programs')  # the latter: PROGRAMS
    return name in NEEDED or re.fullmatch(r'lib[\w-]+\.so(\.\d+)+', name) is not None


def add(tar, name, data, mode=0o644):
    info = tarfile.TarInfo(name)
    info.size, info.mode = len(data), mode
    tar.addfile(info, io.BytesIO(data))


def pack(entries):
    """A .tar.gz of (name, data, mode), the same bytes for the same content."""
    raw = io.BytesIO()
    with gzip.GzipFile(fileobj=raw, mode='wb', mtime=0) as packed, tarfile.open(fileobj=packed, mode='w') as tar:
        for name, data, mode in entries:
            add(tar, name, data, mode)
    return raw.getvalue()


def source_archive(upstream, profile, revision):
    tree = [
        ('armsx2/' + p.relative_to(upstream).as_posix(), p.read_bytes(), p.stat().st_mode & 0o755)
        for p in sorted(upstream.rglob('*')) if p.is_file()
    ]
    recipe = [
        *BENCH.glob('ps2_arm_*'), BENCH / 'ps2_armgles.c', BENCH / 'ps2_pace.c', BENCH / 'ps2_vice_pace.sh',
        BENCH / 'ps2_engine.sh', BENCH / 'rgds_prof.c'
    ]
    return pack(
        [
            ('README', README.format(revision=revision).encode(), 0o644), ('upstream.tar.gz', pack(tree), 0o644),
            ('ps2.profdata', profile.read_bytes(), 0o644),
            *(('recipe/' + p.name, p.read_bytes(), 0o644) for p in sorted(recipe))
        ]
    )


def stage(folder, upstream, profile, target=TARGET):
    names = [p.relative_to(folder).as_posix() for p in sorted(folder.rglob('*')) if p.is_file()]
    keep = [n for n in names if wanted(n)]
    missing = [n for n in NEEDED if n not in keep]
    if missing: raise SystemExit('Not a PS2 engine folder, missing ' + ', '.join(missing))
    if hashlib.sha256((folder / BIOS).read_bytes()).hexdigest() != BIOS_SHA256:
        raise SystemExit(f'{BIOS} is not the OpenPS2BIOS 0.8 release.')
    revision = re.search(r'^revision=([0-9a-f]{40})$', (BENCH / 'ps2_arm_build.sh').read_text(), re.M).group(1)
    if f'rgds-{revision[:10]}-pgo'.encode() not in (folder / 'armsx2_libretro.so').read_bytes():
        raise SystemExit("The core is not the tuned build (pgo) of the recipe's ARMSX2 commit.")
    # The last one is in tests/, which the build's setup reads: without it the released source cannot be built.
    whole = ('COPYING.GPLv3', 'pcsx2-libretro/Main.cpp', 'tests/ctest/core/StubHost.cpp')
    if not all((upstream / name).is_file() for name in whole):
        raise SystemExit(f'{upstream} is not a whole ARMSX2 source tree.')
    if (upstream / '.rgds-source').exists() or b'RGDS_' in (upstream / 'pcsx2/R5900.cpp').read_bytes():
        raise SystemExit(f'{upstream} has our patches in it already: give the tree without them.')
    if target.exists(): shutil.rmtree(target)
    for name in keep:
        (target / name).parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(folder / name, target / name)
    # Vice City's frame target and detail distance, from this checkout.
    (target / 'system/cheats').mkdir()
    subprocess.run(['sh', BENCH / 'ps2_vice_pace.sh', 'auto', target / 'system/cheats', '40'], check=True)
    # The programs each known game draws with, built while it starts (ps2_arm_preload.patch).
    shutil.copytree(PROGRAMS, target / 'system/resources/gl_programs')
    (target / 'licenses').mkdir()
    shutil.copyfile(upstream / 'COPYING.GPLv3', target / 'licenses/COPYING.GPLv3')
    shutil.copyfile(upstream / 'bin/docs/ThirdPartyLicenses.html', target / 'licenses/ThirdPartyLicenses.html')
    shutil.copyfile(Path(__file__).parent / 'OpenPS2BIOS-LICENSE', target / 'licenses/OpenPS2BIOS')
    shutil.copyfile(Path(__file__).parent / 'NOTICE', target / 'licenses/NOTICE')
    (target / SOURCE).write_bytes(source_archive(upstream, profile, revision))
    files = {
        p.relative_to(target).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
        for p in sorted(target.rglob('*')) if p.is_file()
    }
    record = {'revision': revision, 'files': files}
    (target / 'engine.json').write_text(json.dumps(record, indent=2, sort_keys=True) + '\n')
    return files, [n for n in names if n not in keep]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('folder', type=Path)
    parser.add_argument('--upstream', type=Path, required=True)
    parser.add_argument('--profile', type=Path, required=True)
    args = parser.parse_args()
    files, left = stage(args.folder.resolve(), args.upstream.resolve(), args.profile.resolve())
    size = sum((TARGET / n).stat().st_size for n in files if n != SOURCE)
    print(
        f'staged {len(files) - 1} files, {size >> 20} MB, and {(TARGET / SOURCE).stat().st_size >> 20} MB of source '
        f'in {TARGET.relative_to(ROOT)}'
    )
    if left: print('left out:', ', '.join(left[:20]) + (' ...' if len(left) > 20 else ''))


if __name__ == '__main__':
    main()
