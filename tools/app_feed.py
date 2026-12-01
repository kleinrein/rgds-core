#!/usr/bin/env python3
"""Build, sign and verify the app store's feed (docs/APP_STORE_PLAN.md section 3; runtime/app_store.py reads it).

    python3 tools/app_feed.py build [--zips build/apps] [--extras extras.json] [--out feed.json]
    python3 tools/app_feed.py init [--key ~/.config/rgds/store-key.pem] [--key-id store-2026]
    python3 tools/app_feed.py sign --key ~/.config/rgds/store-key.pem --key-id store-2026 [feed.json]
    python3 tools/app_feed.py verify [--trust packaging/store-trust.json] [feed.json]

build reads every app zip (as tools/build_apps.py makes them: one folder <id>/ with app.ini), takes name, version,
author, category, screens, network, rating and description from app.ini, the size and sha256 from the zip, and
points url at the GitHub release asset of the `rgds-core-apps` repository: <id>-<version>/<id>.zip. The extras file (JSON, or
YAML when PyYAML is installed) adds what app.ini does not carry, per id: license, cover, shots, about in other
languages, boards, min_core, kind, added, url; and at its top a `featured` list of ids.

init makes the store's own Ed25519 key (never the OTA key; docs/STORE_PLAN.md 3.2) at ~/.config/rgds/store-key.pem,
mode 0600, refusing to overwrite one, and pins its public key in packaging/store-trust.json, which the RG DS OS
image carries as app/os/store-trust.json. The owner runs it once, then commits store-trust.json.

sign turns feed.json, in place, into the envelope the OTA feed uses (tools/publish_update.py's sign()):
{"key_id", "signed": base64 of canonical JSON, "signature"}. The signed JSON gains target (rgds-os), sequence (the
publish time, so never lower than an earlier feed's), issued, and expires (30 days on). Signing an envelope again
re-signs its contents with new times. verify checks it against store-trust.json (or --trust).
"""
import argparse
import base64
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import time
import zipfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'runtime'))
sys.dont_write_bytecode = True
from age_rating import minimum_age  # noqa: E402
from publish_update import OPENSSL, sign as sign_envelope  # noqa: E402

REPOSITORY = 'kleinrein/rgds-core-apps'
RELEASE_URL = 'https://github.com/{repo}/releases/download/{id}-{version}/{id}.zip'
LICENSE = 'GPL-3.0-or-later'  # our own apps share RG DS Core's licence unless the extras say otherwise
TRUST = ROOT / 'packaging/store-trust.json'
KEY = Path.home() / '.config/rgds/store-key.pem'
VALID = 30 * 86400
TARGET = 'rgds-os'


def read_extras(path):
    if path is None: return {}
    text = Path(path).read_text()
    if Path(path).suffix in ('.yaml', '.yml'):
        import yaml
        return yaml.safe_load(text) or {}
    return json.loads(text)


def app_ini(archive):
    """(folder name, app.ini fields) of an app zip."""
    names = [n for n in archive.namelist() if n.endswith('app.ini') and n.count('/') <= 1]
    if not names: raise ValueError('no app.ini')
    name = min(names, key=len)
    text = archive.read(name).decode('utf-8-sig')
    fields = {k.strip(): v.strip() for k, _, v in (line.partition('=') for line in text.splitlines()) if _}
    return (name.split('/')[0] if '/' in name else ''), fields


def feed_rating(rating):
    """app.ini's rating (PEGI 3) as the feed's: all, or the age."""
    age = minimum_age(rating or '')
    if age is None: return ''
    return 'all' if age <= 3 else str(age)


def entry(zip_path, extras, repo, min_core):
    body = Path(zip_path).read_bytes()
    with zipfile.ZipFile(zip_path) as archive:
        top, fields = app_ini(archive)
    ident = top or Path(zip_path).stem
    extra = dict(extras.get(ident, {}))
    version = fields.get('version', '1.0.0')
    item = dict(
        id=ident,
        kind=extra.pop('kind', 'app'),
        name=fields.get('name', ident),
        version=version,
        author=fields.get('author', ''),
        license=extra.pop('license', LICENSE),
        category=fields.get('category', 'tools'),
        rating=extra.pop('rating', feed_rating(fields.get('rating'))),
        boards=extra.pop('boards', ['rgds', 'rgds-plus']),
        screens=fields.get('screens', 'top'),
        min_core=extra.pop('min_core', min_core),
        size=len(body),
        sha256=hashlib.sha256(body).hexdigest(),
        url=extra.pop('url', RELEASE_URL.format(repo=repo, id=ident, version=version)),
        cover=extra.pop('cover', ''),
        shots=extra.pop('shots', []),
        about=dict({'en': fields.get('description', '')}, **extra.pop('about', {})),
        network=fields.get('network', '0') == '1',
    )
    item.update(extra)  # anything else the extras name (added, …) as it is
    return item


def build(args):
    extras = read_extras(args.extras)
    zips = sorted(Path(args.zips).glob('*.zip'))
    if not zips: raise SystemExit(f'No app zips in {args.zips}. Run python3 tools/build_apps.py all first.')
    min_core = args.min_core or (ROOT / 'VERSION').read_text().strip()
    entries = [entry(z, extras, args.repo, min_core) for z in zips]
    feed = dict(schema=1, entries=entries)
    if extras.get('featured'): feed['featured'] = list(extras['featured'])
    Path(args.out).parent.mkdir(parents=True, exist_ok=True)
    Path(args.out).write_text(json.dumps(feed, indent=1, ensure_ascii=False) + '\n')
    Path(str(args.out) + '.sig').unlink(missing_ok=True)  # an old signature is for other bytes
    print(f'{args.out}: {len(entries)} entries ({", ".join(e["id"] for e in entries)}); not signed yet')


def feed_contents(raw):
    """The feed JSON of a plain feed.json or of an envelope (signed again from its contents), without the fields
    signing sets."""
    value = json.loads(raw)
    if isinstance(value, dict) and 'signed' in value: value = json.loads(base64.b64decode(value['signed']))
    if not isinstance(value, dict) or value.get('schema') != 1 or not isinstance(value.get('entries'), list):
        raise SystemExit('That is not a schema 1 app feed.')
    for key in ('target', 'sequence', 'issued', 'expires'):
        value.pop(key, None)
    return value


def sign(args):
    feed = Path(args.feed)
    value = feed_contents(feed.read_bytes())
    now = int(time.time())
    try:
        before = json.loads(base64.b64decode(json.loads(feed.read_bytes())['signed'])).get('sequence', 0)
    except (KeyError, TypeError, ValueError):
        before = 0
    value.update(target=TARGET, sequence=max(now, before + 1), issued=now, expires=now + VALID)
    public = sign_envelope(value, Path(args.key).expanduser(), args.key_id, feed)
    print(
        f'{feed} signed with key {args.key_id} (public {public}): sequence {value["sequence"]}, '
        f'expires {time.strftime("%Y-%m-%d %H:%M UTC", time.gmtime(value["expires"]))}'
    )
    keys = trust_keys(TRUST)
    if keys.get(args.key_id) != public:
        print(f'warning: {args.key_id} with that public key is not pinned in {TRUST}; handhelds will refuse it')
    Path(str(feed) + '.sig').unlink(missing_ok=True)  # the detached signature of earlier builds


def trust_keys(path):
    try:
        config = json.loads(Path(path).read_text())
    except (OSError, ValueError):
        return {}
    return config.get('keys', {}) if isinstance(config, dict) and isinstance(config.get('keys'), dict) else {}


def verify(args):
    from app_store import Untrusted, authentic, expired
    keys = trust_keys(args.trust)
    if not keys: raise SystemExit(f'{args.trust}: no store keys pinned (run python3 tools/app_feed.py init)')
    feed = Path(args.feed)
    try:
        value = authentic(feed.read_bytes(), keys)
    except Untrusted as error:
        raise SystemExit(f'{feed}: NOT trusted: {error}')
    when = time.strftime('%Y-%m-%d %H:%M UTC', time.gmtime(value['expires']))
    if expired(value): raise SystemExit(f'{feed}: signature trusted but EXPIRED on {when}; sign it again')
    print(
        f'{feed}: signature trusted, sequence {value["sequence"]}, expires {when}, '
        f'{len(value["entries"])} valid entries'
    )


def init(args):
    key = Path(args.key).expanduser()
    if key.exists(): raise SystemExit(f'{key} already exists; not overwriting a signing key.')
    trust = Path(args.trust)
    config = json.loads(trust.read_text()) if trust.is_file() else dict(schema=1, keys={})
    if args.key_id in config.get('keys', {}):
        raise SystemExit(f'{args.key_id} is already pinned in {trust}; choose another --key-id.')
    key.parent.mkdir(parents=True, exist_ok=True, mode=0o700)
    mask = os.umask(0o077)
    try:
        subprocess.run([OPENSSL, 'genpkey', '-algorithm', 'ED25519', '-out', str(key)], check=True, capture_output=True)
    finally:
        os.umask(mask)
    key.chmod(0o600)
    public = subprocess.run(
        [OPENSSL, 'pkey', '-in', str(key), '-pubout', '-outform', 'DER'], check=True, capture_output=True
    ).stdout
    if public[:12] != bytes.fromhex('302a300506032b6570032100') or len(public) != 44:
        raise SystemExit(f'{OPENSSL} did not make an Ed25519 key. Install OpenSSL 3.')
    config.setdefault('keys', {})[args.key_id] = public[-32:].hex()
    config.pop('note', None)
    trust.write_text(json.dumps(config, indent=2) + '\n')
    print(f'{key}: new store key (keep it backed up, never in the repository)')
    print(f'{trust}: pinned {args.key_id} = {public[-32:].hex()}; commit it so the next image carries it')


def main():
    parser = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    sub = parser.add_subparsers(dest='command', required=True)
    b = sub.add_parser('build', help='write feed.json from app zips')
    b.add_argument('--zips', default=str(ROOT / 'build/apps'))
    b.add_argument('--extras', help='per-entry extras (JSON or YAML)')
    b.add_argument('--out', default='feed.json')
    b.add_argument('--repo', default=REPOSITORY)
    b.add_argument('--min-core', help='default: this checkout\'s VERSION')
    i = sub.add_parser('init', help='make the store key and pin it in packaging/store-trust.json')
    i.add_argument('--key', default=str(KEY))
    i.add_argument('--key-id', default=time.strftime('store-%Y'))
    i.add_argument('--trust', default=str(TRUST))
    s = sub.add_parser('sign', help='turn feed.json into a signed envelope')
    s.add_argument('feed', nargs='?', default='feed.json')
    s.add_argument('--key', required=True, help='the store\'s Ed25519 private key (PEM)')
    s.add_argument('--key-id', required=True, help='its key id in packaging/store-trust.json')
    v = sub.add_parser('verify', help='check the envelope against the store keys')
    v.add_argument('feed', nargs='?', default='feed.json')
    v.add_argument('--trust', default=str(TRUST))
    args = parser.parse_args()
    dict(build=build, sign=sign, verify=verify, init=init)[args.command](args)


if __name__ == '__main__':
    main()
