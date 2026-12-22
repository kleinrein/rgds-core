#pragma once
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

namespace ctr_wireless {
// Keep the invite within Nearby's game field and distinct from DS code-CRC IDs.
// The cartridge's media ID matches the base program ID for these games.
inline std::string game_id(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    char header[32];
    if (!in.seekg(0x100).read(header, sizeof header)) return {};
    const std::string magic(header, 4);
    if (magic != "NCSD" && magic != "NCCH") return {};
    const char* id = header + (magic == "NCSD" ? 8 : 24);
    if (std::string(id + 4, 4) != std::string("\0\0\4\0", 4)) return {};
    unsigned low = 0;
    for (int i = 3; i >= 0; --i) low = (low << 8) | static_cast<unsigned char>(id[i]);
    // Mario Kart 7 and New Super Mario Bros. 2, original RG DS test cartridges.
    if (low != 0x30700 && low != 0x7af00) return {};
    char text[12];
    std::snprintf(text, sizeof text, "CTR%08X", low);
    return text;
}
} // namespace ctr_wireless
