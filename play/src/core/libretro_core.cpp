// SPDX-License-Identifier: GPL-3.0-or-later
// RG DS Play: a libretro core (one .so, fceumm, snes9x, picodrive, ...) behind the play::Core interface, so every
// system it brings gets RG DS Play's screens, menu, frames and saves. The libretro API has no user pointer in its
// callbacks and a core keeps global state, so one core runs per process; shadow() (the companion's silent copy)
// is therefore not available for these systems.
#include "core.hpp"
#include "libretro/libretro.h"
#include "n64_rom.hpp"
#include "zx_machine.hpp"

#include "rc_libretro.h" // rcheevos: the system's memory as RetroAchievements reads it

#include <algorithm>
#include <chrono>
#include <array>
#include <atomic>
#include <cctype>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <type_traits>
#include <unistd.h>

namespace play {

static std::string lower_extension(const std::string& path) {
    const auto dot = path.rfind('.');
    std::string ext = dot == std::string::npos ? "" : path.substr(dot);
    for (char& c : ext) {
        c = char(std::tolower(static_cast<unsigned char>(c)));
    }
    return ext;
}

class LibretroCore;

namespace {

LibretroCore* g_active = nullptr; // the one core the callbacks belong to
const GlHost* g_gl = nullptr;     // the player's GLES context for cores that draw with the GPU

// The few GLES 3 calls the adapter makes itself (its framebuffer and the read-back), loaded through the host so the
// player links no GL library of its own.
namespace gl {
using uint = unsigned;
constexpr uint FRAMEBUFFER = 0x8D40, READ_FRAMEBUFFER = 0x8CA8, RENDERBUFFER = 0x8D41, COLOR_ATTACHMENT0 = 0x8CE0,
               DEPTH_STENCIL_ATTACHMENT = 0x821A, DEPTH_ATTACHMENT = 0x8D00, RGBA8 = 0x8058, DEPTH24_STENCIL8 = 0x88F0,
               DEPTH_COMPONENT24 = 0x81A6, RGBA = 0x1908, UNSIGNED_BYTE = 0x1401, FRAMEBUFFER_COMPLETE = 0x8CD5,
               PACK_ALIGNMENT = 0x0D05, DRAW_FRAMEBUFFER = 0x8CA9, READ_FRAMEBUFFER_BINDING = 0x8CAA,
               DRAW_FRAMEBUFFER_BINDING = 0x8CA6, TEXTURE_2D = 0x0DE1, COLOR_BUFFER_BIT = 0x4000, NEAREST = 0x2600,
               SCISSOR_TEST = 0x0C11, COLOR_WRITEMASK = 0x0C23;

struct Api {
    void (*GenFramebuffers)(int, uint*);
    void (*DeleteFramebuffers)(int, const uint*);
    void (*BindFramebuffer)(uint, uint);
    void (*GenRenderbuffers)(int, uint*);
    void (*DeleteRenderbuffers)(int, const uint*);
    void (*BindRenderbuffer)(uint, uint);
    void (*RenderbufferStorage)(uint, uint, int, int);
    void (*FramebufferRenderbuffer)(uint, uint, uint, uint);
    uint (*CheckFramebufferStatus)(uint);
    void (*PixelStorei)(uint, int);
    void (*ReadPixels)(int, int, int, int, uint, uint, void*);
    // For a frame copied by the GPU into the panel's texture; without them frames are read back.
    void (*FramebufferTexture2D)(uint, uint, uint, uint, int);
    void (*BlitFramebuffer)(int, int, int, int, int, int, int, int, uint, uint);
    void (*GetIntegerv)(uint, int*);
    void (*GetBooleanv)(uint, unsigned char*);
    unsigned char (*IsEnabled)(uint);
    void (*Enable)(uint);
    void (*Disable)(uint);
    void (*ColorMask)(unsigned char, unsigned char, unsigned char, unsigned char);

    bool load() {
        bool ok = true;
        auto get = [&](auto& fn, const char* name) {
            fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(g_gl->proc(name));
            ok = ok && fn;
        };
        get(GenFramebuffers, "glGenFramebuffers");
        get(DeleteFramebuffers, "glDeleteFramebuffers");
        get(BindFramebuffer, "glBindFramebuffer");
        get(GenRenderbuffers, "glGenRenderbuffers");
        get(DeleteRenderbuffers, "glDeleteRenderbuffers");
        get(BindRenderbuffer, "glBindRenderbuffer");
        get(RenderbufferStorage, "glRenderbufferStorage");
        get(FramebufferRenderbuffer, "glFramebufferRenderbuffer");
        get(CheckFramebufferStatus, "glCheckFramebufferStatus");
        get(PixelStorei, "glPixelStorei");
        get(ReadPixels, "glReadPixels");
        const bool needed = ok;
        get(FramebufferTexture2D, "glFramebufferTexture2D");
        get(BlitFramebuffer, "glBlitFramebuffer");
        get(GetIntegerv, "glGetIntegerv");
        get(GetBooleanv, "glGetBooleanv");
        get(IsEnabled, "glIsEnabled");
        get(Enable, "glEnable");
        get(Disable, "glDisable");
        get(ColorMask, "glColorMask");
        can_blit = ok;
        return needed;
    }

    bool can_blit = false;
};
} // namespace gl

// A name as a profile code: "Legend of Zelda, The (USA)" -> LEGEND_OF_ZELDA, "SUPER MARIOKART" -> SUPER_MARIOKART.
std::string title_code(std::string name) {
    for (char open : {'(', '['}) {
        const char close = open == '(' ? ')' : ']';
        for (size_t at; (at = name.find(open)) != std::string::npos;) {
            const size_t end = name.find(close, at);
            name.erase(at, end == std::string::npos ? std::string::npos : end - at + 1);
        }
    }
    std::string out;
    for (char ch : name) {
        auto c = static_cast<unsigned char>(ch);
        if (c == '\'') {
            continue; // Simon's -> SIMONS
        }
        if (std::isalnum(c)) {
            out += char(std::toupper(c));
        } else if (!out.empty() && out.back() != '_') {
            out += '_';
        }
    }
    while (!out.empty() && out.back() == '_') {
        out.pop_back();
    }
    if (out.size() > 4 && out.compare(out.size() - 4, 4, "_THE") == 0) {
        out.erase(out.size() - 4);
    }
    if (out.rfind("THE_", 0) == 0) {
        out.erase(0, 4);
    }
    return out;
}

uint32_t crc32(const uint8_t* data, size_t size) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (int k = 0; k < 8; ++k) {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1)));
        }
    }
    return ~crc;
}

// A cartridge's own bytes, without the header a dumper or a format puts in front: iNES's 16 bytes, a SNES copier's 512.
std::pair<const uint8_t*, size_t> cartridge_bytes(const std::vector<uint8_t>& file, const std::string& system) {
    size_t skip = 0;
    if (system == "nes" && file.size() > 16 && std::memcmp(file.data(), "NES\x1A", 4) == 0) {
        skip = 16;
    }
    if (system == "snes" && file.size() % 1024 == 512) {
        skip = 512;
    }
    return {file.data() + skip, file.size() - skip};
}

// A SNES cartridge's internal name (21 bytes at 7FC0 for LoROM, FFC0 for HiROM): the header whose checksum and
// complement add up wins.
std::string snes_title(const uint8_t* rom, size_t size) {
    for (size_t base : {size_t(0x7FC0), size_t(0xFFC0), size_t(0x40FFC0)}) {
        if (base + 0x20 > size) {
            continue;
        }
        const unsigned complement = rom[base + 0x1C] | (rom[base + 0x1D] << 8);
        const unsigned checksum = rom[base + 0x1E] | (rom[base + 0x1F] << 8);
        if ((complement ^ checksum) != 0xFFFF) {
            continue;
        }
        return std::string(reinterpret_cast<const char*>(rom + base), 21);
    }
    return {};
}

// QuackShot's Rev A cartridge (the common 512 KiB dump) wires its two 256 KiB halves to 000000-0FFFFF (the lower,
// repeated) and 100000-13FFFF (the upper), as its header's ROM end says; the game jumps there at boot. Genesis Plus
// GX maps it so; PicoDrive doesn't and hangs on a black screen, so the player hands it the image as the bus sees it.
std::vector<uint8_t> md_bus_image(const std::vector<uint8_t>& rom) {
    if (rom.size() != 0x80000 || std::memcmp(rom.data() + 0x180, "GM 00004054-01", 14) != 0 || rom[0x18E] != 0xA4 ||
        rom[0x18F] != 0xB3) {
        return {};
    }
    std::vector<uint8_t> bus(0x140000);
    for (size_t at = 0; at < 0x100000; at += 0x40000) {
        std::memcpy(bus.data() + at, rom.data(), 0x40000);
    }
    std::memcpy(bus.data() + 0x100000, rom.data() + 0x40000, 0x40000);
    return bus;
}

// Cores that cannot start without the owner's own BIOS files: what to put where, in words for the owner (the core
// itself only logs it and refuses the game). Empty when nothing is missing. Names are matched as the cores do.
bool has_kickstart(const std::string& system_dir) {
    std::error_code missing;
    for (const auto& file : std::filesystem::directory_iterator(system_dir, missing)) {
        std::string name = file.path().filename().string();
        for (auto& c : name) {
            c = char(std::tolower(static_cast<unsigned char>(c)));
        }
        if (name.rfind("kick", 0) == 0 || name.rfind("amiga-os-", 0) == 0 ||
            name.find("kickstart") != std::string::npos) {
            return true;
        }
    }
    return false;
}

std::string missing_bios(const std::string& system, const std::string& system_dir, const std::string& rom_path) {
    // The Amiga: AROS, the free Kickstart PUAE carries, cannot run floppy games (they bang on the hardware as the
    // real ROM sets it up), so a disk image without a Kickstart of the owner's gets told what to add.
    if (system == "amiga" && !has_kickstart(system_dir)) {
        std::string ext = std::filesystem::path(rom_path).extension().string();
        for (auto& c : ext) {
            c = char(std::tolower(static_cast<unsigned char>(c)));
        }
        if (ext == ".adf" || ext == ".adz" || ext == ".dms" || ext == ".ipf" || ext == ".zip") {
            return "Amiga games need a Kickstart ROM (kick34005.A500) in the BIOS folder";
        }
    }

    struct Need {
        const char* system;
        const char* title;
        std::vector<std::vector<const char*>> files; // each entry: names, any one of which will do
        const char* detail;
    };

    static const Need needs[] = {
        {"coleco", "ColecoVision", {{"colecovision.rom", "coleco.rom", "os7.u2"}}, ""},
        {"intellivision", "Intellivision", {{"exec.bin"}, {"grom.bin"}}, ""},
        // YabaSanshiro's own replacement BIOS is for debugging only, and the core refuses a game without a real one.
        {"saturn", "Saturn", {{"saturn_bios.bin", "sega_101.bin", "mpr-17933.bin"}}, ""},
    };
    for (const Need& need : needs) {
        if (system != need.system) {
            continue;
        }
        std::string absent;
        for (const auto& names : need.files) {
            bool found = false;
            for (const char* name : names) {
                for (const char* sub : {"", "/gearcoleco"}) {
                    std::error_code ignored;
                    if (std::filesystem::is_regular_file(system_dir + sub + "/" + name, ignored)) {
                        found = true;
                    }
                }
            }
            if (!found) {
                absent += (absent.empty() ? "" : ", ") + std::string(names[0]);
            }
        }
        if (!absent.empty()) {
            return std::string(need.title) + " needs " + absent + " in the BIOS folder";
        }
    }
    return {};
}

} // namespace

class LibretroCore final : public Core {
public:
    ~LibretroCore() override { close(); }

    bool open(const std::string& library, const std::string& archive_path, const std::string& system,
              const std::string& system_dir, const std::string& save_dir, const std::vector<uint8_t>& battery,
              std::string& error) {
        if (g_active) {
            error = "A libretro core is already running in this process";
            return false;
        }
        // A zipped or 7z game: these cores read only the game itself (handed a zip, snes9x ran its bytes as a
        // corrupt cartridge, a black screen), so the player unpacks it under its data folder first. VICE opens a
        // C64 zip itself (play_options.unpacked_disks); the saves stay named by the archive (the session's path).
        std::string rom_path = archive_path;
        const std::string archive_extension = lower_extension(archive_path);
        if ((archive_extension == ".zip" || archive_extension == ".7z") && system != "c64" && system != "scummvm" &&
            system != "amiga" && system != "dos" && system != "arcade" && system != "flash" && system != "easyrpg" &&
            system != "mkxpz") {
            // VICE, PUAE, DOSBox Pure, MAME, Ruffle, EasyRPG and mkxp-z open their own archives.
            // Each system's game files, as runtime/play_options.py's SYSTEMS and FOLDER_EXTENSIONS name them, the
            // file a core is given first (a disc's .m3u or .cue before its tracks).
            static const std::map<std::string, std::vector<std::string>> games = {
                {"nes", {".nes", ".fds", ".unf", ".unif"}},
                {"snes", {".sfc", ".smc"}},
                {"md", {".md", ".gen", ".smd", ".32x", ".bin"}},
                {"sms", {".sms", ".gg"}},
                {"gg", {".gg", ".sms"}},
                {"sg", {".sg", ".sc"}},
                {"segacd", {".m3u", ".cue", ".chd", ".iso"}},
                {"pico", {".md", ".bin", ".gen", ".smd"}},
                {"coleco", {".col", ".cv", ".rom", ".bin"}},
                {"intellivision", {".int", ".rom", ".bin"}},
                {"msx", {".mx1", ".mx2", ".rom", ".dsk", ".cas"}},
                {"cpc", {".m3u", ".dsk", ".cdt", ".sna", ".cpr"}},
                {"pce", {".pce"}},
                {"pcecd", {".m3u", ".cue", ".ccd", ".chd", ".toc"}},
                {"atari", {".a26", ".bin"}},
                {"atari7800", {".a78", ".bin"}},
                {"atari5200", {".a52", ".bin"}},
                {"lynx", {".lnx"}},
                {"wonderswan", {".ws", ".wsc", ".pc2"}},
                {"ngp", {".ngp", ".ngc", ".ngpc", ".npc"}},
                {"vb", {".vb", ".vboy", ".bin"}},
                {"pico8", {".p8", ".png"}},
                {"psx", {".m3u", ".cue", ".chd", ".pbp"}},
                {"n64", {".z64", ".n64", ".v64"}},
                {"zx", {".tzx", ".tap", ".z80", ".sna", ".szx", ".dsk", ".trd", ".scl"}},
                {"zxnext", {".nex"}},
                {"psp", {".iso", ".cso", ".pbp", ".chd"}},
                {"dc", {".m3u", ".gdi", ".cdi", ".chd", ".cue"}},
                {"saturn", {".m3u", ".cue", ".ccd", ".mds", ".chd", ".iso"}},
                {"gw", {".mgw"}}};
            const auto found = games.find(system);
            if (found == games.end()) {
                error = "This system's games cannot be played from an archive";
                return false;
            }
            rom_path = unpack_game(archive_path, found->second, save_dir + "/cache/unpacked", error);
            if (rom_path.empty()) {
                return false;
            }
            std::fprintf(stderr, "rgds-play: unpacked %s\n", rom_path.c_str());
        }
        lib_ = dlopen(library.c_str(), RTLD_NOW | RTLD_LOCAL);
        if (!lib_) {
            error = std::string("The core could not be loaded: ") + dlerror();
            return false;
        }
#define SYM(name)                                                                                                      \
    if (!(name##_ = reinterpret_cast<decltype(name##_)>(dlsym(lib_, #name)))) {                                        \
        error = "The core lacks " #name;                                                                               \
        close();                                                                                                       \
        return false;                                                                                                  \
    }
        SYM(retro_init)
        SYM(retro_deinit)
        SYM(retro_api_version)
        SYM(retro_get_system_info)
        SYM(retro_get_system_av_info)
        SYM(retro_set_environment)
        SYM(retro_set_video_refresh)
        SYM(retro_set_audio_sample)
        SYM(retro_set_audio_sample_batch)
        SYM(retro_set_input_poll)
        SYM(retro_set_input_state)
        SYM(retro_set_controller_port_device)
        SYM(retro_reset)
        SYM(retro_run)
        SYM(retro_serialize_size)
        SYM(retro_serialize)
        SYM(retro_unserialize)
        SYM(retro_load_game)
        SYM(retro_unload_game)
        SYM(retro_get_memory_data)
        SYM(retro_get_memory_size)
#undef SYM
        // Optional: snes9x's record of each scanline's Mode 7 state and its PPU
        // (the palette is 70 bytes in), exported by our build (libretro-snes9x
        // 0001-export-mode7-line-data.patch) and by the libretro buildbot's macOS one.
        mode7_lines_ = reinterpret_cast<const int16_t*>(dlsym(lib_, "LineMatrixData"));
        mode7_ppu_ = reinterpret_cast<const uint8_t*>(dlsym(lib_, "PPU"));
        // PicoDrive's machine (pico/pico_int.h: struct Pico starts with the VDP's registers, struct PicoMem is
        // the 68000's RAM, video RAM, the Z80's RAM, the ports, the colours and the vertical scroll), which its
        // libretro builds export.
        md_pico_ = reinterpret_cast<const uint8_t*>(dlsym(lib_, "Pico"));
        md_mem_ = reinterpret_cast<const uint8_t*>(dlsym(lib_, "PicoMem"));
        // Fuse's read map (os/buildroot/package/libretro-fuse/0001-export-memory-map.patch): its memory as the Z80
        // sees it, the 128K's banks paged in.
        zx_pages_ = reinterpret_cast<const uint8_t*>(dlsym(lib_, "memory_map_read"));
        zx_tape_playing_ = reinterpret_cast<int (*)()>(dlsym(lib_, "tape_is_playing"));
        zx_tape_loading_ = reinterpret_cast<int (*)()>(dlsym(lib_, "loader_tape_loading"));
        zx_cpu_ = reinterpret_cast<const uint8_t*>(dlsym(lib_, "z80"));
        overlay_visible_ = reinterpret_cast<bool (*)()>(dlsym(lib_, "retro_rgds_overlay_visible"));
        // The touch screen's keypad (libretro-gearcoleco and libretro-freeintv 0001) and the Pico's pen and storyware
        // page (libretro-picodrive 0001).
        keypad_ = reinterpret_cast<void (*)(unsigned, unsigned)>(dlsym(lib_, "retro_rgds_keypad"));
        pico_pen_ = reinterpret_cast<void (*)(int, int, int, int)>(dlsym(lib_, "retro_rgds_pico_pen"));
        pico_page_ = reinterpret_cast<int (*)()>(dlsym(lib_, "retro_rgds_pico_page"));
        pico_set_page_ = reinterpret_cast<void (*)(int)>(dlsym(lib_, "retro_rgds_pico_set_page"));
        // The Amstrad CPC's autorun (libretro-cap32 0001): whether it is still typing the game's command, which no
        // state holds, and the command to drop when a state is loaded over a game that has only just started.
        cpc_loading_ = reinterpret_cast<bool (*)()>(dlsym(lib_, "retro_rgds_loading"));
        cpc_cancel_autorun_ = reinterpret_cast<void (*)()>(dlsym(lib_, "retro_rgds_cancel_autorun"));
        // The Dreamcast VMU's screen (libretro-flycast 0001).
        vmu_ = reinterpret_cast<unsigned long long (*)(unsigned, unsigned char*)>(dlsym(lib_, "retro_rgds_vmu"));
        flush_saves_ = reinterpret_cast<void (*)()>(dlsym(lib_, "retro_rgds_flush_saves"));
        // Flash's pointer, drawn by the player over the picture (ruffle_libretro's retro_rgds_pointer).
        pointer_ = reinterpret_cast<bool (*)(int*, int*)>(dlsym(lib_, "retro_rgds_pointer"));
        // Optional: a core without cheats just lists none.
        retro_cheat_reset_ = reinterpret_cast<decltype(retro_cheat_reset_)>(dlsym(lib_, "retro_cheat_reset"));
        retro_cheat_set_ = reinterpret_cast<decltype(retro_cheat_set_)>(dlsym(lib_, "retro_cheat_set"));
        if (retro_api_version_() != RETRO_API_VERSION) {
            error = "The core speaks another libretro API version";
            close();
            return false;
        }
        system_ = system;
        system_dir_ = system_dir;
        fbneo_ = system == "arcade" && std::filesystem::path(library).filename().string().rfind("fbneo", 0) == 0;
        save_dir_ = save_dir;
        if (system == "zxnext") {
            // Keep esxDOS writes apart from read-only data beside the executable, even for packed games.
            const auto stem = std::filesystem::path(archive_path).stem().string();
            if (stem.empty() || stem == "." || stem == "..") {
                error = "Invalid Next game name";
                return false;
            }
            save_dir_ += "/saves/zxnext/" + stem;
            std::error_code failed;
            std::filesystem::create_directories(save_dir_, failed);
            if (failed) {
                error = "Cannot create the Next save folder";
                return false;
            }
        }
        if (system == "scummvm") {
            // ScummVM names a save by the kind of game ("monkey.s00", for the demo and the whole game alike, and
            // SKY-VM.000 whatever the folder): each game's saves in a folder of its own, named as the game's.
            save_dir_ += "/saves/scummvm/" + std::filesystem::path(rom_path).parent_path().filename().string();
            std::error_code failed;
            std::filesystem::create_directories(save_dir_, failed);
        }
        if (system == "easyrpg") {
            // Every RPG Maker game names its saves Save01.lsd to Save15.lsd: each game's in a folder of its own, named
            // as the game's folder (or a zipped game's file). The core writes them there (libretro-easyrpg 0001).
            const std::filesystem::path rom(rom_path);
            const bool database = lower_extension(rom_path) == ".ldb";
            save_dir_ += "/saves/easyrpg/" + (database ? rom.parent_path().filename().string() : rom.stem().string());
            std::error_code failed;
            std::filesystem::create_directories(save_dir_, failed);
            // The saves a game came with (copied from a computer or another handheld, Save01.lsd ... beside its
            // database): brought into its save folder once, while that folder has none of its own yet.
            if (database) {
                bool any_here = false;
                for (const auto& entry : std::filesystem::directory_iterator(save_dir_, failed)) {
                    if (lower_extension(entry.path().string()) == ".lsd") {
                        any_here = true;
                        break;
                    }
                }
                failed.clear();
                if (!any_here) {
                    for (const auto& entry : std::filesystem::directory_iterator(rom.parent_path(), failed)) {
                        const std::string name = entry.path().filename().string();
                        // SaveNN.lsd, and Save.lgs (Maniac Patch's shared save)
                        const std::string kind = lower_extension(name);
                        if ((kind != ".lsd" && kind != ".lgs") || !entry.is_regular_file(failed)) {
                            continue;
                        }
                        std::error_code copy_failed;
                        std::filesystem::copy_file(entry.path(), save_dir_ + "/" + name, copy_failed);
                    }
                }
            }
        }
        if (system == "flash") {
            // Ruffle keeps a Flash game's own saves (SharedObjects, .sol) in a folder named as the game, under here.
            save_dir_ += "/saves/flash";
            std::error_code failed;
            std::filesystem::create_directories(save_dir_, failed);
        }
        if (system == "dos") {
            // DOSBox Pure keeps what a game writes to its drive (its saves, its setup) as "<game>.pure.zip" in the
            // save folder: all of them in a folder of their own.
            save_dir_ += "/saves/dos";
            std::error_code failed;
            std::filesystem::create_directories(save_dir_, failed);
        }
        rom_path_ = rom_path;
        game_file_ = archive_path;
        zx_tape_game_ = system == "zx" && (lower_extension(rom_path) == ".tzx" || lower_extension(rom_path) == ".tap");
        zx_tape_seen_ = zx_past_loader_ = false;
        c64_resumed_ = false;
        dos_game_ = false;
        zx_quiet_frames_ = 0;
        if (system == "n64") {
            // GLideN64 at the N64's own 320 x 240 (a quarter of the drawing and the read-back of 640 x 480; the panel
            // shows it at 2x), on the dynarec and the HLE RSP. The threaded renderer: the emulation on a thread of its
            // own beside GLideN64's drawing took Mario Kart 64's race from ~13 to ~9 ms a frame on the A55s (frames
            // over budget from ~120 to ~15 in 300), for a frame of input lag. No framebuffer emulation: GLideN64 then draws straight into the player's
            // framebuffer, faster on the Mali-G52, and its copy of an emulated framebuffer to the screen made Mesa
            // 25.0's Panfrost crash in pan_preload_emit_pre_frame_dcd a minute into Mario Kart 64 (every run, the same
            // race moment). Homebrew alone gets it: what a game draws with the CPU is not seen without (sblobber64's
            // menu was a plain grey screen). One way only: GLideN64's own picture copied back to RDRAM went over what
            // the CPU had drawn there (its text on black), and cost 1.4 ms a frame.
            uint8_t header[0x40] = {};
            std::ifstream rom(rom_path, std::ios::binary);
            rom.read(reinterpret_cast<char*>(header), sizeof header);
            const bool homebrew = n64_homebrew(header, size_t(rom.gcount()));
            variables_ = {{"mupen64plus-rdp-plugin", "gliden64"},
                          {"mupen64plus-EnableFBEmulation", homebrew ? "True" : "False"},
                          {"mupen64plus-rsp-plugin", "hle"},
                          {"mupen64plus-cpucore", "dynamic_recompiler"},
                          {"mupen64plus-ThreadedRenderer", "True"},
                          {"mupen64plus-aspect", "4:3"},
                          {"mupen64plus-43screensize", "320x240"}};
            if (homebrew) {
                variables_["mupen64plus-EnableCopyColorToRDRAM"] = "Off";
            }
        }
        if (system == "scummvm") {
            // Software drawing (the player's picture path) and a mouse, as Flash and DOS have: the second screen's
            // touch pad moves it as a laptop's does, and a finger on the picture puts the cursor there and holds the
            // left button until it lifts (scumm_mouse). ScummVM's own pointer mode clicked only when the finger lifted,
            // took a held finger for the right button and moved the cursor only under a finger, so nothing could be
            // pointed at from the pad.
            variables_ = {{"scummvm_pointer_device", "mouse"},
                          {"scummvm_mouse_speed", "1.0"},
                          {"scummvm_video_hw_acceleration", "disabled"},
                          // A and B click like the finger's tap and hold, X the game's own menu, Y skips a scene, L a
                          // line of speech, R pauses. Start is ScummVM's menu (saving, loading, quitting).
                          {"scummvm_mapper_a", "RETROKE_LEFT_BUTTON"},
                          {"scummvm_mapper_b", "RETROKE_RIGHT_BUTTON"},
                          {"scummvm_mapper_x", "RETROK_F5"},
                          {"scummvm_mapper_y", "RETROK_ESCAPE"},
                          {"scummvm_mapper_l", "RETROK_PERIOD"},
                          {"scummvm_mapper_r", "RETROK_SPACE"}};
        }
        if (system == "zx") {
            // A Spectrum 48K, a 128K for the tapes that need one, chosen here (zx_tape_needs_128k): Fuse's own choice
            // gives a 128K to any tape with 128 in its name, SpeedLock's loaders reset a 128K given a 48K-and-128K
            // tape like Out Run's, and the game never started. No border (256 x 192, so profiles can name rows),
            // tapes at the machine's own speed (run_frame hurries them) and quietly.
            std::vector<uint8_t> tape;
            if (zx_tape_game_) {
                std::ifstream in(rom_path, std::ios::binary);
                tape.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
            }
            const bool wants_128k = zx_tape_game_ && zx_tape_needs_128k(rom_path, tape);
            variables_ = {
                {"fuse_machine", wants_128k ? "Spectrum 128K" : "Spectrum 48K"},
                {"fuse_auto_machine", "disabled"},
                {"fuse_size_border", "none"},
                {"fuse_fast_load", "disabled"},
                {"fuse_load_sound", "disabled"},
                // The pad is a Kempston joystick plus Start (Enter) and L2 (Space). No digit keys on X, Y, L, R:
                // games read 1-5 and 6-0 as the Sinclair and Cursor joysticks, so a shoulder button sent
                // Out Run's "up" (accelerate). The menus' number keys come from the second screen's keyboard.
                {"fuse_joypad_x", "<none>"},
                {"fuse_joypad_y", "<none>"},
                {"fuse_joypad_l", "<none>"},
                {"fuse_joypad_r", "<none>"},
                {"fuse_joypad_start", "Enter"},
                {"fuse_joypad_l2", "Space"},
                {"fuse_joypad_r2", "<none>"}};
            // Out Run's keyboard scheme (Q accelerate, A brake, O/P steer, M gear) on the pad as well, beside the
            // Kempston joystick: whichever the game's control menu is set to, the pad drives the car. The game
            // reads only the chosen scheme, so the other is harmless.
            std::string name = rom_path;
            for (auto& c : name) {
                c = char(std::tolower(static_cast<unsigned char>(c)));
            }
            if (name.find("out run") != std::string::npos || name.find("outrun") != std::string::npos ||
                name.find("out_run") != std::string::npos) {
                variables_["fuse_joypad_up"] = "q";
                variables_["fuse_joypad_down"] = "a";
                variables_["fuse_joypad_left"] = "o";
                variables_["fuse_joypad_right"] = "p";
                variables_["fuse_joypad_a"] = "q";
                variables_["fuse_joypad_b"] = "m";
            }
        }
        if (system == "c64") {
            variables_ = {{"vice_autoloadwarp", "enabled"}}; // a disk or tape loads at full speed
        }
        // Arcade, FBNeo: every other set. Its vertical games come on their side and are turned here (rotated), so
        // they stand upright and the tall screen can put them over both panels; 32-bit colour; high scores kept
        // where the board's own hiscore.dat (in the BIOS folder's fbneo) knows where a game keeps them.
        if (system == "arcade" && fbneo_) {
            variables_ = {{"fbneo-vertical-mode", "disabled"},
                          {"fbneo-allow-depth-32", "enabled"},
                          {"fbneo-hiscores", "enabled"}};
        }
        // Arcade, mame2003-plus (built with only the two-monitor cabinets): straight into the game, no MAME screens
        // over it. Punch-Out!! draws its two monitors one over the other (256 x 448), a Vs. dual board side by side
        // (512 x 240): play/profiles/arcade puts each on its own panel.
        else if (system == "arcade") {
            variables_ = {
                {"mame2003-plus_skip_disclaimer", "enabled"},    {"mame2003-plus_skip_warnings", "enabled"},
                {"mame2003-plus_display_setup", "disabled"},     {"mame2003-plus_input_interface", "retropad"},
                {"mame2003-plus_core_sys_subfolder", "enabled"}, {"mame2003-plus_core_save_subfolder", "enabled"}};
        }
        // The Amstrad CPC (Caprice32, its own ROMs: no BIOS): a 6128 that types the disk's or tape's RUN itself, tapes at
        // full speed, quietly and with no status bar over the picture. Select keeps no combo of the core's (its menus
        // and its keyboard over the game): the second screen has the CPC's keys. A Plus cartridge (.cpr) needs a
        // 6128+ (the core refuses one otherwise).
        if (system == "cpc") {
            variables_ = {{"cap32_model", lower_extension(rom_path) == ".cpr" ? "6128+" : "6128"},
                          {"cap32_autorun", "enabled"},
                          {"cap32_tape_fastload", "maximum"},
                          {"cap32_combokey", "disabled"},
                          {"cap32_statusbar", "disabled"},
                          {"cap32_scr_crop", "disabled"}, // the whole frame: cpc_present crops it
                          {"cap32_floppy_sound", "disabled"},
                          {"cap32_gfx_colors", "16bit"}};
        }
        // The Amiga: the left stick (and the D-pad) is the joystick, the right one the mouse, with its buttons on L2 and
        // R2 (PUAE's own); Select keeps no keyboard of the core's (the second screen has the Amiga's). Without a
        // Kickstart of the owner's in the BIOS folder, AROS, the free one PUAE carries.
        // The Virtual Boy always draws both eyes, side by side with no gap (384 x 224 each), in its own red on black:
        // picture() is the left eye, other_eye() the right one, which the player puts on the second screen for 3D. The
        // right stick is the controller's right D-pad (Teleroboxer, Red Alarm, Jack Bros.).
        if (system == "vb") {
            variables_ = {{"vb_3dmode", "side-by-side"},
                          {"vb_sidebyside_separation", "0"},
                          {"vb_color_mode", "black & red"},
                          {"vb_anaglyph_preset", "disabled"},
                          {"vb_right_analog_to_digital", "enabled"}};
        }
        // The Atari 5200 (a5200): the owner's 5200.rom when it is in the BIOS folder, else the free Altirra OS the core
        // carries, said quietly instead of a missing-BIOS notice. The stick is analog (the left stick, as the 5200's
        // own); the keypad is the second screen's.
        if (system == "atari5200") {
            std::error_code ignored;
            const bool own = std::filesystem::is_regular_file(system_dir + "/5200.rom", ignored);
            variables_ = {{"a5200_bios", own ? "official" : "internal"}, {"a5200_analog_device", "analog_stick"}};
        }
        // The Lynx (Handy): the core turns the picture itself for the games played with the Lynx held upright (their
        // cartridge header says so), so the player just sees a tall frame. Frames go out at 60 Hz, the panel's rate.
        // The owner's lynxboot.img is used when it is in the BIOS folder, else Handy starts the cartridge itself.
        if (system == "lynx") {
            variables_ = {{"handy_rot", "Auto"}, {"handy_refresh_rate", "60"}};
        }
        // The WonderSwan (Beetle WonderSwan, no BIOS): a game made to be held upright says so in its cartridge's footer
        // (bit 0 of the fourth byte from the end), and the core turns its picture and the pad with it: the D-pad is
        // then the Y pad the game moves with, the face buttons the X pad, A and B on L and R. Select turns nothing
        // (the core's own toggle). Frames at 60 Hz, the panel's rate (the core drops every fifth of the 75).
        if (system == "wonderswan") {
            std::ifstream in(rom_path, std::ios::binary | std::ios::ate);
            const std::streamoff size = in ? std::streamoff(in.tellg()) : 0;
            char flags = 0;
            if (size >= 16) {
                in.seekg(size - 4);
                in.read(&flags, 1);
            }
            variables_ = {{"wswan_rotate_display", (flags & 1) ? "portrait" : "landscape"},
                          {"wswan_rotate_keymap", "auto"},
                          {"wswan_60hz_mode", "enabled"},
                          {"wswan_mono_palette", "wonderswan"},
                          {"wswan_gfx_colors", "16bit"}};
        }
        // The Neo Geo Pocket (Beetle NeoPop, no BIOS: its own start-up): the console set to English, which the games'
        // menus and text follow. A is the pad's B (the lower, left button, as on the Pocket), B its A, Option Start.
        if (system == "ngp") {
            variables_ = {{"ngp_language", "english"}};
        }
        if (system == "amiga") {
            // The borders cropped away as each game draws its screen (a PAL game's 320 x 256), in low resolution
            // until a game draws in high (then twice as wide, its lines doubled by deepen): the game as large as
            // the panel takes it instead of a 720-wide frame with its border, shown at half height.
            variables_ = {{"puae_analogmouse", "right"},
                          {"puae_mapper_select", "---"},
                          {"puae_video_resolution", "auto-lores"},
                          {"puae_crop", "auto"},
                          {"puae_crop_mode", "both"}};
            const bool kickstart = has_kickstart(system_dir);
            if (!kickstart) {
                variables_["puae_kickstart"] = "aros";
            }
        }
        // DOS (DOSBox Pure): the pad as Pure maps it for the game it knows (its keyb2joypad list), else the arrows and
        // Enter, Space, Esc...; the mouse is the second screen's touch pad (move_pad_mouse), counted as motion, never
        // as a place on the screen. No L3 menu or on-screen keyboard over the game: the second screen has the keys
        // and the next disk. Save states without rewind; the start menu still asks which program to run, once.
        if (system == "dos") {
            variables_ = {{"dosbox_pure_mouse_input", "virtual"},
                          {"dosbox_pure_on_screen_keyboard", "false"},
                          {"dosbox_pure_savestate", "on"},
                          {"dosbox_pure_auto_mapping", "true"},
                          {"dosbox_pure_cycles", "auto"}};
        }
        // The PSP's own 480 x 272 on the JIT: every extra pixel is drawing and read-back the A55s and the Mali-G52 lack.
        // Two frames queued for the GPU, so the emulation and the GL calls run side by side. A frame left undrawn when
        // the game falls behind, so its speed and sound hold: OutRun 2006's races draw 24-42 fps at full speed on the
        // RG DS, and only a game too heavy for 60 gives anything up.
        if (system == "psp") {
            variables_ = {{"ppsspp_internal_resolution", "480x272"},
                          {"ppsspp_cpu_core", "JIT"},
                          {"ppsspp_inflight_frames", "Up to 2"},
                          {"ppsspp_frameskip", "1"},
                          {"ppsspp_auto_frameskip", "enabled"}};
        }
        // The Dreamcast at its own 640 x 480 (the RG DS panel's size, so a dot is a pixel; the Plus scales it), the
        // SH4 on its own thread beside the drawing, a frame left undrawn only when the SH4 falls behind. Per-strip
        // sorting of the translucent polygons: per-pixel needs more than the Mali-G52's GLES 3.1, and per-triangle
        // draws twice as many (~750 a frame in Crazy Taxi's drive, each a fixed cost on Panfrost): per-strip took that
        // drive from ~52 to ~57 game frames a second (2026-11-23). No anisotropic filtering (nothing to gain on PSP
        // either) and no full framebuffer emulation (slower, and N64's framebuffer copies crashed Panfrost). The
        // triggers are the handheld's buttons. The VMU's screen goes to the second screen, not over the game; one VMU
        // per game, so a game's saves stay its own. Flycast's libretro options are named "reicast_..." (its
        // CORE_OPTION_NAME, kept for old configs): with "flycast_..." keys none of these reached the core before
        // 2026-11-23, and it ran on its own defaults (no frameskip, analogue triggers, shared VMUs).
        if (system == "dc") {
            variables_ = {{"reicast_internal_resolution", "640x480"},
                          {"reicast_threaded_rendering", "enabled"},
                          {"reicast_auto_skip_frame", "some"},
                          {"reicast_alpha_sorting", "per-strip (fast, least accurate)"},
                          {"reicast_anisotropic_filtering", "off"},
                          {"reicast_emulate_framebuffer", "disabled"},
                          {"reicast_texupscale", "1"},
                          {"reicast_gdrom_fast_loading", "enabled"},
                          {"reicast_digital_triggers", "enabled"},
                          {"reicast_per_content_vmus", "VMU A1"},
                          {"reicast_vmu1_screen_display", "disabled"},
                          {"reicast_vmu2_screen_display", "disabled"},
                          {"reicast_vmu3_screen_display", "disabled"},
                          {"reicast_vmu4_screen_display", "disabled"},
                          {"reicast_show_vmu_screen_settings", "disabled"},
                          {"reicast_lightgun1_crosshair", "disabled"}};
        }
        // The Saturn (YabaSanshiro) in its own resolution on the ARM64 SH-2 recompiler, a frame left undrawn when the
        // game falls behind. The 4 MB RAM cartridge is always in: the fighting games that need it find it, the others
        // ignore it. The rotating backgrounds are drawn by the core's own thread, not a compute shader (GLES 3.1).
        if (system == "saturn") {
            variables_ = {{"yabasanshiro_sh2coretype", "dynarec"},
                          {"yabasanshiro_frameskip", "enabled"},
                          {"yabasanshiro_force_hle_bios", "disabled"},
                          {"yabasanshiro_addon_cart", "4M_extended_ram"},
                          {"yabasanshiro_resolution_mode", "original"},
                          {"yabasanshiro_rbg_resolution_mode", "original"},
                          {"yabasanshiro_rbg_use_compute_shader", "disabled"},
                          {"yabasanshiro_polygon_mode", "perspective_correction"}};
        }
        // RGDS_PLAY_CORE_OPTIONS="key=value;key=value": options over the player's own, for trying a core's settings.
        if (const char* extra = std::getenv("RGDS_PLAY_CORE_OPTIONS")) {
            std::string list = extra;
            for (size_t at = 0; at < list.size();) {
                size_t end = list.find(';', at);
                if (end == std::string::npos) {
                    end = list.size();
                }
                const std::string item = list.substr(at, end - at);
                const size_t eq = item.find('=');
                if (eq != std::string::npos) {
                    variables_[item.substr(0, eq)] = item.substr(eq + 1);
                    std::fprintf(stderr, "play: core option %s\n", item.c_str());
                }
                at = end + 1;
            }
        }
        if (system == "nes") {
            // A known picture: eight rows of overscan off the top and the bottom (256 x 224), so profiles can name
            // rows; no crosshair over a touch-aimed Zapper.
            variables_ = {{"fceumm_overscan_v_top", "8"},
                          {"fceumm_overscan_v_bottom", "8"},
                          {"fceumm_overscan_h_left", "0"},
                          {"fceumm_overscan_h_right", "0"},
                          {"fceumm_show_crosshair", "disabled"}};
        }
        if (system == "ps2") {
            // The native-only Play! build sizes its framebuffer for 1x, even with developer overrides.
            variables_["play_res_multi"] = "1x";
        }
        g_active = this;
        retro_set_environment_(environment_cb);
        retro_init_();
        inited_ = true;
        retro_set_video_refresh_(video_cb);
        retro_set_audio_sample_(audio_sample_cb);
        retro_set_audio_sample_batch_(audio_batch_cb);
        retro_set_input_poll_(input_poll_cb);
        retro_set_input_state_(input_state_cb);

        retro_system_info info{};
        retro_get_system_info_(&info);
        name_ = info.library_name ? info.library_name : "libretro";
        retro_game_info game{};
        game.path = rom_path_.c_str();
        if (system_ == "md") {
            std::ifstream in(rom_path_, std::ios::binary);
            const std::vector<uint8_t> file{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
            bus_ = md_bus_image(file);
            if (!bus_.empty() && info.need_fullpath) {
                // The core reads the game from a file: a copy with the bus's layout, removed on close.
                const char* tmp = std::getenv("TMPDIR");
                bus_path_ = std::string(tmp && *tmp ? tmp : "/tmp") + "/rgds-play-" + std::to_string(getpid()) + ".md";
                std::ofstream out(bus_path_, std::ios::binary);
                out.write(reinterpret_cast<const char*>(bus_.data()), std::streamsize(bus_.size()));
                out.close();
                if (out) {
                    game.path = bus_path_.c_str();
                }
            } else if (!bus_.empty()) {
                game.data = bus_.data();
                game.size = bus_.size();
            }
            if (!bus_.empty()) {
                rom_ = file; // the cartridge's own bytes name the game (identify)
            }
        }
        if (!info.need_fullpath && bus_.empty()) {
            std::ifstream in(rom_path_, std::ios::binary);
            rom_.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
            if (rom_.empty()) {
                error = "The ROM could not be read";
                close();
                return false;
            }
            game.data = rom_.data();
            game.size = rom_.size();
        }
        if (const std::string need = missing_bios(system_, system_dir_, rom_path_); !need.empty()) {
            error = need;
            close();
            return false;
        }
        if (!retro_load_game_(&game)) {
            error = hw_refused_ ? "This system needs a GPU context the core can use" : "The core refused the game";
            close();
            return false;
        }
        loaded_ = true;
        retro_system_av_info av{};
        retro_get_system_av_info_(&av);
        apply_av(av);
        retro_set_controller_port_device_(0, joypad_);
        // Flycast plugs the expansion slots (the VMU in A1) only once every port has a device, as RetroArch sets
        // them all; with port A alone the game finds no VMU and saves nothing.
        if (system_ == "dc") {
            for (unsigned port = 1; port < 4; ++port) {
                retro_set_controller_port_device_(port, RETRO_DEVICE_NONE);
            }
        }
        identify();
        restore_battery(battery);
        battery_seen_ = battery_hash();
        return true;
    }

    const char* system() const override { return system_.c_str(); }

    // The cartridge's CRC-32 (without a dumper's header): "CRC_3FE272FB", the same for every name a file is given.
    std::string game_code() const override { return code_; }

    std::vector<std::string> other_codes() const override {
        std::vector<std::string> codes;
        if (system_ != "scummvm") {
            return codes;
        }
        std::error_code error;
        for (const auto& file :
             std::filesystem::directory_iterator(std::filesystem::path(rom_path_).parent_path(), error)) {
            codes.push_back(title_code(file.path().filename().string()));
        }
        return codes;
    }

    bool finished() const override { return finished_; }

    bool menu_over_game() const override { return overlay_visible_ && overlay_visible_(); }

    bool set_keypad(unsigned mask) override {
        if (!keypad_) {
            return false;
        }
        keypad_(0, mask);
        return true;
    }

    uint64_t vmu_screen(uint8_t* dots) const override { return vmu_ ? vmu_(0, dots) : 0; }

    bool pointer(int& x, int& y) override { return pointer_ && loaded_ && pointer_(&x, &y); }

    bool flush_saves() override {
        if (!flush_saves_ || !loaded_) {
            return false;
        }
        flush_saves_();
        return true;
    }

    bool set_pico_pen(int x, int y, bool down, bool storyware) override {
        if (system_ != "pico" || !pico_pen_) {
            return false;
        }
        pico_pen_(x, y, down ? 1 : 0, storyware ? 1 : 0);
        return true;
    }

    int pico_page() const override { return system_ == "pico" && pico_page_ ? pico_page_() : -1; }

    void set_pico_page(int page) override {
        if (system_ == "pico" && pico_set_page_) {
            pico_set_page_(page);
        }
    }

    std::string game_file() const override { return game_file_; }

    std::string content_path() const override { return rom_path_; }

    // RetroAchievements reads memory as RetroArch hands it over: the core's memory maps where it gives them, else
    // its system and save RAM, laid out by rcheevos for the console.
    uint32_t achievement_memory(uint32_t console, uint32_t address, uint8_t* buffer, uint32_t size) override {
        if (!loaded_) {
            return 0;
        }
        if (!ra_ready_ || ra_console_ != console) {
            if (ra_ready_) {
                rc_libretro_memory_destroy(&ra_regions_);
            }
            retro_memory_map map{maps_.data(), unsigned(maps_.size())};
            ra_ready_ = rc_libretro_memory_init(&ra_regions_, maps_.empty() ? nullptr : &map, ra_core_memory, console);
            ra_console_ = console;
            std::fprintf(stderr, "rgds-play: RetroAchievements memory: %u regions, %zu bytes%s\n", ra_regions_.count,
                         ra_regions_.total_size, ra_ready_ ? "" : " (none usable)");
        }
        return ra_ready_ ? rc_libretro_memory_read(&ra_regions_, address, buffer, size) : 0;
    }

    bool set_panel_buttons(uint32_t retro_mask) override {
        panel_ = retro_mask;
        return true;
    }

    bool read_rom(uint32_t offset, uint32_t size, std::vector<uint8_t>& out) override {
        std::ifstream in(rom_path_, std::ios::binary);
        uint8_t head[4] = {};
        if (!in.read(reinterpret_cast<char*>(head), 4)) {
            return false;
        }
        // An N64 dump's order shows in its first word (80 37 12 40 as the cartridge has it): a whole word or
        // halfword is read, then put right.
        const int swap = system_ != "n64" ? 0 : head[0] == 0x40 ? 4 : head[0] == 0x37 ? 2 : 0;
        const uint32_t start = swap ? offset & ~3u : offset, skip = offset - start;
        std::vector<uint8_t> bytes(size_t(size) + skip + 4);
        in.seekg(start);
        in.read(reinterpret_cast<char*>(bytes.data()), std::streamsize(bytes.size()));
        bytes.resize(size_t(in.gcount()));
        if (swap) {
            for (size_t i = 0; i + size_t(swap) <= bytes.size(); i += size_t(swap)) {
                std::reverse(bytes.begin() + std::ptrdiff_t(i), bytes.begin() + std::ptrdiff_t(i) + swap);
            }
        }
        if (bytes.size() <= skip) {
            return false;
        }
        out.assign(bytes.begin() + skip, bytes.begin() + std::min<size_t>(bytes.size(), skip + size_t(size)));
        return true;
    }

    // The cartridge's own name where it has one (SNES), else the file's name: LEGEND_OF_ZELDA.
    std::string header_title() const override { return title_; }

    double frame_rate() const override { return fps_ > 1.0 ? fps_ : 60.0; }

    void run_frame(uint32_t buttons) override {
        buttons_ = buttons;
        if (mouse_) {
            move_mouse();
        }
        // The touch pad's motion since the last frame, told once.
        pad_dx_ = int16_t(std::clamp(pad_pending_x_, -32767, 32767)),
        pad_dy_ = int16_t(std::clamp(pad_pending_y_, -32767, 32767));
        pad_pending_x_ = pad_pending_y_ = 0;
        if (system_ == "scummvm") {
            scumm_mouse();
        }
        trigger_now_ = trigger_frames_ > 0 || aim_down_;
        if (trigger_frames_ > 0) {
            --trigger_frames_;
        }
        rumble_ = 0;
        if (hw_.context_type != RETRO_HW_CONTEXT_NONE) {
            // A GPU-drawing core runs only with its context current; its first frame makes the context and the
            // framebuffer and tells the core (context_reset), as RetroArch does after loading.
            if (!loaded_ || gpu_failed_ || !g_gl || !g_gl->begin(hw_major_, hw_minor_)) {
                return;
            }
            if (!fbo_ && !make_framebuffer()) {
                g_gl->end();
                gpu_failed_ = true; // stays black instead of retrying every frame
                return;
            }
            aim_framebuffer();
            const auto run_start = profile_clock::now();
            profile_.start(run_start);
            retro_run_();
            profile_.add(0, run_start);
            // The auto-load: mupen64plus takes a state only once its emulation has started, inside the first
            // retro_run, so after it (a few tries, then given up).
            if (!pending_state_.empty()) {
                // ARMSX2 has no machine to load into for its first frames, and then a refused state is refused for good.
                const bool waits = system_ == "ps2" && !retro_serialize_size_() && frames_ < 1800;
                // The disc first: closing the tray resets the drive, which the state then puts back as it was.
                if (pending_disk_ >= 0 && pending_disk_ != disk_index()) {
                    set_disk(pending_disk_);
                }
                pending_disk_ = -1;
                if (waits) {
                } else if (retro_unserialize_(pending_state_.data(), pending_state_.size())) {
                    std::fprintf(stderr, "play: state loaded at frame %llu\n", (unsigned long long)frames_ + 1);
                    pending_state_.clear();
                } else if (frames_ >= 10) {
                    std::fputs("play: the saved state could not be loaded\n", stderr);
                    pending_state_.clear();
                }
            }
            g_gl->end();
        } else {
            retro_run_();
            // DOSBox Pure's resume point, once DOSBox says a program of the game runs (its start menu's choice or the
            // game's own auto start): the whole machine comes back, the game where it was left.
            if (system_ == "dos" && !pending_state_.empty()) {
                if (dos_game_) {
                    if (retro_unserialize_(pending_state_.data(), pending_state_.size())) {
                        std::fprintf(stderr, "play: state loaded at frame %llu, the DOS game running\n",
                                     (unsigned long long)frames_ + 1);
                    } else {
                        std::fputs("play: the saved state could not be loaded\n", stderr);
                    }
                    pending_state_.clear();
                }
            } else if (!pending_state_.empty()) {
                // VICE takes a state only once it has run: one given before its first frame is lost, and with it
                // the autostart, leaving BASIC's READY.
                if (retro_unserialize_(pending_state_.data(), pending_state_.size())) {
                    c64_resumed_ = true;
                    if (pending_disk_ >= 0 && pending_disk_ != disk_index()) {
                        set_disk(pending_disk_);
                    }
                } else {
                    std::fputs("play: the saved state could not be loaded\n", stderr);
                }
                pending_state_.clear();
            }
            // A Spectrum tape runs through at the machine's own speed (Fuse's fast load breaks SpeedLock's
            // loaders): while it loads, more of the machine's frames per frame shown, heard as silence. A game that
            // loads its stages (Out Run) leaves the tape playing while it runs, so loading is a loader reading the
            // tape (our Fuse's loader_tape_loading), or, in a Fuse without it, the tape playing with interrupts off.
            if (zx_tape_loading()) {
                const size_t heard = audio_.size();
                for (int i = 0; i < zx_tape_frames && zx_tape_loading(); ++i) {
                    retro_run_();
                }
                audio_.resize(heard);
                zx_tape_seen_ = true, zx_quiet_frames_ = 0;
            } else if (zx_tape_seen_ && ++zx_quiet_frames_ >= zx_settled_frames) {
                zx_past_loader_ = true;
            }
        }
        if (++frames_ % 60 == 0) {
            const uint64_t h = battery_hash();
            if (h != battery_seen_) {
                battery_seen_ = h;
                ++battery_revision_;
            }
        }
    }

    void set_fast_forward(bool on) override { fast_forward_ = on; }

    void set_sticks(int16_t lx, int16_t ly, int16_t rx, int16_t ry) override { sticks_ = {lx, ly, rx, ry}; }

    Picture picture() const override {
        if (stereo()) {
            return {frame_.data(), fw_ / 2, fh_, fw_}; // the left eye
        }
        return {frame_.data(), fw_, fh_, fw_};
    }

    Picture other_eye() const override {
        if (!stereo()) {
            return {};
        }
        return {frame_.data() + fw_ / 2, fw_ / 2, fh_, fw_};
    }

    bool read_back_latest() override {
        if (!drew_target_ || fw_ <= 0 || fh_ <= 0) {
            return false; // picture() already holds the pixels
        }
        const unsigned w = unsigned(fw_), h = unsigned(fh_);
        return on_gpu([&] {
            read_back(w, h);
            return true;
        });
    }

    void set_gl_target(unsigned texture, int w, int h) override {
        target_ = texture;
        target_w_ = w;
        target_h_ = h;
        retarget_ = true; // a new texture can carry the old one's name
    }

    bool drew_gl_target() const override { return drew_target_; }

    uint64_t pictures() const override { return pictures_; }

    bool md_video(MdVideo& out) const override {
        // Trusted only while the core's work RAM is where that layout says it is.
        if (system_ != "md" || !md_pico_ || !md_mem_ || !loaded_ ||
            retro_get_memory_data_(RETRO_MEMORY_SYSTEM_RAM) != md_mem_) {
            return false;
        }
        out.vram = reinterpret_cast<const uint16_t*>(md_mem_ + 0x10000);
        out.cram = reinterpret_cast<const uint16_t*>(md_mem_ + 0x22010);
        out.vsram = reinterpret_cast<const uint16_t*>(md_mem_ + 0x22100);
        out.reg = md_pico_;
        return true;
    }

    bool mode7(Mode7& out) const override {
        if (system_ != "snes" || !mode7_lines_ || !mode7_ppu_ || memory_size(RETRO_MEMORY_VIDEO_RAM) < 0x10000) {
            return false;
        }
        out.lines = mode7_lines_;
        out.palette = reinterpret_cast<const uint16_t*>(mode7_ppu_ + 70);
        out.vram = static_cast<const uint8_t*>(memory(RETRO_MEMORY_VIDEO_RAM));
        // snes9x leaves the overscan out of a 224-line picture: its first row is scanline 8.
        out.first_line = fh_ == 224 ? 8 : 0;
        // OBJSEL's parts 2122, 2124 and 2126 bytes in (ppu.h), trusted only while
        // the core's decoded sprite table (OBJ[128], 12 bytes each from 582: HPos,
        // VPos) agrees with the table it decoded (OAMData, 2140 in).
        const uint8_t* oam = mode7_ppu_ + 2140;
        bool same = true;
        for (int i = 0; i < 128 && same; ++i) {
            int16_t h;
            uint16_t v;
            std::memcpy(&h, mode7_ppu_ + 582 + 12 * i, 2);
            std::memcpy(&v, mode7_ppu_ + 584 + 12 * i, 2);
            const int x = oam[4 * i] | (((oam[512 + i / 4] >> (2 * (i & 3))) & 1) << 8);
            same = (x & 0x100 ? x - 512 : x) == h && v == oam[4 * i + 1];
        }
        if (same) {
            uint16_t base, second;
            std::memcpy(&base, mode7_ppu_ + 2122, 2);
            std::memcpy(&second, mode7_ppu_ + 2124, 2);
            out.objsel = true;
            out.obj_base = base;
            out.obj_second = base + 0x2000 + second;
            out.obj_sizes = mode7_ppu_[2126] & 7;
        }
        return out.vram != nullptr;
    }

    float rumble() const override { return rumble_; }

    // ARMSX2 asks for 68 MiB, writes a 64-bit length and a compressed archive of 10 to 20, and takes them back without
    // the rest. The buffer's other pages are never touched, so they take no memory, and the card gets the archive only.
    bool save_ps2_state(size_t size, std::vector<uint8_t>& out) {
        if (!pending_state_.empty()) {
            return false; // the resume point is not back yet: a save now would replace it with the disc's start
        }
        const std::unique_ptr<uint8_t, decltype(&std::free)> buffer(static_cast<uint8_t*>(std::calloc(1, size)),
                                                                    &std::free);
        if (!buffer || !retro_serialize_(buffer.get(), size)) {
            return false;
        }
        uint64_t length = 0;
        std::memcpy(&length, buffer.get(), sizeof length);
        if (!length || length > size - sizeof length) {
            return false;
        }
        out.assign(buffer.get(), buffer.get() + sizeof length + length);
        return true;
    }

    // A GPU-drawing core emulates on until the state is taken (mupen64plus does), so its context is current then too.
    bool save_state(std::vector<uint8_t>& out) override {
        return on_gpu([&] {
            const size_t size = retro_serialize_size_();
            if (!size) {
                return false;
            }
            if (system_ == "ps2") {
                return save_ps2_state(size, out);
            }
            out.resize(size);
            if (!retro_serialize_(out.data(), size)) {
                return false;
            }
            // snes9x's libretro side keeps the mouse's place as the sum of every move it was told, outside the
            // state, while the state holds where the SNES last saw it: kept after the state, so a load in a new
            // run can put the sum back (else the core walks the gap 127 counts a poll, the cursor still for seconds).
            if (mouse_) {
                const int16_t sum[2] = {sum_x_, sum_y_};
                out.insert(out.end(), mouse_tag, mouse_tag + 4);
                out.insert(out.end(), reinterpret_cast<const uint8_t*>(sum), reinterpret_cast<const uint8_t*>(sum) + 4);
            }
            // VICE's state doesn't say which disk is in the drive.
            if (disk_count() > 1) {
                const int32_t disk = disk_index();
                out.insert(out.end(), disk_tag, disk_tag + 4);
                out.insert(out.end(), reinterpret_cast<const uint8_t*>(&disk),
                           reinterpret_cast<const uint8_t*>(&disk) + 4);
            }
            return true;
        });
    }

    // retro_cheat_reset, then every code that is on at its own index (cores replace a code by index).
    bool apply_cheats(const std::vector<CheatCode>& codes) override {
        if (!loaded_ || !retro_cheat_reset_ || !retro_cheat_set_) {
            return false;
        }
        retro_cheat_reset_(); // storing codes needs no GL context, so this works before a GPU core's first frame
        for (size_t i = 0; i < codes.size(); ++i) {
            if (codes[i].on) {
                retro_cheat_set_(unsigned(i), true, codes[i].code.c_str());
            }
        }
        return true;
    }

    bool load_state(const std::vector<uint8_t>& given) override {
        if (given.empty()) {
            return false;
        }
        std::vector<uint8_t> in = given;
        int32_t disk = -1;
        if (in.size() > 8 && std::memcmp(in.data() + in.size() - 8, disk_tag, 4) == 0) {
            std::memcpy(&disk, in.data() + in.size() - 4, 4);
            in.resize(in.size() - 8);
        }
        if (in.size() > 8 && std::memcmp(in.data() + in.size() - 8, mouse_tag, 4) == 0) {
            int16_t sum[2];
            std::memcpy(sum, in.data() + in.size() - 4, 4);
            in.resize(in.size() - 8);
            // The next poll moves the sum to where it was when the state was kept (int16 wraps, as the core's).
            sync_x_ = int16_t(sum[0] - sum_x_), sync_y_ = int16_t(sum[1] - sum_y_), syncing_ = true;
        }
        if (loaded_ && hw_.context_type != RETRO_HW_CONTEXT_NONE && !fbo_ && !gpu_failed_) {
            pending_state_ = in; // the auto-load comes before the first frame makes the context
            pending_disk_ = system_ == "saturn" ? disk : -1;
            return true;
        }
        if (loaded_ && system_ == "c64" && !frames_) {
            pending_state_ = in, pending_disk_ = disk;
            return true;
        }
        // DOSBox Pure takes a state only while DOS runs a program of the game's (not its own start menu or prompt):
        // one given at boot, the resume point, was refused every time. It waits for the game to start, as below.
        if (loaded_ && system_ == "dos" && !dos_game_) {
            pending_state_ = in;
            std::fputs("play: the state waits for the DOS game to start\n", stderr);
            return true;
        }
        // A Spectrum tape game: the machine as it is, to come back to if the state turns out to hold BASIC waiting
        // for a command and no game (zx_at_prompt): the tape then loads from its start instead.
        std::vector<uint8_t> before;
        if (loaded_ && zx_tape_game_ && zx_pages_) {
            before.resize(retro_serialize_size_());
            if (before.empty() || !retro_serialize_(before.data(), before.size())) {
                before.clear();
            }
        }
        if (system_ == "saturn" && disk >= 0 && disk != disk_index()) {
            on_gpu([&] { return set_disk(disk), true; }); // before the state, as in run_frame
        }
        const bool ok = on_gpu([&] { return retro_unserialize_(in.data(), in.size()); });
        if (ok && !before.empty() && zx_at_prompt()) {
            std::fputs("play: the state holds BASIC waiting for a command and no game: not loaded\n", stderr);
            retro_unserialize_(before.data(), before.size());
            // Before the first frame (the auto-load) the machine has not typed its LOAD "" yet, and what was kept
            // comes back without it: Fuse's reset opens the tape again, as the first start did.
            if (!frames_) {
                retro_reset_();
            }
            return false;
        }
        if (ok && disk >= 0 && disk != disk_index()) {
            set_disk(disk);
        }
        if (ok) {
            c64_resumed_ = true;
        }
        // A state comes back with the core's own idea of what is plugged in: the gun goes back in.
        if (ok && lightgun_) {
            retro_set_controller_port_device_(1, RETRO_DEVICE_SUBCLASS(RETRO_DEVICE_MOUSE, 0));
        }
        if (ok) {
            zx_past_loader_ = true;
        }
        // The CPC's autorun queued RUN"... when the game loaded: typed into the resumed game, it pressed keys there.
        if (ok && system_ == "cpc" && cpc_cancel_autorun_) {
            cpc_cancel_autorun_();
        }
        return ok;
    }

    bool still_loading() const override {
        // DOSBox Pure keeps no state of its start menu or prompt: the last checkpoint stays until the game runs.
        if (system_ == "dos") {
            return !pending_state_.empty() || !dos_game_;
        }
        if (system_ == "c64") {
            return !pending_state_.empty() || (!c64_resumed_ && frames_ < c64_autostart_frames);
        }
        // The CPC typing its autorun command, which Caprice32's states don't hold (a tape's place they do: 0001).
        if (system_ == "cpc") {
            return cpc_loading_ && cpc_loading_();
        }
        return zx_tape_game_ && (!zx_past_loader_ || zx_tape_loading() || zx_at_prompt());
    }

    // A Spectrum's BASIC waiting for a command line, as after a tape that failed to load or was stopped with BREAK:
    // the ROM's editor has put its error handler (ED-ERROR, 107F) on the machine stack where ERR_SP (5C3D) points,
    // and it is not a program's INPUT (FLAGX, 5C71, bit 5). While a program or LOAD runs the word there is MAIN-4
    // (1303). Nothing to keep or to come back to: a state of it brought every later start to the same prompt.
    bool zx_at_prompt() const {
        if (system_ != "zx" || !zx_pages_) {
            return false;
        }
        auto byte = [&](uint32_t address) -> uint32_t {
            const uint8_t* p = byte_at(address & 0xFFFF);
            return p ? *p : 0;
        };
        const uint32_t sp = byte(0x5C3D) | byte(0x5C3E) << 8;
        return sp >= 0x4000 && (byte(sp) | byte(sp + 1) << 8) == 0x107F && !(byte(0x5C71) & 0x20);
    }

    // Addresses as the system's CPU sees them: an NES's 0000-07FF and its cartridge RAM at 6000, a SNES's work RAM
    // at 7E0000-7FFFFF, a Master System's at C000-DFFF. Little-endian, one byte at a time, so a value may span pages.
    // An N64's are its RDRAM by physical address (profiles write 0F69A4 for 800F69A4: their top bit marks a banked
    // address), big-endian like its CPU. A Mega Drive's are the 68000's work RAM at FF0000-FFFFFF, big-endian too.
    // A Spectrum's are its Z80's 64 KiB, the banks paged in now; a C64's its 64 KiB of RAM (under the ROMs and I/O).
    uint32_t peek(uint32_t address, int size) override {
        if (size < 1 || size > 4) {
            return 0;
        }
        uint32_t value = 0;
        if (system_ == "n64" || system_ == "md" || system_ == "segacd" || system_ == "pico") {
            for (int i = 0; i < size; ++i) {
                const uint8_t* p = byte_at(address + uint32_t(i));
                value = (value << 8) | (p ? *p : 0);
            }
            return value;
        }
        for (int i = size - 1; i >= 0; --i) {
            const uint8_t* p = byte_at(address + uint32_t(i));
            value = (value << 8) | (p ? *p : 0);
        }
        return value;
    }

    void poke8(uint32_t address, int bank, uint8_t value) override {
        (void)bank;
        if (const uint8_t* p = byte_at(address)) {
            *const_cast<uint8_t*>(p) = value;
        }
    }

    // Duck Hunt's Zapper: the second port is a light gun aimed at a pixel of the picture, its trigger held a few
    // frames so the game sees the shot and then looks for the light where it was aimed.
    bool set_lightgun(bool on) override {
        if (!loaded_ || system_ != "nes") {
            return false;
        }
        lightgun_ = on;
        // fceumm's Zapper: a subclass of the mouse on the second port.
        retro_set_controller_port_device_(1, on ? RETRO_DEVICE_SUBCLASS(RETRO_DEVICE_MOUSE, 0) : RETRO_DEVICE_JOYPAD);
        return true;
    }

    // Mario Paint's SNES Mouse: the first port is the mouse, moved by touch (core.hpp).
    bool set_mouse(bool on) override {
        if (!loaded_ || system_ != "snes") {
            return false;
        }
        mouse_ = on;
        retro_set_controller_port_device_(0, on ? RETRO_DEVICE_MOUSE : joypad_);
        return true;
    }

    void set_mouse_cursor(int x, int y) override { cursor_x_ = x, cursor_y_ = y; }

    // DOS's and Flash's mouse from the second screen's touch pad (core.hpp).
    bool move_pad_mouse(int dx, int dy, bool left, bool right) override {
        if (!loaded_ || (system_ != "dos" && system_ != "flash" && system_ != "scummvm" && system_ != "easyrpg")) {
            return false;
        }
        pad_pending_x_ += dx, pad_pending_y_ += dy;
        pad_left_ = left, pad_right_ = right;
        return true;
    }

    int16_t pad_mouse(unsigned id) const {
        switch (id) {
        case RETRO_DEVICE_ID_MOUSE_X:
            return pad_dx_;
        case RETRO_DEVICE_ID_MOUSE_Y:
            return pad_dy_;
        case RETRO_DEVICE_ID_MOUSE_LEFT:
            return (system_ == "scummvm" ? scumm_left_ : pad_left_) ? 1 : 0;
        case RETRO_DEVICE_ID_MOUSE_RIGHT:
            return pad_right_ ? 1 : 0;
        default:
            return 0;
        }
    }

    // ScummVM's mouse: the pad's motion, or a finger on the picture. ScummVM counts the mouse a pixel a count and
    // stops it at the screen's edges, and a game may move the cursor itself, so where it is is known only after it
    // has been pushed into the top left corner: a finger that lands sends it there first (one frame), then to the
    // finger, and the left button is held from the next frame until the finger lifts. While it stays down the cursor
    // follows it from that known place.
    void scumm_mouse() {
        const bool finger = aim_down_ && aim_x_ >= 0 && aim_y_ >= 0;
        const int w = std::max(1, fw_), h = std::max(1, fh_);
        int dx = pad_dx_, dy = pad_dy_;
        if (finger && scumm_phase_ == 0) {
            dx = dy = -0x4000; // into the corner
            scumm_x_ = scumm_y_ = 0;
            scumm_phase_ = 1;
        } else if (finger) {
            const int x = std::clamp(aim_x_, 0, w - 1), y = std::clamp(aim_y_, 0, h - 1);
            dx = x - scumm_x_, dy = y - scumm_y_;
            scumm_x_ = x, scumm_y_ = y;
            scumm_phase_ = scumm_phase_ == 1 ? 2 : 3; // the button from the frame after the cursor got there
        } else {
            scumm_phase_ = 0;
            scumm_x_ = std::clamp(scumm_x_ + dx, 0, w - 1), scumm_y_ = std::clamp(scumm_y_ + dy, 0, h - 1);
        }
        pad_dx_ = int16_t(std::clamp(dx, -32767, 32767)), pad_dy_ = int16_t(std::clamp(dy, -32767, 32767));
        scumm_left_ = pad_left_ || scumm_phase_ == 3;
    }

    // This frame's motion and buttons: toward the finger (or where the D-pad nudged it), the left button held only
    // once the cursor is there, so touching down doesn't draw a line from where the cursor was.
    void move_mouse() {
        const bool known = cursor_x_ >= 0 && cursor_y_ >= 0;
        const int cx = known ? cursor_x_ : guess_x_, cy = known ? cursor_y_ : guess_y_;
        const bool finger = aim_down_ && aim_x_ >= 0 && aim_y_ >= 0;
        if (finger) {
            goal_x_ = aim_x_, goal_y_ = aim_y_;
        }
        const int nudge_x = (buttons_ & Button::Right ? 2 : 0) - (buttons_ & Button::Left ? 2 : 0),
                  nudge_y = (buttons_ & Button::Down ? 2 : 0) - (buttons_ & Button::Up ? 2 : 0);
        if (!finger && (nudge_x || nudge_y)) {
            goal_x_ = cx + nudge_x, goal_y_ = cy + nudge_y;
        }
        if (goal_x_ < 0) {
            goal_x_ = cx, goal_y_ = cy;
        }
        // A known cursor is chased by half the way a frame (a game that moves it more than a pixel a count
        // still settles); an unknown one is counted as moving a pixel a count.
        auto step = [&](int to, int at) {
            const int d = to - at;
            return std::clamp(known && std::abs(d) > 1 ? d / 2 : d, -24, 24);
        };
        mouse_dx_ = int16_t(step(goal_x_, cx));
        mouse_dy_ = int16_t(step(goal_y_, cy));
        if (!known) {
            guess_x_ = std::clamp(guess_x_ + mouse_dx_, 0, std::max(0, fw_ - 1)),
            guess_y_ = std::clamp(guess_y_ + mouse_dy_, 0, std::max(0, fh_ - 1));
        }
        const bool there = std::abs(goal_x_ - cx) <= 2 && std::abs(goal_y_ - cy) <= 2;
        if (!finger) {
            settled_ = false;
        } else if (there) {
            settled_ = true;
        }
        mouse_left_ = (finger && settled_) || (buttons_ & Button::A);
        mouse_right_ = (buttons_ & Button::B) != 0;
    }

    int16_t mouse(unsigned id) {
        switch (id) {
        case RETRO_DEVICE_ID_MOUSE_X: {
            const int16_t d = syncing_ ? sync_x_ : mouse_dx_;
            sum_x_ = int16_t(sum_x_ + d);
            return d;
        }
        case RETRO_DEVICE_ID_MOUSE_Y: {
            const int16_t d = syncing_ ? sync_y_ : mouse_dy_;
            sum_y_ = int16_t(sum_y_ + d);
            syncing_ = false; // the core reads X, then Y
            return d;
        }
        case RETRO_DEVICE_ID_MOUSE_LEFT:
            return mouse_left_ ? 1 : 0;
        case RETRO_DEVICE_ID_MOUSE_RIGHT:
            return mouse_right_ ? 1 : 0;
        default:
            return 0;
        }
    }

    void set_key(unsigned key, bool down) override {
        if (key >= keys_.size() || keys_[key] == down) {
            return;
        }
        keys_[key] = down;
        if (keyboard_event_) {
            keyboard_event_(down, key, 0, 0);
        }
    }

    int disk_count() override { return disk_.get_num_images ? int(disk_.get_num_images()) : 0; }

    int disk_index() override { return disk_.get_image_index ? int(disk_.get_image_index()) : 0; }

    std::vector<std::string> joysticks() const override {
        if (system_ == "c64") {
            return {"Port 1", "Port 2"};
        }
        std::vector<std::string> names;
        for (const auto& j : zx_joysticks_) {
            names.push_back(j.first);
        }
        return names;
    }

    int joystick() const override {
        if (system_ == "c64") {
            const auto it = variables_.find("vice_joyport");
            return it != variables_.end() && it->second == "1" ? 0 : 1; // VICE's own default: port 2
        }
        for (size_t i = 0; i < zx_joysticks_.size(); ++i) {
            if (zx_joysticks_[i].second == joypad_) {
                return int(i);
            }
        }
        return 0;
    }

    void set_joystick(int index) override {
        if (system_ == "c64") {
            // Read at VICE's next frame (GET_VARIABLE_UPDATE). A name forcing a port ("(j1)") keeps it.
            variables_["vice_joyport"] = index == 0 ? "1" : "2";
            variables_updated_ = true;
            return;
        }
        if (index < 0 || index >= int(zx_joysticks_.size())) {
            return;
        }
        joypad_ = zx_joysticks_[size_t(index)].second;
        // Fuse takes the interface at its next frame, without a reset (the pad is a port device, not a peripheral).
        if (loaded_ && !mouse_) {
            retro_set_controller_port_device_(0, joypad_);
        }
    }

    void set_disk(int index) override {
        if (index < 0 || index >= disk_count() || !disk_.set_eject_state || !disk_.set_image_index) {
            return;
        }
        disk_.set_eject_state(true);
        disk_.set_image_index(unsigned(index));
        disk_.set_eject_state(false);
    }

    void set_pointer(int x, int y, bool pressed) override {
        aim_x_ = x;
        aim_y_ = y;
        if (pressed && !aim_down_) {
            trigger_frames_ = 4;
        }
        aim_down_ = pressed;
    }

    size_t audio(int16_t* stereo, size_t max_frames) override {
        const size_t frames = std::min(max_frames, audio_.size() / 2);
        std::memcpy(stereo, audio_.data(), frames * 2 * sizeof(int16_t));
        audio_.erase(audio_.begin(), audio_.begin() + static_cast<std::ptrdiff_t>(frames * 2));
        return frames;
    }

    unsigned audio_rate() const override { return rate_ ? rate_ : 48000; }

    std::vector<uint8_t> battery() const override {
        const auto* sram = static_cast<const uint8_t*>(memory(RETRO_MEMORY_SAVE_RAM));
        const size_t size = memory_size(RETRO_MEMORY_SAVE_RAM);
        return sram && size ? std::vector<uint8_t>(sram, sram + size) : std::vector<uint8_t>{};
    }

    uint64_t battery_revision() const override { return battery_revision_; }

    void restore_battery(const std::vector<uint8_t>& bytes) override {
        auto* sram = static_cast<uint8_t*>(memory(RETRO_MEMORY_SAVE_RAM));
        const size_t size = memory_size(RETRO_MEMORY_SAVE_RAM);
        if (sram && size && !bytes.empty()) {
            std::memcpy(sram, bytes.data(), std::min(size, bytes.size()));
        }
    }

    void set_layers(unsigned) override {}

    std::unique_ptr<Core> shadow() const override { return nullptr; }

public:
    // The core torn down with its context current (close_gpu_core), the library kept until the destructor.
    void close_gpu() {
        if (hw_.context_type == RETRO_HW_CONTEXT_NONE || !loaded_) {
            return;
        }
        const bool current = g_gl && g_gl->begin(hw_major_, hw_minor_);
        if (current && fbo_ && hw_.context_destroy) {
            hw_.context_destroy();
        }
        retro_unload_game_();
        retro_deinit_();
        loaded_ = inited_ = false;
        if (current) {
            if (fbo_) {
                gl_.DeleteFramebuffers(1, &fbo_);
            }
            if (target_fbo_) {
                gl_.DeleteFramebuffers(1, &target_fbo_);
            }
            if (depth_) {
                gl_.DeleteRenderbuffers(1, &depth_);
            }
            if (colour_) {
                gl_.DeleteRenderbuffers(1, &colour_);
            }
            g_gl->end();
        }
        fbo_ = depth_ = colour_ = target_fbo_ = attached_ = direct_ = refused_ = 0;
    }

private:
    void close() {
        if (hw_.context_type != RETRO_HW_CONTEXT_NONE) {
            close_gpu();
        }
        if (ra_ready_) {
            rc_libretro_memory_destroy(&ra_regions_);
        }
        ra_ready_ = false;
        if (loaded_) {
            retro_unload_game_();
        }
        if (inited_) {
            retro_deinit_();
        }
        loaded_ = inited_ = false;
        if (g_active == this) {
            g_active = nullptr;
        }
        if (lib_) {
            dlclose(lib_);
        }
        lib_ = nullptr;
        mode7_lines_ = nullptr;
        mode7_ppu_ = nullptr;
        md_pico_ = md_mem_ = nullptr;
        zx_pages_ = nullptr;
        zx_tape_playing_ = nullptr;
        zx_tape_loading_ = nullptr;
        zx_cpu_ = nullptr;
        cpc_loading_ = nullptr;
        cpc_cancel_autorun_ = nullptr;
        flush_saves_ = nullptr;
        pointer_ = nullptr;
        if (!bus_path_.empty()) {
            std::remove(bus_path_.c_str());
        }
        bus_path_.clear();
        bus_.clear();
    }

    template <class F> bool on_gpu(F&& call) {
        if (!loaded_) {
            return false;
        }
        if (hw_.context_type == RETRO_HW_CONTEXT_NONE) {
            return call();
        }
        if (!fbo_ || gpu_failed_ || !g_gl->begin(hw_major_, hw_minor_)) {
            return false; // no frame drawn yet
        }
        const bool ok = call();
        g_gl->end();
        return ok;
    }

    void* memory(unsigned id) const { return loaded_ ? retro_get_memory_data_(id) : nullptr; }

    // The byte at a CPU address: from the core's memory map (libretro's rules: `select` picks the bits that must
    // match `start`, `disconnect` the bits that are dropped), else from its work RAM where each system keeps it.
    const uint8_t* byte_at(uint32_t address) const {
        if (!loaded_) {
            return nullptr;
        }
        if (system_ == "zx") {
            // Fuse's read map: 32 pages of 2 KiB, each entry (32 bytes) starting with the pointer to its bytes.
            if (!zx_pages_ || address > 0xFFFF) {
                return nullptr;
            }
            const uint8_t* page = *reinterpret_cast<const uint8_t* const*>(zx_pages_ + 32 * (address >> 11));
            return page ? page + (address & 0x7FF) : nullptr;
        }
        if (system_ == "n64") {
            // mupen64plus keeps RDRAM as the CPU's 32-bit words in the host's order: a byte is at its address ^ 3.
            const auto* ram = static_cast<const uint8_t*>(memory(RETRO_MEMORY_SYSTEM_RAM));
            const uint32_t offset = (address & 0x1FFFFFFF) ^ 3;
            return ram && offset < memory_size(RETRO_MEMORY_SYSTEM_RAM) ? ram + offset : nullptr;
        }
        for (const auto& d : maps_) {
            if (!d.ptr || !d.len || (d.flags & RETRO_MEMDESC_CONST) || (d.addrspace && *d.addrspace)) {
                continue;
            }
            const uint64_t select = d.select ? d.select : ~uint64_t(0);
            if ((address & select) != (d.start & select)) {
                continue;
            }
            if (!d.select && (address < d.start || address - d.start >= d.len)) {
                continue;
            }
            uint64_t offset = reduce(address - d.start, d.disconnect);
            if (offset >= d.len) {
                offset %= d.len;
            }
            return static_cast<const uint8_t*>(d.ptr) + d.offset + offset;
        }
        const auto* ram = static_cast<const uint8_t*>(memory(RETRO_MEMORY_SYSTEM_RAM));
        const size_t total = memory_size(RETRO_MEMORY_SYSTEM_RAM);
        if (!ram || !total) {
            return nullptr;
        }
        uint32_t offset = address;
        if (system_ == "nes") {
            if (address >= 0x6000 && address < 0x8000) {
                const auto* sram = static_cast<const uint8_t*>(memory(RETRO_MEMORY_SAVE_RAM));
                const size_t size = memory_size(RETRO_MEMORY_SAVE_RAM);
                return sram && address - 0x6000 < size ? sram + (address - 0x6000) : nullptr;
            }
            if (address >= 0x2000) {
                return nullptr;
            }
            offset = address & 0x7FF;
        } else if (system_ == "snes") {
            if (address >= 0x7E0000 && address < 0x800000) {
                offset = address - 0x7E0000;
            } else if ((address & 0xFFFF) < 0x2000 &&
                       ((address >> 16) < 0x40 || ((address >> 16) >= 0x80 && (address >> 16) < 0xC0))) {
                offset = address & 0x1FFF; // the low 8 KiB mirrored into the system banks
            }
        } else if (system_ == "sms" || system_ == "gg" || system_ == "sg") {
            if (address >= 0xC000) {
                offset = (address - 0xC000) & 0x1FFF;
            }
        } else if (system_ == "md" || system_ == "segacd" || system_ == "pico") {
            // PicoDrive keeps the 64 KiB (mirrored from E00000 up) as the 68000's 16-bit words in the host's
            // order: a byte is at its address ^ 1.
            if ((address & 0xFFFFFF) < 0xE00000) {
                return nullptr;
            }
            offset = (address & 0xFFFF) ^ 1;
        }
        return offset < total ? ram + offset : nullptr;
    }

    static uint64_t reduce(uint64_t address, uint64_t mask) {
        while (mask) {
            const uint64_t low = (mask & (0 - mask)) - 1; // the bits under the lowest set bit of the mask
            address = (address & low) | ((address >> 1) & ~low);
            mask = (mask & (mask - 1)) >> 1;
        }
        return address;
    }

    void identify() {
        std::vector<uint8_t> file = rom_;
        // A ScummVM game is its folder.
        if (system_ == "scummvm") {
            title_ = title_code(std::filesystem::path(rom_path_).parent_path().filename().string());
        } else if (file.empty() && system_ != "dos" && system_ != "arcade" && system_ != "ps2") {
            // PS2 discs (even small compressed ones), DOS games and arcade sets go by name.
            // No cartridge is this big. A disc image goes by its name below: reading OutRun 2006's 633 MB ISO just for
            // a CRC kept the screen dark for 16 s, and no profile names a disc by CRC.
            constexpr std::uintmax_t largest_cartridge = 128 * 1024 * 1024;
            std::error_code size_error;
            const std::uintmax_t size = std::filesystem::file_size(rom_path_, size_error);
            if (size_error || size <= largest_cartridge) {
                std::ifstream in(rom_path_, std::ios::binary);
                file.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
            }
        }
        if (!file.empty()) {
            auto [bytes, size] = cartridge_bytes(file, system_);
            char crc[16];
            std::snprintf(crc, sizeof crc, "CRC_%08X", crc32(bytes, size));
            code_ = crc;
            if (system_ == "snes") {
                title_ = title_code(snes_title(bytes, size));
            }
            // A Mega Drive cartridge's overseas name (48 bytes at 150), under "SEGA" at 100.
            if ((system_ == "md" || system_ == "pico") && size >= 0x180 && std::memcmp(bytes + 0x100, "SEGA", 4) == 0) {
                title_ = title_code(std::string(reinterpret_cast<const char*>(bytes + 0x150), 48));
            }
        }
        if (title_.empty()) {
            auto slash = rom_path_.rfind('/');
            std::string name = slash == std::string::npos ? rom_path_ : rom_path_.substr(slash + 1);
            if (auto dot = name.rfind('.'); dot != std::string::npos) {
                name.erase(dot);
            }
            title_ = title_code(name);
        }
        if (code_.empty()) {
            code_ = title_;
        }
    }

    // A finger on the picture (ScummVM's games).
    int16_t pointer(unsigned id) const {
        switch (id) {
        case RETRO_DEVICE_ID_POINTER_X:
            return aim_x_ < 0 ? -0x8000 : int16_t(aim_x_ * 0xFFFF / std::max(1, fw_) - 0x7FFF);
        case RETRO_DEVICE_ID_POINTER_Y:
            return aim_y_ < 0 ? -0x8000 : int16_t(aim_y_ * 0xFFFF / std::max(1, fh_) - 0x7FFF);
        case RETRO_DEVICE_ID_POINTER_PRESSED:
            return aim_down_ ? 1 : 0;
        default:
            return 0;
        }
    }

    int16_t lightgun(unsigned id) const {
        const bool aimed = aim_x_ >= 0 && aim_y_ >= 0 && aim_x_ < fw_ && aim_y_ < fh_;
        switch (id) {
        case RETRO_DEVICE_ID_LIGHTGUN_SCREEN_X:
            return aimed ? int16_t(aim_x_ * 0xFFFE / std::max(1, fw_ - 1) - 0x7FFF) : -0x8000;
        case RETRO_DEVICE_ID_LIGHTGUN_SCREEN_Y:
            return aimed ? int16_t(aim_y_ * 0xFFFE / std::max(1, fh_ - 1) - 0x7FFF) : -0x8000;
        case RETRO_DEVICE_ID_LIGHTGUN_IS_OFFSCREEN:
            return aimed ? 0 : 1;
        case RETRO_DEVICE_ID_LIGHTGUN_TRIGGER:
            return trigger_now_ && aimed ? 1 : 0;
        default:
            return 0;
        }
    }

    size_t memory_size(unsigned id) const { return loaded_ ? retro_get_memory_size_(id) : 0; }

    // The framebuffer the core draws into, at the largest size it said it draws; false when the GPU can't make it.
    bool make_framebuffer() {
        if (!gl_.load()) {
            std::fputs("play: the GPU context lacks framebuffer calls\n", stderr);
            return false;
        }
        const int w = std::max(1, max_w_), h = std::max(1, max_h_);
        gl_.GenFramebuffers(1, &fbo_);
        gl_.BindFramebuffer(gl::FRAMEBUFFER, fbo_);
        gl_.GenRenderbuffers(1, &colour_);
        gl_.BindRenderbuffer(gl::RENDERBUFFER, colour_);
        gl_.RenderbufferStorage(gl::RENDERBUFFER, gl::RGBA8, w, h);
        gl_.FramebufferRenderbuffer(gl::FRAMEBUFFER, gl::COLOR_ATTACHMENT0, gl::RENDERBUFFER, colour_);
        // Stencil only when asked (GLideN64 draws its 3D straight into this framebuffer, so it needs the depth).
        if (hw_.depth || hw_.stencil) {
            gl_.GenRenderbuffers(1, &depth_);
            gl_.BindRenderbuffer(gl::RENDERBUFFER, depth_);
            gl_.RenderbufferStorage(gl::RENDERBUFFER, hw_.stencil ? gl::DEPTH24_STENCIL8 : gl::DEPTH_COMPONENT24, w, h);
            gl_.FramebufferRenderbuffer(gl::FRAMEBUFFER,
                                        hw_.stencil ? gl::DEPTH_STENCIL_ATTACHMENT : gl::DEPTH_ATTACHMENT,
                                        gl::RENDERBUFFER, depth_);
        }
        if (gl_.CheckFramebufferStatus(gl::FRAMEBUFFER) != gl::FRAMEBUFFER_COMPLETE) {
            std::fprintf(stderr, "play: the core's %d x %d framebuffer is incomplete\n", w, h);
            return false;
        }
        std::fprintf(stderr, "play: GPU core framebuffer %d x %d\n", w, h);
        if (hw_.context_reset) {
            hw_.context_reset();
        }
        return true;
    }

    // A core that draws top row first can draw straight into the panel's texture: the texture becomes the
    // framebuffer's colour and the frame is never copied (Flycast with package patch 0008: two full-screen copies and
    // four GPU job submits a frame less). Before each run, the core's context current. Only when the last frame was
    // the texture's size; the renderbuffer comes back when the texture goes or the size changes.
    void aim_framebuffer() {
        static const bool allowed = [this] {
            const char* e = std::getenv("RGDS_PLAY_FBO_TEXTURE");
            return e ? std::atoi(e) != 0 : system_ == "dc";
        }();
        gl::uint want = allowed && target_ && !hw_.bottom_left_origin && target_ != refused_ && hw_w_ == target_w_ &&
                                hw_h_ == target_h_
                            ? target_
                            : 0;
        if (want == direct_ && !retarget_) {
            return;
        }
        retarget_ = false;
        attached_ = 0; // the copy's framebuffer takes its texture again too
        gl_.BindFramebuffer(gl::FRAMEBUFFER, fbo_);
        if (want) {
            gl_.FramebufferTexture2D(gl::FRAMEBUFFER, gl::COLOR_ATTACHMENT0, gl::TEXTURE_2D, want, 0);
            if (gl_.CheckFramebufferStatus(gl::FRAMEBUFFER) != gl::FRAMEBUFFER_COMPLETE) {
                refused_ = want, want = 0;
            }
        }
        if (!want) {
            gl_.FramebufferRenderbuffer(gl::FRAMEBUFFER, gl::COLOR_ATTACHMENT0, gl::RENDERBUFFER, colour_);
        }
        if (want != direct_) {
            std::fprintf(stderr, "play: the core draws %s\n",
                         want ? "into the panel's texture" : "into its own buffer");
        }
        direct_ = want;
    }

    // The frame the core just drew, into the panel's texture by the GPU, the right way up: no wait for the drawing to
    // finish and no copy through uncached memory (OutRun 2006's races lost 17-20 ms a frame to glReadPixels).
    // The blit obeys the scissor and the colour mask, which are the core's: put back after.
    bool blit_to_target(unsigned w, unsigned h) {
        if (!target_ || !gl_.can_blit || int(w) != target_w_ || int(h) != target_h_) {
            return false;
        }
        int read = 0, draw = 0;
        gl_.GetIntegerv(gl::READ_FRAMEBUFFER_BINDING, &read);
        gl_.GetIntegerv(gl::DRAW_FRAMEBUFFER_BINDING, &draw);
        if (!target_fbo_) {
            gl_.GenFramebuffers(1, &target_fbo_);
        }
        gl_.BindFramebuffer(gl::DRAW_FRAMEBUFFER, target_fbo_);
        if (attached_ != target_) {
            gl_.FramebufferTexture2D(gl::DRAW_FRAMEBUFFER, gl::COLOR_ATTACHMENT0, gl::TEXTURE_2D, target_, 0);
            attached_ = gl_.CheckFramebufferStatus(gl::DRAW_FRAMEBUFFER) == gl::FRAMEBUFFER_COMPLETE ? target_ : 0;
            std::fprintf(stderr, "play: frames %s the panel's texture\n", attached_ ? "drawn into" : "cannot go into");
        }
        const bool ok = attached_ != 0;
        if (ok) {
            gl_.BindFramebuffer(gl::READ_FRAMEBUFFER, fbo_);
            const unsigned char scissor = gl_.IsEnabled(gl::SCISSOR_TEST);
            unsigned char mask[4] = {1, 1, 1, 1};
            gl_.GetBooleanv(gl::COLOR_WRITEMASK, mask);
            if (scissor) {
                gl_.Disable(gl::SCISSOR_TEST);
            }
            gl_.ColorMask(1, 1, 1, 1);
            const int sw = int(w), sh = int(h), flip = hw_.bottom_left_origin;
            gl_.BlitFramebuffer(0, 0, sw, sh, 0, flip ? sh : 0, sw, flip ? 0 : sh, gl::COLOR_BUFFER_BIT, gl::NEAREST);
            gl_.ColorMask(mask[0], mask[1], mask[2], mask[3]);
            if (scissor) {
                gl_.Enable(gl::SCISSOR_TEST);
            }
            resize(sw, sh);
        }
        gl_.BindFramebuffer(gl::READ_FRAMEBUFFER, gl::uint(read));
        gl_.BindFramebuffer(gl::DRAW_FRAMEBUFFER, gl::uint(draw));
        return ok;
    }

    // The frame the core just drew, into frame_: rows bottom-up in GL, bytes R, G, B, A as Picture wants them.
    void read_back(unsigned w, unsigned h) {
        if (!fbo_ || !w || !h) {
            return;
        }
        readback_.resize(static_cast<size_t>(w) * h);
        gl_.BindFramebuffer(gl::READ_FRAMEBUFFER, fbo_);
        gl_.PixelStorei(gl::PACK_ALIGNMENT, 4);
        const auto read_start = profile_clock::now();
        gl_.ReadPixels(0, 0, static_cast<int>(w), static_cast<int>(h), gl::RGBA, gl::UNSIGNED_BYTE, readback_.data());
        profile_.add(1, read_start);
        copy_frame(readback_.data(), w, h);
    }

    void copy_frame(const uint32_t* px, unsigned w, unsigned h) {
        resize(static_cast<int>(w), static_cast<int>(h));
        const bool flip = hw_.bottom_left_origin;
        for (unsigned y = 0; y < h; ++y) {
            const uint32_t* src = px + static_cast<size_t>(flip ? h - 1 - y : y) * w;
            uint32_t* dst = frame_.data() + static_cast<size_t>(y) * fw_;
            for (unsigned x = 0; x < w; ++x) {
                dst[x] = src[x] | 0xFF000000u;
            }
        }
    }

    void apply_av(const retro_system_av_info& av) {
        fps_ = av.timing.fps;
        rate_ = static_cast<unsigned>(av.timing.sample_rate + 0.5);
        max_w_ = static_cast<int>(std::max(av.geometry.max_width, av.geometry.base_width));
        max_h_ = static_cast<int>(std::max(av.geometry.max_height, av.geometry.base_height));
        if (system_ == "cpc") {
            resize(cpc_crop_w, cpc_crop_h * 2); // cpc_present: the screen, its lines twice
        } else {
            resize_turned(static_cast<int>(av.geometry.base_width), static_cast<int>(av.geometry.base_height));
        }
    }

    void resize(int w, int h) {
        if (w <= 0 || h <= 0) {
            return;
        }
        if (w != fw_ || h != fh_) {
            fw_ = w;
            fh_ = h;
            frame_.assign(static_cast<size_t>(w) * h, 0xFF000000u);
        }
    }

    uint64_t battery_hash() const {
        const auto* sram = static_cast<const uint8_t*>(memory(RETRO_MEMORY_SAVE_RAM));
        const size_t size = memory_size(RETRO_MEMORY_SAVE_RAM);
        uint64_t h = 1469598103934665603ull;
        for (size_t i = 0; sram && i < size; ++i) {
            h = (h ^ sram[i]) * 1099511628211ull;
        }
        return h;
    }

    // The libretro callbacks.
    static bool environment_cb(unsigned cmd, void* data) { return g_active && g_active->environment(cmd, data); }

    static void video_cb(const void* data, unsigned w, unsigned h, size_t pitch) {
        if (g_active) {
            g_active->video(data, w, h, pitch);
        }
    }

    static void audio_sample_cb(int16_t l, int16_t r) {
        if (!g_active) {
            return;
        }
        g_active->audio_.push_back(l);
        g_active->audio_.push_back(r);
    }

    static size_t audio_batch_cb(const int16_t* data, size_t frames) {
        if (g_active) {
            g_active->audio_.insert(g_active->audio_.end(), data, data + frames * 2);
        }
        return frames;
    }

    static void input_poll_cb() {}

    static int16_t input_state_cb(unsigned port, unsigned device, unsigned index, unsigned id) {
        if (g_active && port == 1 && g_active->lightgun_ && (device & 0xFF) == RETRO_DEVICE_LIGHTGUN) {
            return g_active->lightgun(id);
        }
        if (g_active && port == 0 && g_active->mouse_ && (device & 0xFF) == RETRO_DEVICE_MOUSE) {
            return g_active->mouse(id);
        }
        if (g_active && port == 0 &&
            (g_active->system_ == "dos" || g_active->system_ == "flash" || g_active->system_ == "scummvm" ||
             g_active->system_ == "easyrpg") &&
            (device & 0xFF) == RETRO_DEVICE_MOUSE) {
            return g_active->pad_mouse(id);
        }
        // Whichever port the core keeps its keyboard on (Fuse: the third).
        if ((device & 0xFF) == RETRO_DEVICE_KEYBOARD) {
            return g_active && id < g_active->keys_.size() && g_active->keys_[id];
        }
        if (g_active && port == 0 && (device & 0xFF) == RETRO_DEVICE_POINTER) {
            return g_active->pointer(id);
        }
        if (!g_active || port != 0) {
            return 0;
        }
        if ((device & 0xFF) == RETRO_DEVICE_ANALOG) {
            const auto& s = g_active->sticks_;
            const bool right = index == RETRO_DEVICE_INDEX_ANALOG_RIGHT;
            if (index != RETRO_DEVICE_INDEX_ANALOG_LEFT && !right) {
                return 0;
            }
            return id == RETRO_DEVICE_ID_ANALOG_X ? s[right ? 2 : 0] : s[right ? 3 : 1];
        }
        if ((device & 0xFF) != RETRO_DEVICE_JOYPAD) {
            return 0;
        }
        uint32_t b = g_active->buttons_;
        // N64: the buttons by their labels (mupen64plus reads N64 A from RetroPad B and N64 B from RetroPad Y, an
        // Xbox pad's places; X and Y have no N64 meaning, the C buttons are the right stick), and Z (mupen64plus's
        // L2: items in Mario Kart, aiming in Zelda) on L, where a handheld's thumb rests; the rarely used N64 L
        // shoulder goes to L2.
        if (g_active->system_ == "n64") {
            b = (b & ~(A | B | X | Y | L | L2)) | (b & A ? B : 0) | (b & B ? Y : 0) | (b & L ? L2 : 0) |
                (b & L2 ? L : 0);
        }
        // Saturn: the pad's lower row is A, B, C and its upper one X, Y, Z. A and B are the handheld's lower and right
        // buttons, X and Y the left and upper ones; the core reads C from L and Z from R, so they are turned round: C, the
        // one games use most, is under the right hand. L2 and R2 are the pad's own shoulders.
        if (g_active->system_ == "saturn") {
            b = (b & ~(L | R)) | (b & R ? L : 0) | (b & L ? R : 0);
        }
        // Atari 2600: one fire button. Stella reads it from RetroPad B (joystick) and Y (paddle), so on a handheld
        // whose right-hand A is the natural thumb button, A, B, X and Y all fire; the shoulders stay the console's
        // difficulty switches (the second screen's panel drives those as well).
        if (g_active->system_ == "atari" && (b & (A | B | X | Y))) {
            b |= B | Y;
        }
        // Atari 7800: ProSystem reads button 1 from RetroPad B and 2 from A, so Y is 1 and X is 2 as well. Its X is
        // the console's Reset and L and R its difficulty switches, held: those are the second screen's console
        // switches, never a thumb's slip.
        if (g_active->system_ == "atari7800") {
            b = (b & ~(X | Y | L | R)) | (b & Y ? B : 0) | (b & X ? A : 0);
        }
        // Atari 5200: a5200's Fire 1 on A and Fire 2 on B, its keypad (X *, Y #, R 0 and the rest on L2, R2, L3, R3)
        // the second screen's; L would open the core's own on-screen keypad over the game.
        if (g_active->system_ == "atari5200") {
            b &= ~(L | L2 | R2);
        }
        // Virtual Boy: Beetle VB reads the right D-pad from L2, R2, L3 and R3; that pad is the right stick here, so the
        // handheld's L2 and R2 (fast-forward, a menu) never nudge it.
        if (g_active->system_ == "vb") {
            b &= ~(L2 | R2);
        }

        static const struct {
            unsigned id;
            uint32_t bit;
        } map[] = {{RETRO_DEVICE_ID_JOYPAD_B, Button::B},           {RETRO_DEVICE_ID_JOYPAD_Y, Button::Y},
                   {RETRO_DEVICE_ID_JOYPAD_SELECT, Button::Select}, {RETRO_DEVICE_ID_JOYPAD_START, Button::Start},
                   {RETRO_DEVICE_ID_JOYPAD_UP, Button::Up},         {RETRO_DEVICE_ID_JOYPAD_DOWN, Button::Down},
                   {RETRO_DEVICE_ID_JOYPAD_LEFT, Button::Left},     {RETRO_DEVICE_ID_JOYPAD_RIGHT, Button::Right},
                   {RETRO_DEVICE_ID_JOYPAD_A, Button::A},           {RETRO_DEVICE_ID_JOYPAD_X, Button::X},
                   {RETRO_DEVICE_ID_JOYPAD_L, Button::L},           {RETRO_DEVICE_ID_JOYPAD_R, Button::R},
                   {RETRO_DEVICE_ID_JOYPAD_L2, Button::L2},         {RETRO_DEVICE_ID_JOYPAD_R2, Button::R2}};

        const uint32_t panel = g_active->panel_;
        if (id == RETRO_DEVICE_ID_JOYPAD_MASK) {
            int16_t mask = int16_t(panel & 0xFFFF);
            for (const auto& m : map) {
                if (b & m.bit) {
                    mask |= int16_t(1 << m.id);
                }
            }
            return mask;
        }
        if (id < 16 && (panel & (1u << id))) {
            return 1;
        }
        for (const auto& m : map) {
            if (m.id == id) {
                return (b & m.bit) ? 1 : 0;
            }
        }
        return 0;
    }

    static void log_cb(enum retro_log_level level, const char* fmt, ...) {
        if (level < RETRO_LOG_INFO) {
            return;
        }
        va_list args;
        va_start(args, fmt);
        char line[4096];
        std::vsnprintf(line, sizeof line, fmt, args);
        va_end(args);
        // DOSBox Pure names the program DOS runs whenever it changes, from its emulation thread: DOSBOX is its
        // prompt and PUREMENU its start menu, anything else the game (as its own dbp_game_running).
        static constexpr char status[] = "[DOSBOX STATUS] Program: ";
        if (g_active && g_active->system_ == "dos" && std::strncmp(line, status, sizeof status - 1) == 0) {
            const char* name = line + sizeof status - 1;
            const char* end = std::strstr(name, " - ");
            const std::string program(name, end ? size_t(end - name) : std::strlen(name));
            g_active->dos_game_ = program != "DOSBOX" && program != "PUREMENU";
        }
        std::fputs("play: core: ", stderr);
        std::fputs(line, stderr);
    }

    static uintptr_t hw_framebuffer_cb() { return g_active ? g_active->fbo_ : 0; }

    static retro_proc_address_t hw_proc_cb(const char* name) {
        return g_gl ? reinterpret_cast<retro_proc_address_t>(g_gl->proc(name)) : nullptr;
    }

    static bool rumble_cb(unsigned port, enum retro_rumble_effect, uint16_t strength) {
        if (g_active && port == 0) {
            g_active->rumble_ = std::max(g_active->rumble_, strength / 65535.0f);
        }
        return true;
    }

    bool environment(unsigned cmd, void* data) {
        switch (cmd) {
        case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT: {
            const auto format = *static_cast<const enum retro_pixel_format*>(data);
            if (format != RETRO_PIXEL_FORMAT_XRGB8888 && format != RETRO_PIXEL_FORMAT_RGB565 &&
                format != RETRO_PIXEL_FORMAT_0RGB1555) {
                return false;
            }
            pixel_format_ = format;
            return true;
        }
        case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
            *static_cast<const char**>(data) = system_dir_.c_str();
            return true;
        case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
            *static_cast<const char**>(data) = save_dir_.c_str();
            return true;
        case RETRO_ENVIRONMENT_GET_CORE_ASSETS_DIRECTORY:
            *static_cast<const char**>(data) = system_dir_.c_str();
            return true;
        case RETRO_ENVIRONMENT_GET_CAN_DUPE:
            *static_cast<bool*>(data) = true;
            return true;
        case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
            static_cast<retro_log_callback*>(data)->log = log_cb;
            return true;
        case RETRO_ENVIRONMENT_GET_RUMBLE_INTERFACE:
            static_cast<retro_rumble_interface*>(data)->set_rumble_state = rumble_cb;
            return true;
        case RETRO_ENVIRONMENT_GET_INPUT_BITMASKS:
            return true;
        case RETRO_ENVIRONMENT_SHUTDOWN:
            if (g_active) {
                g_active->finished_ = true;
            }
            return true;
        case RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION:
            *static_cast<unsigned*>(data) = 2;
            return true;
        case RETRO_ENVIRONMENT_GET_LANGUAGE:
            *static_cast<unsigned*>(data) = RETRO_LANGUAGE_ENGLISH;
            return true;
        case RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE:
            *static_cast<int*>(data) = 3;
            return true;
        case RETRO_ENVIRONMENT_GET_VARIABLE: {
            auto* v = static_cast<retro_variable*>(data);
            auto it = v->key ? variables_.find(v->key) : variables_.end();
            v->value = it == variables_.end() ? nullptr : it->second.c_str();
            return it != variables_.end();
        }
        case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
            // Only an option the player changes while the game runs (the C64's joystick port).
            *static_cast<bool*>(data) = g_active && std::exchange(g_active->variables_updated_, false);
            return true;
        // The core's options stay at the defaults it declares, as RetroArch answers them through GET_VARIABLE (a
        // core can't rely on an unset option: mupen64plus's texture cache size is then 0 and GLideN64 corrupts its
        // heap). What the player set itself (open()) wins.
        case RETRO_ENVIRONMENT_SET_VARIABLES:
            for (const auto* v = static_cast<const retro_variable*>(data); v && v->key; ++v) {
                // "Description; first|second|...": the first value is the default
                const char* values = v->value ? std::strchr(v->value, ';') : nullptr;
                if (!values) {
                    continue;
                }
                std::string first(values + 1 + std::strspn(values + 1, " "));
                first = first.substr(0, first.find('|'));
                variables_.emplace(v->key, first);
            }
            return true;
        case RETRO_ENVIRONMENT_SET_CORE_OPTIONS:
            option_defaults(*static_cast<const retro_core_option_definition* const*>(data));
            return true;
        case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_INTL:
            option_defaults(static_cast<const retro_core_options_intl*>(data)->us);
            return true;
        case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2:
            option_defaults(static_cast<const retro_core_options_v2*>(data)->definitions);
            return true;
        case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2_INTL:
            option_defaults(static_cast<const retro_core_options_v2_intl*>(data)->us->definitions);
            return true;
        case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY:
        case RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS:
            return true;
        case RETRO_ENVIRONMENT_SET_DISK_CONTROL_INTERFACE:
            disk_ = *static_cast<const retro_disk_control_callback*>(data);
            return true;
        case RETRO_ENVIRONMENT_SET_KEYBOARD_CALLBACK:
            keyboard_event_ = static_cast<const retro_keyboard_callback*>(data)->callback;
            return true;
        case RETRO_ENVIRONMENT_SET_CONTROLLER_INFO: {
            // The pad as the system's own joystick where the core offers several: a Spectrum's Kempston, the
            // interface most of its games read (Fuse's first port is otherwise the cursor keys).
            const auto* port = static_cast<const retro_controller_info*>(data);
            // The Spectrum's others are offered on the keyboard screen (joysticks()): Sinclair and Cursor, which games
            // without Kempston read as keys. Not the Fuller box, a peripheral Fuse resets the machine to plug in.
            const char* wanted = (system_ == "zx" || system_ == "zxnext") ? "Kempston Joystick" : nullptr;
            if (wanted && port && port->types) {
                zx_joysticks_.clear();
                for (const char* name : {"Kempston", "Sinclair 1", "Sinclair 2", "Cursor", "QAOP"}) {
                    for (unsigned i = 0; i < port->num_types; ++i) {
                        if (port->types[i].desc &&
                            std::string(port->types[i].desc) == std::string(name) + " Joystick") {
                            zx_joysticks_.emplace_back(name, port->types[i].id);
                        }
                    }
                }
                for (unsigned i = 0; i < port->num_types; ++i) {
                    if (port->types[i].desc && std::strcmp(port->types[i].desc, wanted) == 0) {
                        joypad_ = port->types[i].id;
                    }
                }
            }
            return true;
        }
        case RETRO_ENVIRONMENT_SET_MEMORY_MAPS: {
            // Where each part of the system's memory is, so peek() reads the addresses profiles write.
            const auto* map = static_cast<const retro_memory_map*>(data);
            maps_.assign(map->descriptors, map->descriptors + map->num_descriptors);
            return true;
        }
        case RETRO_ENVIRONMENT_SET_SUBSYSTEM_INFO:
        case RETRO_ENVIRONMENT_SET_SUPPORT_ACHIEVEMENTS:
        case RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME:
        case RETRO_ENVIRONMENT_SET_MESSAGE:
            return true;
        case RETRO_ENVIRONMENT_SET_GEOMETRY: {
            const auto* g = static_cast<const retro_game_geometry*>(data);
            resize_turned(static_cast<int>(g->base_width), static_cast<int>(g->base_height));
            return true;
        }
        case RETRO_ENVIRONMENT_SET_ROTATION:
            // Only FBNeo's is honoured (above: rotated). mame2003-plus asks too, and turns its picture itself when told
            // no, as it always has been here (its Punch-Out!! profile counts its rows as it draws them).
            if (system_ != "arcade" || !fbneo_) {
                return false;
            }
            rotation_ = *static_cast<const unsigned*>(data) & 3;
            return true;
        case RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO:
            apply_av(*static_cast<const retro_system_av_info*>(data));
            return true;
        case RETRO_ENVIRONMENT_GET_FASTFORWARDING:
            // PPSSPP's own wait for a game under 60 fps stands aside then (package patch 0005); no other core is told
            *static_cast<bool*>(data) = fast_forward_ && system_ == "psp";
            return true;
        case 0x800003: // RetroArch's GET_CLEAR_ALL_THREAD_WAITS_CB: mupen64plus's threaded renderer calls it
            // unchecked when it stops or saves a state; the player has no thread waits to clear
            *static_cast<retro_environment_t*>(data) = [](unsigned, void*) {
                return true;
            };
            return true;
        case RETRO_ENVIRONMENT_GET_PREFERRED_HW_RENDER:
            *static_cast<unsigned*>(data) = RETRO_HW_CONTEXT_OPENGLES3;
            return g_gl != nullptr;
        case RETRO_ENVIRONMENT_SET_HW_RENDER: {
            // GLES only (the device's Panfrost; desktop GL and Vulkan cores are not offered a context).
            auto* hw = static_cast<retro_hw_render_callback*>(data);
            int major = 2, minor = 0;
            if (hw->context_type == RETRO_HW_CONTEXT_OPENGLES3) {
                major = 3;
            } else if (hw->context_type == RETRO_HW_CONTEXT_OPENGLES_VERSION) {
                major = static_cast<int>(hw->version_major);
                minor = static_cast<int>(hw->version_minor);
                // mkxp-z probes from GLES 3.2 down before the player's window exists. Accept a version the RG DS can create.
                if (system_ == "mkxpz" && (major > 3 || (major == 3 && minor > 1))) {
                    return false;
                }
            } else if (hw->context_type != RETRO_HW_CONTEXT_OPENGLES2) {
                hw_refused_ = true;
                return false;
            }
            if (!g_gl) {
                hw_refused_ = true;
                return false;
            }
            hw->get_current_framebuffer = hw_framebuffer_cb;
            hw->get_proc_address = hw_proc_cb;
            hw_ = *hw;
            hw_major_ = major;
            hw_minor_ = minor;
            return true;
        }
        default:
            return false; // Vulkan, perf counters, cameras: not here
        }
    }

    // Each option's declared default (its first value when it names none), unless already set.
    template <class Definition> void option_defaults(const Definition* d) {
        for (; d && d->key; ++d) {
            const char* value = d->default_value ? d->default_value : d->values[0].value;
            if (value) {
                variables_.emplace(d->key, value);
            }
        }
    }

    void video(const void* data, unsigned w, unsigned h, size_t pitch) {
        if (!data) {
            return; // a duplicated frame: the last picture stands
        }
        ++pictures_;
        if (data == RETRO_HW_FRAME_BUFFER_VALID) {
            hw_w_ = int(w), hw_h_ = int(h);
            if (direct_ && direct_ == target_ && hw_w_ == target_w_ && hw_h_ == target_h_) {
                drew_target_ = true; // already there
                resize(hw_w_, hw_h_);
                return;
            }
            drew_target_ = !direct_ && blit_to_target(w, h);
            if (!drew_target_) {
                read_back(w, h);
            }
            return;
        }
        drew_target_ = false;
        const auto* src = static_cast<const uint8_t*>(data);
        if (system_ == "cpc") {
            cpc_full_.resize(static_cast<size_t>(w) * h);
            for (unsigned y = 0; y < h; ++y) {
                convert_row(src + y * pitch, cpc_full_.data() + static_cast<size_t>(y) * w, w);
            }
            cpc_present(static_cast<int>(w), static_cast<int>(h));
            return;
        }
        if (rotation_) {
            return rotated(src, w, h, pitch);
        }
        if (widen(w, h) != 1 || deepen(w, h) != 1) {
            return stretched(src, w, h, pitch);
        }
        resize(static_cast<int>(w), static_cast<int>(h));
        for (unsigned y = 0; y < h; ++y) {
            convert_row(src + y * pitch, frame_.data() + static_cast<size_t>(y) * fw_, w);
        }
    }

    // A frame the core asked to be turned (RETRO_ENVIRONMENT_SET_ROTATION, quarter turns counter-clockwise): FBNeo
    // draws a vertical arcade game as its board's monitor scans it, on its side, and leaves turning it upright to the
    // frontend. picture() is the game as it stands, so every view, checkpoint picture and the tall screen see that.
    void rotated(const uint8_t* src, unsigned w, unsigned h, size_t pitch) {
        const bool quarter = rotation_ & 1;
        resize(static_cast<int>(quarter ? h : w), static_cast<int>(quarter ? w : h));
        row_.resize(w);
        for (unsigned y = 0; y < h; ++y) {
            convert_row(src + y * pitch, row_.data(), w);
            for (unsigned x = 0; x < w; ++x) {
                // Where (x, y) lands: a quarter turn counter-clockwise puts the top right corner at the top left.
                const unsigned tx = rotation_ == 1 ? y : rotation_ == 2 ? w - 1 - x : h - 1 - y;
                const unsigned ty = rotation_ == 1 ? w - 1 - x : rotation_ == 2 ? h - 1 - y : x;
                frame_[static_cast<size_t>(ty) * fw_ + tx] = row_[x];
            }
        }
    }

    // The picture's size for a frame of w x h, turned as the core asked.
    void resize_turned(int w, int h) {
        if (rotation_ & 1) {
            return resize(h, w);
        }
        resize(w * widen(w, h), h * deepen(w, h));
    }

    // Machines whose pixels were never square, given the shape their screens had, since the player shows square ones:
    // the Atari 2600's 160 clocks across a television (its 160 x 210 a narrow strip otherwise, a quarter of the panel),
    // and an Amiga picture in high resolution on single lines (640 x 256, half as tall as it looked).
    int widen(unsigned w, unsigned) const { return system_ == "atari" && w > 0 && w < 256 ? 2 : 1; }

    int deepen(unsigned w, unsigned h) const { return system_ == "amiga" && h > 0 && w >= h * 2 ? 2 : 1; }

    void stretched(const uint8_t* src, unsigned w, unsigned h, size_t pitch) {
        const int kx = widen(w, h), ky = deepen(w, h);
        resize(static_cast<int>(w) * kx, static_cast<int>(h) * ky);
        row_.resize(w);
        for (unsigned y = 0; y < h; ++y) {
            convert_row(src + y * pitch, row_.data(), w);
            uint32_t* dst = frame_.data() + static_cast<size_t>(y) * ky * fw_;
            if (kx == 1) {
                std::copy_n(row_.data(), w, dst);
            } else {
                for (unsigned x = 0; x < w; ++x) {
                    dst[2 * x] = dst[2 * x + 1] = row_[x];
                }
            }
            if (ky == 2) {
                std::copy_n(dst, fw_, dst + fw_);
            }
        }
    }

    void convert_row(const uint8_t* row, uint32_t* dst, unsigned w) const {
        if (pixel_format_ == RETRO_PIXEL_FORMAT_XRGB8888) {
            const auto* p = reinterpret_cast<const uint32_t*>(row);
            for (unsigned x = 0; x < w; ++x) {
                dst[x] = rgb_to_px(p[x] & 0xFFFFFFu);
            }
        } else if (pixel_format_ == RETRO_PIXEL_FORMAT_RGB565) {
            const auto* p = reinterpret_cast<const uint16_t*>(row);
            for (unsigned x = 0; x < w; ++x) {
                const uint16_t v = p[x];
                const uint32_t r = ((v >> 11) & 0x1F) * 255 / 31, g = ((v >> 5) & 0x3F) * 255 / 63,
                               b = (v & 0x1F) * 255 / 31;
                dst[x] = rgb_to_px((r << 16) | (g << 8) | b);
            }
        } else { // 0RGB1555
            const auto* p = reinterpret_cast<const uint16_t*>(row);
            for (unsigned x = 0; x < w; ++x) {
                const uint16_t v = p[x];
                const uint32_t r = ((v >> 10) & 0x1F) * 255 / 31, g = ((v >> 5) & 0x1F) * 255 / 31,
                               b = (v & 0x1F) * 255 / 31;
                dst[x] = rgb_to_px((r << 16) | (g << 8) | b);
            }
        }
    }

    // The Amstrad CPC's full frame (768 x 272: mode 2's dot width, the whole border) as the player shows it. Its
    // lines drawn twice, so the player's square pixels give it the monitor's shape instead of a picture half as tall.
    // Cropped to the screen with a narrow band of border (640 x 240 from 64, 21) while nothing but the border's one
    // colour is outside that: a game drawing into the border (overscan, raster bars, a tape's loading stripes) gets the
    // whole frame. Half a second of plain border crops again, a sixth of a second of a drawn one shows it all (a
    // machine starting up draws a few frames of neither, which should not make the picture jump).
    static constexpr int cpc_crop_x = 64, cpc_crop_y = 21, cpc_crop_w = 640, cpc_crop_h = 240;

    void cpc_present(int w, int h) {
        const uint32_t* full = cpc_full_.data();
        bool plain = w >= cpc_crop_x + cpc_crop_w && h >= cpc_crop_y + cpc_crop_h;
        const uint32_t border = full[0];
        for (int y = 0; plain && y < h; ++y) {
            const uint32_t* row = full + static_cast<size_t>(y) * w;
            const bool inside = y >= cpc_crop_y && y < cpc_crop_y + cpc_crop_h;
            for (int x = 0; x < w; ++x) {
                if (inside && x == cpc_crop_x) {
                    x += cpc_crop_w;
                }
                if (x < w && row[x] != border) {
                    plain = false;
                    break;
                }
            }
        }
        if (plain) {
            cpc_drawn_ = 0, cpc_crop_ = cpc_crop_ || ++cpc_plain_ >= 30;
        } else {
            cpc_plain_ = 0, cpc_crop_ = cpc_crop_ && ++cpc_drawn_ < 10;
        }
        const bool crop = cpc_crop_ && w >= cpc_crop_x + cpc_crop_w && h >= cpc_crop_y + cpc_crop_h;
        const int x0 = crop ? cpc_crop_x : 0, y0 = crop ? cpc_crop_y : 0;
        const int cw = crop ? cpc_crop_w : w, ch = crop ? cpc_crop_h : h;
        resize(cw, ch * 2);
        for (int y = 0; y < ch; ++y) {
            uint32_t* dst = frame_.data() + static_cast<size_t>(y) * 2 * fw_;
            std::copy_n(full + static_cast<size_t>(y0 + y) * w + x0, cw, dst);
            std::copy_n(dst, cw, dst + fw_);
        }
    }

    void* lib_ = nullptr;
    bool inited_ = false, loaded_ = false;
    void (*retro_init_)() = nullptr;
    void (*retro_deinit_)() = nullptr;
    unsigned (*retro_api_version_)() = nullptr;
    void (*retro_get_system_info_)(retro_system_info*) = nullptr;
    void (*retro_get_system_av_info_)(retro_system_av_info*) = nullptr;
    void (*retro_set_environment_)(retro_environment_t) = nullptr;
    void (*retro_set_video_refresh_)(retro_video_refresh_t) = nullptr;
    void (*retro_set_audio_sample_)(retro_audio_sample_t) = nullptr;
    void (*retro_set_audio_sample_batch_)(retro_audio_sample_batch_t) = nullptr;
    void (*retro_set_input_poll_)(retro_input_poll_t) = nullptr;
    void (*retro_set_input_state_)(retro_input_state_t) = nullptr;
    void (*retro_set_controller_port_device_)(unsigned, unsigned) = nullptr;
    void (*retro_reset_)() = nullptr;
    void (*retro_run_)() = nullptr;
    size_t (*retro_serialize_size_)() = nullptr;
    bool (*retro_serialize_)(void*, size_t) = nullptr;
    bool (*retro_unserialize_)(const void*, size_t) = nullptr;
    bool (*retro_load_game_)(const retro_game_info*) = nullptr;
    void (*retro_unload_game_)() = nullptr;
    void* (*retro_get_memory_data_)(unsigned) = nullptr;
    size_t (*retro_get_memory_size_)(unsigned) = nullptr;
    void (*retro_cheat_reset_)() = nullptr;
    void (*retro_cheat_set_)(unsigned, bool, const char*) = nullptr;

    std::string system_, name_, rom_path_, system_dir_, save_dir_, bus_path_;
    std::vector<uint8_t> rom_, bus_; // bus_: an image laid out as the cartridge's bus (md_bus_image)
    std::string code_, title_;       // identify()
    std::vector<retro_memory_descriptor> maps_;
    rc_libretro_memory_regions_t ra_regions_{};
    bool ra_ready_ = false;
    uint32_t ra_console_ = 0;

    static void ra_core_memory(uint32_t id, rc_libretro_core_memory_info_t* info) {
        info->data = g_active ? static_cast<uint8_t*>(g_active->memory(id)) : nullptr;
        info->size = g_active && info->data ? g_active->memory_size(id) : 0;
    }

    const int16_t* mode7_lines_ = nullptr;
    const uint8_t* mode7_ppu_ = nullptr;
    const uint8_t *md_pico_ = nullptr, *md_mem_ = nullptr;
    const uint8_t* zx_pages_ = nullptr;  // Fuse's memory_map_read
    int (*zx_tape_playing_)() = nullptr; // Fuse's tape_is_playing
    int (*zx_tape_loading_)() = nullptr; // our Fuse's loader_tape_loading (libretro-fuse 0002)
    const uint8_t* zx_cpu_ = nullptr;    // Fuse's z80 (processor in fuse/z80/z80.h), iff1 at byte 36

    bool zx_tape_loading() const {
        if (zx_tape_loading_) {
            return zx_tape_loading_();
        }
        return zx_tape_playing_ && zx_tape_playing_() && (!zx_cpu_ || !zx_cpu_[36]);
    }

    static constexpr int zx_tape_frames = 16;
    // A tape game counts as loaded once a loader has run and then stopped for two seconds; before the first block
    // too it isn't one yet (the machine is still typing LOAD "").
    static constexpr int zx_settled_frames = 120;
    bool zx_tape_game_ = false, zx_tape_seen_ = false, zx_past_loader_ = false;
    int zx_quiet_frames_ = 0;
    unsigned joypad_ = RETRO_DEVICE_JOYPAD;                      // the first port's device (SET_CONTROLLER_INFO)
    std::vector<std::pair<std::string, unsigned>> zx_joysticks_; // Fuse's joystick interfaces: name, device id
    bool variables_updated_ = false;                             // an option changed live (GET_VARIABLE_UPDATE)
    std::array<bool, RETROK_LAST> keys_{};
    retro_disk_control_callback disk_{};
    retro_keyboard_event_t keyboard_event_ = nullptr; // VICE hears its keys, Fuse reads them
    bool lightgun_ = false, aim_down_ = false, trigger_now_ = false;
    int aim_x_ = -1, aim_y_ = -1, trigger_frames_ = 0;
    bool finished_ = false;
    bool (*overlay_visible_)() = nullptr;
    void (*keypad_)(unsigned, unsigned) = nullptr;
    std::vector<uint32_t> cpc_full_; // cpc_present
    bool cpc_crop_ = true;
    int cpc_plain_ = 0, cpc_drawn_ = 0;
    bool (*cpc_loading_)() = nullptr;
    void (*cpc_cancel_autorun_)() = nullptr;
    unsigned long long (*vmu_)(unsigned, unsigned char*) = nullptr;
    void (*flush_saves_)() = nullptr;
    bool (*pointer_)(int*, int*) = nullptr;
    void (*pico_pen_)(int, int, int, int) = nullptr;
    int (*pico_page_)() = nullptr;
    void (*pico_set_page_)(int) = nullptr;
    std::string game_file_;
    uint32_t panel_ = 0; // a touch panel's buttons, as RETRO_DEVICE_ID_JOYPAD_* bits
    bool mouse_ = false, mouse_left_ = false, mouse_right_ = false, settled_ = false;
    int cursor_x_ = -1, cursor_y_ = -1, guess_x_ = 128, guess_y_ = 112, goal_x_ = -1, goal_y_ = -1;
    int16_t mouse_dx_ = 0, mouse_dy_ = 0;
    int pad_pending_x_ = 0, pad_pending_y_ = 0; // DOS's touch pad: motion not yet told, and this frame's
    int16_t pad_dx_ = 0, pad_dy_ = 0;
    bool pad_left_ = false, pad_right_ = false;
    // ScummVM's cursor where it is known to be (scumm_mouse), how far a finger's landing has got, its left button.
    int scumm_x_ = 0, scumm_y_ = 0, scumm_phase_ = 0;
    bool scumm_left_ = false;
    int16_t sum_x_ = 0, sum_y_ = 0, sync_x_ = 0, sync_y_ = 0; // what the core has been told in all; a load's catch-up
    bool syncing_ = false;
    static constexpr uint8_t mouse_tag[4] = {'R', 'G', 'M', 'O'};
    static constexpr uint8_t disk_tag[4] = {'R', 'G', 'D', 'K'};
    std::map<std::string, std::string> variables_;
    enum retro_pixel_format pixel_format_ = RETRO_PIXEL_FORMAT_0RGB1555;
    std::vector<uint32_t> frame_;
    int fw_ = 0, fh_ = 0;
    unsigned rotation_ = 0;     // quarter turns counter-clockwise the core asked for (rotated)
    bool fbneo_ = false;        // the arcade core is FBNeo (mame2003-plus has the two-monitor cabinets)
    std::vector<uint32_t> row_; // one converted row of a frame being turned

    // Beetle VB's frame is both eyes side by side (the options above): 768 wide.
    bool stereo() const { return system_ == "vb" && fw_ == 768; }

    double fps_ = 60.0;
    unsigned rate_ = 48000;
    std::vector<int16_t> audio_;
    uint32_t buttons_ = 0;
    std::array<int16_t, 4> sticks_{}; // left x, y, right x, y
    float rumble_ = 0;
    retro_hw_render_callback hw_{}; // context_type NONE: the core draws on the CPU
    int hw_major_ = 2, hw_minor_ = 0, max_w_ = 0, max_h_ = 0;
    bool hw_refused_ = false, gpu_failed_ = false;
    gl::Api gl_{};
    gl::uint fbo_ = 0, colour_ = 0, depth_ = 0;
    gl::uint target_ = 0, target_fbo_ = 0, attached_ = 0; // the panel's texture (set_gl_target) and its framebuffer
    int target_w_ = 0, target_h_ = 0;
    gl::uint direct_ = 0, refused_ = 0; // the panel's texture as the core's own framebuffer colour (aim_framebuffer)
    int hw_w_ = 0, hw_h_ = 0;           // the size of the last frame a GPU core drew
    bool retarget_ = false;
    bool drew_target_ = false;
    bool fast_forward_ = false;
    uint64_t pictures_ = 0;
    std::vector<uint32_t> readback_;
    std::vector<uint8_t> pending_state_;
    int pending_disk_ = -1;
    // VICE boots and types its LOAD and RUN in about this long: a state from before it only has BASIC's READY in it.
    static constexpr uint64_t c64_autostart_frames = 600;
    bool c64_resumed_ = false;
    std::atomic<bool> dos_game_{false}; // DOSBox Pure runs a program of the game's (log_cb, from its thread)
    // RGDS_PLAY_PROFILE=1: every 300 frames, the core's frame (retro_run, the read-back included), the read-back alone
    // and the time from one frame's start to the next, average and worst in ms, for measuring a GPU core's speed on the
    // device.
    using profile_clock = std::chrono::steady_clock;

    struct Profile {
        bool on = std::getenv("RGDS_PLAY_PROFILE") != nullptr;
        double sum[3]{}, worst[3]{};
        unsigned count[3]{}, over = 0;
        profile_clock::time_point started{};

        void start(profile_clock::time_point now) {
            if (on && started != profile_clock::time_point{}) {
                const double ms = std::chrono::duration<double, std::milli>(now - started).count();
                sum[2] += ms;
                worst[2] = std::max(worst[2], ms);
                ++count[2];
            }
            started = now;
        }

        void add(int i, profile_clock::time_point start) {
            if (!on) {
                return;
            }
            const double ms = std::chrono::duration<double, std::milli>(profile_clock::now() - start).count();
            sum[i] += ms;
            worst[i] = std::max(worst[i], ms);
            ++count[i];
            if (i == 0 && ms > 16.7) {
                ++over;
            }
            if (i == 0 && count[0] == 300) {
                std::fprintf(stderr,
                             "play: profile run %.2f avg %.2f worst (%u over 16.7) read %.2f avg %.2f worst, "
                             "frame %.2f avg %.2f worst\n",
                             sum[0] / count[0], worst[0], over, count[1] ? sum[1] / count[1] : 0.0, worst[1],
                             count[2] ? sum[2] / count[2] : 0.0, worst[2]);
                const auto kept = started;
                *this = Profile{};
                started = kept;
            }
        }
    } profile_;

    uint64_t frames_ = 0, battery_seen_ = 0, battery_revision_ = 0;
};

void set_gl_host(const GlHost* host) {
    g_gl = host;
}

void close_gpu_core() {
    if (g_active) {
        g_active->close_gpu();
    }
}

OpenResult open_libretro(const std::string& library, const std::string& rom_path, const std::string& system,
                         const std::string& system_dir, const std::string& save_dir,
                         const std::vector<uint8_t>& battery) {
    OpenResult result;
    auto core = std::make_unique<LibretroCore>();
    if (core->open(library, rom_path, system, system_dir, save_dir, battery, result.error)) {
        result.core = std::move(core);
    }
    return result;
}

} // namespace play
