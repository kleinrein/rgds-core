"""Updates, extra content and mods of 3DS games: src/platform/ctr_content.hpp and runtime/ctr_content.py on the same
files, and what both must say about them."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / 'runtime'), str(ROOT / 'tests')]

import ctr_content as content
from ctr_fixture import MK7, cartridge, cia, extra_of, mod, ncch, state, update_of

PROBE = ROOT / 'build/host/ctr-content-probe'


def line(item):
    return '%s %s %016X %d %d %d %s' % (
        item.kind, item.fault, item.title, item.version, item.items, item.size, item.path
    )


class CtrContentTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        PROBE.parent.mkdir(parents=True, exist_ok=True)
        subprocess.run(
            [
                os.environ.get('CXX', 'clang++'), '-std=c++17', '-O1', '-Wall', '-Wextra', '-Werror', '-Isrc/platform',
                'tests/ctr_content_probe.cpp', '-o',
                str(PROBE)
            ],
            cwd=ROOT,
            check=True
        )

    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name).resolve()
        self.card = self.root / 'card/roms/3ds'
        self.device = self.root / 'data/roms/3ds'
        for folder in (self.card, self.device):
            folder.mkdir(parents=True)
        self.game = self.card / 'Mario Kart 7.3ds'
        self.game.write_bytes(cartridge(MK7, services=('srv:', 'nwm::UDS')))
        self.cache = self.root / 'cache/3ds-content.tsv'
        self.ini = self.root / 'library/addons.ini'
        self.point = self.root / 'library/auto-rgds-play.dss'
        env = mock.patch.dict(os.environ, RGDS_3DS_CONTENT_ROOT=str(self.device))
        env.start()
        self.addCleanup(env.stop)

    def probe(self, *args):
        done = subprocess.run([str(PROBE), *map(str, args)], capture_output=True, check=True)
        return os.fsdecode(done.stdout)

    def cia(self, data, name='a.cia'):
        path = self.root / name
        path.write_bytes(data)
        found = content.read_cia(path)
        self.assertEqual(self.probe('cia', path), (line(found) if found else 'not a cia') + '\n')
        return found

    def find(self, cached=True):
        """find, choose, text and the save point's questions in both languages; the Python answers."""
        with_cache, without = [], []
        for out, cache in ((without, ''), (with_cache, self.cache)):
            if out is with_cache and not cached: continue
            addons = content.find(self.game, cache)
            choices = content.read_choices(self.ini)
            chosen = content.choose(addons, choices)
            out.append('update ' + (line(addons.update) if addons.update else 'none'))
            out += ['extra ' + line(item) for item in addons.extra]
            out += ['mod %s %s %d %d %s' % (m.name, m.fault, m.files, m.bytes, m.root) for m in addons.mods]
            out += ['unusable ' + line(item) for item in addons.unusable]
            out.append('empty %d' % chosen.empty())
            out += os.fsdecode(content.text(chosen, addons.title)).splitlines()
            out.append('state %s %d' % (content.state_id(self.point), content.differs(self.point, chosen)))
            recorded = content.state_text(self.point)
            if recorded is not None:
                made = content.parse(recorded)
                out.append('there %d' % (content.still_there(made[0]) if made else -1))
            ini = self.ini.read_bytes() if self.ini.exists() else None
            content.write_choices(self.ini, choices)
            mine = self.ini.read_bytes() if self.ini.exists() else None
            kept = cache.read_bytes() if cache and cache.exists() else None
            if ini is not None: self.ini.write_bytes(ini)
            self.assertEqual(self.probe('find', self.game, cache, self.ini, self.point).splitlines(), out)
            self.assertEqual(self.ini.read_bytes() if self.ini.exists() else None, mine)
            if cache:  # the C++ writes the same cache from nothing
                cache.unlink(missing_ok=True)
                self.probe('find', self.game, cache, self.ini, self.point)
                self.assertEqual(cache.read_bytes() if cache.exists() else b'', kept or b'')
        if with_cache: self.assertEqual(with_cache, without)
        return addons, chosen

    # ---- one file ----

    def test_kinds(self):
        for title, kind in (
            (MK7, 'game'), (update_of(MK7), 'update'), (extra_of(MK7), 'extra'), (0x000480044b454945, 'other'),
            (0x0004001000021000, 'other')
        ):
            found = self.cia(cia(title, 1040))
            self.assertEqual((found.kind, found.fault, found.title, found.version), (kind, 'none', title, 1040))
        self.assertIsNone(self.cia(b'not a cia at all'))
        self.assertIsNone(self.cia(b''))
        self.assertIsNone(content.read_cia(self.root / 'missing.cia'))

    def test_encryption(self):
        title = update_of(MK7)
        for expect, program, marked in (
            ('none', ncch(title), False),
            ('none', ncch(title), True),  # decrypted, the TMD's bit left on: no proof
            ('none', ncch(title, plain=False), False),  # the extended header can be read
            ('encrypted', ncch(title, plain=False, jump=0x1122334455667788), False),
            ('encrypted', ncch(title, plain=False, extended=False), False),
            ('encrypted', b'\xa5' * 0x800, True),
            ('broken', b'\xa5' * 0x800, False),
        ):
            self.assertEqual(self.cia(cia(title, contents=[(0, program)], encrypted=marked)).fault, expect)
        # extra content has no extended header, and every part of it is used
        title, good = extra_of(MK7), ncch(extra_of(MK7), extended=False)
        bad = ncch(extra_of(MK7), extended=False, plain=False)
        self.assertEqual(self.cia(cia(title, contents=[(0, good), (1, bad)])).fault, 'encrypted')
        # a game's manual is not used
        self.assertEqual(self.cia(cia(MK7, contents=[(0, ncch(MK7)), (1, b'\xa5' * 0x200)])).fault, 'none')

    def test_present_contents(self):
        title = extra_of(MK7)
        part = ncch(title, extended=False)
        # the bit belongs to the content's index, not its place; one that is not there takes no space
        found = self.cia(cia(title, contents=[(0, part), (5, b'\xa5' * 0x400), (9, part), (300, part)], absent=(5,)))
        self.assertEqual((found.fault, found.items), ('none', 3))
        self.assertEqual(self.cia(cia(title, contents=[(0, part)], absent=(0,))).fault, 'empty')
        self.assertEqual(self.cia(cia(title, contents=[])).fault, 'empty')
        self.assertEqual(self.cia(cia(update_of(MK7), contents=[(0, part), (1, part)], absent=(0,))).fault, 'broken')

    def test_damaged_files(self):
        whole = cia(update_of(MK7), 1040)
        for length in (4, 0x100, 0x201f, 0x2020, 0x2a40, 0x2e00, 0x2f00, 0x3700, len(whole) - 1):
            self.assertEqual(self.cia(whole[:length]).fault, 'broken', hex(length))
        self.assertEqual(self.cia(cia(update_of(MK7), signature=0x20000)).fault, 'broken')
        for at, value in ((16, b'\xff\xff\xff\x7f'), (8, b'\xff\xff\xff\xff'), (12, b'\xf0\xff\xff\xff')):
            self.assertEqual(self.cia(whole[:at] + value + whole[at + 4:]).fault, 'broken')
        tmd = whole.index((0x10004).to_bytes(4, 'big'))
        count, size = tmd + 0x140 + 0x9e, tmd + 0x140 + 0xc4 + 0x900 + 8
        self.assertEqual(self.cia(whole[:count] + b'\xff\xff' + whole[count + 2:]).fault, 'broken')
        self.assertEqual(self.cia(whole[:size] + b'\xff' * 8 + whole[size + 8:]).fault, 'broken')

    def test_games(self):
        for name, data, expect in (
            ('a.3ds', cartridge(MK7, services=('srv:', 'nwm::UDS')),
             (MK7, True, 0x4000, 4)), ('a.cci', cartridge(MK7, services=('srv:', 'nwm::EXT')), (MK7, False, 0x4000, 4)),
            ('a.cxi', ncch(MK7, services=('nwm::UDS',)), (MK7, True, 0, 4)),
            ('a.cia', cia(MK7, contents=[(0, ncch(MK7, services=['fs:USER'] * 33 + ['nwm::UDS']))]),
             None), ('a.3dsx', b'3DSX' + bytes(0x400), (0, False, 0, 0)), ('b.3ds', b'', (0, False, 0, 0))
        ):
            path = self.root / name
            path.write_bytes(data)
            offset, length = content.game_ncch(path)
            found = content.game_title(path), content.game_has_wireless(path), offset, length
            self.assertEqual(self.probe('game', path), '%016X %d %d %d\n' % found)
            if expect: self.assertEqual(found, expect)
            else: self.assertEqual(found[:2] + (data[offset + 0x100:offset + 0x104],), (MK7, True, b'NCCH'))

    # ---- everything for one game ----

    def test_nothing(self):
        addons, chosen = self.find()
        self.assertEqual((addons.title, chosen.empty(), chosen.id()), (MK7, True, 'plain'))
        self.assertFalse(self.cache.exists())

    def test_which_files_are_the_games(self):
        for place, title, version in (
            ('updates/old.cia', update_of(MK7), 1024), ('anywhere/new.CIA', update_of(MK7),
                                                        1040), ('updates/other.cia', update_of(0x55d00), 5232),
            ('dlc.cia', extra_of(MK7), 16), ('dlc-old.cia', extra_of(MK7), 1), ('dlc2.cia', extra_of(MK7, 3), 2),
            ('dlc3.cia', extra_of(0x55d00), 2), ('game.cia', MK7, 0), ('.hidden/x.cia', update_of(MK7), 9000),
            ('Pocket Native/x.cia', update_of(MK7), 9001), ('mods/x.cia', update_of(MK7), 9002),
            ('1/2/3/4/five.cia', extra_of(MK7, 5), 1), ('1/2/3/4/5/six.cia', extra_of(MK7, 6), 1)
        ):
            mod(self.card, {place: cia(title, version)})
        (self.card / 'link.cia').symlink_to(self.card / '.hidden/x.cia')
        mod(self.device, {'updates/bad.cia': cia(update_of(MK7), 1056)[:-1]})
        addons, chosen = self.find()
        self.assertEqual(addons.update.path, self.card / 'anywhere/new.CIA')
        self.assertEqual([(e.title & 0xff, e.version) for e in addons.extra], [(0, 16), (3, 2), (5, 1)])
        self.assertEqual([(u.fault, u.version) for u in addons.unusable], [('broken', 1056)])
        self.assertEqual(len(self.cache.read_text().splitlines()), 10)
        self.assertFalse(chosen.empty())

    def test_the_newest_updates_of_the_whole_card_at_once(self):
        mod(
            self.card, {
                'updates/old.cia': cia(update_of(MK7), 1024),
                'updates/new.cia': cia(update_of(MK7), 1040),
                'updates/other.cia': cia(update_of(0x55d00), 5232),
                'updates/cut.cia': cia(update_of(0x55e00), 9)[:-1],
                'updates/dlc.cia': cia(extra_of(MK7), 16),
            }
        )
        mod(self.device, {'updates/newer.cia': cia(update_of(MK7), 1056)})
        for _ in range(2):  # read from the files, then from the cache
            self.assertEqual(self.probe('updates', self.game, self.cache), '30700 1056\n55d00 5232\n')
        self.assertEqual(self.find()[0].update.version, 1056)

    def test_only_the_mods_asked_for_are_looked_into(self):
        for name in ('A', 'B'):
            mod(self.card / 'mods/0004000000030700' / name, {'romfs/x': b'1'})
        self.assertEqual(self.probe('only', self.game), 'update none\n')
        self.assertIn('mod B none 1 1 ', self.probe('only', self.game, 'B', 'Gone'))
        self.assertNotIn('mod A', self.probe('only', self.game, 'B', 'Gone'))

    def test_the_cache_is_only_a_cache(self):
        path = self.card / 'updates/u.cia'
        mod(self.card, {'updates/u.cia': cia(update_of(MK7), 1024)})
        self.find()
        self.cache.write_text(self.cache.read_text().replace('\t1024\t', '\t77\t') + 'rubbish\n')
        self.assertEqual(content.find(self.game, self.cache).update.version, 77)  # it is what answers
        os.utime(path, ns=(1, 1))
        self.assertEqual(self.find()[0].update.version, 1024)
        path.unlink()
        self.assertIsNone(content.find(self.game, self.cache).update)
        self.assertEqual(self.cache.read_text(), '')
        self.find()

    def test_roots(self):
        self.assertEqual(content.roots(self.game), [self.card, self.device])
        self.assertEqual(content.roots(self.card / 'Racing/a.3ds'), [self.card, self.device])
        self.assertEqual(content.roots(self.root / 'card/3DS/roms/a.3ds'), [self.root / 'card/3DS', self.device])
        self.assertEqual(content.roots(self.root / 'games/a.3ds'), [self.root / 'games', self.device])
        self.assertEqual(content.roots(self.device / 'x/a.3ds'), [self.device])

    def test_mods(self):
        by_title, by_name = self.card / 'mods/0004000000030700', self.card / 'mods/Mario Kart 7'
        mod(by_title / 'HD Textures', {'romfs/a.bin': b'12345', 'romfs/b/c.bin': b'1', 'romfs/.DS_Store': b'x'})
        mod(by_title / 'Code', {'exefs/code.ips': b'PATCHEOF', 'readme.txt': b'hi'})
        mod(by_name / 'HD Textures', {'romfs/other.bin': b'not this one'})
        mod(by_name / 'Luma', {'luma/titles/0004000000030700/code.bps': b'BPS1'})
        mod(by_name / 'Other game', {'luma/titles/0004000000055D00/code.bps': b'BPS1'})
        mod(by_name / 'Nothing', {'readme.txt': b'hi'})
        mod(by_name / 'Tab\there', {'romfs/a': b'1'})
        mod(by_name / 'Long', {'romfs/' + '/'.join('d' * 16) + '/a': b'1'})
        mod(by_name / ('n' * 121), {'romfs/a': b'1'})
        (by_name / 'No files/romfs').mkdir(parents=True)
        mod(self.device / 'mods/0004000000030700/Device', {'code.bin': b'123'})
        self.ini.parent.mkdir(parents=True)
        self.ini.write_text('schema=1\nmod_on_0=HD Textures\nmod_on_1=Luma\nmod_on_2=Nothing\nmod_on_3=Gone\n')
        addons, chosen = self.find()
        self.assertEqual(
            {m.name: (m.fault, m.files, m.bytes)
             for m in addons.mods}, {
                 'Code': ('none', 2, 10),
                 'Device': ('none', 1, 3),
                 'HD Textures': ('none', 2, 6),
                 'Long': ('broken', 0, 0),
                 'Luma': ('none', 1, 4),
                 'No files': ('empty', 0, 0),
                 'Nothing': ('empty', 0, 0),
                 'Other game': ('wronggame', 0, 0),
                 'Tab\there': ('broken', 0, 0),
                 'n' * 121: ('broken', 0, 0)
             }
        )
        self.assertEqual([m.name for m in chosen.mods], ['HD Textures', 'Luma'])
        self.assertEqual(chosen.mods[1].root, by_name / 'Luma/luma/titles/0004000000030700')
        for number in range(40):
            mod(by_title / ('m%02d' % number), {'code.bin': b'1'})
        self.assertEqual(len(self.find()[0].mods), 32)

    def test_identity_of_a_set(self):
        def id_of(*names, update=False):
            chosen = content.choose(content.find(self.game), content.Choices(update, True, set(names)))
            return chosen.id()

        folder = self.card / 'mods/0004000000030700'
        mod(folder / 'A', {'romfs/x': b'1', 'romfs.txt': b'22'})
        mod(folder / 'B', {'romfs/x': b'1'})
        mod(self.card, {'dlc.cia': cia(extra_of(MK7), 1)})
        self.assertEqual(id_of(), 'plain')  # extra content is not in it
        mod(self.card, {'u.cia': cia(update_of(MK7), 1040)})
        size = (self.card / 'u.cia').stat().st_size

        def fnv(text):
            value = 0xcbf29ce484222325
            for byte in text.encode():
                value = (value ^ byte) * 0x100000001b3 % 2**64
            return '%016x' % value

        self.assertEqual(id_of(update=True), fnv('update 0004000E00030700 1040 %d\n' % size))
        self.assertEqual(id_of('B', 'A'), fnv('mod A\nromfs.txt\t2\nromfs/x\t1\nmod B\nromfs/x\t1\n'))
        before = id_of('A')
        mod(folder / 'A', {'romfs/y': b''})
        self.assertNotEqual(id_of('A'), before)
        # what changes the program counts by what is in it, not only by its size
        content.write_choices(self.ini, content.Choices(mods_on={'C'}))
        for name in ('code.bin', 'exefs/code.ips', 'code.bps', 'EXEFS/ExHeader.bin'):
            mod(folder / 'C', {'romfs/code.bin': b'12', name: b'old'})
            before = id_of('C')
            old = self.find()[1].id()
            mod(folder / 'C', {'romfs/code.bin': b'34'})
            self.assertEqual(id_of('C'), before)
            mod(folder / 'C', {name: b'new'})
            self.assertNotEqual(id_of('C'), before)
            self.assertNotEqual(self.find()[1].id(), old)
        mod(folder / 'D', {'code.bin': b'123456789', 'romfs/x': b'1'})
        self.assertEqual(id_of('D'), fnv('mod D\ncode.bin\t9\tCBF43926\nromfs/x\t1\n'))

    def test_a_set_reads_its_mods_for_the_id_once(self):
        mod(self.card / 'mods/0004000000030700/A', {'romfs/x': b'1'})
        chosen = content.choose(content.find(self.game), content.Choices(mods_on={'A'}))
        with mock.patch.object(content.Set, 'fresh_id', autospec=True, side_effect=content.Set.fresh_id) as walk:
            self.assertEqual(len({chosen.id() for _ in range(5)}), 1)
            self.assertTrue(content.still_there(chosen))  # this one looks again
        self.assertEqual(walk.call_count, 2)

    def test_choices(self):
        self.assertEqual(content.read_choices(self.ini), content.Choices())
        content.write_choices(self.ini, content.Choices(False, False, {'Ü', 'b=c', 'a'}))
        self.assertEqual(self.ini.read_text(), 'schema=1\nupdate=0\nextra=0\nmod_on_0=a\nmod_on_1=b=c\nmod_on_2=Ü\n')
        self.assertEqual(content.read_choices(self.ini), content.Choices(False, False, {'Ü', 'b=c', 'a'}))
        self.find()
        content.write_choices(self.ini, content.Choices())
        self.assertFalse(self.ini.exists())

    # ---- save points ----

    def test_text_and_save_points(self):
        folder = self.card / 'mods/0004000000030700/HD Textures'
        mod(folder, {'romfs/a': b'1'})
        mod(self.card, {'updates/mk7.cia': cia(update_of(MK7), 1040), 'updates/dlc.cia': cia(extra_of(MK7), 16)})
        everything = content.Choices(mods_on={'HD Textures'})
        content.write_choices(self.ini, everything)
        addons, chosen = self.find()
        made = content.text(chosen, MK7)
        size = (self.card / 'updates/mk7.cia').stat().st_size, (self.card / 'updates/dlc.cia').stat().st_size
        self.assertEqual(
            made.decode(), 'rgds-content\t1\ntitle\t0004000000030700\nid\t%s\nupdate\t1040\t%d\t%s\n'
            'extra\t0004008C00030700\t16\t%d\t%s\nmod\tHD Textures\t%s\n' %
            (chosen.id(), size[0], self.card / 'updates/mk7.cia', size[1], self.card / 'updates/dlc.cia', folder)
        )
        parsed, title = content.parse(made)
        self.assertEqual((title, content.text(parsed, title), parsed.recorded), (MK7, made, chosen.id()))

        def differs(choices, text=made):
            state(self.point, text)
            content.write_choices(self.ini, choices)
            self.find()
            return content.differs(self.point, content.choose(content.find(self.game), choices))

        self.assertFalse(differs(everything))
        self.assertTrue(differs(content.Choices()))
        self.assertTrue(differs(content.Choices(False, True, {'HD Textures'})))
        self.assertTrue(differs(content.Choices(True, False, {'HD Textures'})))  # its extra content would be missed
        another = made.replace(b'0004008C00030700', b'0004008C00030701')
        self.assertTrue(differs(everything, another))  # one extra content is not another
        plain = content.Choices(False, False)
        self.assertFalse(differs(plain, None))
        self.assertFalse(differs(content.Choices(False, True), None))  # adding extra content is no difference
        self.assertTrue(differs(content.Choices(), None))
        self.assertTrue(differs(plain, b'rgds-content\t2\nnews\n'))  # from a later version
        self.assertEqual(content.state_id(self.point), 'unknown')
        self.point.unlink()
        self.assertFalse(content.differs(self.point, chosen))

        state(self.point, made)
        self.assertTrue(content.still_there(parsed))
        mod(folder, {'romfs/a': b'12'})
        self.find()
        self.assertFalse(content.still_there(parsed))
        mod(folder, {'romfs/a': b'2'})
        self.assertTrue(content.still_there(parsed))
        (self.card / 'updates/dlc.cia').unlink()
        self.find()
        self.assertFalse(content.still_there(parsed))

    def test_bad_texts(self):
        good = b'rgds-content\t1\ntitle\t0004000000030700\nid\tplain\n'
        self.assertIsNotNone(content.parse(good))
        for bad in (
            b'', b'\n', good[:-1], good[15:], b'rgds-content\t1\nid\tplain\n', good.replace(b'id', b'ix'),
            good + b'update\tx\t1\t/a\n', good + b'update\t1\t1\n', good + b'extra\tzz\t1\t1\t/a\n', good + b'\n',
            good + b'mod\t' + b'm' * 65536 + b'\t/a\n'
        ):
            self.assertIsNone(content.parse(bad), bad[:80])
            if bad:
                state(self.point, bad)
                self.find(cached=False)
        # a trailer that claims more than the file holds
        self.point.write_bytes(b'x' * 20 + b'\xff\0\0\0T3DSCONT')
        self.assertIsNone(content.state_text(self.point))
        self.find(cached=False)

    def test_engine(self):
        engine = self.root / 'engine'
        with mock.patch.dict(os.environ, RGDS_3DS_ENGINE=str(engine)):
            self.assertIsNone(content.engine_folder())
            mod(engine, {'run.sh': b'', 'features': b'content 0\ncheats 1\n'})
            self.assertEqual(content.engine_folder(), engine)
            self.assertFalse(content.engine_has(engine, 'content'))
            self.assertEqual(self.probe('engine'), '%s 0\n' % engine)
            mod(engine, {'features': b'content 1\ncheats 1\n'})
            self.assertTrue(content.engine_has(engine, 'content'))
            self.assertEqual(self.probe('engine'), '%s 1\n' % engine)


if __name__ == '__main__':
    unittest.main()
