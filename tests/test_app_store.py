import base64
import hashlib
import json
import os
import subprocess
import sys
import tempfile
import time
import unittest
import zipfile
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'runtime'))

import app_store  # noqa: E402
from app_store import AppStore, parse, rating_age, suitable  # noqa: E402

# macOS ships LibreSSL as /usr/bin/openssl, which lacks Ed25519; runtime/update_crypto.py uses Homebrew's OpenSSL 3.
OPENSSL = next(
    (
        p for p in ('/opt/homebrew/opt/openssl@3/bin/openssl', '/usr/local/opt/openssl@3/bin/openssl')
        if sys.platform == 'darwin' and Path(p).exists()
    ), 'openssl'
)


class Services:
    def __init__(self, app, data, preview=False):
        self.app, self.data, self.preview, self.fields = Path(app), Path(data), preview, {}
        self.published = []

    def publish(self, **fields):
        self.fields.update({key: str(value) for key, value in fields.items()})
        self.published.append(dict(self.fields))


def app_zip(path, ident='calc', version='1.0.0', name='Calc'):
    with zipfile.ZipFile(path, 'w') as archive:
        archive.writestr(f'{ident}/app.ini', f'schema=1\nname={name}\nexec=run.sh\nversion={version}\nauthor=Us\n')
        archive.writestr(f'{ident}/run.sh', 'echo hi\n')
    return path


def entry(ident='calc', **extra):
    item = dict(
        id=ident,
        kind='app',
        name=ident.title(),
        version='1.0.0',
        author='RG DS Core',
        license='GPL-3.0-or-later',
        category='tools',
        rating='all',
        boards=['rgds', 'rgds-plus'],
        screens='both',
        min_core='0.1.0',
        size=1,
        sha256='0' * 64,
        url='https://github.com/kleinrein/rgds-core-apps/releases/download/x/x.zip',
        about={
            'en': 'English  text.',
            'nb': 'Norsk tekst.'
        },
        network=False
    )
    item.update(extra)
    return item


class AppStoreTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.keys = tempfile.TemporaryDirectory()
        cls.key = Path(cls.keys.name) / 'key'
        subprocess.run(
            [OPENSSL, 'genpkey', '-algorithm', 'ED25519', '-out',
             str(cls.key)], check=True, capture_output=True
        )
        cls.public = subprocess.run(
            [OPENSSL, 'pkey', '-in', str(cls.key), '-pubout', '-outform', 'DER'], check=True, capture_output=True
        ).stdout[-32:]
        cls.other = Path(cls.keys.name) / 'other'
        subprocess.run(
            [OPENSSL, 'genpkey', '-algorithm', 'ED25519', '-out',
             str(cls.other)], check=True, capture_output=True
        )

    @classmethod
    def tearDownClass(cls):
        cls.keys.cleanup()

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        root = Path(self.temp.name)
        self.app, self.data, self.apps = root / 'app', root / 'userdata', root / 'apps'
        (self.app / 'assets/store').mkdir(parents=True)
        (root / 'state').mkdir()
        self.data.mkdir()
        (self.app / 'VERSION').write_text('1.0.0\n')
        (root / 'state/store-trust.json').write_text(json.dumps(dict(schema=1, keys={'test': self.public.hex()})))
        env = {'RGDS_APPS_ROOT': str(self.apps), 'RGDS_BOARD': 'rgds'}
        patcher = mock.patch.dict(os.environ, env)
        patcher.start()
        self.addCleanup(patcher.stop)
        os.environ.pop('RGDS_STORE_DEV', None)
        for name, value in (('ALLOW_FILE', True), ('FEED_URL', (root / 'online/feed.json').as_uri())):
            patcher = mock.patch.object(app_store, name, value)
            patcher.start()
            self.addCleanup(patcher.stop)
        self.services = Services(self.app, self.data)

    def store(self):
        return AppStore(self.services)

    def write_feed(
        self,
        folder,
        entries,
        signed=True,
        key=None,
        key_id='test',
        sequence=None,
        age=0,
        valid=30,
        target='rgds-os',
        **extra
    ):
        """feed.json in `folder`: a signed envelope (tools/publish_update.py's) or, with signed=False, plain JSON.
        `age` days ago it was issued, `valid` days it lasts; the sequence defaults to the issue time."""
        from publish_update import sign
        folder = Path(folder)
        folder.mkdir(parents=True, exist_ok=True)
        value = dict(schema=1, entries=entries, **extra)
        if not signed:
            body = json.dumps(value).encode()
            (folder / 'feed.json').write_bytes(body)
            return body
        issued = int(time.time()) - age * 86400
        value.update(target=target, issued=issued, expires=issued + valid * 86400)
        value['sequence'] = sequence if sequence is not None else issued
        sign(value, key or self.key, key_id, folder / 'feed.json')
        return (folder / 'feed.json').read_bytes()

    def age_cache(self):
        old = time.time() - 7 * 3600
        os.utime(self.data / 'cache/store/feed.json', (old, old))

    def package(self, ident='calc', version='1.0.0'):
        path = app_zip(Path(self.temp.name) / f'pkg-{ident}-{version}.zip', ident, version)
        body = path.read_bytes()
        return entry(ident, version=version, size=len(body), sha256=hashlib.sha256(body).hexdigest(), url=path.as_uri())

    # -- parsing and filtering --
    def test_parse_drops_malformed_entries_and_refuses_other_schemas(self):
        feed = parse(json.dumps(dict(schema=1, entries=[entry(), entry('bad id!'), entry('x', sha256='nope'), 7])))
        self.assertEqual([e['id'] for e in feed['entries']], ['calc'])
        with self.assertRaises(ValueError):
            parse(json.dumps(dict(schema=2, entries=[])))

    def test_board_min_core_and_age_filters(self):
        self.assertTrue(suitable(entry(), 'rgds', '1.0.0'))
        self.assertFalse(suitable(entry(boards=['rgds-plus']), 'rgds', '1.0.0'))
        self.assertTrue(suitable(entry(boards=['rgds-plus']), None, '1.0.0'))  # a computer filters nothing
        self.assertFalse(suitable(entry(min_core='1.2.0'), 'rgds', '1.0.0'))
        self.assertTrue(suitable(entry(min_core='0.9.2'), 'rgds', '1.0.0'))
        self.assertTrue(suitable(entry(rating='all'), 'rgds', '1.0.0', max_age=7))
        self.assertFalse(suitable(entry(rating='12'), 'rgds', '1.0.0', max_age=7))
        self.assertTrue(suitable(entry(rating='PEGI 7'), 'rgds', '1.0.0', max_age=7))
        self.assertFalse(suitable(entry(rating=''), 'rgds', '1.0.0', max_age=17))  # unrated: hidden from kids
        self.assertTrue(suitable(entry(rating=''), 'rgds', '1.0.0'))
        self.assertEqual(
            (rating_age('all'), rating_age('16'), rating_age('ESRB T'), rating_age('?')), (0, 16, 13, None)
        )

    # -- signatures and fallbacks --
    def test_signed_online_feed_is_used_and_cached(self):
        self.write_feed(Path(self.temp.name) / 'online', [entry()])
        store = self.store()
        self.assertEqual([e['id'] for e in store.feed()['entries']], ['calc'])
        self.assertEqual(store.source, 'ok')
        self.assertFalse(store.stale)
        self.assertIn(b'"signed"', (self.data / 'cache/store/feed.json').read_bytes())

    def test_only_the_store_trust_file_is_trusted(self):
        root = Path(self.temp.name)
        self.write_feed(root / 'online', [entry()])
        # the same key pinned only as an OTA key: refused
        (root / 'state/store-trust.json').unlink()
        (root /
         'state/update-trust.json').write_text(json.dumps(dict(schema=1, feed='', keys={'test': self.public.hex()})))
        (self.app / 'os').mkdir()
        (self.app / 'os/update-trust.json').write_text(json.dumps(dict(schema=1, keys={'test': self.public.hex()})))
        with self.assertRaisesRegex(ValueError, 'verified'):
            self.store().feed()
        self.assertEqual(self.services.fields['st_feed'], 'untrusted')
        # no store trust file at all, the shipped empty one, then the image's os/ copy
        self.assertEqual(app_store.trusted_keys(self.app, self.data), {})
        (self.app / 'packaging').mkdir()
        shipped = (ROOT / 'packaging/store-trust.json').read_bytes()
        (self.app / 'packaging/store-trust.json').write_bytes(shipped)
        self.assertEqual(app_store.trusted_keys(self.app, self.data), json.loads(shipped)['keys'])
        (self.app / 'os/store-trust.json').write_text(json.dumps(dict(schema=1, keys={'img': self.public.hex()})))
        self.write_feed(root / 'online', [entry()], key_id='img')
        self.assertEqual(self.store().feed()['entries'][0]['id'], 'calc')
        # state/ wins over the image's copy
        (root / 'state/store-trust.json').write_text(json.dumps(dict(schema=1, keys={'test': self.public.hex()})))
        self.assertEqual(set(app_store.trusted_keys(self.app, self.data)), {'test'})

    def test_envelope_is_checked(self):
        online = Path(self.temp.name) / 'online'
        cases = {
            'wrong key id': dict(key_id='nobody'),
            'wrong target': dict(target='rgds-stock-aarch64'),
            'valid too long': dict(valid=200),
        }
        for name, extra in cases.items():
            with self.subTest(name):
                self.write_feed(online, [entry()], **extra)
                with self.assertRaises(ValueError):
                    self.store().feed()
                self.assertFalse((self.data / 'cache/store/feed.json').exists())
        # the signed bytes changed after signing
        self.write_feed(online, [entry()])
        note = json.loads((online / 'feed.json').read_text())
        inner = json.loads(base64.b64decode(note['signed']))
        inner['entries'][0]['url'] = 'https://github.com/evil/x.zip'
        note['signed'] = base64.b64encode(json.dumps(inner).encode()).decode()
        (online / 'feed.json').write_text(json.dumps(note))
        with self.assertRaises(ValueError):
            self.store().feed()
        # the old detached .sig format is no longer read
        body = json.dumps(dict(schema=1, entries=[entry()])).encode()
        (online / 'feed.json').write_bytes(body)
        with self.assertRaises(ValueError):
            self.store().feed()

    def test_rollback_is_refused(self):
        online = Path(self.temp.name) / 'online'
        self.write_feed(self.data / 'cache/store', [entry('newer')], sequence=2000)
        self.age_cache()
        self.write_feed(online, [entry('older')], sequence=1000)
        store = self.store()
        self.assertEqual(store.feed()['entries'][0]['id'], 'newer')
        self.assertEqual(store.source, 'cached')
        self.assertIn('older', store.warning)
        # the same sequence with other contents is a rollback too
        self.write_feed(online, [entry('other')], sequence=2000)
        self.assertEqual(self.store().feed()['entries'][0]['id'], 'newer')
        # a higher one replaces the cache
        self.write_feed(online, [entry('newest')], sequence=3000)
        store = self.store()
        self.assertEqual(store.feed()['entries'][0]['id'], 'newest')
        self.assertEqual(store.source, 'ok')

    def test_expired_online_feed_is_refused(self):
        self.write_feed(Path(self.temp.name) / 'online', [entry()], age=31)
        with self.assertRaisesRegex(ValueError, 'verified'):
            self.store().feed()
        self.assertFalse((self.data / 'cache/store/feed.json').exists())
        self.write_feed(self.data / 'cache/store', [entry('cached')])
        self.age_cache()
        store = self.store()
        self.assertEqual(store.feed()['entries'][0]['id'], 'cached')
        self.assertIn('expired', store.warning)

    def test_expired_cache_is_for_browsing_only(self):
        self.write_feed(self.data / 'cache/store', [self.package()], age=40)
        self.store().browse(dict(section='tools'))
        f = self.services.fields
        self.assertEqual((f['st_count'], f['st_0_id'], f['st_feed']), ('1', 'calc', 'cached'))
        self.assertIn('out of date', f['message'])
        with self.assertRaisesRegex(ValueError, 'expired'):
            self.store().get(dict(id='calc'))
        self.assertFalse((self.apps / 'calc').exists())
        # a fresh but expired cache still asks the network, and a current feed there installs
        self.write_feed(Path(self.temp.name) / 'online', [self.package()])
        store = self.store()
        store.get(dict(id='calc'))
        self.assertEqual(store.source, 'ok')
        self.assertTrue((self.apps / 'calc/app.ini').is_file())

    def test_feed_tool_signs_and_verifies(self):
        import contextlib
        import io
        feed = Path(self.temp.name) / 'feed.json'
        feed.write_text(json.dumps(dict(schema=1, entries=[entry()])))
        trust = Path(self.temp.name) / 'trust.json'
        trust.write_text(json.dumps(dict(schema=1, keys={'test': self.public.hex()})))
        tool = sys.modules['tools_app_feed']
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            tool.sign(mock.Mock(feed=str(feed), key=str(self.key), key_id='test'))
            first = json.loads(base64.b64decode(json.loads(feed.read_text())['signed']))
            tool.sign(mock.Mock(feed=str(feed), key=str(self.key), key_id='test'))  # signing again
            tool.verify(mock.Mock(feed=str(feed), trust=str(trust)))
        value = json.loads(base64.b64decode(json.loads(feed.read_text())['signed']))
        self.assertEqual(value['target'], 'rgds-os')
        self.assertGreater(value['sequence'], first['sequence'])
        self.assertEqual(value['expires'] - value['issued'], 30 * 86400)
        self.assertIn('signature trusted', out.getvalue())
        trust.write_text(json.dumps(dict(schema=1, keys={'test': '00' * 32})))
        with self.assertRaises(SystemExit):
            tool.verify(mock.Mock(feed=str(feed), trust=str(trust)))
        with self.assertRaises(SystemExit):
            tool.verify(mock.Mock(feed=str(feed), trust=str(ROOT / 'packaging/update-trust.json')))

    def test_feed_tool_init_refuses_to_overwrite(self):
        tool = sys.modules['tools_app_feed']
        key = Path(self.temp.name) / 'cfg/store-key.pem'
        trust = Path(self.temp.name) / 'store-trust.json'
        trust.write_text(json.dumps(dict(schema=1, keys={})))  # as shipped before the owner made the store key
        with mock.patch.object(tool, 'OPENSSL', OPENSSL), mock.patch('sys.stdout', new=__import__('io').StringIO()):
            tool.init(mock.Mock(key=str(key), key_id='store-2026', trust=str(trust)))
            self.assertEqual(key.stat().st_mode & 0o777, 0o600)
            pinned = json.loads(trust.read_text())['keys']
            self.assertEqual(list(pinned), ['store-2026'])
            before = key.read_bytes()
            with self.assertRaises(SystemExit):
                tool.init(mock.Mock(key=str(key), key_id='store-2027', trust=str(trust)))
        self.assertEqual(key.read_bytes(), before)

    def test_feed_signed_by_an_unknown_key_is_never_used(self):
        self.write_feed(Path(self.temp.name) / 'online', [entry()], key=self.other)
        with self.assertRaisesRegex(ValueError, 'verified'):
            self.store().feed()
        self.assertEqual(self.services.fields['st_feed'], 'untrusted')
        self.assertFalse((self.data / 'cache/store/feed.json').exists())

    def test_tampered_feed_falls_back_to_the_cache_and_says_so(self):
        self.write_feed(self.data / 'cache/store', [entry('cached')], sequence=1)
        self.age_cache()
        online = Path(self.temp.name) / 'online'
        self.write_feed(online, [entry('real')])
        note = json.loads((online / 'feed.json').read_text())
        note['signed'] = base64.b64encode(json.dumps(dict(schema=1, entries=[entry('evil')])).encode()).decode()
        (online / 'feed.json').write_text(json.dumps(note))
        store = self.store()
        self.assertEqual([e['id'] for e in store.feed()['entries']], ['cached'])
        self.assertEqual(store.source, 'cached')
        self.assertIn('could not be verified', store.warning)

    def test_fresh_cache_skips_the_network(self):
        self.write_feed(self.data / 'cache/store', [entry('cached')])
        self.write_feed(Path(self.temp.name) / 'online', [entry('online')])
        store = self.store()
        self.assertEqual(store.feed()['entries'][0]['id'], 'cached')
        self.assertEqual(store.source, 'ok')

    def test_order_is_cache_then_bundled(self):
        self.write_feed(self.app / 'assets/store', [entry('bundled')])
        store = self.store()
        self.assertEqual(store.feed()['entries'][0]['id'], 'bundled')
        self.assertEqual(store.source, 'bundled')
        self.write_feed(self.data / 'cache/store', [entry('cached')])
        self.age_cache()
        store = self.store()
        self.assertEqual(store.feed()['entries'][0]['id'], 'cached')
        self.assertEqual(store.source, 'cached')

    def test_unsigned_bundled_feed_only_with_the_dev_switch(self):
        self.write_feed(self.app / 'assets/store', [entry('bundled')], signed=False)
        with self.assertRaises(ValueError):
            self.store().feed()
        self.assertEqual(self.services.fields['st_feed'], 'untrusted')
        with mock.patch.dict(os.environ, {'RGDS_STORE_DEV': '1'}):
            self.assertEqual(self.store().feed()['entries'][0]['id'], 'bundled')
        with mock.patch.dict(os.environ, {'RGDS_STORE_DEV': '0'}):
            with self.assertRaises(ValueError):
                self.store().feed()

    def test_unsigned_cache_is_not_trusted_even_with_the_dev_switch(self):
        self.write_feed(self.data / 'cache/store', [entry('cached')], signed=False)
        with mock.patch.dict(os.environ, {'RGDS_STORE_DEV': '1'}):
            with self.assertRaises(ValueError):
                self.store().feed()

    def test_no_feed_anywhere(self):
        with self.assertRaisesRegex(ValueError, 'not available'):
            self.store().feed()
        self.assertEqual(self.services.fields['st_feed'], 'none')

    def test_shipped_starter_feed_parses(self):
        # signed with the store key pinned in packaging/store-trust.json (tools/app_feed.py sign)
        keys = json.loads((ROOT / 'packaging/store-trust.json').read_bytes())['keys']
        feed = app_store.authentic((ROOT / 'assets/store/feed.json').read_bytes(), keys)
        self.assertEqual(
            {e['id']
             for e in feed['entries']},
            {'calculator', 'clock', 'flipbook', 'hwtest', 'notes', 'paintbox', 'puzzles', 'snake', 'terminal'}
        )

    def test_file_urls_refused_outside_tests(self):
        with mock.patch.object(app_store, 'ALLOW_FILE', False):
            self.assertFalse(app_store.allowed('file:///etc/passwd'))
        self.assertFalse(app_store.allowed('http://github.com/x'))
        self.assertFalse(app_store.allowed('https://example.com/x'))
        self.assertTrue(app_store.allowed('https://github.com/kleinrein/rgds-core-apps/releases/download/a/b.zip'))

    # -- browse --
    def test_browse_publishes_rows_for_a_section(self):
        self.write_feed(
            Path(self.temp.name) / 'online', [
                entry('calc'),
                entry('paint', category='create', network=True, screens='top'),
                entry('plusonly', boards=['rgds-plus']),
                entry('grown', rating='18'),
            ]
        )
        app_zip(Path(self.temp.name) / 'calc.zip', 'calc', '0.9.0')
        import apps
        apps.install(Path(self.temp.name) / 'calc.zip', self.apps)
        self.services.fields['st_7_id'] = 'stale'
        self.store().browse(dict(section='tools', lang='nb-NO', max_age=12))
        f = self.services.fields
        self.assertEqual((f['st_section'], f['st_count'], f['st_feed'], f['st_updates']), ('tools', '1', 'ok', '1'))
        self.assertNotIn('st_7_id', f)
        self.assertEqual(f['st_0_id'], 'calc')
        self.assertEqual(f['st_0_installed'], '0.9.0')
        self.assertEqual(f['st_0_action'], 'update')
        self.assertEqual(f['st_0_about'], 'Norsk tekst.')
        for suffix in (
            'name', 'author', 'license', 'size', 'version', 'kind', 'category', 'network', 'screens', 'cover', 'shot',
            'icon'
        ):
            self.assertIn(f'st_0_{suffix}', f)
        self.store().browse(dict(section='create', lang='fr'))
        self.assertEqual(
            (f['st_count'], f['st_0_id'], f['st_0_network'], f['st_0_action']), ('1', 'paint', '1', 'install')
        )
        self.assertEqual(f['st_0_about'], 'English text.')

    def test_featured_list_then_newest(self):
        online = Path(self.temp.name) / 'online'
        self.write_feed(online, [entry('a'), entry('b'), entry('c')], featured=['c', 'missing', 'a'])
        self.store().browse(dict(section='featured'))
        f = self.services.fields
        self.assertEqual([f['st_0_id'], f['st_1_id']], ['c', 'a'])
        self.write_feed(online, [entry('a', added='2026-01-01'), entry('b', added='2026-03-01'), entry('c')])
        (self.data / 'cache/store/feed.json').unlink()
        self.store().browse(dict(section='featured'))
        self.assertEqual([f['st_0_id'], f['st_1_id'], f['st_2_id']], ['b', 'a', 'c'])

    def test_browse_all_groups_by_category(self):
        self.write_feed(
            self.data / 'cache/store', [
                entry('a', category='play'),
                entry('b', category='tools'),
                entry('c', category='play'),
                entry('d', category='tools')
            ]
        )
        self.store().browse(dict(section='all'))
        f = self.services.fields
        self.assertEqual((f['st_section'], f['st_count']), ('all', '4'))
        self.assertEqual([f[f'st_{n}_id'] for n in range(4)], ['b', 'd', 'a', 'c'])

    def test_an_installed_app_without_a_cover_shows_its_own_icon(self):
        self.write_feed(Path(self.temp.name) / 'online', [entry('calc'), entry('paint')])
        archive = app_zip(Path(self.temp.name) / 'calc.zip', 'calc')
        with zipfile.ZipFile(archive, 'a') as zipped:
            zipped.write(ROOT / 'apps/calculator/icon.png', 'calc/icon.png')
        import apps
        apps.install(archive, self.apps)
        self.store().browse(dict(section='tools'))
        f = self.services.fields
        rows = {f[f'st_{n}_id']: n for n in range(2)}
        icon = Path(f[f'st_{rows["calc"]}_icon'])
        self.assertEqual((icon.name, icon.read_bytes()[:2]), ('box.bmp', b'BM'))  # the Apps shelf's cover, made now
        self.assertTrue(icon.is_relative_to(self.data / 'library'))
        self.assertEqual(f[f'st_{rows["calc"]}_cover'], '')
        self.assertEqual(f[f'st_{rows["paint"]}_icon'], '')  # not installed: the bag
        self.store().remove(dict(id='calc'))
        self.assertEqual(f[f'st_{rows["calc"]}_icon'], '')

    def test_an_app_not_installed_shows_the_feeds_icon(self):
        # rgds-core-apps carries icons/<id>.png; the store crops it like a shelf cover, transparency kept
        icon_url = (ROOT / 'apps/calculator/icon.png').as_uri()
        self.write_feed(Path(self.temp.name) / 'online', [entry('paint', icon=icon_url)])
        self.store().browse(dict(section='tools'))
        f = self.services.fields
        icon = Path(f['st_0_icon'])
        self.assertEqual((icon.name, icon.read_bytes()[:2]), ('icon.bmp', b'BM'))
        self.assertEqual(f['st_0_cover'], '')

    def test_browse_refuses_unknown_sections(self):
        with self.assertRaises(ValueError):
            self.store().browse(dict(section='games'))

    # -- get, check, remove --
    def test_get_installs_and_detects_updates(self):
        online = Path(self.temp.name) / 'online'
        first = self.package('calc', '1.0.0')
        self.write_feed(online, [first])
        self.store().browse(dict(section='tools'))
        self.store().get(dict(id='calc'))
        self.assertTrue((self.apps / 'calc/app.ini').is_file())
        f = self.services.fields
        self.assertNotIn('st_get', f)
        self.assertEqual(
            (f['st_0_installed'], f['st_0_action'], f['st_received']), ('1.0.0', 'open', str(first['size']))
        )
        self.assertTrue(
            any(p.get('st_get') == 'calc' and p.get('st_size') == str(first['size']) for p in self.services.published)
        )
        self.assertEqual(list((self.data / 'cache/store/downloads').iterdir()), [])
        self.store().check({})
        self.assertEqual(f['st_updates'], '0')
        self.write_feed(online, [self.package('calc', '1.1.0')])
        (self.data / 'cache/store/feed.json').unlink()
        self.store().check({})
        self.assertEqual(f['st_updates'], '1')
        self.store().get(dict(id='calc'))
        self.assertIn('version=1.1.0', (self.apps / 'calc/app.ini').read_text())
        self.assertEqual(f['st_updates'], '0')

    def test_hash_mismatch_is_refused(self):
        bad = self.package()
        bad['sha256'] = 'f' * 64
        self.write_feed(Path(self.temp.name) / 'online', [bad])
        with self.assertRaisesRegex(ValueError, 'intact'):
            self.store().get(dict(id='calc'))
        self.assertFalse((self.apps / 'calc').exists())
        self.assertEqual(list((self.data / 'cache/store/downloads').iterdir()), [])

    def test_larger_than_the_feed_says_is_refused(self):
        big = self.package()
        big['size'] -= 10
        self.write_feed(Path(self.temp.name) / 'online', [big])
        with self.assertRaisesRegex(ValueError, 'larger'):
            self.store().get(dict(id='calc'))
        self.assertFalse((self.apps / 'calc').exists())

    def test_package_under_another_name_is_refused(self):
        item = self.package('calc')
        item['id'] = 'other'
        self.write_feed(Path(self.temp.name) / 'online', [item])
        with self.assertRaisesRegex(ValueError, 'another name'):
            self.store().get(dict(id='other'))
        self.assertFalse((self.apps / 'calc').exists())

    def test_packs_and_kid_hidden_entries_are_refused(self):
        self.write_feed(Path(self.temp.name) / 'online', [entry('themes', kind='pack'), entry('grown', rating='18')])
        with self.assertRaisesRegex(ValueError, 'Packs come later'):
            self.store().get(dict(id='themes'))
        with self.assertRaisesRegex(ValueError, 'not in the store'):
            self.store().get(dict(id='grown', max_age=12))

    def test_remove_keeps_or_forgets_data(self):
        online = Path(self.temp.name) / 'online'
        self.write_feed(online, [self.package()])
        self.store().browse(dict(section='tools'))
        self.store().get(dict(id='calc'))
        (self.data / 'apps/calc').mkdir(parents=True)
        self.store().remove(dict(id='calc'))
        f = self.services.fields
        self.assertFalse((self.apps / 'calc').exists())
        self.assertTrue((self.data / 'apps/calc').is_dir())
        self.assertEqual((f['st_0_installed'], f['st_0_action']), ('', 'install'))
        self.store().get(dict(id='calc'))
        self.store().remove(dict(id='calc', forget_data=True))
        self.assertFalse((self.data / 'apps/calc').exists())
        with self.assertRaises(ValueError):
            self.store().remove(dict(id='calc'))

    def test_download_resumes_from_a_part_file(self):
        import http.server
        import threading
        item = self.package()
        body = Path(item['url'][len('file://'):]).read_bytes()
        seen = []

        class Ranged(http.server.BaseHTTPRequestHandler):
            def do_GET(self):
                seen.append(self.headers.get('Range'))
                start = int(self.headers['Range'][6:-1]) if self.headers.get('Range') else 0
                self.send_response(206 if start else 200)
                if start: self.send_header('Content-Range', f'bytes {start}-{len(body)-1}/{len(body)}')
                self.send_header('Content-Length', str(len(body) - start))
                self.end_headers()
                self.wfile.write(body[start:])

            def log_message(self, *args):
                pass

        server = http.server.HTTPServer(('127.0.0.1', 0), Ranged)
        threading.Thread(target=server.serve_forever, daemon=True).start()
        self.addCleanup(server.server_close)
        self.addCleanup(server.shutdown)
        item['url'] = f'http://127.0.0.1:{server.server_port}/calc.zip'
        self.write_feed(Path(self.temp.name) / 'online', [item])
        downloads = self.data / 'cache/store/downloads'
        downloads.mkdir(parents=True)
        (downloads / (item['sha256'] + '.part')).write_bytes(body[:100])
        (downloads / ('0' * 64 + '.part')).write_bytes(b'stale')
        with mock.patch.object(app_store, 'allowed', lambda url: str(url).startswith(('file:', 'http://127.0.0.1'))):
            self.store().get(dict(id='calc'))
        self.assertEqual(seen, ['bytes=100-'])
        self.assertTrue((self.apps / 'calc/app.ini').is_file())
        self.assertEqual(list(downloads.iterdir()), [])


def _load_feed_tool():
    import importlib.util
    spec = importlib.util.spec_from_file_location('tools_app_feed', ROOT / 'tools/app_feed.py')
    module = importlib.util.module_from_spec(spec)
    sys.modules['tools_app_feed'] = module
    spec.loader.exec_module(module)


sys.path.insert(0, str(ROOT / 'tools'))
_load_feed_tool()

if __name__ == '__main__':
    unittest.main()
