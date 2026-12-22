#pragma once
// Pocket Native builds beside the 3DS games (runtime/pocket_native.py, docs/3DS.md#pocket-native): whether a 3DS game
// has one, which the Game options page's 3DS engine row says. The runtime decides at launch; keep both alike.
#include <array>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>

namespace rgds {
namespace fs = std::filesystem;

// The title id the kit names a build's folder by: a card's media id (NCSD, 0x108) or a program's id (NCCH, 0x118).
inline std::string pocket_native_title(const fs::path& rom) {
    std::ifstream in(rom, std::ios::binary);
    std::array<unsigned char, 0x200> head{};
    if (!in.read(reinterpret_cast<char*>(head.data()), head.size())) {
        return "";
    }
    const auto magic = [&](const char* text) {
        return std::string(head.begin() + 0x100, head.begin() + 0x104) == text;
    };
    const size_t at = magic("NCSD") ? 0x108 : magic("NCCH") ? 0x118 : 0;
    if (!at) {
        return "";
    }
    uint64_t value = 0;
    for (int i = 7; i >= 0; --i) {
        value = value << 8 | head[at + size_t(i)];
    }
    if (!value) {
        return "";
    }
    char text[17];
    std::snprintf(text, sizeof text, "%016llX", static_cast<unsigned long long>(value));
    return text;
}

inline std::optional<fs::path> pocket_build_for(const fs::path& rom, const std::string& title) {
    if (title.empty()) {
        return std::nullopt;
    }
    std::error_code error;
    for (const auto& root : {rom.parent_path(), rom.parent_path().parent_path()}) {
        for (const char* folder : {"", "Pocket Native/games", "games", "Pocket Native/pocket-native/games",
                                   "pocket-native/games"}) {
            auto build = root / folder / title;
            if (fs::is_regular_file(build / "title.so", error)) {
                return build;
            }
        }
    }
    return std::nullopt;
}

inline bool pocket_native_build(const fs::path& rom) {
    return pocket_build_for(rom, pocket_native_title(rom)).has_value();
}
}
