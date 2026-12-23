// tests/test_ctr_content.py's window into src/platform/ctr_content.hpp: one command, its answer as lines of text.
#include "ctr_content.hpp"
#include <iostream>

using namespace ctr_content;

static std::string line(const Cia& cia) {
    return std::string(detail::KINDS[int(cia.kind)]) + " " + detail::FAULTS[int(cia.fault)] + " " +
           detail::hex(cia.title) + " " + std::to_string(cia.version) + " " + std::to_string(cia.items) + " " +
           std::to_string(cia.size) + " " + cia.path.string();
}

static void print(const std::optional<Cia>& update, const std::vector<Cia>& extra, const std::vector<Mod>& mods) {
    std::cout << "update " << (update ? line(*update) : "none") << "\n";
    for (const auto& cia : extra) {
        std::cout << "extra " << line(cia) << "\n";
    }
    for (const auto& mod : mods) {
        std::cout << "mod " << mod.name << " " << detail::FAULTS[int(mod.fault)] << " " << mod.files << " " << mod.bytes
                  << " " << mod.root.string() << "\n";
    }
}

int main(int argc, char** argv) {
    const std::vector<std::string> a(argv + 1, argv + argc);
    if (a.at(0) == "cia") {
        const auto cia = read_cia(a.at(1));
        std::cout << (cia ? line(*cia) : "not a cia") << "\n";
    } else if (a[0] == "game") {
        uint64_t offset = 0;
        const auto length = game_ncch(a.at(1), offset);
        std::cout << detail::hex(game_title(a[1])) << " " << game_has_wireless(a[1]) << " " << offset << " " << length
                  << "\n";
    } else if (a[0] == "find") { // GAME CACHE ADDONS_INI STATE
        const auto addons = find(a.at(1), a.at(2));
        print(addons.update, addons.extra, addons.mods);
        for (const auto& cia : addons.unusable) {
            std::cout << "unusable " << line(cia) << "\n";
        }
        const auto choices = read_choices(a.at(3));
        const auto set = choose(addons, choices);
        std::cout << "empty " << set.empty() << "\n" << text(set, addons.title);
        std::cout << "state " << state_id(a.at(4)) << " " << differs(a[4], set) << "\n";
        if (const auto content = state_text(a[4])) {
            const auto made = parse(*content, nullptr);
            std::cout << "there " << (made ? still_there(*made) : -1) << "\n";
        }
        write_choices(a[3], choices);
    } else if (a[0] == "updates") { // GAME CACHE
        for (const auto& [low, version] : newest_updates(roots(a.at(1)), a.at(2))) {
            std::cout << std::hex << low << " " << std::dec << version << "\n";
        }
    } else if (a[0] == "only") { // GAME MOD...
        const std::set<std::string> names(a.begin() + 2, a.end());
        const auto addons = find(a.at(1), "", &names);
        print(addons.update, addons.extra, addons.mods);
    } else if (a[0] == "engine") {
        const auto engine = engine_folder();
        std::cout << (engine ? engine->string() : "none") << " " << (engine && engine_has(*engine, "content")) << "\n";
    } else {
        return 2;
    }
    return 0;
}
