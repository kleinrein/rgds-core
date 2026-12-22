// Pocket Native builds beside the 3DS games (src/launcher/pocket_native.hpp, runtime/pocket_native.py): the title a
// game file names, whether it has a build, and the 3DS shelf leaving the builds' own game copies out
// (tests/test_pocket_native.py builds and runs this under the sanitizers).
#include "launcher/model.hpp"
#include "launcher/pocket_native.hpp"
#include <cstdio>
#include <cstdlib>

namespace {
int failures = 0;

void check(bool ok, const char* what) {
    if (ok) {
        return;
    }
    std::printf("FAIL: %s\n", what);
    failures++;
}

void card(const rgds::fs::path& path, unsigned long long title, const char* magic = "NCSD", size_t at = 0x108) {
    rgds::fs::create_directories(path.parent_path());
    std::string head(0x400, '\0');
    head.replace(0x100, 4, magic);
    for (int i = 0; i < 8; ++i) {
        head[at + size_t(i)] = char((title >> (8 * i)) & 0xff);
    }
    std::ofstream(path, std::ios::binary) << head;
}
} // namespace

int main(int argc, char** argv) {
    namespace fs = rgds::fs;
    const fs::path root = argc > 1 ? fs::path(argv[1]) : fs::temp_directory_path() / "pocket-native-test";
    fs::remove_all(root);
    const auto games = root / "roms/3ds";
    card(games / "Mario Kart 7.cci", 0x0004000000030700ULL);
    card(games / "a.cxi", 0x000400000ABCDE00ULL, "NCCH", 0x118);
    check(rgds::pocket_native_title(games / "Mario Kart 7.cci") == "0004000000030700", "a card's media id");
    check(rgds::pocket_native_title(games / "a.cxi") == "000400000ABCDE00", "a program's id");
    check(rgds::pocket_native_title(games / "missing.cci").empty(), "no file, no title");
    check(!rgds::pocket_native_build(games / "Mario Kart 7.cci"), "no build yet");
    // the kit's folder, copied as it is: its copy of the game must not be listed beside the game
    const auto build = games / "Pocket Native/pocket-native/games/0004000000030700";
    fs::create_directories(build);
    std::ofstream(build / "title.so") << "elf";
    card(build / "game.3ds", 0x0004000000030700ULL);
    check(rgds::pocket_native_build(games / "Mario Kart 7.cci"), "the kit's folder");
    const auto loose = games / "games/000400000ABCDE00";
    fs::create_directories(loose);
    std::ofstream(loose / "title.so") << "elf";
    card(loose / "game.3ds", 0x000400000ABCDE00ULL);
    check(rgds::pocket_native_build(games / "a.cxi"), "a games folder");
    const auto listed = rgds::scan_system({games}, "3ds");
    check(listed.size() == 2, "the shelf has the two games and none of the builds' copies");
    for (const auto& game : listed) {
        check(game.path.string().find("title.so") == std::string::npos && game.path.filename().string() != "game.3ds",
              "no build copy listed");
    }
    const auto kit = games / "Pocket Native";
    const auto compiled = kit / "games/0004000000030800";
    fs::create_directories(compiled);
    std::ofstream(compiled / "name.txt") << "Kit game\r\n";
    const auto rom = kit / "roms/0004000000030800.3ds";
    card(rom, 0x0004000000030800ULL);
    check(rgds::scan_system({games}, "3ds").size() == 2, "incomplete kit ignored");
    std::ofstream(compiled / "title.so") << "elf";
    check(rgds::pocket_native_build(rom), "kit ROM uses its sibling games folder");
    const auto full = rgds::scan_system({games}, "3ds");
    check(full.size() == 3 && std::any_of(full.begin(), full.end(), [&](const auto& game) {
        return game.title == "Kit game" && game.path == fs::canonical(rom);
    }), "whole kit listed by name");
    const auto existing = games / "Original.cci";
    card(existing, 0x0004000000030800ULL);
    check(rgds::pocket_native_build(existing), "shelf ROM uses kit");
    const auto both = rgds::scan_system({games}, "3ds");
    check(both.size() == 3 && std::any_of(both.begin(), both.end(), [&](const auto& game) {
        return game.path == fs::canonical(existing);
    }), "existing ROM wins");
    fs::rename(compiled, games / compiled.filename());
    check(rgds::pocket_native_build(existing), "drop compiled folder directly beside ROM");
    fs::remove_all(root);
    if (failures) {
        return 1;
    }
    std::printf("pocket native: ok\n");
    return 0;
}
