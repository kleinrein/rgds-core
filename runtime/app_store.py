"""The app store (docs/APP_STORE_PLAN.md, phase 2): our signed feed of apps, listed programs and packs, installed
with runtime/apps.py.

The feed is feed.json, published from the `rgds-core-apps` repository (FEED_URL), in the envelope the OTA feed uses
(runtime/ota.py, tools/publish_update.py): {"key_id", "signed": base64 of the exact JSON bytes, "signature": base64
Ed25519 over those bytes}. The store has its own key, never the OTA one (docs/STORE_PLAN.md 3.2): the key ids come
from store-trust.json only (state/ wins, for testing; then the image's os/ copy; then packaging/), and without one
every feed is untrusted. The signed JSON carries schema 1, target rgds-os, sequence (publish time, never lower than
the cached feed's: a lower one, or the same one with other bytes, is a rollback and refused), issued and expires.
An expired feed from the network is refused; an expired cached or bundled one still lists the store, but installs
from it are refused. tools/app_feed.py builds, signs and verifies it. A feed whose signature fails is never used.
It is read at most every 6 hours and kept in cache/store; without the network the cached copy, then the one inside
this release (assets/store/feed.json), still lists the store. A plain, unsigned bundled copy is accepted only with
RGDS_STORE_DEV=1, for host testing.

Entries this handheld cannot run are left out: boards without this board (rgds / rgds-plus, from the device tree,
or RGDS_BOARD), and a min_core newer than this RG DS Core. A browse with max_age (a Kid profile) also hides entries
rated above it; an entry without a rating we know counts as unrated and is hidden then too.

Status fields (device/status.ini):
    st_feed (ok|cached|bundled|untrusted|none), st_section, st_count, st_updates,
    st_<n>_{id,name,author,license,size,version,installed,action,kind,category,network,screens,about,cover,shot,icon};
    icon is an installed app's own picture (its Apps shelf cover), or for one not installed the feed's icon PNG
    (fetched and cropped like a shelf cover), which the launcher shows when cover is empty;
    while a download runs st_get (its id), st_received and st_size.
Actions (payload JSON on stdin): store-browse {section, lang?, max_age?}, store-get {id, max_age?},
store-remove {id, forget_data?}, store-check {}."""
import base64
import hashlib
import http.client
import json
import os
from pathlib import Path
import re
import ssl
import time
import urllib.error
import urllib.parse
import urllib.request
import zipfile

import apps
from age_rating import minimum_age
from update_crypto import verify as verify_signature

FEED_URL = 'https://raw.githubusercontent.com/kleinrein/rgds-core-apps/main/feed.json'
AGENT = 'RG-DS-Core app store (+https://github.com/kleinrein/rgds-core)'
FRESH = 6 * 3600  # a cached feed younger than this is used without asking the network again
TRUSTED_HOSTS = (
    'raw.githubusercontent.com', 'github.com', 'objects.githubusercontent.com', 'release-assets.githubusercontent.com'
)
ALLOW_FILE = False  # tests only: lets file:// URLs through the trusted-host check
FEED_LIMIT = 4 << 20
IMAGE_LIMIT = 4 << 20
PACKAGE_LIMIT = 512 << 20
RETRIES = 4
KINDS = ('app', 'listed', 'pack', 'game')
SECTIONS = ('featured', 'tools', 'create', 'play', 'watch-listen', 'connect', 'look')
# 'all': the launcher's one list, every entry grouped by category in SECTIONS order (the feed's order within one)
BROWSE = SECTIONS + ('all',)
NEWEST = 12  # Featured without a featured list: this many of the newest entries
SHA256 = re.compile(r'^[0-9a-f]{64}$')
BOARDS = ('rgds', 'rgds-plus')
TARGET = 'rgds-os'
LONGEST = 90 * 86400  # a feed valid longer than this is refused (app_feed.py signs for 30 days)


class Untrusted(ValueError):
    """A feed whose signature is missing or does not verify."""
    warning = 'The app list online could not be verified, so it is not used.'


class Expired(Untrusted):
    """A feed from the network past its expires time (or a device clock that is wrong)."""
    warning = 'The app list online has expired, so it is not used. Check the date and time.'


class Rollback(Untrusted):
    """A feed from the network older than the one this handheld already has."""
    warning = 'The app list online is older than the one on this handheld, so it is not used.'


class Restart(Exception):
    """The connection must be reopened; the bytes already in the part file stay."""


RESUMABLE = (Restart, urllib.error.URLError, http.client.HTTPException, ssl.SSLError, TimeoutError, ConnectionError)


def allowed(url):
    parts = urllib.parse.urlsplit(str(url or ''))
    if parts.scheme == 'file': return ALLOW_FILE
    return parts.scheme == 'https' and (parts.hostname or '') in TRUSTED_HOSTS


def checked(url):
    if not allowed(url): raise ValueError('That download is not from a source the store allows.')
    return url


class SecureRedirect(urllib.request.HTTPRedirectHandler):
    """GitHub release assets redirect to its object storage: only to hosts the store trusts."""
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        return super().redirect_request(req, fp, code, msg, headers, checked(newurl))


def opener():
    return urllib.request.build_opener(SecureRedirect())


def fetch(url, limit, timeout=20):
    """The whole body of a small file (the feed, a picture) from a trusted host."""
    request = urllib.request.Request(checked(url), headers={'User-Agent': AGENT})
    with opener().open(request, timeout=timeout) as response:
        checked(response.geturl())
        body = response.read(limit + 1)
    if len(body) > limit: raise ValueError('That download is larger than the store allows.')
    return body


def board(compatible=Path('/proc/device-tree/compatible')):
    """rgds or rgds-plus; None where there is no device tree (a computer), which then filters nothing."""
    wanted = os.environ.get('RGDS_BOARD', '')
    if wanted in BOARDS: return wanted
    try:
        tree = Path(compatible).read_bytes()
    except OSError:
        return None
    return 'rgds-plus' if b'anbernic,rg-ds-plus' in tree else 'rgds'


def rating_age(rating):
    """The feed's rating as an age: all -> 0, '12' -> 12, 'PEGI 12' -> 12; None for no rating we know."""
    text = str(rating if rating is not None else '').strip()
    if text.lower() == 'all': return 0
    if text.isdigit(): return int(text)
    return minimum_age(text)


def newer(feed_version, installed_version):
    return apps._version(installed_version) < apps._version(feed_version)


def trusted_keys(app, data):
    """The store's key ids from store-trust.json: state/ (the owner's testing copy) wins over the image's os/ copy,
    then packaging/ (a computer). Never the OTA channel's update-trust.json."""
    root = Path(data).parent
    for path in (
        root / 'state/store-trust.json', Path(app) / 'os/store-trust.json', Path(app) / 'packaging/store-trust.json'
    ):
        try:
            config = json.loads(path.read_bytes())
        except (OSError, ValueError):
            continue
        if isinstance(config, dict) and config.get('schema') == 1 and isinstance(config.get('keys'), dict):
            return config['keys']
    return {}


def envelope(raw):
    """The feed file as JSON when it is a signed envelope, else None."""
    try:
        value = json.loads(raw)
    except ValueError:
        return None
    return value if isinstance(value, dict) and 'signed' in value else None


def opened(raw, keys):
    """The signed bytes inside a feed envelope; Untrusted unless one of `keys` signed them."""
    note = envelope(raw)
    try:
        public = bytes.fromhex(keys[note['key_id']])
        signed = base64.b64decode(note['signed'], validate=True)
        signature = base64.b64decode(note['signature'], validate=True)
    except (KeyError, TypeError, ValueError, AttributeError):
        raise Untrusted('The app list is not signed by RG DS Core.') from None
    if not verify_signature(public, signature, signed): raise Untrusted('The app list is not signed by RG DS Core.')
    return signed


def authentic(raw, keys):
    """The feed inside a trusted envelope, with its sequence, issued, expires and digest checked for shape (not
    against the clock: see expired())."""
    signed = opened(raw, keys)
    feed = parse(signed)
    if feed.get('target') != TARGET: raise Untrusted('The app list is not for RG DS OS.')
    if any(type(feed.get(key)) is not int for key in ('sequence', 'issued', 'expires')):
        raise Untrusted('The app list is damaged.')
    if not 0 < feed['sequence'] < 2**53 or not feed['issued'] < feed['expires'] <= feed['issued'] + LONGEST:
        raise Untrusted('The app list is damaged.')
    feed['digest'] = hashlib.sha256(signed).hexdigest()
    return feed


def expired(feed, now=None):
    """Whether a signed feed is past its expires time; an unsigned dev feed never is."""
    return 'expires' in feed and (time.time() if now is None else now) >= feed['expires']


def older(online, local):
    """Whether `online` would roll back `local`: a lower sequence, or the same one with other bytes."""
    if local is None or 'sequence' not in local: return False
    return online['sequence'] < local['sequence'] or (
        online['sequence'] == local['sequence'] and online['digest'] != local['digest']
    )


def entry_valid(entry):
    if not isinstance(entry, dict): return False
    if not apps.ID.match(str(entry.get('id', ''))) or entry.get('kind', 'app') not in KINDS: return False
    if not isinstance(entry.get('name'), str) or not isinstance(entry.get('version'), str): return False
    if type(entry.get('size')) is not int or not 0 < entry['size'] <= PACKAGE_LIMIT: return False
    if not SHA256.match(str(entry.get('sha256', ''))) or not isinstance(entry.get('url'), str): return False
    boards = entry.get('boards', list(BOARDS))
    return isinstance(boards, list)


def parse(body):
    """The feed's entries that are well formed; ValueError for a feed that is not schema 1."""
    try:
        feed = json.loads(body)
    except ValueError:
        raise ValueError('The app list is damaged.') from None
    if not isinstance(feed, dict) or feed.get('schema') != 1 or not isinstance(feed.get('entries'), list):
        raise ValueError('The app list is from a newer RG DS Core. Update first.')
    feed['entries'] = [e for e in feed['entries'] if entry_valid(e)]
    if not isinstance(feed.get('featured', []), list): feed['featured'] = []
    return feed


def suitable(entry, here, core, max_age=None):
    """Whether an entry belongs in this handheld's store: its board, its min_core and, for a Kid profile, its
    rating."""
    if here is not None and here not in entry.get('boards', BOARDS): return False
    wanted = apps._version(entry.get('min_core', ''))
    if wanted and apps._version(core) and apps._version(core) < wanted: return False
    if max_age is not None:
        age = rating_age(entry.get('rating'))
        if age is None or age > max_age: return False
    return True


def about(entry, lang):
    texts = entry.get('about') if isinstance(entry.get('about'), dict) else {}
    lang = str(lang or 'en')
    for key in (lang, lang.split('-')[0].split('_')[0], 'en'):
        if isinstance(texts.get(key), str): return ' '.join(texts[key].split())
    return ''


def safe(name):
    return re.sub(r'[^A-Za-z0-9._-]+', '_', name)


class AppStore:
    def __init__(self, services):
        self.services = services
        self.preview = services.preview
        self.cache = Path(services.data) / 'cache/store'
        self.bundled = Path(services.app) / 'assets/store/feed.json'
        self.keys = trusted_keys(services.app, services.data)
        self.board = board()
        self.core = apps.core_version(services.app)
        self.source = 'none'
        self.warning = ''
        self.stale = False  # the feed in use has expired: browse it, install nothing from it

    # -- the feed --
    def read_signed(self, body, unsigned_ok=False):
        if envelope(body) is None:
            if unsigned_ok: return parse(body)
            raise Untrusted('The app list is not signed.')
        return authentic(body, self.keys)

    def load(self, path, unsigned_ok=False):
        return self.read_signed(Path(path).read_bytes(), unsigned_ok)

    def chosen(self, feed, source):
        self.source = source
        self.stale = expired(feed)
        if self.stale and not self.warning:
            self.warning = 'This app list is out of date. Connect to Wi-Fi to install apps.'
        return feed

    def feed(self):
        """The newest trusted feed: fresh cache, network, cache, bundled. Sets self.source (st_feed) and
        self.stale."""
        cached = self.cache / 'feed.json'
        untrusted = False
        local = None
        try:
            local = self.load(cached)
            fresh = time.time() - cached.stat().st_mtime < FRESH and not expired(local)
        except Untrusted:
            untrusted, fresh = True, False
        except (OSError, ValueError):
            fresh = False
        if local is not None and (fresh or self.preview): return self.chosen(local, 'ok' if fresh else 'cached')
        if not self.preview:
            try:
                body = fetch(FEED_URL, FEED_LIMIT)
                online = self.read_signed(body)
                if expired(online): raise Expired('The app list online has expired.')
                if older(online, local): raise Rollback('The app list online is older than the cached one.')
                self.cache.mkdir(parents=True, exist_ok=True)
                pending = self.cache / 'feed.json.part'
                pending.write_bytes(body)
                pending.replace(cached)
                (self.cache / 'feed.json.sig').unlink(missing_ok=True)  # the detached signature of earlier builds
                return self.chosen(online, 'ok')
            except Untrusted as error:
                untrusted = True
                self.warning = error.warning
                print(f'App store: the feed online was refused: {error}', flush=True)
            except (OSError, ValueError) as error:
                print(f'App store: the feed online is not available: {error}', flush=True)
        if local is not None: return self.chosen(local, 'cached')
        try:
            bundled = self.load(self.bundled, unsigned_ok=os.environ.get('RGDS_STORE_DEV') == '1')
            return self.chosen(bundled, 'bundled')
        except Untrusted:
            untrusted = True
        except (OSError, ValueError):
            pass
        self.source = 'untrusted' if untrusted else 'none'
        self.services.publish(st_feed=self.source)
        if untrusted: raise ValueError('The app list could not be verified. Try again later.')
        raise ValueError('The app list is not available. Check Wi-Fi and try again.')

    def entries(self, max_age=None):
        feed = self.feed()
        return feed, [e for e in feed['entries'] if suitable(e, self.board, self.core, max_age)]

    def installed(self):
        return {fields['id']: fields.get('version', '') or '0' for fields in apps.installed()}

    def action(self, entry, installed):
        if entry.get('kind', 'app') == 'pack' or entry['id'] not in installed: return 'install'
        return 'update' if newer(entry['version'], installed[entry['id']]) else 'open'

    def updates(self, entries, installed):
        return sum(
            1 for e in entries
            if e.get('kind', 'app') in ('app',
                                        'listed') and e['id'] in installed and newer(e['version'], installed[e['id']])
        )

    # -- pictures --
    def picture(self, entry, name, url):
        """A cover or screenshot as a BMP in cache/store/<id>/ (the launcher draws BMPs); fetched once per URL."""
        if not isinstance(url, str) or not url: return ''
        folder = self.cache / safe(entry['id'])
        path = folder / (name + '.bmp')
        source = folder / (name + '.url')
        try:
            if path.is_file() and source.read_text() == url: return str(path)
        except OSError:
            pass
        if self.preview or not allowed(url): return ''
        try:
            from scraper import image_to_bmp
            folder.mkdir(parents=True, exist_ok=True)
            content = fetch(url, IMAGE_LIMIT)
            # an icon is cropped to what it draws and keeps its transparency, as apps.artwork makes shelf covers
            if name == 'icon' and content[:8] == b'\x89PNG\r\n\x1a\n':
                from portmaster import icon_bmp
                png = folder / 'icon.png'
                png.write_bytes(content)
                made = icon_bmp(png, path)
                png.unlink(missing_ok=True)
                if not made: image_to_bmp(content, path)
            else:
                image_to_bmp(content, path)
            source.write_text(url)
            return str(path)
        except Exception as error:  # an entry without a picture still installs
            print(f'App store: {name} not saved for {entry["id"]}: {error}', flush=True)
            return ''

    def icon(self, entry, installed):
        """An installed app's Apps shelf cover (library/<key>/box.bmp, its icon cropped by apps.artwork, made now if
        it is missing), so a row whose feed entry has no cover still shows the app; '' when not installed."""
        if entry.get('kind', 'app') == 'pack' or entry['id'] not in installed: return ''
        try:
            from library import game_key
            key = game_key(apps.root() / entry['id'] / apps.MANIFEST)
            shelf = Path(self.services.data) / 'library' / key / 'box.bmp'
            if not shelf.is_file(): apps.artwork(self.services.data)
            return str(shelf) if shelf.is_file() else ''
        except Exception as error:  # the row keeps the bag
            print(f'App store: icon for {entry["id"]}: {error}', flush=True)
            return ''

    # -- actions --
    def browse(self, payload):
        payload = payload if isinstance(payload, dict) else {}
        section = payload.get('section', 'featured')
        if section not in BROWSE: raise ValueError('Choose a section of the store.')
        max_age = payload.get('max_age')
        max_age = max_age if type(max_age) is int and max_age >= 0 else None
        fields = self.services.fields
        # the previous section's rows go at once: the launcher shows only rows tagged with the section it asked for
        for key in [k for k in fields if re.match(r'st_(\d+_|section$|count$)', k)]:
            fields.pop(key)
        self.services.publish(state='busy', message='', st_section=section, st_count=0)
        feed, entries = self.entries(max_age)
        installed = self.installed()
        if section == 'featured':
            by_id = {e['id']: e for e in entries}
            chosen = [by_id[i] for i in feed.get('featured', []) if i in by_id]
            if not chosen:
                # newest first: by the entry's added date where it has one, else the feed's own order, last first
                order = list(reversed(entries))
                chosen = sorted(order, key=lambda e: str(e.get('added', '')), reverse=True)[:NEWEST]
        elif section == 'all':
            rank = {c: i for i, c in enumerate(SECTIONS)}
            chosen = sorted(entries, key=lambda e: rank.get(str(e.get('category', '')), len(SECTIONS)))
        else:
            chosen = [e for e in entries if e.get('category') == section]
        lang = payload.get('lang', 'en')
        for index, entry in enumerate(chosen):
            prefix = f'st_{index}_'
            fields.update(
                {
                    prefix + 'id': entry['id'],
                    prefix + 'name': entry['name'],
                    prefix + 'author': str(entry.get('author', '')),
                    prefix + 'license': str(entry.get('license', '')),
                    prefix + 'size': str(entry['size']),
                    prefix + 'version': entry['version'],
                    prefix + 'installed': installed.get(entry['id'], '') if entry.get('kind', 'app') != 'pack' else '',
                    prefix + 'action': self.action(entry, installed),
                    prefix + 'kind': entry.get('kind', 'app'),
                    prefix + 'category': str(entry.get('category', '')),
                    prefix + 'network': str(int(bool(entry.get('network')))),
                    prefix + 'screens': str(entry.get('screens', 'top')),
                    prefix + 'about': about(entry, lang),
                    prefix + 'cover': '',
                    prefix + 'shot': '',
                    prefix + 'icon': self.icon(entry, installed),
                }
            )
        # the list first, the pictures as they arrive
        self.services.publish(
            state='ready',
            message=self.warning,
            st_feed=self.source,
            st_section=section,
            st_count=len(chosen),
            st_updates=self.updates(entries, installed)
        )
        for index, entry in enumerate(chosen):
            shots = entry.get('shots') if isinstance(entry.get('shots'), list) else []
            pictures = [('cover', entry.get('cover')), ('shot', shots[0] if shots else '')]
            # The feed's icon (a PNG beside feed.json in rgds-core-apps) for an app not installed yet; an installed
            # one already shows its Apps shelf cover.
            if not fields.get(f'st_{index}_icon'): pictures.append(('icon', entry.get('icon')))
            for name, url in pictures:
                path = self.picture(entry, 'shot1' if name == 'shot' else name, url)
                if path:
                    fields[f'st_{index}_{name}'] = path
                    self.services.publish()

    def check(self, payload=None):
        _, entries = self.entries()
        self.services.publish(
            state='ready',
            message=self.warning,
            st_feed=self.source,
            st_updates=self.updates(entries, self.installed())
        )

    def find(self, payload):
        if not isinstance(payload, dict): raise ValueError('Choose an app from the store.')
        max_age = payload.get('max_age')
        _, entries = self.entries(max_age if type(max_age) is int and max_age >= 0 else None)
        entry = next((e for e in entries if e['id'] == str(payload.get('id', ''))), None)
        if entry is None: raise ValueError('That app is not in the store for this handheld.')
        return entry

    def get(self, payload):
        entry = self.find(payload)
        if self.stale:
            raise ValueError(
                'The app list on this handheld has expired, so nothing is installed from it. '
                'Connect to Wi-Fi and check the date and time, then try again.'
            )
        kind, name, size = entry.get('kind', 'app'), entry['name'], entry['size']
        if kind == 'pack': raise ValueError('Packs come later.')
        if kind == 'game': raise ValueError('Games from the store come later.')
        self.services.publish(
            state='busy', message='', st_feed=self.source, st_get=entry['id'], st_received=0, st_size=size
        )
        if self.preview:
            self.services.fields.pop('st_get', None)
            self.services.publish(state='ready', message=f'Installing {name} simulated.')
            return
        package = self.download(entry)
        try:
            with zipfile.ZipFile(package) as archive:
                top, _ = apps._members(archive)
            if (top or entry['id']) != entry['id']: raise ValueError(f'{name} is packed under another name.')
            apps.install(package, app=self.services.app)
        except zipfile.BadZipFile:
            raise ValueError(f'{name} did not arrive intact. Try again.') from None
        finally:
            package.unlink(missing_ok=True)
        try:
            apps.artwork(self.services.data)
        except Exception as error:  # the cover is made again at the next start
            print(f'App store: cover for {entry["id"]}: {error}', flush=True)
        self.mark(entry['id'], entry['version'], 'open', self.icon(entry, {entry['id']: entry['version']}))
        self.services.fields.pop('st_get', None)
        _, entries = self.entries()
        self.services.publish(
            state='ready',
            message=f'{name} is on your Apps shelf.',
            st_received=size,
            st_updates=self.updates(entries, self.installed())
        )

    def remove(self, payload):
        if not isinstance(payload, dict): raise ValueError('Choose an app to remove.')
        app_id = str(payload.get('id', ''))
        apps.remove(app_id, data=self.services.data, keep_data=not payload.get('forget_data'))
        self.mark(app_id, '', 'install')
        try:
            _, entries = self.entries()
            self.services.publish(st_feed=self.source, st_updates=self.updates(entries, self.installed()))
        except ValueError:
            pass  # removed all the same; the count waits for the next browse
        self.services.publish(state='ready', message='The app is removed.')

    def mark(self, app_id, version, action, icon=''):
        fields = self.services.fields
        for key, value in list(fields.items()):
            if re.fullmatch(r'st_\d+_id', key) and value == app_id:
                fields[key[:-3] + '_installed'] = version
                fields[key[:-3] + '_action'] = action
                fields[key[:-3] + '_icon'] = icon

    # -- downloading --
    def download(self, entry):
        """The entry's package in cache/store/downloads, resumed from a part file a dropped link left, checked
        against the feed's size and sha256. Returns the finished file's path."""
        folder = self.cache / 'downloads'
        folder.mkdir(parents=True, exist_ok=True)
        part = folder / (entry['sha256'] + '.part')
        for stale in folder.glob('*.part'):
            if stale != part: stale.unlink(missing_ok=True)
        size, failures = entry['size'], 0
        while True:
            offset = part.stat().st_size if part.exists() else 0
            if offset > size: part.unlink()
            if offset >= size: break
            try:
                if self.receive(entry, part, offset): failures = 0
                else: failures += 1
            except RESUMABLE as error:
                failures += 1
                if failures >= RETRIES:
                    raise ValueError(f'{entry["name"]} did not download. Check Wi-Fi and try again.') from error
                time.sleep(min(8, 2**failures) if not ALLOW_FILE else 0)
                continue
            if failures >= RETRIES: raise ValueError(f'{entry["name"]} did not download. Try again.')
        digest = hashlib.sha256()
        with part.open('rb') as stream:
            for block in iter(lambda: stream.read(1 << 20), b''):
                digest.update(block)
        if part.stat().st_size != size or digest.hexdigest() != entry['sha256']:
            part.unlink(missing_ok=True)
            raise ValueError(f'{entry["name"]} did not arrive intact. Try again.')
        done = folder / (entry['id'] + '.zip')
        part.replace(done)
        return done

    def receive(self, entry, part, offset):
        """One connection's worth of the package; returns whether bytes arrived."""
        size = entry['size']
        headers = {'User-Agent': AGENT}
        if offset: headers['Range'] = f'bytes={offset}-'
        try:
            response = opener().open(urllib.request.Request(checked(entry['url']), headers=headers), timeout=30)
        except urllib.error.HTTPError as error:
            if error.code == 416 and offset:
                part.unlink()
                raise Restart() from error  # the part no longer matches: start clean
            if error.code in (408, 429) or error.code >= 500: raise Restart() from error
            raise ValueError(f'{entry["name"]} is not available right now.') from error
        start = offset
        with response:
            checked(response.geturl())
            status = getattr(response, 'status', None)
            if status in (None, 200):
                offset = 0  # the whole file again (a server that ignores Range, or a file:// URL in tests)
            elif status != 206 or response.headers.get('Content-Range') != f'bytes {offset}-{size-1}/{size}':
                part.unlink(missing_ok=True)
                raise Restart()
            received, last = offset, 0.0
            with part.open('ab' if offset else 'wb') as output:
                while True:
                    block = response.read(128 << 10)
                    if not block: break
                    received += len(block)
                    if received > size: raise ValueError(f'{entry["name"]} is larger than the store says.')
                    output.write(block)
                    if time.monotonic() - last >= .2:
                        last = time.monotonic()
                        self.services.publish(st_received=received)
                output.flush()
                os.fsync(output.fileno())
        self.services.publish(st_received=received)
        return received > start
