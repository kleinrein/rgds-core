#!/usr/bin/env python3
"""Build our own store apps (apps/*/) with rgds-appkit, for the Mac and for the handheld, and package them.

    python3 tools/build_apps.py [host|device|all] [--app ID]

Each app is a folder apps/<id>/ with app.ini, src/*.cpp and an icon (icon.png, or make_icon.py that draws it). The
kit (sdk/appkit) and the launcher's look it shares with RG DS Play's second screen (play/src/ui) are compiled in.
SDL is not linked: the kit loads it at run time, as the launcher does, so the device build needs only SDL's headers.

    host    clang++ with Homebrew's SDL2 headers   -> build/apps/host/<id>/ (run it from there)
    device  zig c++ for aarch64-linux-gnu.2.17, -mcpu=cortex_a55, the launcher's flags (tools/build.py)
            -> build/apps/device/<id>/ and build/apps/<id>.zip (folder <id>/ with app.ini, the program, the icon),
               which `python3 runtime/apps.py install` accepts; `apps.py check` runs on the staged folder.

Apps with included=1 in app.ini come with the system: tools/own_os_build.py calls stage_included() to put their
device zips in the release's apps-included/, and runtime/apps.py install_included installs them at the start.
"""
import argparse
import fcntl
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import sys
import time
import zipfile

ROOT = Path(__file__).resolve().parents[1]
KIT_SOURCES = (
    'sdk/appkit/src/appkit.cpp', 'sdk/appkit/src/keyboard.cpp', 'play/src/ui/canvas.cpp', 'play/src/ui/kit.cpp',
    'play/src/ui/look.cpp', 'play/src/ui/words.cpp'
)
KIT_INCLUDES = ('-Isrc', '-Iplay/src', '-Isdk/appkit/include')
DEVICE_TARGET = 'aarch64-linux-gnu.2.17'


def sdl_includes():
    if not shutil.which('sdl2-config'):
        raise SystemExit('SDL2 development headers required (brew install sdl2).')
    flags = shlex.split(subprocess.check_output(['sdl2-config', '--cflags'], text=True))
    return [flag for flag in flags if flag.startswith('-I')]


def apps(only=None):
    found = sorted(path.parent for path in (ROOT / 'apps').glob('*/app.ini'))
    if only:
        found = [path for path in found if path.name == only]
        if not found: raise SystemExit('No app %s in apps/.' % only)
    return found


def manifest(folder):
    fields = {}
    for line in (folder / 'app.ini').read_text(encoding='utf-8').splitlines():
        if '=' in line and not line.lstrip().startswith('#'):
            key, value = line.split('=', 1)
            fields[key.strip()] = value.strip()
    return fields


def compiler(target):
    if target == 'host':
        command = [os.environ.get('CXX', 'clang++'), '-std=c++17', '-O2', '-Wall', '-Wextra', '-Werror']
        return command + ([] if sys.platform == 'darwin' else ['-ldl']), os.environ.copy()
    if not shutil.which('zig'):
        return None, None
    # The device launcher's command line (tools/build.py), stripped as it is without llvm-objcopy.
    command = [
        'zig', 'c++', '-target', DEVICE_TARGET, '-mcpu=cortex_a55', '-std=c++17', '-O3', '-flto', '-Wall', '-Wextra',
        '-Werror', '-ldl', '-Wl,--strip-all'
    ]
    env = os.environ.copy()
    env['ZIG_GLOBAL_CACHE_DIR'] = str(ROOT / '.cache' / 'zig')
    env['ZIG_LOCAL_CACHE_DIR'] = str(ROOT / '.cache' / 'zig-local')
    return command, env


def newest(paths):
    return max((path.stat().st_mtime for path in paths if path.exists()), default=0)


def kit_inputs():
    files = [ROOT / source for source in KIT_SOURCES]
    for folder in ('sdk/appkit/include', 'play/src/ui', 'src/launcher', 'src/platform'):
        files += (ROOT / folder).rglob('*.hpp')
    return files


def record_inputs(record, command, env, sources):
    """Writes down the files the compiler really read, so a launcher header no app includes rebuilds no app."""
    listed = subprocess.run(
        [part for part in command if not part.startswith(('-Wl,', '-l', '-flto'))] + ['-MM', '-x', 'c++', '-'],
        cwd=ROOT,
        env=env,
        # Together on stdin: zig lists the headers of one source at a time.
        input=''.join('#include "%s"\n' % (ROOT / source) for source in sources),
        capture_output=True,
        text=True
    )
    if listed.returncode:
        print('  no list of its headers, so any of them rebuilds it: ' + listed.stderr.strip()[:200])
        record.unlink(missing_ok=True)
        return
    words = listed.stdout.replace('\\\n', ' ').split()
    record.write_text('\n'.join(sorted({word for word in words if (ROOT / word).is_file()})) + '\n')


def recorded_inputs(record):
    """The files of the last build, or None when there is no list or one of them is gone."""
    if not record.exists(): return None
    paths = [ROOT / line for line in record.read_text().splitlines()]
    return paths if paths and all(path.exists() for path in paths) else None


def icon(folder, staged):
    fields = manifest(folder)
    name = fields.get('icon', 'icon.png')
    source = folder / name
    if not source.exists() and (folder / 'make_icon.py').exists():
        subprocess.run([sys.executable, str(folder / 'make_icon.py'), str(source)], check=True, cwd=ROOT)
    if source.exists(): shutil.copy2(source, staged / name)


def build_app(folder, target, includes):
    """One build of an app at a time: tools/test.py runs parts of a test class side by side, and each asks for it."""
    locks = ROOT / 'build' / 'apps' / target
    locks.mkdir(parents=True, exist_ok=True)
    with open(locks / ('.' + folder.name + '.lock'), 'w') as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        return build_locked(folder, target, includes)


def build_locked(folder, target, includes):
    fields = manifest(folder)
    app_id, program = folder.name, fields.get('exec', folder.name)
    command, env = compiler(target)
    if command is None:
        print('zig not found: skipping the device build of %s.' % app_id)
        return None
    staged = ROOT / 'build' / 'apps' / target / app_id
    staged.mkdir(parents=True, exist_ok=True)
    output = staged / program
    sources = sorted((folder / 'src').glob('*.cpp'))
    own = sources + list((folder / 'src').glob('*.hpp')) + [ROOT / source for source in KIT_SOURCES]
    record = staged.parent / ('.' + app_id + '.inputs')
    recorded = recorded_inputs(record)
    inputs = own + (kit_inputs() if recorded is None else recorded)
    if output.exists() and output.stat().st_mtime >= newest(inputs) and not os.environ.get('RGDS_REBUILD'):
        print('%s is up to date.' % output.relative_to(ROOT))
    else:
        print('Building %s: %s' % (target, output.relative_to(ROOT)), flush=True)
        candidate = output.with_name('.' + program + '.tmp')
        began = time.time()
        command = command + includes + list(KIT_INCLUDES) + ['-I' + str((folder / 'src').relative_to(ROOT))]
        compiled = [str(source.relative_to(ROOT)) for source in sources] + list(KIT_SOURCES)
        subprocess.run(command + compiled + ['-o', str(candidate)], cwd=ROOT, env=env, check=True)
        record_inputs(record, command, env, compiled)
        if target == 'device':
            sys.path.insert(0, str(ROOT / 'tools'))
            from elf_abi import inspect_elf
            info = inspect_elf(candidate, source='RGDS app build')
            if info['machine'] != 'aarch64' or info['glibc_minimum'] != '2.17':
                candidate.unlink()
                raise SystemExit(
                    'Unexpected device ABI for %s: %s, glibc %s' % (app_id, info['machine'], info['glibc_minimum'])
                )
        candidate.chmod(0o755)
        os.utime(candidate, (began, began))  # a file saved while this compiled is newer, and builds again
        candidate.replace(output)
    shutil.copy2(folder / 'app.ini', staged / 'app.ini')
    icon(folder, staged)
    # The app's own translations (tr() in the kit): apps/<id>/locales/<language>.tsv.
    if (folder / 'locales').is_dir():
        shutil.copytree(folder / 'locales', staged / 'locales', dirs_exist_ok=True)
    # Files the program reads beside itself (the Terminal's baked fonts): apps/<id>/assets/.
    if (folder / 'assets').is_dir():
        shutil.copytree(folder / 'assets', staged / 'assets', dirs_exist_ok=True)
    check = subprocess.run(
        [sys.executable, str(ROOT / 'runtime/apps.py'), 'check',
         str(staged)], cwd=ROOT, capture_output=True, text=True
    )
    print('  apps.py check: ' + (check.stdout + check.stderr).strip())
    if check.returncode: raise SystemExit('apps.py check failed for %s' % staged)
    if target == 'device': return package(staged, app_id)
    return staged


def package(staged, app_id):
    """build/apps/<id>.zip: one folder <id>/ holding the staged files, programs marked executable."""
    archive = ROOT / 'build' / 'apps' / (app_id + '.zip')
    temporary = archive.with_suffix('.zip.tmp')
    with zipfile.ZipFile(temporary, 'w', zipfile.ZIP_DEFLATED) as zip_file:
        for path in sorted(staged.rglob('*')):
            if path.is_dir() or path.name.startswith('.'): continue
            info = zipfile.ZipInfo.from_file(path, app_id + '/' + path.relative_to(staged).as_posix())
            info.compress_type = zipfile.ZIP_DEFLATED
            mode = 0o755 if os.access(path, os.X_OK) else 0o644
            info.external_attr = (0o100000 | mode) << 16
            zip_file.writestr(info, path.read_bytes())
    temporary.replace(archive)
    print('  packaged %s' % archive.relative_to(ROOT))
    return archive


def included_apps():
    """The apps that come with the system (included=1 in app.ini)."""
    return [folder for folder in apps() if manifest(folder).get('included') == '1']


def stage_included(target):
    """Builds the device zip of every included app (up to date ones are not rebuilt) and puts it in `target` as
    <id>.zip, replacing what was there. Returns the ids."""
    target = Path(target)
    if target.exists(): shutil.rmtree(target)
    found = included_apps()
    if not found: return []
    target.mkdir(parents=True)
    includes = sdl_includes()
    for folder in found:
        archive = build_app(folder, 'device', includes)
        if archive is None:
            raise SystemExit('zig is needed to build %s, an app that comes with the system.' % folder.name)
        shutil.copy2(archive, target / archive.name)
    return [folder.name for folder in found]


def main():
    parser = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    parser.add_argument('target', nargs='?', default='all', choices=('host', 'device', 'all'))
    parser.add_argument('--app', help='only this app (its folder name)')
    args = parser.parse_args()
    includes = sdl_includes()
    targets = ('host', 'device') if args.target == 'all' else (args.target,)
    for folder in apps(args.app):
        for target in targets:
            build_app(folder, target, includes)
    return 0


if __name__ == '__main__':
    sys.exit(main())
