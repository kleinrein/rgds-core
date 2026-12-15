#!/usr/bin/env python3
"""Create and preview CORE Worlds using the host launcher's own pack loader."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
WORLDS = ROOT / 'themes/worlds'
LAUNCHER = ROOT / 'build/host/rgds-launcher'
PAGES = ('home', 'settings', 'theme', 'display', 'motion', 'brightness', 'power', 'battery', 'sound', 'vibration',
         'controls', 'connectivity', 'system', 'library', 'album', 'journal', 'files', 'achievements', 'updates')


def pack_id(value):
    if not re.fullmatch('[a-z0-9_-]{1,48}', value):
        raise argparse.ArgumentTypeError('Use 1–48 lowercase letters, numbers, underscores or hyphens.')
    return value


def create(name, source):
    dest = WORLDS / name
    if dest.exists():
        raise SystemExit(f'{dest} already exists')
    shutil.copytree(WORLDS / source, dest)
    manifest = dest / 'world.ini'
    title = name.replace('_', ' ').replace('-', ' ').title().strip()[:24] or 'New World'
    manifest.write_text(re.sub('^name=.*$', f'name={title}', manifest.read_text(), flags=re.M))
    print(dest)


def preview(name, pages, dark):
    if not LAUNCHER.exists():
        raise SystemExit('Build the launcher with python3 tools/build.py host first.')
    if not (WORLDS / name).is_dir():
        raise SystemExit(f'No pack named {name}')
    output = ROOT / 'build/worlds' / name / ('dark' if dark else 'light')
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as temp:
        data = Path(temp)
        (data / 'ui.ini').write_text(f'schema=1\nworld={name}\nanimations=0\nmenu_music=0\nmenu_sounds=0\n')
        report = data / 'report.json'
        shot = data / 'screen.bmp'
        for page in pages or PAGES:
            entry = ['--home'] if page == 'home' else ['--settings']
            if page not in ('settings', 'home'):
                entry += ['--section', page]
            run = subprocess.run(
                [LAUNCHER, '--preview', '--data', data, '--frames', '8', '--mode', 'dark' if dark else 'light',
                 '--cache-report', report, '--screenshot', shot, *entry],
                cwd=ROOT, env=dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy'),
                capture_output=True, text=True, timeout=20
            )
            if run.returncode:
                raise SystemExit(run.stderr or run.stdout or 'Preview failed')
            result = json.loads(report.read_text())
            if result.get('world_id') != name:
                raise SystemExit(f'Launcher did not load {name}. Check the manifest and layout files.\n{run.stderr}')
            target = output / (page + '.bmp')
            shutil.copyfile(shot, target)
            print(result['world_screen'], target)


def unlock_preview(name, dark):
    """Drive a temporary profile through the normal boot PIN prompt and its destination."""
    if not LAUNCHER.exists():
        raise SystemExit('Build the launcher with python3 tools/build.py host first.')
    if not (WORLDS / name).is_dir():
        raise SystemExit(f'No pack named {name}')
    with tempfile.TemporaryDirectory() as temp:
        data = Path(temp)
        profiles = data / 'profiles'
        (profiles / 'p1').mkdir(parents=True)
        (profiles / 'p1/profile.ini').write_text('schema=1\nname=Guest\npicture=2\nrestricted=1\n')
        (profiles / 'active').write_text('owner\n')
        salt = os.urandom(8).hex()
        digest = salt + ':1111'
        for _ in range(2000):
            digest = hashlib.sha256((digest + salt).encode()).hexdigest()
        (profiles / 'index.ini').write_text(
            f'schema=1\nowner_name=Preview\nask_at_boot=0\nowner_pin={salt}:{digest}\n'
        )
        (data / 'setup.ini').write_text('done=1\n')
        (data / 'ui.ini').write_text(f'schema=1\nworld={name}\nmenu_music=0\nanimations=1\n')
        script = data / 'input.txt'
        script.write_text(''.join(f'{800 + i * 340} key A\n' for i in range(4)))
        report = data / 'report.json'
        subprocess.run(
            [LAUNCHER, '--preview', '--boot-startup', '--data', data, '--input-script', script,
             '--seconds', '4', '--cache-report', report, '--mode', 'dark' if dark else 'light'],
            cwd=ROOT, check=True, timeout=20
        )
        result = json.loads(report.read_text())
        if result['world_id'] != name or not result['unlock_frames']:
            raise SystemExit('No reveal played. Check the world ID and unlock setting.')
        print(f"{name} played {result['unlock_frames']} unlock frames")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest='action', required=True)
    new = commands.add_parser('new', help='copy a starter pack')
    new.add_argument('id', type=pack_id)
    bases = sorted(
        p.name for p in WORLDS.iterdir()
        if re.fullmatch('[a-z0-9_-]{1,48}', p.name) and (p / 'world.ini').is_file()
    )
    new.add_argument('--base', choices=bases, default='crystal')
    render = commands.add_parser('preview', help='verify the pack and write screenshots in build/worlds')
    render.add_argument('id', type=pack_id)
    render.add_argument('--page', action='append', choices=PAGES, help='repeat for multiple pages, defaults to all')
    render.add_argument('--dark', action='store_true')
    unlock = commands.add_parser('unlock', help='watch the post-PIN reveal on a temporary profile')
    unlock.add_argument('id', type=pack_id)
    unlock.add_argument('--dark', action='store_true')
    args = parser.parse_args()
    if args.action == 'new':
        create(args.id, args.base)
    elif args.action == 'unlock':
        unlock_preview(args.id, args.dark)
    else:
        preview(args.id, args.page, args.dark)


if __name__ == '__main__':
    main()
