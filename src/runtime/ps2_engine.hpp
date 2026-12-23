#pragma once
// PlayStation 2 on ARMSX2: an optional engine folder (docs/PLAY_CORES.md, "ARMSX2 in the menu"). Without it, or for a
// disc format it cannot read, PS2 games keep using Play!. The folder holds:
//   core.so                  the adapter rgds-play loads (os/device-bench/ps2_armgles.c); it needs the next one
//   armsx2_libretro.so       and the libraries it needs beside it
//   system/                  bios/, resources/, cheats/ and armsx2-libretro.ini
#include "../platform/vice_city.hpp"
#include "plan_options.hpp"

#include <cstdlib>

namespace rgds::run {

inline std::optional<fs::path> ps2_engine(const fs::path& game) {
    static const Strings formats = {".iso", ".cso", ".chd", ".elf"};
    if (!contains(formats, lower(game.extension().string()))) {
        return std::nullopt;
    }
    std::vector<fs::path> folders = {"/data/rgds/engines/armsx2", "/usr/share/rgds/engines/armsx2"};
    if (auto forced = getenv_opt("RGDS_PS2_ENGINE")) {
        folders = {*forced}; // tests
    }
    for (auto& folder : folders) {
        if (is_file(folder / "core.so") && is_file(folder / "armsx2_libretro.so") &&
            is_file(folder / "system/armsx2-libretro.ini") && is_dir(folder / "system/bios") &&
            is_dir(folder / "system/resources")) {
            return folder;
        }
    }
    return std::nullopt;
}

// The memory cards: the player's own, beside its other RG DS Play saves.
inline fs::path ps2_cards(const fs::path& player) {
    return player / "emulators/rgds-play/armsx2/memcards";
}

// The core wants one writable system folder. The card can be exFAT, which has no links, so the folder is put together in
// RAM: the engine's read-only parts and the player's memory cards linked in, the settings a fresh copy each time.
// `game` holds the player's settings for this game.
inline fs::path ps2_system(const fs::path& engine, const fs::path& data, const fs::path& player, const fs::path& rom,
                           const fs::path& game, bool prepare) {
    fs::path root = getenv_opt("RGDS_PS2_RUN").value_or("/run/rgds/ps2");
    if (!prepare) {
        return root;
    }
    auto folder = root / "pcsx2";
    auto cards = ps2_cards(player), cache = data / "emulators/rgds-play/armsx2/cache";
    make_dirs(folder / "inis");
    make_dirs(cards);
    make_dirs(cache);
    auto link = [&](const fs::path& target, const char* name) {
        auto at = folder / name;
        std::error_code ec;
        auto kind = fs::symlink_status(at, ec).type();
        if (kind == fs::file_type::symlink) {
            fs::remove(at);
        } else if (kind != fs::file_type::not_found) {
            throw LaunchError("The PS2 engine's folder in memory is damaged: restart the handheld.");
        }
        fs::create_directory_symlink(target, at);
    };
    link(engine / "system/bios", "bios");
    link(engine / "system/resources", "resources");
    if (is_dir(engine / "system/cheats")) {
        link(engine / "system/cheats", "cheats");
        const auto patch = engine / "system/cheats" / vice_city::patch_file;
        const auto chosen = get(read_fields(game / vice_city::settings_file), "distance", "");
        if (!chosen.empty() && is_file(patch) && vice_city::is_disc(rom)) {
            const auto own = folder / "cheats-game";
            make_dirs(own);
            std::ifstream in(patch, std::ios::binary);
            const std::string text((std::istreambuf_iterator<char>(in)), {});
            std::ofstream out(own / vice_city::patch_file, std::ios::binary);
            out << vice_city::with_distance(text, vice_city::distance_index(chosen));
            out.close();
            if (out) {
                link(own, "cheats"); // else the engine's own distance
            }
        }
    }
    link(cards, "memcards");
    link(cache, "cache");
    copy_bytes(engine / "system/armsx2-libretro.ini", folder / "inis/armsx2-libretro.ini");
    return root;
}

inline void ps2_environment(Env& env, const fs::path& engine) {
    auto existing = env_get(env, "LD_LIBRARY_PATH");
    // first, as it was measured; the folder has no SDL or Mesa of its own
    env["LD_LIBRARY_PATH"] = existing.empty() ? S(engine) : S(engine) + ":" + existing;
    // Panfrost copies images on the CPU with this extension; without it the core copies through a framebuffer.
    env["MESA_EXTENSION_OVERRIDE"] = "-GL_EXT_copy_image";
    env["MALLOC_ARENA_MAX"] = "2";
    env["SDL_NO_SIGNAL_HANDLERS"] = "1"; // the recompiler handles memory faults
    env["RGDS_PLAY_PACED"] = "1";        // one field a pass: a late game does not run several and drop pictures
    env["RGDS_PLAY_FRAME_LIMIT"] = "2";  // light frames make up for the heavy ones
    env["RGDS_PLAY_STRETCH"] = "1";      // sound without gaps while a game runs slow
    env["RGDS_PLAY_CORE_OPTIONS"] =
        "armsx2_renderer=OpenGL;armsx2_upscale=1x;armsx2_show_fps=disabled;armsx2_blending_accuracy=Minimum;"
        "armsx2_dithering=Off;armsx2_trilinear_filtering=Off;armsx2_vu1_thread=auto;"
        "armsx2_hw_download_mode=Disable Readbacks;armsx2_ee_cycle_rate=100%;armsx2_cheats=enabled";
}

} // namespace rgds::run
