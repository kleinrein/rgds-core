#pragma once
// Switch games on Eden (src/runtime/plan_impl.hpp switch_plan): the size a game is drawn at, chosen on its Graphics
// page, and the folder it sees as its SD card.
#include <algorithm>
#include <array>
#include <cctype>
#include <filesystem>
#include <string>

namespace rgds::switch_game {

struct Size {
    const char* name; // as shown and as stored
    int setting;      // Eden's resolution_setup
};

// A handheld Switch draws 1280 x 720; half of that fills the RG DS's panel exactly.
inline constexpr std::array<Size, 4> sizes = {{{"320x180", 0}, {"640x360", 1}, {"960x540", 2}, {"1280x720", 3}}};
inline constexpr size_t size_default = 1;
inline constexpr const char* settings_file = "switch.ini"; // beside game.ini: size=640x360

inline size_t size_index(const std::string& name) {
    for (size_t i = 0; i < sizes.size(); i++) {
        if (name == sizes[i].name) {
            return i;
        }
    }
    return size_default;
}

// Homebrew comes as the contents of an SD card, <card>/switch/<game>.nro with the game's files beside it. Unpacked on
// the shelf (or in a folder of its own there), that card is the folder above the inner "switch"; a loose .nro has the
// shelf itself.
inline std::filesystem::path card_folder(const std::filesystem::path& game) {
    std::filesystem::path inner, shelf;
    for (auto folder = game.parent_path(); folder.has_relative_path(); folder = folder.parent_path()) {
        auto name = folder.filename().string();
        std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        if (name == "switch") {
            inner = inner.empty() ? folder : inner;
            shelf = folder;
        }
    }
    return shelf.empty() ? game.parent_path() : inner == shelf ? shelf : inner.parent_path();
}

} // namespace rgds::switch_game
