"""The launcher's translation tables: what the 3DS pages say is in every one, in letters the fonts have, and no table
holds another language's sentences."""
import itertools
from pathlib import Path
import re
import struct
import unittest

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / 'src/launcher'
# Languages this close share whole sentences.
RELATED = [{'nb-NO', 'nn-NO', 'da-DK', 'sv-SE'}, {'en-US', 'en-GB'}, {'es-ES', 'pt-BR', 'pt-PT'}, {'ru-RU', 'uk-UA'}]


def table(path):
    return dict(line.split('\t', 1) for line in path.read_text().splitlines() if '\t' in line and line[0] != '#')


def glyphs(name):
    data = (ROOT / 'assets/fonts' / name).read_bytes()
    count = struct.unpack_from('<4s4I', data)[4]
    return {struct.unpack_from('<I', data, 20 + 32 * i)[0] for i in range(count)}


class LocaleTableTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tables = {path.stem: table(path) for path in sorted((ROOT / 'assets/locales').glob('*-*.tsv'))}

    def texts_of_the_3ds_pages(self):
        options = (SOURCE / 'ctr_options.hpp').read_text()
        # every string in the rows, the pickers and the toasts of that file but the settings' own names and values
        options = options[options.index('inline std::vector<Option>'):options.
                          index('inline bool write')] + options[options.index('void App::ctr_options'):]
        for name in (
            'schema', 'position', 'border', 'red', 'green', 'blue', 'tall', 'gain', 'dead', 'invert', 'dpad', 'key',
            'ctr.ini', 'ctr.rgba', '.png', '=', '\\n', '1'
        ):
            options = options.replace('"%s"' % name, '')
        found = [
            text for text in re.findall(r'"([^"\n]+)"', options) if not re.fullmatch(r'\d+%|[ABXYLR]|[ZLR]+2?', text)
        ]
        start = (SOURCE / 'start_screen.hpp').read_text()
        found += re.findall(r'"([A-Z][^"\n]+)"', start[start.index('bool App::ask_how_to_start'):])
        addons = (SOURCE / 'addons_screen.hpp').read_text()
        found += [
            text + '{0}' if text[-1] == ' ' else text for text in re.findall(r'"([A-Z][^"\n]+)"', addons)
            if text != 'Mod added to '
        ]
        found += [
            'Mod added to {0}. Turn it on in Updates & mods.', '3DS engine', 'Position and borders', '3DS controls',
            '{0} has another version of the game. Both need the same update.', 'Not tried yet', 'Hosting', 'Done'
        ]
        found = [text for text in found if text not in ('RGDS_CTR_PLAIN',)]
        self.assertGreater(len(found), 80)
        return set(found)

    def test_every_table_has_the_3ds_pages(self):
        for text in sorted(self.texts_of_the_3ds_pages()):
            missing = [name for name, known in self.tables.items() if text not in known]
            self.assertEqual(missing, [], text)

    def test_the_fonts_have_every_letter_of_them(self):
        latin = glyphs('rounded-20.rgf')
        extra = {'ja-JP': 'rounded-ja-20.rgf', 'ko-KR': 'rounded-ko-20.rgf', 'zh-CN': 'rounded-zh-20.rgf'}
        texts = self.texts_of_the_3ds_pages()
        for name, known in self.tables.items():
            have = latin | (glyphs(extra[name]) if name in extra else set())
            for text in texts:
                self.assertEqual({c for c in known[text] if ord(c) not in have}, set(), (name, text))

    def test_no_table_holds_another_languages_sentences(self):
        for (one, mine), (other, theirs) in itertools.combinations(self.tables.items(), 2):
            if any({one, other} <= group for group in RELATED): continue
            shared = [
                key for key, value in mine.items()
                if len(value) > 24 and value.count(' ') > 2 and value != key and theirs.get(key) == value
            ]
            self.assertEqual(shared, [], (one, other))


if __name__ == '__main__':
    unittest.main()
