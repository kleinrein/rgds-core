#pragma once
#include "ctr_content.hpp"
#include <cstdio>
#include <filesystem>
#include <string>

namespace ctr_wireless {
// Mario Kart 7, New Super Mario Bros. 2 and Super Smash Bros.: Japan, USA, Europe.
// Only the European ones have been played (docs/3DS.md). Every other game with local play may be tried.
inline constexpr unsigned GAMES[] = {0x30600, 0x30800, 0x30700, 0x7ad00, 0x7ae00, 0x7af00, 0xb8b00, 0xedf00, 0xee000};

inline bool tested(unsigned low) {
    for (const unsigned game : GAMES) {
        if (game == low) {
            return true;
        }
    }
    return false;
}

// CTR and the game's eight digits; a game played with an update has a dash and the update's version after them.
inline std::string id_text(unsigned low, unsigned update_version = 0) {
    char text[17];
    std::snprintf(text, sizeof text, update_version ? "CTR%08X-%04X" : "CTR%08X", low, update_version & 0xffff);
    return text;
}

// An id that came from another handheld or a file.
inline bool known(const std::string& id) {
    if ((id.size() != 11 && id.size() != 16) || id.compare(0, 3, "CTR") || (id.size() == 16 && id[11] != '-')) {
        return false;
    }
    for (size_t i = 3; i < id.size(); ++i) {
        if (i != 11 && !((id[i] >= '0' && id[i] <= '9') || (id[i] >= 'A' && id[i] <= 'F'))) {
            return false;
        }
    }
    return true;
}

inline bool tested(const std::string& id) {
    return known(id) && tested(static_cast<unsigned>(std::strtoul(id.substr(3, 8).c_str(), nullptr, 16)));
}

// Keep the invite within Nearby's game field (16 characters) and distinct from DS code-CRC IDs. Empty: a game without
// local play. The tested ones have it; the others are asked, in their list of services.
inline std::string game_id(const std::filesystem::path& path, unsigned update_version = 0) {
    const auto title = ctr_content::game_title(path);
    const auto low = static_cast<unsigned>(title & 0xffffffff);
    if (title >> 32 != ctr_content::GAME_HIGH || (!tested(low) && !ctr_content::game_has_wireless(path))) {
        return {};
    }
    return id_text(low, update_version);
}
} // namespace ctr_wireless
