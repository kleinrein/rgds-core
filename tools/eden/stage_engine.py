#!/usr/bin/env python3
"""Stage the Switch engine (Eden) for the OS image: build/engines/eden, which tools/own_os_build.py puts in the image as
/usr/share/rgds/engines/eden (src/runtime/plan_impl.hpp switch_engine, docs/SYSTEMS.md "Nintendo Switch").

  stage_engine.py WORK

WORK holds src (Eden with our changes, its CPM cache in src/.cache/cpm), and engine (eden-panels and lib, as played on a
handheld). run.sh, base.ini and panfrost.json come from this folder.

Eden is GPL-3.0, so its source goes with it: source.tar.gz holds the tree the program was built from, every library
linked into it and the build recipe. own_os_build.py moves that archive to the release's source file. No keys, firmware
or games are ever staged: only the files named here. engine.json lists every file with its SHA-256.
"""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import tarfile

ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent
TARGET = ROOT / 'build/engines/eden'
SOURCE = 'source.tar.gz'
OWN = ('run.sh', 'base.ini', 'panfrost.json')
BUILT = ('eden-panels', 'lib/libvulkan.so.1', 'lib/libzstd.so.1')
RECIPE = ('configure.sh', 'build.sh', 'rgds-headless.patch', 'NOTICE', *OWN)
README = """The RG DS OS build of Eden (GPL-3.0, eden/LICENSE.txt), changed for the RG DS and RG DS Plus.

Eden is https://git.eden-emu.dev/eden-emu/eden at {revision}. This is not an official Eden
build: do not report its faults to the Eden project.

eden/                the tree the program was built from, our changes in it (also recipe/rgds-headless.patch)
eden/.cache/cpm/     the libraries linked into it, as downloaded by its build
recipe/              the build scripts, and the files beside the program

On ARM64 Linux with clang 19 and cmake: put eden in a folder as src, then
  EDEN_WORK=that-folder bash recipe/configure.sh && EDEN_WORK=that-folder bash recipe/build.sh
The program is build/bin/eden-cli, installed as eden-panels.
"""


def without_home(data):
    """The program without the name of the builder's home folder, which its log messages carry: same length, so nothing
    in the file moves."""
    home = str(Path.home()).encode()
    neutral = b'/build'.ljust(len(home), b'_')[:len(home)]
    return data.replace(home, neutral)


def sources(src):
    """(name in the archive, path) of Eden's own files and its libraries."""
    listed = subprocess.run(['git', '-C', str(src), 'ls-files', '-z', '-c', '-o', '--exclude-standard'],
                            check=True, capture_output=True).stdout.decode().split('\0')
    names = {n for n in listed if n and (src / n).is_file()}
    cpm = src / '.cache/cpm'
    names |= {p.relative_to(src).as_posix() for p in cpm.rglob('*')
              if (p.is_file() or p.is_symlink()) and '.git' not in p.relative_to(cpm).parts}
    return [('eden/' + n, src / n) for n in sorted(names)]


def archive(src, out):
    revision = subprocess.run(['git', '-C', str(src), 'rev-parse', 'HEAD'], check=True, capture_output=True,
                              text=True).stdout.strip()

    def plain(info):
        info.uid = info.gid = 0
        info.uname = info.gname = ''
        return info

    readme = out.parent / 'README.source'
    readme.write_text(README.format(revision=revision))
    with tarfile.open(out, 'w:gz', compresslevel=6) as tar:
        tar.add(readme, 'README', filter=plain)
        for name in RECIPE: tar.add(HERE / name, 'recipe/' + name, filter=plain)
        for name, path in sources(src): tar.add(path, name, recursive=False, filter=plain)
    readme.unlink()


def notice(cpm):
    """NOTICE and the licence of every linked library."""
    parts = [(HERE / 'NOTICE').read_text()]
    for library in sorted(cpm.glob('*/*')):
        found = [p for p in sorted(library.iterdir()) if p.is_file() and p.name.lower().startswith(('licen', 'copying'))]
        if not found and library.parent.name != 'nx_tzdb': raise SystemExit(f'{library} has no licence file.')
        for path in found:
            title = f'{library.parent.name} {library.name}: {path.name}'
            parts.append(f'{title}\n{"=" * len(title)}\n\n{path.read_text(errors="replace").strip()}\n')
    return '\n\n'.join(parts)


def stage(work, target=TARGET):
    src, engine = work / 'src', work / 'engine'
    missing = [str(p) for p in (*(engine / n for n in BUILT), src / 'LICENSE.txt', src / '.cache/cpm') if not p.exists()]
    if missing: raise SystemExit('Not an Eden build, missing ' + ', '.join(missing))
    if target.exists(): shutil.rmtree(target)
    for name in BUILT:
        (target / name).parent.mkdir(parents=True, exist_ok=True)
        (target / name).write_bytes(without_home((engine / name).read_bytes()))
    for name in OWN: shutil.copyfile(HERE / name, target / name)
    for name in ('run.sh', 'eden-panels'): (target / name).chmod(0o755)
    (target / 'licenses').mkdir()
    shutil.copyfile(src / 'LICENSE.txt', target / 'licenses/LICENSE.txt')
    (target / 'licenses/NOTICE').write_text(notice(src / '.cache/cpm'))
    for path in sorted((src / 'LICENSES').glob('*.txt')): shutil.copyfile(path, target / 'licenses' / path.name)
    archive(src, target / SOURCE)
    files = {p.relative_to(target).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
             for p in sorted(target.rglob('*')) if p.is_file()}
    (target / 'engine.json').write_text(json.dumps(dict(files=files), indent=2, sort_keys=True) + '\n')
    size = sum((target / n).stat().st_size for n in files if n != SOURCE)
    print(f'{target}: {len(files)} files, {size >> 20} MB and {(target / SOURCE).stat().st_size >> 20} MB of source')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('work', type=Path)
    stage(parser.parse_args().work.resolve())
