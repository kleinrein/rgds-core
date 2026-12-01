#!/usr/bin/env python3
"""Lint RG DS's own C/C++ with clang-tidy (checks in .clang-tidy).

clang-tidy is pinned in requirements-format.txt and installed beside the formatters in .cache/format-tools. Each
program is linted as the build compiles it (one translation unit per .cpp, the same include paths), and a warning in
a header is reported once however many units include it. DSCore keeps upstream's code and is not linted here.

Existing warnings are recorded in tools/lint_baseline.tsv; the run fails only on warnings that are not in it, so the
code gets stricter one change at a time. Fixing a baselined warning needs nothing more than --update-baseline.

  python3 tools/lint.py                  lint everything, exit 1 on new warnings
  python3 tools/lint.py --changed        same, but only report files changed against HEAD (and new ones)
  python3 tools/lint.py --all            print every warning, baselined ones too
  python3 tools/lint.py --update-baseline   accept the current warnings as the baseline
  python3 tools/lint.py --deep           add the clang static analyzer (slow: minutes for the launcher)
  python3 tools/lint.py src/launcher     only report warnings under these paths

A unit that does not compile on this machine (missing SDL2, mGBA or rcheevos sources) is listed as skipped.

Each unit's result is kept in .cache/format-tools/lint-cache.json with the hash of every file it includes, its flags,
.clang-tidy and the pinned version; an unchanged unit is not linted again (--no-cache lints everything).
"""
import argparse
from collections import Counter
import hashlib
import json
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import os
import re
import shlex
import shutil
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import format as fmt  # noqa: E402  the pinned tool install lives there

ROOT = fmt.ROOT
BASELINE = ROOT / 'tools' / 'lint_baseline.tsv'
CACHE = fmt.TOOLS / 'lint-cache.json'
WARNING = re.compile(
    r'^(?P<path>[^\s:][^:]*):(?P<line>\d+):(?P<col>\d+): (?P<level>warning|error): (?P<message>.*?) '
    r'\[(?P<check>[\w.,-]+)\]$'
)


def sdl_includes():
    """-I for SDL2's own folder and its parent (sources include both <SDL.h> and <SDL2/SDL.h>)."""
    if not shutil.which('sdl2-config'):
        return []
    flags = [f for f in shlex.split(subprocess.check_output(['sdl2-config', '--cflags'], text=True)) if f[:2] == '-I']
    return flags + ['-I' + str(Path(f[2:]).parent) for f in flags]


def units():
    """(source, flags) for every translation unit, mirroring tools/build*.py."""
    sdl = sdl_includes()
    play = ['-Iplay/src', '-Isrc']
    cache = ROOT / '.cache'
    play_extra = [
        '-I' + str(cache / 'mgba-source/include'), '-I' + str(cache / 'rcheevos-source/include'),
        '-I' + str(cache / 'rcheevos-source/src'), '-Iplay/src/core/libretro', '-DRC_CLIENT_SUPPORTS_HASH'
    ]
    # mGBA's generated headers and defines, from the last host build of RG DS Play (tools/build_play.py host).
    mgba = ROOT / 'build/play/mgba-host'
    if (mgba / 'build.ninja').is_file():
        lines = (mgba / 'build.ninja').read_text().splitlines()
        defines = next((line for line in lines if line.startswith('  DEFINES = ')), '')
        play_extra += ['-I' + str(mgba / 'include'), *shlex.split(defines.split('=', 1)[1] if defines else '')]
    found = [
        ('src/launcher/main.cpp', sdl + ['-Isrc', '-Iplay/src']),
        (
            'src/platform/emulator_bridge.cpp',
            sdl + ['-Isrc', '-Iplay/src', '-DRGDS_MANUAL_READER', '-DPLAY_READER_STB_ZLIB']
        ),
        ('src/runtime/run_main.cpp', ['-Isrc/runtime', '-Isrc']),
        ('src/music/engine.cpp', sdl + ['-Isrc']),
    ]
    for source in sorted((ROOT / 'play/src').glob('*/*.cpp')):
        name = source.relative_to(ROOT).as_posix()
        if '/third_party/' not in name:
            found.append((name, sdl + play + play_extra))
    kit = ['-Isrc', '-Iplay/src', '-Isdk/appkit/include']
    for source in sorted((ROOT / 'sdk/appkit/src').glob('*.cpp')):
        found.append((source.relative_to(ROOT).as_posix(), sdl + kit))
    for source in sorted((ROOT / 'apps').glob('*/src/*.cpp')):
        name = source.relative_to(ROOT).as_posix()
        found.append((name, sdl + kit + ['-I' + str(source.parent.relative_to(ROOT))]))
    return found


def system_flags():
    if sys.platform == 'darwin':
        sdk = subprocess.run(['xcrun', '--show-sdk-path'], capture_output=True, text=True).stdout.strip()
        if sdk: return ['-isysroot', sdk]
    return []


def relative(path):
    resolved = Path(path)
    if not resolved.is_absolute(): resolved = ROOT / resolved
    try:
        return resolved.resolve().relative_to(ROOT).as_posix()
    except ValueError:
        return None


def lint_unit(unit, extra_checks, base_flags):
    """(source, warnings, skip_reason) with warnings as (path, line, check, message)."""
    source, flags = unit
    command = [str(fmt.tool('clang-tidy')), '--quiet', source]
    if extra_checks: command.append('--checks=' + extra_checks)
    command += ['--', '-std=c++17', *base_flags, *flags]
    result = subprocess.run(command, cwd=ROOT, capture_output=True, text=True, errors='replace')
    found, errors = [], []
    for raw in result.stdout.splitlines():
        match = WARNING.match(raw)
        if not match: continue
        if match['check'].startswith('clang-diagnostic-error') or match['level'] == 'error':
            errors.append(raw)
            continue
        path = relative(match['path'])
        if path is None: continue  # a system or SDK header
        found.append((path, int(match['line']), match['check'], match['message']))
    if errors:
        return source, [], errors[0].split(': error: ', 1)[-1]
    return source, found, None


def file_hash(path):
    try:
        return hashlib.sha256((ROOT / path).read_bytes()).hexdigest()
    except OSError:
        return None


def unit_key(unit, extra_checks, base_flags):
    """Everything about a unit's lint besides its included files: flags, checks, config and tool pins."""
    source, flags = unit
    digest = hashlib.sha256(json.dumps([source, flags, extra_checks, base_flags]).encode())
    for name in ('.clang-tidy', 'requirements-format.txt'):
        digest.update(name.encode() + b'\0' + (ROOT / name).read_bytes())
    return digest.hexdigest()


def dependencies(unit, base_flags):
    """{repository file: sha256} for the unit's source and every repository header it includes."""
    source, flags = unit
    command = [os.environ.get('CXX', 'clang++'), '-std=c++17', *base_flags, *flags, '-MM', '-MF', '-', source]
    result = subprocess.run(command, cwd=ROOT, capture_output=True, text=True, errors='replace')
    if result.returncode != 0:
        return None
    names = result.stdout.replace('\\\n', ' ').split(':', 1)[-1].split()
    found = {}
    for name in names:
        path = relative(name)
        if path is not None:
            found[path] = file_hash(path)
    return found


def cached_lint(unit, extra_checks, base_flags, cache):
    """lint_unit, or its remembered result when no input changed; also returns the cache entry to keep."""
    source = unit[0]
    k = unit_key(unit, extra_checks, base_flags)
    entry = cache.get(source)
    if entry and entry.get('key') == k and all(file_hash(p) == h for p, h in entry['deps'].items()):
        return (source, [tuple(w) for w in entry['warnings']], None), entry
    deps = dependencies(unit, base_flags)
    result = lint_unit(unit, extra_checks, base_flags)
    # A skipped unit is not remembered: what it lacked (an mGBA checkout, SDL2) is not among its files.
    if result[2] or deps is None or any(h is None for h in deps.values()):
        return result, None
    # Read the files again: one edited while clang-tidy ran must not be remembered as linted.
    if any(file_hash(p) != h for p, h in deps.items()):
        return result, None
    return result, {'key': k, 'deps': deps, 'warnings': [list(w) for w in result[1]]}


def read_cache():
    try:
        data = json.loads(CACHE.read_text())
        return data if isinstance(data, dict) else {}
    except (OSError, ValueError):
        return {}


def write_cache(cache):
    CACHE.parent.mkdir(parents=True, exist_ok=True)
    pending = CACHE.with_name(f'.lint-cache-{os.getpid()}.json')
    pending.write_text(json.dumps(cache, sort_keys=True))
    os.replace(pending, CACHE)


def key(warning):
    """Baseline key: no line number, so edits elsewhere in a file do not resurface its old warnings."""
    path, _, check, message = warning
    return f'{path}\t{check}\t{message}'


def read_baseline():
    if not BASELINE.is_file(): return Counter()
    lines = [line for line in BASELINE.read_text().splitlines() if line and not line.startswith('#')]
    counts = Counter()
    for line in lines:
        count, _, rest = line.partition('\t')
        counts[rest] += int(count)
    return counts


def write_baseline(counts):
    header = (
        '# Known clang-tidy warnings (tools/lint.py): count, file, check, message. New warnings fail the lint;\n'
        '# these do not. Shrink it by fixing them, then: python3 tools/lint.py --update-baseline\n'
    )
    body = ''.join(f'{n}\t{k}\n' for k, n in sorted(counts.items()))
    BASELINE.write_text(header + body)


def changed_files():
    names = fmt.git_files('diff', '--name-only', '--diff-filter=d', 'HEAD')
    return set(names + fmt.git_files('ls-files', '--others', '--exclude-standard'))


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--changed', action='store_true', help='only report files changed against HEAD, plus new ones')
    parser.add_argument('--all', action='store_true', help='print baselined warnings as well')
    parser.add_argument('--update-baseline', action='store_true', help='write the current warnings as the baseline')
    parser.add_argument('--deep', action='store_true', help='also run the clang static analyzer (slow)')
    parser.add_argument('-j', '--jobs', type=int, default=os.cpu_count() or 4)
    parser.add_argument('--no-cache', action='store_true', help='lint every unit, ignoring lint-cache.json')
    parser.add_argument('paths', nargs='*', help='only report warnings under these paths (repository-relative)')
    args = parser.parse_args(argv)
    if args.update_baseline and (args.changed or args.paths):
        parser.error('--update-baseline needs the whole tree: drop --changed and paths')

    fmt.ensure_tools()
    extra = '-*,clang-analyzer-*,-clang-analyzer-security.insecureAPI.*' if args.deep else ''
    if extra:
        # --checks replaces the list; keep .clang-tidy's and add the analyzer on top.
        config = subprocess.run(
            [str(fmt.tool('clang-tidy')), '--dump-config'], cwd=ROOT, capture_output=True, text=True
        ).stdout
        listed = re.search(r"Checks:\s*'([^']*)'", config)
        extra = (listed[1] if listed else '') + ',clang-analyzer-*,-clang-analyzer-security.insecureAPI.*'
    base_flags = system_flags()
    todo = units()
    print(f'clang-tidy: {len(todo)} units on {args.jobs} jobs ...', file=sys.stderr, flush=True)
    cache = {} if args.no_cache else read_cache()
    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        pairs = list(pool.map(lambda unit: cached_lint(unit, extra, base_flags, cache), todo))
    results = [result for result, _ in pairs]
    fresh = dict(read_cache())
    for (source, _, _), entry in pairs:
        if entry is None:
            fresh.pop(source, None)
        else:
            fresh[source] = entry
    write_cache(fresh)
    reused = sum(1 for (source, _, _), entry in pairs if entry is not None and cache.get(source) is entry)
    if reused:
        print(f'clang-tidy: {reused} unchanged units from the cache', file=sys.stderr)

    skipped = [(source, reason) for source, _, reason in results if reason]
    seen, warnings = set(), []
    for _, found, _ in results:
        for warning in found:
            if warning in seen: continue
            seen.add(warning)
            warnings.append(warning)
    warnings.sort()
    for source, reason in skipped:
        print(f'skipped {source}: does not compile here ({reason})', file=sys.stderr)

    if args.update_baseline:
        if skipped:
            print('Not writing the baseline: skipped units would drop their warnings from it.', file=sys.stderr)
            return 2
        counts = Counter(key(w) for w in warnings)
        write_baseline(counts)
        print(f'Baseline: {sum(counts.values())} warnings in {BASELINE.relative_to(ROOT)}.', file=sys.stderr)
        return 0

    only = changed_files() if args.changed else None
    roots = [relative(p) for p in args.paths]

    def wanted(path):
        if only is not None and path not in only: return False
        return not roots or any(r == '.' or path == r or path.startswith(r.rstrip('/') + '/') for r in roots if r)

    # Spend the baseline per key in line order: the first N of a key are known, any beyond that are new.
    allowance = read_baseline()
    new, known = [], []
    for warning in warnings:
        k = key(warning)
        if allowance[k] > 0:
            allowance[k] -= 1
            known.append(warning)
        else:
            new.append(warning)
    shown = [w for w in (warnings if args.all else new) if wanted(w[0])]
    for path, line, check, message in shown:
        print(f'{path}:{line}: {message} [{check}]')
    new_here = [w for w in new if wanted(w[0])]
    gone = sum(allowance.values())
    print(
        f'{len(new_here)} new, {len([w for w in known if wanted(w[0])])} baselined'
        f'{f", {len(skipped)} units skipped" if skipped else ""}.',
        file=sys.stderr
    )
    if gone and not skipped and only is None and not roots:
        print(f'{gone} baselined warnings no longer fire: python3 tools/lint.py --update-baseline', file=sys.stderr)
    return 1 if new_here else 0


if __name__ == '__main__':
    sys.exit(main())
