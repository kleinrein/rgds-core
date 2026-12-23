"""Game information and extra pictures: parsing, matching, merging and what is skipped on a second run."""
import io
import sys
import tempfile
import unittest
import zipfile
import zlib
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'runtime'))
sys.path.insert(1, str(Path(__file__).resolve().parent))
import game_info
import public_artwork as art
import scraper
from library import read_fields, write_fields

DATABASE = b'''<?xml version="1.0" encoding="UTF-8"?>
<datafile>
  <game name="Puzzle (USA)">
    <id>ABCE</id><type>DS</type><region>NTSC-U</region><languages>EN,FR</languages>
    <locale lang="EN"><title>Puzzle Quest</title><synopsis>Match gems.

Win the day.</synopsis></locale>
    <locale lang="FR"><title>Puzzle Quete</title><synopsis>Alignez des gemmes.</synopsis></locale>
    <developer>Acme</developer><publisher>Acme Games</publisher>
    <date year="2007" month="5" day="9"/><genre>puzzle,strategy</genre>
    <rating type="ESRB" value="E"/>
    <wi-fi players="4"><feature>online</feature></wi-fi>
    <input players-multi-cart="2" players-single-cart="1"/>
  </game>
  <game name="Unrated (USA)"><id>BBBE</id><locale lang="EN"><title>Unrated</title></locale>
    <rating type="ESRB" value=""/></game>
  <game name="Unrated (Europe)"><id>BBBP</id><locale lang="EN"><title>Unrated</title></locale>
    <rating type="PEGI" value="7"/></game>
  <game name="Unrated (Japan)"><id>BBBJ</id><locale lang="EN"><title>Unrated</title></locale>
    <rating type="CERO" value="B"/></game>
  <game name="Lonely (USA)"><id>CCCE</id><locale lang="EN"><title>Lonely</title></locale>
    <rating type="ESRB" value=""/></game>
  <game name="Other (USA)"><id>ZZZE</id><locale lang="EN"><title>Other</title></locale></game>
</datafile>'''

SERIALS = '''clrmamepro (
\tname "Nintendo - Game Boy Advance"
)

game (
\tname "Hero Saga (USA)"
\tregion "USA"
\tserial "AHRE"
\trom ( name "Hero Saga (USA).gba" size 8 crc {crc} md5 AA sha1 BB serial "AHRE" )
)
'''


def dat(key, value, crc, name="Hero Saga (USA)"):
    return 'clrmamepro (\n\tname "x"\n)\n\ngame (\n\tcomment "%s"\n\t%s\n\trom ( crc %s )\n)\n' % (
        name, key + ' ' + value, crc
    )


class Client:
    """Stands in for PublicClient: catalogues come from a dict and nothing touches the network."""
    def __init__(self, catalogs=None, fetched=None, cache=None):
        self.catalogs, self.fetched, self.cache = catalogs or {}, fetched or {}, cache
        self.requests = []

    def catalog(self, filename, url, parse):
        self.requests.append(filename)
        if filename not in self.catalogs: raise scraper.ScraperError('catalog unavailable')
        return parse(self.catalogs[filename])

    def fetch(self, url, limit=0):
        self.requests.append(url)
        for fragment, content in self.fetched.items():
            if fragment in url: return content
        raise scraper.NotFound()

    def names_for_code(self, code, system='nds'):
        return []


class GameInfoTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.item = self.root / 'item'
        self.item.mkdir()

    def archive(self):
        path = self.root / 'dstdb.zip'
        with zipfile.ZipFile(path, 'w') as packed:
            packed.writestr('dstdb.xml', DATABASE)
        return path

    def ds_rom(self, name='Puzzle.nds'):
        path = self.root / name
        path.write_bytes(b'\0' * 12 + b'ABCE' + b'\0' * 500)
        return path

    def rom_3ds(self, name='mk7.cci', code='AMKP'):
        header = bytearray(0x4200)
        header[0x100:0x104] = b'NCSD'
        header[0x4100:0x4104] = b'NCCH'
        serial = ('CTR-P-' + code).encode()
        header[0x4150:0x4150 + len(serial)] = serial
        path = self.root / name
        path.write_bytes(bytes(header))
        return path

    def test_a_3ds_cia_is_known_by_its_product_code_too(self):
        import ctr_fixture
        program = bytearray(ctr_fixture.ncch(ctr_fixture.MK7))
        program[0x150:0x15A] = b'CTR-P-AMKP'
        path = self.root / '3ds/0004000000030700.cia'
        path.parent.mkdir()
        path.write_bytes(ctr_fixture.cia(ctr_fixture.MK7, contents=[(0, bytes(program))]))
        self.assertEqual(art.rom_identity(path), ('3ds', '0004000000030700', 'AMKP'))

    def test_a_3ds_game_is_known_by_its_product_code_not_its_file_name(self):
        self.assertEqual(art.rom_identity(self.rom_3ds()), ('3ds', 'mk7', 'AMKP'))
        # a lone CXI has its one partition at the start
        cxi = bytearray(0x200)
        cxi[0x100:0x104] = b'NCCH'
        cxi[0x150:0x15A] = b'CTR-P-ABEP'
        self.assertEqual(art.ctr_code(bytes(cxi)), 'ABEP')
        self.assertEqual(art.ctr_code(b'\0' * 0x4200), '')

    def test_3ds_serials_in_the_no_intro_list_are_found_by_game_code(self):
        raw = 'game (\n\tname "Mario Kart 7 (Europe)"\n\tserial "CTR-P-AMKP"\n)\n'
        self.assertEqual(art.serial_index(raw), {'AMKP': ['Mario Kart 7 (Europe)']})

    def test_parse_kinds_ignores_unknown_words_and_keeps_order(self):
        self.assertEqual(game_info.parse_kinds('title, info,bogus'), ('info', 'title'))
        self.assertEqual(game_info.parse_kinds(''), ())

    def test_parse_dat_reads_crc_name_and_value(self):
        raw = dat('genre', '"Shooter"', 'abcdef12') + dat('users', '2', '00000001', 'Two')
        self.assertEqual(game_info.parse_dat(raw, 'genre'), {'ABCDEF12': ('Hero Saga (USA)', 'Shooter')})
        self.assertEqual(game_info.parse_dat(raw, 'users'), {'00000001': ('Two', '2')})
        with self.assertRaises(scraper.ScraperError):
            game_info.parse_dat('nothing here', 'genre')

    def test_no_intro_list_gives_names_by_crc(self):
        names = game_info.parse_dat(SERIALS.format(crc='0000ABCD'), '')
        self.assertEqual(names['0000ABCD'][0], 'Hero Saga (USA)')

    def test_a_board_without_a_value_is_no_rating_and_another_region_stands_in(self):
        records = game_info.gametdb_records(self.archive(), {'BBBE', 'CCCE', 'BBBP'})
        # The strictest of the regions that have one: CERO B (12) over PEGI 7.
        self.assertEqual((records['BBBE']['rating'], records['BBBE']['rating_source']), ('CERO B', 'region'))
        # Its own rating is its own, however strict the others.
        self.assertEqual(records['BBBP']['rating'], 'PEGI 7')
        self.assertNotIn('rating_source', records['BBBP'])
        # No region has one.
        self.assertEqual(records['CCCE']['rating'], '')

    def test_saving_clears_what_an_earlier_version_kept_of_a_rating(self):
        info = game_info.GameInfo(None, ('info',))
        write_fields(self.item / 'info.ini', {'title': 'Keep', 'rating': 'ESRB'})
        info.save_information(self.item, {'info_title': 'T', 'rating': ''}, {}, 'GameTDB')
        self.assertNotIn('rating', read_fields(self.item / 'info.ini'))
        self.assertEqual(read_fields(self.item / 'info.ini')['title'], 'Keep')
        info.save_information(self.item, {'rating': 'CERO B', 'rating_source': 'region'}, {}, 'GameTDB')
        self.assertEqual(read_fields(self.item / 'info.ini')['rating_source'], 'region')
        info.save_information(self.item, {'rating': 'PEGI 7'}, {}, 'GameTDB')
        saved = read_fields(self.item / 'info.ini')
        self.assertEqual(saved['rating'], 'PEGI 7')
        self.assertNotIn('rating_source', saved)

    def test_a_game_from_an_older_version_goes_again_only_for_a_rating(self):
        info = game_info.GameInfo(None, ('info',))
        write_fields(self.item / 'info-status.ini', {'info': 'ok', 'version': '1'})
        write_fields(self.item / 'info.ini', {'rating': 'PEGI 3'})
        self.assertFalse(info.needs(self.item, 'info', False))
        write_fields(self.item / 'info.ini', {'rating': 'PEGI'})
        self.assertTrue(info.needs(self.item, 'info', False))
        write_fields(self.item / 'info-status.ini', {'info': 'missing', 'version': '1'})
        write_fields(self.item / 'info.ini', {})
        self.assertTrue(info.needs(self.item, 'info', False))
        write_fields(self.item / 'info-status.ini', {'info': 'missing', 'version': str(game_info.VERSION)})
        self.assertFalse(info.needs(self.item, 'info', False))

    def test_the_n64_list_is_the_one_with_the_ratings(self):
        self.assertEqual(game_info.LIST_NAMES[('n64', 'esrb')], 'Nintendo - Nintendo 64 (BigEndian)')

    def test_gametdb_records_stream_only_wanted_codes(self):
        records = game_info.gametdb_records(self.archive(), {'ABCE'})
        self.assertEqual(set(records), {'ABCE'})
        record = records['ABCE']
        self.assertEqual(record['genre'], 'Puzzle, Strategy')
        self.assertEqual(record['release'], '2007-05-09')
        self.assertEqual(record['rating'], 'ESRB E')
        self.assertEqual(record['players'], 4)
        self.assertEqual(record['features'], 'online')
        self.assertEqual(set(record['synopses']), {'EN', 'FR'})

    def test_ds_information_keeps_library_title_and_existing_developer(self):
        rom = self.ds_rom()
        write_fields(self.item / 'info.ini', {'title': 'My own title', 'developer': 'Mine', 'provider': 'Libretro'})
        info = game_info.GameInfo(Client(), ('info',))
        info.prepare([rom], lambda _: self.item)
        info.records = game_info.gametdb_records(self.archive(), {'ABCE'})
        self.assertEqual(info.process(rom, self.item), {'info': 'ok'})
        saved = read_fields(self.item / 'info.ini')
        self.assertEqual(saved['title'], 'My own title')
        self.assertEqual(saved['developer'], 'Mine')
        self.assertEqual(saved['info_title'], 'Puzzle Quest')
        self.assertEqual(saved['publisher'], 'Acme Games')
        self.assertEqual(saved['year'], '2007')
        self.assertEqual(saved['players'], '4')
        self.assertEqual(saved['synopsis_languages'], 'EN,FR')
        self.assertEqual((self.item / 'synopsis.EN.txt').read_text(), 'Match gems.\n\nWin the day.\n')
        self.assertEqual(read_fields(self.item / 'info-status.ini'), {'info': 'ok', 'version': '2'})

    def test_second_run_skips_found_and_missing_entries_but_force_retries(self):
        rom = self.ds_rom()
        info = game_info.GameInfo(Client(), ('info',))
        info.records = {}
        self.assertEqual(info.process(rom, self.item), {'info': 'missing'})
        self.assertEqual(info.process(rom, self.item), {'info': 'cached'})
        self.assertEqual(info.process(rom, self.item, force=True), {'info': 'missing'})

    def test_unavailable_database_is_an_error_that_is_retried(self):
        rom = self.ds_rom()
        info = game_info.GameInfo(Client(), ('info',))
        info.records_error = 'The game information database was unreadable.'
        self.assertTrue(info.process(rom, self.item)['info'].startswith('error'))
        self.assertNotIn('info', read_fields(self.item / 'info-status.ini'))

    def test_prepare_downloads_once_and_only_when_a_ds_game_needs_it(self):
        rom = self.ds_rom()
        client = Client(fetched={'dstdb.zip': self.archive().read_bytes()}, cache=self.root / 'cache')
        info = game_info.GameInfo(client, ('info',))
        info.prepare([rom], lambda _: self.item)
        self.assertIn('ABCE', info.records)
        self.assertTrue((self.root / 'cache/gametdb-ds.zip').exists())
        write_fields(self.item / 'info-status.ini', {'info': 'ok', 'version': '2'})
        client.requests.clear()
        game_info.GameInfo(client, ('info',)).prepare([rom], lambda _: self.item)
        self.assertEqual(client.requests, [])

    def test_gba_information_matches_by_rom_crc(self):
        rom = self.root / 'Hero Saga.gba'
        rom.write_bytes(b'hero' * 64)
        crc = '%08X' % zlib.crc32(rom.read_bytes())
        client = Client(
            catalogs={
                'gba-developer.dat': dat('developer', '"Acme"', crc),
                'gba-genre.dat': dat('genre', '"rpg"', crc),
                'gba-releaseyear.dat': dat('releaseyear', '"2004"', crc),
                'gba-releasemonth.dat': dat('releasemonth', '"6"', crc),
                'gba-maxusers.dat': dat('users', '2', crc),
                'gba-esrb.dat': dat('esrb_rating', '"T"', crc),
                'gba-publisher.dat': dat('publisher', '"Acme Games"', '00000000'),
                'gba-franchise.dat': dat('franchise', '"Hero"', '00000000'),
                'gba-serials.dat': SERIALS.format(crc=crc)
            }
        )
        info = game_info.GameInfo(client, ('info',))
        self.assertEqual(info.process(rom, self.item), {'info': 'ok'})
        saved = read_fields(self.item / 'info.ini')
        self.assertEqual(saved['developer'], 'Acme')
        self.assertEqual(saved['release'], '2004-06')
        self.assertEqual(saved['rating'], 'ESRB T')
        self.assertEqual(saved['players'], '2')
        self.assertEqual(saved['info_provider'], 'Libretro database')
        self.assertNotIn('publisher', saved)
        self.assertEqual(saved['info_title'], 'Hero Saga')

    def test_game_codes_and_crc_names_share_one_cached_list(self):
        import os
        import public_artwork as art
        cache = self.root / 'catalogs'
        cache.mkdir()
        (cache / 'gba-nointro.dat').write_text('an older copy')
        client = art.PublicClient(cache=cache)
        with patch.object(client, 'fetch', return_value=SERIALS.format(crc='0000ABCD').encode()) as fetch:
            game_info.GameInfo(client, ('info',)).crc_names('gba')
            client.names_for_code('ABCE', 'gba')
        self.assertEqual(fetch.call_count, 1)
        self.assertEqual(sorted(os.listdir(cache)), ['gba-serials.dat'])

    def test_zip_crc_comes_from_the_directory_without_unpacking(self):
        inner = b'gb' * 100
        packed = self.root / 'game.zip'
        with zipfile.ZipFile(packed, 'w') as archive:
            archive.writestr('Game.gb', inner)
        self.assertEqual(game_info.rom_crc(packed), '%08X' % zlib.crc32(inner))

    def test_picture_uses_exact_no_intro_name_then_stores_a_bmp(self):
        rom = self.root / 'renamed.gb'
        rom.write_bytes(b'tetris' * 20)
        crc = '%08X' % zlib.crc32(rom.read_bytes())
        names = SERIALS.format(crc=crc).replace('Hero Saga (USA)', 'Tetris (World)')
        page = '<a href="Tetris%20(World).png">x</a><a href="Other.png">y</a>'
        client = Client(
            catalogs={
                'gb-serials.dat': names,
                'gb-snap.html': page,
                'gb-title.html': page
            },
            fetched={'Named_Snaps/Tetris%20%28World%29.png': b'png'}
        )
        info = game_info.GameInfo(client, ('snap', 'title'))
        with patch.object(game_info, 'image_to_bmp') as save:
            outcome = info.process(rom, self.item)
        self.assertEqual(outcome, {'snap': 'ok', 'title': 'missing'})
        save.assert_called_once_with(b'png', self.item / 'snap.bmp')
        self.assertEqual(read_fields(self.item / 'info-status.ini')['title'], 'missing')

    def test_pick_name_prefers_the_roms_region_and_never_crosses_sequels(self):
        index = ['Puzzle (Europe)', 'Puzzle (USA)', 'Puzzle 2 (USA)']
        self.assertEqual(game_info.pick_name(index, ['Puzzle'], 'ABCE'), 'Puzzle (USA)')
        self.assertEqual(game_info.pick_name(index, ['Puzzle'], 'ABCP'), 'Puzzle (Europe)')
        self.assertEqual(game_info.pick_name(index, ['Puzzle (USA)'], 'ABCP'), 'Puzzle (USA)')
        self.assertEqual(game_info.pick_name(index, ['Puzzle 3'], 'ABCE'), '')

    def test_scrape_runs_extras_without_touching_the_cover_result(self):
        rom = self.ds_rom()
        data = self.root / 'data'
        item = data / 'library' / scraper.game_key(rom)
        item.mkdir(parents=True)
        (item / 'box.bmp').write_bytes(b'BM')
        info = game_info.GameInfo(Client(), ('info',))
        info.records = game_info.gametdb_records(self.archive(), {'ABCE'})
        with patch.object(info, 'prepare'):
            scraper.scrape(data, art.PublicClient(), [rom], extras=info)
        self.assertEqual(read_fields(data / 'scraper/status.ini')['state'], 'done')
        self.assertEqual(read_fields(item / 'info.ini')['publisher'], 'Acme Games')
        self.assertEqual((item / 'box.bmp').read_bytes(), b'BM')


if __name__ == '__main__':
    unittest.main()
