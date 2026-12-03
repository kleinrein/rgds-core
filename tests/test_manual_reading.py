"""DS reading mode (docs/MANUALS_PLAN.md, phase 4): the bridge's reader on the lower panel and the hand-over of its
touches, the game menu's request, and its Manual tile."""
import io
import json
import os
from pathlib import Path
import shutil
import signal
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile
import zlib

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'runtime'))
sys.path.insert(0, str(Path(__file__).resolve().parent / 'reference'))
sys.path.insert(0, str(ROOT / 'tests'))
sys.path.insert(0, str(ROOT))
from game_menu import GameMenu
from library import game_key, read_fields, write_fields
from tools import build
from test_game_menu import Inputs, Process

BINARY = Path(os.environ.get('RGDS_TEST_LAUNCHER', ROOT / 'build/host/rgds-launcher'))


def scanned_pdf(width=100, height=150, colour=(255, 0, 0)):
    """One page that is one deflated picture, as a scan is."""
    data = zlib.compress(bytes(colour) * (width * height))
    return b''.join(
        (
            b'%PDF-1.7\n1 0 obj\n<< /Type /Catalog /Pages 2 0 R >>\nendobj\n',
            b'2 0 obj\n<< /Type /Pages /Kids [3 0 R] /Count 1 >>\nendobj\n',
            b'3 0 obj\n<< /Type /Page /Parent 2 0 R /Resources << /XObject << /Im 4 0 R >> >> >>\nendobj\n',
            b'4 0 obj\n<< /Type /XObject /Subtype /Image /Filter /FlateDecode /ColorSpace /DeviceRGB',
            b' /Width %d /Height %d /BitsPerComponent 8 /Length %d >>\nstream\n' % (width, height, len(data)), data,
            b'\nendstream\nendobj\ntrailer\n<< /Root 1 0 R >>\n%%EOF\n'
        )
    )


def png(width, height, colour):
    def chunk(kind, body):
        return struct.pack('>I', len(body)) + kind + body + struct.pack('>I', zlib.crc32(kind + body))

    rows = (b'\0' + bytes(colour) * width) * height
    return b''.join(
        (
            b'\x89PNG\r\n\x1a\n', chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 2, 0, 0,
                                                             0)), chunk(b'IDAT',
                                                                        zlib.compress(rows)), chunk(b'IEND', b'')
        )
    )


def tap(ms, x, y):
    """Evdev frames of one finger down and up again (struct input_event, 64-bit)."""
    events = [
        (ms, 1, 330, 1), (ms, 3, 57, 3), (ms, 3, 53, x), (ms, 3, 54, y), (ms, 0, 2, 0), (ms, 0, 0, 0), (ms, 1, 330, 0),
        (ms, 0, 2, 0), (ms, 0, 0, 0)
    ]
    return b''.join(struct.pack('<qqHHi', t // 1000, (t % 1000) * 1000, kind, code, v) for t, kind, code, v in events)


CPP = r'''
#define RGDS_BRIDGE_TESTS
#include "platform/emulator_bridge.cpp"
#include <cassert>
#include <chrono>
#include <thread>

std::vector<int> modes;
bool refuse = false;
// The engine's side (dscore rgds_frontend_ui.hpp): the bridge finds it with dlsym.
extern "C" __attribute__((used, visibility("default"))) int rgds_set_reading(int mode) {
    modes.push_back(mode);
    return !refuse;
}
int quiet_peep(SDL_Event*, int, SDL_eventaction, Uint32, Uint32) { return 0; }

fs::path root;
std::string slurp(const fs::path& path) {
    std::ifstream in(path);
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
// The lower panel's frame once the reader's thread has drawn `colour` (0xAARRGGBB) in its middle.
std::vector<uint32_t> wait_for(uint32_t colour, int w, int h) {
    std::vector<uint32_t> px(size_t(w) * h);
    for (int i = 0; i < 500; ++i) {
        manual_reading.paint(px.data(), w, h, w);
        if (px[size_t(h / 2) * w + w / 2] == colour) return px;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    std::fprintf(stderr, "the page never showed: %08x at the middle\n", px[size_t(h / 2) * w + w / 2]);
    assert(false);
    return px;
}
// Touches as the panel reports them, through the bridge's own routing.
void panel(const char* name) {
    assert(ds_touch.open_replay((root / name).string()));
    ds_touch_started = true;
    poll_ds_touch();
}
std::vector<Uint32> game_events() {
    std::vector<Uint32> seen;
    for (auto& event : events)
        if (event.type >= SDL_FINGERDOWN && event.type <= SDL_FINGERMOTION) seen.push_back(event.type);
    events.clear();
    return seen;
}

int main(int argc, char** argv) {
    assert(argc == 3);
    root = argv[1];
    setenv("RGDS_CORE", "dsperate", 1);
    setenv("RGDS_SHARED_MENU", "1", 1);
    setenv("RGDS_CONTROL_FILE", (root / "control").c_str(), 1);
    setenv("RGDS_MANUAL_FONTS", (fs::path(argv[2]) / "assets/fonts").c_str(), 1);
    setenv("RGDS_MANUAL_PREFERENCES", (root / "preferences.ini").c_str(), 1);
    setenv("RGDS_MANUAL_SETTINGS", (root / "manual.ini").c_str(), 1);
    std::ofstream(root / "control.manual") << "stale";
    initialize();
    assert(!fs::exists(root / "control.manual"));

    // A game without a manual: nothing changes.
    setenv("RGDS_MANUAL_ROM", (root / "None.nds").c_str(), 1);
    setenv("RGDS_MANUAL_ART", (root / "none").c_str(), 1);
    assert(ask("manual:1") == "manual-unavailable");
    assert(modes.empty() && !manual_shown);

    setenv("RGDS_MANUAL_ROM", (root / "Game.nds").c_str(), 1);
    setenv("RGDS_MANUAL_ART", (root / "pdf").c_str(), 1);
    // An engine that cannot (one window): the manual stays shut.
    refuse = true;
    assert(ask("manual:1") == "manual-unavailable");
    assert(!manual_shown && !fs::exists(root / "control.manual"));
    refuse = false;
    modes.clear();

    // Opening lifts the finger the game had, and marks the way back for the game menu.
    route_ds_touch({{0, 100, 100}}, false);
    assert(game_events() == std::vector<Uint32>{SDL_FINGERDOWN});
    assert(ask("manual:1") == "manual-opened");
    assert(manual_shown && modes == std::vector<int>{1} && fs::exists(root / "control.manual"));
    assert(game_events() == std::vector<Uint32>{SDL_FINGERUP});
    // The page, red in the middle of a black screen's worth of panel, red and blue the right way round.
    auto shown = wait_for(0xFFFF0000u, 640, 480);
    assert(shown[size_t(240) * 640 + 4] != 0xFFFF0000u); // beside a page this narrow
    // The RG DS Plus's panel: drawn at its own pixels.
    wait_for(0xFFFF0000u, 1024, 768);

    // A tap in the middle is the reader's, not the game's.
    panel("middle.events");
    assert(manual_shown && game_events().empty());
    // The pause button holds the game, and the choice is kept.
    panel("pause.events");
    assert((modes == std::vector<int>{1, 2}) && slurp(root / "manual.ini") == "pause=1\n");
    // The close button gives the panel back; the very next touch is the game's again.
    panel("close-then-game.events");
    assert(!manual_shown && modes.back() == 0 && !fs::exists(root / "control.manual"));
    assert(game_events().empty());
    route_ds_touch(ds_touch.poll(2000), false);
    assert((game_events() == std::vector<Uint32>{SDL_FINGERDOWN, SDL_FINGERUP}));

    // "Pause while reading" was remembered; a CBZ (deflated) opens too, and the game menu closes it.
    modes.clear();
    setenv("RGDS_MANUAL_ART", (root / "cbz").c_str(), 1);
    assert(ask("manual:1") == "manual-opened");
    assert(modes == std::vector<int>{2});
    wait_for(0xFF00FF00u, 640, 480);
    assert(ask("manual:0") == "manual-closed");
    assert(!manual_shown && modes.back() == 0 && !fs::exists(root / "control.manual"));
    assert(ask("manual:0") == "manual-closed"); // twice is no harm
    panel("middle.events");
    assert((game_events() == std::vector<Uint32>{SDL_FINGERDOWN, SDL_FINGERUP}));

    // Leaving the game with the manual open.
    assert(ask("manual:1") == "manual-opened");
    std::puts("passed");
    return 0;
}
'''


@unittest.skipUnless(shutil.which('clang++') and shutil.which('sdl2-config'), 'Host C++/SDL headers required')
class BridgeReadingTests(unittest.TestCase):
    def test_reader_on_the_lower_panel_and_touch_there_and_back(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            source, binary = root / 'reading.cpp', root / 'reading'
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
                timeout=300
            )
            self.assertEqual(compiled.returncode, 0, compiled.stderr[-6000:])
            (root / 'pdf').mkdir()
            (root / 'pdf/manual.pdf').write_bytes(scanned_pdf())
            (root / 'cbz').mkdir()
            packed = io.BytesIO()
            with zipfile.ZipFile(packed, 'w', zipfile.ZIP_DEFLATED) as book:
                book.writestr('01.png', png(100, 150, (0, 255, 0)))
            (root / 'cbz/manual.cbz').write_bytes(packed.getvalue())
            # The buttons (src/platform/manual_reading.hpp): close at the top right, pause beside it.
            (root / 'middle.events').write_bytes(tap(0, 320, 240))
            (root / 'pause.events').write_bytes(tap(0, 530, 36))
            (root / 'close-then-game.events').write_bytes(tap(0, 592, 36) + tap(1000, 200, 200))
            result = subprocess.run([str(binary), str(root), str(ROOT)], capture_output=True, text=True, timeout=60)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn('passed', result.stdout)


class GameMenuManualTests(unittest.TestCase):
    def menu(self, core):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        root = Path(temp.name)
        clock = patch('game_menu.time.monotonic', side_effect=lambda: self.clock)
        self.clock = 100
        clock.start()
        self.addCleanup(clock.stop)
        (root / 'data/session').mkdir(parents=True)
        (root / 'data/session/emulator.control.manual').write_text('open\n')
        child, helper = Process(), Process()
        menu = GameMenu(child, root / 'app', root / 'data', core, root / 'game.nds', {}, Inputs())
        self.addCleanup(menu.close)
        # A marker left by an earlier game does not offer a way back.
        self.assertFalse((root / 'data/session/emulator.control.manual').exists())
        with patch('game_menu.subprocess.Popen', return_value=helper):
            menu.open()
            menu.ready.write_text(str(helper.pid))
        return menu

    def request(self, menu, action, token='1'):
        write_fields(menu.request, dict(token=token, action=action))
        menu.poll()

    def answer(self, menu, state):
        write_fields(Path(str(menu.control) + '.result'), dict(token=menu.pending['token'], state=state))
        self.clock += 1
        menu.poll()

    def test_open_and_close_return_to_the_game(self):
        for action, state in (('manual:1', 'manual-opened'), ('manual:0', 'manual-closed')):
            with self.subTest(action=action):
                menu = self.menu('rgds-experimental')
                self.request(menu, action)
                self.assertEqual(menu.control.read_text().split()[1], action)
                self.assertEqual(menu.child.signals[-1], signal.SIGCONT)  # the engine runs to take the request
                self.answer(menu, state)
                self.assertIsNone(menu.pending)
                self.assertIsNone(menu.menu)
                self.assertFalse(menu.paused)

    def test_a_manual_that_will_not_open_says_so(self):
        menu = self.menu('rgds-experimental')
        self.request(menu, 'manual:1')
        self.answer(menu, 'manual-unavailable')
        status = read_fields(menu.status)
        self.assertEqual(status['state'], 'error')
        self.assertEqual(status['message'], 'Could not open the manual. Your game is unchanged.')
        self.assertIsNotNone(menu.menu)

    def test_only_dscore_reads_manuals_this_way(self):
        menu = self.menu('rgds-play')
        self.request(menu, 'manual:1')
        self.assertIsNone(menu.pending)
        self.assertEqual(read_fields(menu.status)['state'], 'error')
        # Anything but on and off is not a request at all.
        menu = self.menu('rgds-experimental')
        self.request(menu, 'manual:2')
        self.assertIsNone(menu.pending)


@unittest.skipUnless(BINARY.exists(), 'Build the host launcher first')
class ManualTileTests(unittest.TestCase):
    """The game menu's bottom row: Game switcher, Cheats and, for a DS game with a manual, Manual."""
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name).resolve()
        self.data = self.root / 'data'
        self.rom = self.root / 'game.nds'
        self.rom.write_bytes(bytes(0x640))
        self.library = self.data / 'library' / game_key(self.rom)
        self.library.mkdir(parents=True)

    def run_menu(self, script, core='rgds-experimental'):
        (self.root / 'input').write_text(script)
        result = subprocess.run(
            [
                str(BINARY), '--preview', '--game-menu', '--game-core', core, '--game-rom',
                str(self.rom), '--app',
                str(ROOT), '--data',
                str(self.data), '--seconds', '2', '--input-script',
                str(self.root / 'input'), '--cache-report',
                str(self.root / 'report.json')
            ],
            cwd=ROOT,
            env=dict(os.environ, SDL_VIDEODRIVER='dummy'),
            capture_output=True,
            text=True,
            timeout=10
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        return [line for line in result.stdout.splitlines() if line.startswith('Manual request')]

    # From Resume down the left column to the bottom row, then to its right end.
    TO_THE_END = ('Down', 'Down', 'Down', 'Down', 'Right', 'Right', 'A')

    def keys(self, *names):
        return ''.join(f'{100 + i * 60} key {name}\n' for i, name in enumerate(names))

    def test_the_tile_asks_for_the_manual_and_for_the_way_back(self):
        (self.library / 'manual.pdf').write_bytes(scanned_pdf())
        self.assertEqual(self.run_menu(self.keys(*self.TO_THE_END)), ['Manual request (preview): manual:1'])
        (self.data / 'session').mkdir(parents=True, exist_ok=True)
        (self.data / 'session/emulator.control.manual').write_text('open\n')
        self.assertEqual(self.run_menu(self.keys(*self.TO_THE_END)), ['Manual request (preview): manual:0'])

    def test_a_manual_beside_the_game_and_a_tap(self):
        (self.root / 'game.pdf').write_bytes(scanned_pdf())
        self.assertEqual(self.run_menu('200 tap 520 386\n260 release\n'), ['Manual request (preview): manual:1'])

    def test_a_childs_tile_is_for_a_manual_in_the_childs_folder(self):
        (self.library / 'manual.pdf').write_bytes(scanned_pdf())
        kid = self.data / 'profiles/p1'
        kid.mkdir(parents=True)
        (self.data / 'profiles/active').write_text('p1\n')
        self.assertEqual(self.run_menu('200 tap 520 386\n260 release\n'), [])
        own = kid / 'library' / self.library.name
        own.mkdir(parents=True)
        (own / 'manual.pdf').write_bytes(scanned_pdf())
        self.assertEqual(self.run_menu('200 tap 520 386\n260 release\n'), ['Manual request (preview): manual:1'])

    def test_no_manual_no_tile(self):
        self.assertEqual(self.run_menu(self.keys(*self.TO_THE_END)), [])
        self.assertEqual(self.run_menu('200 tap 520 386\n260 release\n'), [])


if __name__ == '__main__':
    unittest.main()
