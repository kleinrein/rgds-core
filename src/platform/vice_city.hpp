#pragma once
// Grand Theft Auto: Vice City on the PS2, US v4.00: how far away it draws detailed models. The engine folder holds a
// patch file for this disc (os/device-bench/ps2_vice_pace.sh); the choice replaces one number in it as the game starts.
#include <array>
#include <filesystem>
#include <fstream>
#include <string>

namespace rgds::vice_city {

struct Distance {
    int percent;
    const char* half; // the upper half of percent / 100 as a float
};

inline constexpr std::array<Distance, 5> distances = {
    {{40, "3ECD"}, {50, "3F00"}, {60, "3F1A"}, {80, "3F4D"}, {100, "3F80"}}};
inline constexpr int distance_default = 40;                   // what the engine's own file has
inline constexpr const char* settings_file = "vice-city.ini"; // beside game.ini: distance=80
inline constexpr const char* patch_file = "SLUS-20552_248E6126.pnach";
inline constexpr const char* distance_line = "patch=1,EE,20248800,extended,3C03";

// The choice's place in `distances`, the default's for anything else.
inline size_t distance_index(const std::string& percent) {
    size_t fallback = 0;
    for (size_t i = 0; i < distances.size(); i++) {
        if (percent == std::to_string(distances[i].percent)) {
            return i;
        }
        if (distances[i].percent == distance_default) {
            fallback = i;
        }
    }
    return fallback;
}

// An uncompressed image of the disc: the name of its program is in the root folder, near the start.
inline bool is_disc(const std::filesystem::path& game) {
    std::ifstream file(game, std::ios::binary);
    std::string head(1 << 20, '\0');
    file.read(head.data(), std::streamsize(head.size()));
    head.resize(size_t(file.gcount()));
    return head.find("SLUS_205.52") != std::string::npos;
}

// The patch file with the chosen distance; unchanged when it has no such line.
inline std::string with_distance(std::string patch, size_t index) {
    const auto at = patch.find(distance_line);
    const auto value = at + std::string(distance_line).size();
    if (at != std::string::npos && value + 4 <= patch.size()) {
        patch.replace(value, 4, distances.at(index).half);
    }
    return patch;
}

} // namespace rgds::vice_city
