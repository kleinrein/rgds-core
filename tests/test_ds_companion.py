"""The companion of the DS Pokémon games (docs/COMPANION.md#ds-games): reading teams and battles out of memory, names out
of the cartridge, and the bridge's hand-over of the lower panel. The game here is made up; nothing of a real one is used."""
import os
from pathlib import Path
import shutil
import signal
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'runtime'))
sys.path.insert(0, str(ROOT / 'tests/reference'))
sys.path.insert(0, str(ROOT / 'tests'))
sys.path.insert(0, str(ROOT))
from library import read_fields, write_fields
from test_manual_reading import BINARY, GameMenuManualTests, ManualTileTests, tap
from tools import build

RAM = 4 << 20
GRASS, WATER, FIRE, GROUND, NORMAL = 12, 11, 10, 4, 0  # as generation 4 numbers them


def narc(members):
    spans, data = b'', b''
    for body in members:
        spans += struct.pack('<II', len(data), len(data) + len(body))
        data += body + bytes(-len(body) % 4)
    table = b'BTAF' + struct.pack('<IHH', 12 + len(spans), len(members), 0) + spans
    names = b'BTNF' + struct.pack('<IIHH', 16, 4, 0, 1)
    body = b'GMIF' + struct.pack('<I', 8 + len(data)) + data
    return b'NARC' + struct.pack(
        '<HHIHH', 0xFFFE, 0x100, 16 + len(table) + len(names) + len(body), 16, 3
    ) + table + names + body


def letters4(text):
    out = []
    for c in text:
        out.append(
            0x12B + ord(c) - 65 if 'A' <= c <= 'Z' else 0x145 + ord(c) -
            97 if 'a' <= c <= 'z' else 0x1AC if c == '?' else 0x1DE
        )
    return out + [0xFFFF]


def text4(strings, seed=0x1234):
    table, data, at = b'', b'', 4 + 8 * len(strings)
    for i, s in enumerate(strings, 1):
        key = seed * 0x2FD * i & 0xFFFF
        key |= key << 16
        letters, k = letters4(s), 0x91BD3 * i & 0xFFFF
        table += struct.pack('<II', (at + len(data)) ^ key, len(letters) ^ key)
        for c in letters:
            data += struct.pack('<H', c ^ k)
            k = k + 0x493D & 0xFFFF
    return struct.pack('<HH', len(strings), seed) + table + data


def cartridge(code):
    """An image with the four archives HeartGold keeps its lists in (a/0/0/2 ...)."""
    species = [bytes([45, 49, 49, 45, 65, 65, NORMAL, NORMAL, 45]) + bytes(35) for _ in range(508)]
    species[1] = bytes([45, 49, 49, 45, 65, 65, GRASS, GRASS, 45]) + bytes(35)
    species[2] = bytes([45, 49, 49, 45, 65, 65, WATER, GROUND, 45]) + bytes(35)
    moves = [bytes([0, 0, 0, 40, NORMAL, 100, 35]) + bytes(9) for _ in range(471)]
    moves[2] = bytes([0, 0, 1, 90, GRASS, 100, 10]) + bytes(9)
    moves[3] = bytes([0, 0, 1, 90, FIRE, 100, 10]) + bytes(9)
    texts = [text4(['x'])] * 760
    texts[237] = text4(['-', 'LEAFY', 'MUDDY'] + ['OTHER'] * 493)
    texts[750] = text4(['-', 'Hit', 'Leaf', 'Flame'] + ['Move'] * 467)
    texts[720] = text4(['-'] + ['Ability'] * 123)
    texts[735] = text4(['TYPE'] * 9 + ['???'] + ['FIRE', 'WATER', 'GRASS'] + ['TYPE'] * 5)
    texts[222] = text4(['Item'] * 480)
    files = {2: narc(species), 11: narc(moves), 20: narc([b'']), 27: narc(texts)}
    # Folders: 0 root > 1 "a" > 2 "0" > 3.. one for each tens digit.
    entries = {0: (b'\x81a\x01\xf0\0', 0), 1: (b'\x810\x02\xf0\0', 0)}
    entries[2] = (b''.join(b'\x81' + str(d).encode() + bytes([3 + d, 0xF0]) for d in range(3)) + b'\0', 0)
    order = sorted(files)
    for d in range(3):
        mine = [n for n in order if n // 10 == d]
        entries[3 + d] = (b''.join(b'\x01' + str(n % 10).encode() for n in mine) + b'\0', order.index(mine[0]))
    fnt, rows = b'', b''
    for i in range(6):
        rows += struct.pack('<IHH', 48 + len(fnt), entries[i][1], 6)
        fnt += entries[i][0]
    fnt = rows + fnt
    start, fat = 0x200 + len(fnt) + 8 * len(order), b''
    body = b''
    for n in order:
        fat += struct.pack('<II', start + len(body), start + len(body) + len(files[n]))
        body += files[n]
    head = bytearray(0x200)
    head[0x0C:0x10] = code
    struct.pack_into('<IIII', head, 0x40, 0x200, len(fnt), 0x200 + len(fnt), len(fat))
    return bytes(head) + fnt + fat + body


def crypt(data, seed):
    out = b''
    for (v,) in struct.iter_unpack('<H', data):
        seed = seed * 0x41C64E6D + 0x6073 & 0xFFFFFFFF
        out += struct.pack('<H', v ^ seed >> 16)
    return out


def record(pid, species, name, hp, most, moves=(1, 2, 3, 0), generation=4, level=20):
    a = struct.pack('<HHIIBB', species, 0, 0x1234, 1000, 70, 65).ljust(32, b'\0')
    b = (struct.pack('<4H', *moves) + bytes([30, 9, 8, 0])).ljust(32, b'\0')
    text = letters4(name) if generation == 4 else [ord(c) for c in name] + [0xFFFF]
    c = struct.pack(f'<{len(text)}H', *text).ljust(32, b'\xff')
    order = (pid >> 13 & 31) % 24
    left, blocks = [a, b, c, bytes(32)], b''
    for f in (6, 2, 1, 1):
        blocks += left.pop(order // f)
        order %= f
    total = sum(v for (v,) in struct.iter_unpack('<H', blocks)) & 0xFFFF
    size = 236 if generation == 4 else 220
    live = struct.pack('<IBBHH5H', 0, level, 0, hp, most, 30, 31, 32, 33, 34).ljust(size - 0x88, b'\0')
    return struct.pack('<IHH', pid, 0, total) + crypt(blocks, total) + crypt(live, pid)


def team(*members):
    size = len(members[0])
    return struct.pack('<II', 6, len(members)) + b''.join(members) + bytes(size * (6 - len(members)))


def fighter(pid, species, hp, most, types, moves=(1, 2, 3, 0)):
    r = bytearray(0xC0)
    struct.pack_into('<H5H4H', r, 0, species, 30, 31, 32, 33, 34, *moves)
    r[0x18:0x20] = b'\6' * 8
    r[0x24:0x28] = bytes([*types, 0, 65])
    r[0x2C:0x30] = bytes([30, 9, 8, 0])
    r[0x34] = 20
    struct.pack_into('<II', r, 0x4C, hp, most)
    struct.pack_into('<I', r, 0x68, pid)
    return bytes(r)


MINE, SECOND, FOE = 0x1E222F6A, 0x7654321F, 0x056B50B4


def memory(**parts):
    ram = bytearray(RAM)
    for at, data in parts.values():
        ram[at:at + len(data)] = data
    return bytes(ram)


def scenes():
    """Four moments: walking, in a battle, a battle where the foe has turned into something else, after it."""
    home = (0x27C674, team(record(MINE, 1, 'SPROUT', 40, 40), record(SECOND, 2, 'POND', 50, 50)))
    before = (0x2A7110, home[1])
    foes = (0x2A7B2C, team(record(FOE, 2, 'MUDDY', 60, 60)))
    now = (0x2CB064, team(record(MINE, 1, 'SPROUT', 25, 40), record(SECOND, 2, 'POND', 50, 50)))
    foes_now = (0x2CB900, team(record(FOE, 2, 'MUDDY', 33, 60)))
    out = (0x2C63E8, fighter(MINE, 1, 24, 40, (GRASS, GRASS)) + fighter(FOE, 2, 32, 60, (WATER, GROUND)))
    turned = (0x2C63E8, fighter(MINE, 1, 24, 40, (GRASS, GRASS)) + fighter(FOE, 1, 32, 60, (GRASS, GRASS)))
    battle = dict(home=home, before=before, foes=foes, now=now, foes_now=foes_now)
    return dict(
        walking=memory(home=home),
        battle=memory(out=out, **battle),
        turned=memory(out=turned, **battle),
        after=memory(home=(home[0], now[1]), before=before, foes=foes, out=out)
    )


CPP = r'''
#define RGDS_BRIDGE_TESTS
#include "platform/emulator_bridge.cpp"
#include <cassert>
#include <chrono>
#include <thread>

using namespace play::ds;
std::vector<int> modes;
std::string image, ram;
extern "C" __attribute__((used, visibility("default"))) int rgds_set_reading(int mode) {
    modes.push_back(mode);
    return 1;
}
int copy_of(const std::string& from, unsigned offset, unsigned char* to, unsigned size) {
    if (!to) return int(from.size());
    if (size_t(offset) + size > from.size()) return 0;
    std::memcpy(to, from.data() + offset, size);
    return int(size);
}
std::mutex swapping;
extern "C" __attribute__((used, visibility("default"))) int rgds_read_memory(unsigned o, unsigned char* to, unsigned n) {
    std::lock_guard<std::mutex> hold(swapping);
    return copy_of(ram, o, to, n);
}
extern "C" __attribute__((used, visibility("default"))) int rgds_read_cartridge(unsigned o, unsigned char* to, unsigned n) {
    return copy_of(image, o, to, n);
}

fs::path root;
std::string slurp(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
std::string ask(const std::string& command) {
    static int number = 0;
    const auto pending = root / "control.new";
    std::ofstream(pending) << ++number << ' ' << command << '\n';
    fs::rename(pending, root / "control");
    test_time += 100;
    tick(true);
    const std::string result = slurp(root / "control.result");
    assert(result.find("token=" + std::to_string(number)) != std::string::npos);
    return result.substr(result.find("state=") + 6, result.find('\n', result.find("state=")) - result.find("state=") - 6);
}
void panel(const char* name) {
    assert(ds_touch.open_replay((root / name).string()));
    ds_touch_started = true;
    // The drawing thread answers a tap on its own time; the bridge asks again with every poll.
    for (int i = 0; i < 40; ++i) {
        poll_ds_touch();
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}
size_t game_touches() {
    size_t seen = 0;
    for (auto& event : events) seen += event.type >= SDL_FINGERDOWN && event.type <= SDL_FINGERMOTION;
    events.clear();
    return seen;
}
Scene scene_of(SceneReader& reader, const char* name) {
    const std::string bytes = slurp(root / name);
    return reader.read(reinterpret_cast<const uint8_t*>(bytes.data()), uint32_t(bytes.size()));
}

void reading() {
    Cartridge cartridge;
    assert(cartridge.open([](uint32_t o, uint8_t* to, uint32_t n) { return copy_of(image, o, to, n) == int(n); }));
    PokemonBook book;
    assert(book.open(cartridge) && book.generation() == 4);
    assert(book.species_name(1) == "LEAFY" && book.move_name(3) == "Flame" && book.type_name(Water) == "Water");
    assert(book.species(2).first == Water && book.species(2).second == Ground);
    assert(book.move(2).type == Grass && book.move(2).kind == MoveKind::Special && book.move(2).power == 90);
    assert(book.icon(1, Bytes(64)).at(0).empty()); // no pictures in this one: names only

    // How hard types hit (quarters).
    assert(effect(Grass, Water, Ground) == 16 && effect(Fire, Water, Ground) == 2 && effect(Ghost, Normal, Normal) == 0);
    assert(effect(Electric, Water, Ground) == 0 && effect(Normal, Normal, NoType) == 4 && effect(Ice, Dragon, Flying) == 16);
    Species levitates;
    levitates.first = levitates.second = Electric;
    assert(effect(Ground, levitates, 26) == 0 && effect(Ground, levitates, 9) == 8);

    SceneReader reader(4);
    Scene s = scene_of(reader, "walking");
    assert(s.found && !s.battle && s.team.size() == 2 && s.team[0].name == "SPROUT" && s.team[0].hp == 40);
    s = scene_of(reader, "battle");
    assert(s.battle && s.team.size() == 2 && s.foes.size() == 1 && s.out == std::vector<int>{0});
    assert(s.team[0].hp == 24 && s.foes[0].hp == 32 && book.species(s.foes[0]).first == Water);
    s = scene_of(reader, "turned");
    assert(s.battle && s.foes[0].species == 1 && book.species(s.foes[0]).first == Grass);
    s = scene_of(reader, "after"); // what the battle leaves behind is not a battle
    assert(s.found && !s.battle && s.foes.empty() && s.team[0].hp == 25);
    // Opened in the middle of a battle, the player's team is still the player's.
    SceneReader late(4);
    s = scene_of(late, "battle");
    assert(s.battle && s.team[0].name == "SPROUT" && s.foes[0].name == "MUDDY");
    // Generation 5: a second copy of the other side is the battle.
    SceneReader five(5);
    s = scene_of(five, "five");
    assert(s.battle && s.team[0].name == "Snivy" && s.foes[0].hp == 7 && s.out == std::vector<int>{0});
    // Noise, and memory that is not a game's.
    std::string noise(1 << 20, '\6');
    assert(!SceneReader(4).read(reinterpret_cast<const uint8_t*>(noise.data()), uint32_t(noise.size())).found);
    for (const char* code : {"ADAE", "CPUJ", "IRBO", "IPGD"}) assert(rgds::DsCompanion::supports(code));
    assert(!rgds::DsCompanion::supports("AMCE") && !rgds::DsCompanion::supports(""));
}

int main(int argc, char** argv) {
    assert(argc == 3);
    root = argv[1];
    image = slurp(root / "game");
    ram = slurp(root / "battle");
    reading();

    setenv("RGDS_CORE", "dsperate", 1);
    setenv("RGDS_SHARED_MENU", "1", 1);
    setenv("RGDS_CONTROL_FILE", (root / "control").c_str(), 1);
    setenv("RGDS_MANUAL_FONTS", (fs::path(argv[2]) / "assets/fonts").c_str(), 1);
    setenv("RGDS_MANUAL_SETTINGS", (root / "manual.ini").c_str(), 1);
    initialize();

    // The menu hears of it; no corner button before the companion was opened once.
    panel("corner.events");
    assert(slurp(root / "control.companion") == "ready\n");
    assert(!companion_shown && !companion_corner_shown && game_touches() == 2);

    assert(ask("companion:1") == "companion-opened");
    assert(companion_shown && modes == std::vector<int>{1} && slurp(root / "control.companion") == "open\n");
    std::vector<uint32_t> px(640 * 480);
    for (int i = 0; i < 500; ++i) {
        ds_companion.paint(px.data(), 640, 480, 640);
        if (px[100 * 640 + 320] != 0xFF000000u) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    assert(px[100 * 640 + 320] != 0xFF000000u);
    // Its touches are not the game's; the layout button leaves the upper screen alone above, and is remembered.
    panel("team.events");
    assert(companion_shown && game_touches() == 0);
    panel("layout.events");
    assert((modes == std::vector<int>{1, 3}));
    assert(slurp(root / "ds-companion.ini") == "screens=large\ncorner=1\n");
    panel("close.events");
    assert(!companion_shown && modes.back() == 0 && game_touches() == 0);
    assert(slurp(root / "control.companion") == "ready\n");

    // Now its button is in the corner: a tap there opens it, and the game sees nothing of that; elsewhere is the game's.
    assert(companion_corner_shown);
    panel("team.events");
    assert(!companion_shown && game_touches() == 2);
    std::fill(px.begin(), px.end(), 0xFF00FF00u);
    rgds::DsCompanion::paint_corner(px.data(), 640, 480, 640);
    assert(px[24 * 640 + 602] != 0xFF00FF00u && px[24 * 640 + 560] == 0xFF00FF00u && px[80 * 640 + 616] == 0xFF00FF00u);
    panel("corner.events");
    assert(companion_shown && modes.back() == 3 && game_touches() == 0);
    // Turned off in the companion, the corner is the game's again.
    panel("corner-off.events");
    panel("close.events");
    assert(!companion_shown && !companion_corner_shown);
    panel("corner.events");
    assert(!companion_shown && game_touches() == 2);

    // A manual and a companion share the panel: never both, and no manual here leaves the companion closed.
    assert(ask("companion:1") == "companion-opened");
    assert(ask("companion:0") == "companion-closed" && ask("companion:0") == "companion-closed");
    // Leaving the game with it open.
    assert(ask("companion:1") == "companion-opened");
    std::puts("passed");
    return 0;
}
'''


@unittest.skipUnless(shutil.which('clang++') and shutil.which('sdl2-config'), 'Host C++/SDL headers required')
class CompanionTests(unittest.TestCase):
    def test_reading_the_game_and_the_lower_panel_there_and_back(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            source, binary = root / 'companion.cpp', root / 'companion'
            source.write_text(CPP)
            flags = subprocess.check_output(['sdl2-config', '--cflags'], text=True).split()
            compiled = subprocess.run(
                [
                    'clang++', '-std=c++17', '-O1', '-Wall', '-Wextra', '-Werror', *flags, '-I' + str(ROOT / 'src'), *(
                        flag if not flag.startswith('-I') else '-I' + str(ROOT / flag[2:])
                        for flag in build.READER_FLAGS
                    ), *(str(ROOT / name) for name in build.READER_SOURCES),
                    str(source), '-rdynamic', '-o',
                    str(binary)
                ],
                capture_output=True,
                text=True,
                timeout=600
            )
            self.assertEqual(compiled.returncode, 0, compiled.stderr[-6000:])
            (root / 'game').write_bytes(cartridge(b'IPKE'))
            for name, data in scenes().items():
                (root / name).write_bytes(data)
            mine, foe = (
                record(p, s, n, h, 30, generation=5)
                for p, s, n, h in ((MINE, 495, 'Snivy', 21), (FOE, 504, 'Patrat', 7))
            )
            full = record(FOE, 504, 'Patrat', 30, 30, generation=5)
            (root / 'five').write_bytes(
                memory(
                    a=(0x20000, team(mine)),
                    b=(0x30000, team(mine)),
                    c=(0x40000, team(full)),
                    d=(0x50000, team(mine)),
                    e=(0x60000, team(foe))
                )
            )
            # The header's buttons, from the right: close, layout, corner.
            for name, x, y in (
                ('corner', 616, 24), ('team', 160, 36), ('layout', 532, 36), ('close', 592, 36),
                ('corner-off', 472, 36)
            ):
                (root / f'{name}.events').write_bytes(tap(0, x, y))
            result = subprocess.run([str(binary), str(root), str(ROOT)], capture_output=True, text=True, timeout=120)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn('passed', result.stdout)


class GameMenuCompanionTests(unittest.TestCase):
    menu, request, answer = GameMenuManualTests.menu, GameMenuManualTests.request, GameMenuManualTests.answer

    def test_open_and_close_return_to_the_game(self):
        for action, state in (('companion:1', 'companion-opened'), ('companion:0', 'companion-closed')):
            with self.subTest(action=action):
                menu = self.menu('rgds-experimental')
                self.request(menu, action)
                self.assertEqual(menu.child.signals[-1], signal.SIGCONT)
                self.answer(menu, state)
                self.assertIsNone(menu.pending)
                self.assertIsNone(menu.menu)

    def test_one_that_will_not_open_says_so_and_only_dscore_has_them(self):
        menu = self.menu('rgds-experimental')
        self.request(menu, 'companion:1')
        self.answer(menu, 'companion-unavailable')
        self.assertEqual(read_fields(menu.status)['message'], 'Could not open the companion. Your game is unchanged.')
        for core, action in (('rgds-play', 'companion:1'), ('rgds-experimental', 'companion:2')):
            menu = self.menu(core)
            self.request(menu, action)
            self.assertIsNone(menu.pending)


@unittest.skipUnless(BINARY.exists(), 'Build the host launcher first')
class CompanionTileTests(unittest.TestCase):
    """The game menu's bottom row: Game switcher, Cheats, Companion and Manual, as many as the game has."""
    setUp, run_menu, keys = ManualTileTests.setUp, ManualTileTests.run_menu, ManualTileTests.keys
    TO_THE_END = ManualTileTests.TO_THE_END

    def test_the_tile_opens_and_closes_it(self):
        self.assertEqual(self.run_menu(self.keys(*self.TO_THE_END)), [])
        (self.data / 'session').mkdir(parents=True, exist_ok=True)
        marker = self.data / 'session/emulator.control.companion'
        marker.write_text('ready\n')
        self.assertEqual(self.run_menu(self.keys(*self.TO_THE_END)), ['Manual request (preview): companion:1'])
        marker.write_text('open\n')
        self.assertEqual(self.run_menu('200 tap 520 386\n260 release\n'), ['Manual request (preview): companion:0'])
        # With a manual too: four in the row, Companion third.
        (self.root / 'game.pdf').write_bytes(b'%PDF-1.7\n')
        self.assertEqual(self.run_menu('200 tap 390 386\n260 release\n'), ['Manual request (preview): companion:0'])
        self.assertEqual(self.run_menu('200 tap 540 386\n260 release\n'), ['Manual request (preview): manual:1'])
        self.assertEqual(self.run_menu(self.keys(*self.TO_THE_END)), ['Manual request (preview): companion:0'])


del ManualTileTests, GameMenuManualTests  # theirs run in their own module

if __name__ == '__main__':
    unittest.main()
