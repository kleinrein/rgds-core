#!/usr/bin/env python3
"""Publish our store apps to the rgds-core-apps repository (docs/APP_STORE_PLAN.md section 3).

    python3 tools/app_release.py prepare [--repo ~/dev/rgds-apps]   # zips, signed feed.json, icons, README
    python3 tools/app_release.py publish [--repo ~/dev/rgds-apps]   # one GitHub release per new app version
    python3 tools/app_release.py resign  [--repo ~/dev/rgds-apps]   # the monthly re-sign, nothing rebuilt

prepare builds every app for the handheld (tools/build_apps.py device), writes feed.json from the zips with each
app's icon (icons/<id>.png, served from the repository's main branch), signs it with the store key
(~/.config/rgds/store-key.pem, key id store-2026; tools/app_feed.py), verifies it, and copies the same signed list
to assets/store/feed.json so the image and the repository carry one list. It changes files only: the owner reviews,
commits and pushes the repository.

publish runs after that push: for each entry whose release (<id>-<version>) does not exist yet it checks the zip
against the signed sha256 and creates the release with gh, carrying build/apps/<id>.zip. Existing releases are left
alone, so an app whose version did not change is never uploaded again; bump version= in its app.ini for an update.

resign signs the repository's feed.json again with new times (it is valid for 30 days, then the Store installs
nothing from it) and copies it into assets/store/feed.json; commit and push it at least once a month.
"""
import argparse
import base64
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
REPOSITORY = 'kleinrein/rgds-core-apps'
RAW = f'https://raw.githubusercontent.com/{REPOSITORY}/main'
KEY = Path.home() / '.config/rgds/store-key.pem'
KEY_ID = 'store-2026'
ZIPS = ROOT / 'build/apps'
BUNDLED = ROOT / 'assets/store/feed.json'

README = f"""# RG DS Core apps

The app store list for [RG DS Core](https://github.com/kleinrein/rgds-core) handhelds (RG DS and RG DS Plus).

- `feed.json` is the signed list the Store on the handheld reads. It is signed with the store key whose public half
  is pinned in rgds-core's `packaging/store-trust.json`; a list that does not verify is refused.
- `icons/<id>.png` are the apps' icons the Store shows.
- Each app version is a release, `<id>-<version>`, carrying `<id>.zip`. The Store checks every download against the
  sha256 in the signed list.

The apps' source lives in rgds-core under `apps/`. This repository is made with `tools/app_release.py` there; don't
edit `feed.json` by hand.
"""


def run(*args, **kwargs):
    print('+ ' + ' '.join(str(a) for a in args), flush=True)
    return subprocess.run([str(a) for a in args], check=True, **kwargs)


def contents(path):
    """The signed JSON inside an envelope."""
    return json.loads(base64.b64decode(json.loads(Path(path).read_text())['signed']))


def sign(feed):
    if not KEY.is_file(): raise SystemExit(f'No store key at {KEY}: run python3 tools/app_feed.py init first.')
    run(sys.executable, ROOT / 'tools/app_feed.py', 'sign', '--key', KEY, '--key-id', KEY_ID, feed)
    run(sys.executable, ROOT / 'tools/app_feed.py', 'verify', feed)
    shutil.copyfile(feed, BUNDLED)
    print(f'{BUNDLED.relative_to(ROOT)} now carries the same signed list')


def prepare(repo):
    if not (repo / '.git').is_dir(): raise SystemExit(f'{repo} is not a clone of {REPOSITORY}.')
    run(sys.executable, ROOT / 'tools/build_apps.py', 'device')
    zips = sorted(ZIPS.glob('*.zip'))
    ids = [z.stem for z in zips]
    icons = repo / 'icons'
    icons.mkdir(exist_ok=True)
    for ident in ids:
        shutil.copyfile(ROOT / 'apps' / ident / 'icon.png', icons / f'{ident}.png')
    extras = {ident: {'icon': f'{RAW}/icons/{ident}.png'} for ident in ids}
    extras_file = ZIPS / 'release-extras.json'
    extras_file.write_text(json.dumps(extras, indent=1))
    feed = repo / 'feed.json'
    run(sys.executable, ROOT / 'tools/app_feed.py', 'build', '--zips', ZIPS, '--extras', extras_file, '--out', feed)
    extras_file.unlink()
    sign(feed)
    if not (repo / 'README.md').is_file(): (repo / 'README.md').write_text(README)
    print(f'\n{repo} is ready: review it, then commit and push it, and run: python3 tools/app_release.py publish')


def publish(repo):
    if shutil.which('gh') is None: raise SystemExit('gh is not installed.')
    for entry in contents(repo / 'feed.json')['entries']:
        tag = f"{entry['id']}-{entry['version']}"
        exists = subprocess.run(['gh', 'release', 'view', tag, '--repo', REPOSITORY], capture_output=True).returncode
        if exists == 0:
            print(f'{tag}: released already')
            continue
        archive = ZIPS / f"{entry['id']}.zip"
        if hashlib.sha256(archive.read_bytes()).hexdigest() != entry['sha256']:
            raise SystemExit(f'{archive} is not the zip feed.json signed: run prepare again.')
        run(
            'gh', 'release', 'create', tag, archive, '--repo', REPOSITORY, '--target', 'main', '--title',
            f"{entry['name']} {entry['version']}", '--notes', entry['about'].get('en', '')
        )


def main():
    parser = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    parser.add_argument('action', choices=('prepare', 'publish', 'resign'))
    parser.add_argument('--repo', type=Path, default=Path.home() / 'dev/rgds-apps')
    args = parser.parse_args()
    repo = args.repo.expanduser().resolve()
    if args.action == 'prepare': prepare(repo)
    elif args.action == 'publish': publish(repo)
    else: sign(repo / 'feed.json')


if __name__ == '__main__':
    os.chdir(ROOT)
    main()
