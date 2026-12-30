#pragma once
#include "../platform/tanuki_scale.hpp"
// What a launch plan reads besides the engine adapters: runtime/shaders.py, play_options.py, emulator_profiles.py,
// controls.py (the stick bindings), dsiware.py, integration.py, achievements.py (the sign-in), audio.py (the
// microphone), direct_display.available and activate.verify_engine. Each function names its Python original.
#include "plan_util.hpp"

namespace rgds::run {

// ---- shaders.py --------------------------------------------------------------------------------------------------

struct Shader {
    std::string name, file;
};

// shaders.catalog(): assets/shaders/catalog.tsv beside the runtime.
inline const std::vector<Shader>& shader_catalog(const fs::path& app) {
    static std::map<std::string, std::vector<Shader>> cache;
    auto key = S(app);
    auto it = cache.find(key);
    if (it != cache.end()) {
        return it->second;
    }
    auto source = app / "assets/shaders/catalog.tsv";
    auto text = read_text(source);
    if (!text) {
        throw LaunchError("[Errno 2] No such file or directory: '" + S(source) + "'");
    }
    std::vector<Shader> entries;
    std::set<std::string> files;
    for (auto& line : split_lines(*text)) {
        if (line.empty() || line[0] == '#') {
            continue;
        }
        auto parts = split(line, '\t');
        if (parts.size() != 5) {
            throw LaunchError("Invalid shader catalog");
        }
        auto id = parse_int(parts[0]);
        if (!id || *id != (long long)entries.size()) {
            throw LaunchError("Invalid shader catalog order");
        }
        entries.push_back({parts[1], parts[2]});
        files.insert(parts[2]);
    }
    if (entries.empty() || entries[0].file != "off" || files.size() != entries.size()) {
        throw LaunchError("Invalid shader catalog");
    }
    return cache[key] = entries;
}

inline bool shader_supported(const fs::path& app, const std::string& core, long long choice) {
    return known_core(core) && choice >= 0 && choice < (long long)shader_catalog(app).size();
}

// Screen filters DSCore works out itself on its direct present (dscore/src/frontend/sdl/screen_filter.cpp): no GL pass,
// so no renderer sink. DS Classic and DS Lite; keep in step with ScreenFilter::supported().
inline bool dscore_cpu_filter(long long choice) {
    return choice == 21 || choice == 22;
}

// ---- play_options.py ---------------------------------------------------------------------------------------------

inline const std::string PLAY_CORE = "rgds-play", PORT_CORE = "portmaster", DS_CORE = "rgds-experimental";

using Strings = std::vector<std::string>;

inline bool contains(const Strings& v, const std::string& s) {
    return std::find(v.begin(), v.end(), s) != v.end();
}

inline const std::vector<std::pair<std::string, Strings>>& SYSTEMS() {
    static const std::vector<std::pair<std::string, Strings>> systems = {
        {"gba", {".gba"}},
        {"gbc", {".gbc"}},
        {"gb", {".gb", ".sgb"}},
        {"nes", {".nes", ".fds", ".unf", ".unif"}},
        {"snes", {".sfc", ".smc"}},
        {"md", {".md", ".gen", ".smd", ".32x"}},
        {"sms", {".sms"}},
        {"gg", {".gg"}},
        {"sg", {".sg", ".sc"}},
        {"segacd", {}},
        {"pico", {}},
        {"coleco", {".col", ".cv"}},
        {"intellivision", {".int"}},
        {"msx", {".mx1", ".mx2", ".cas"}},
        {"cpc", {".cdt", ".cpr"}},
        {"pce", {".pce"}},
        {"pcecd", {}},
        {"atari", {".a26"}},
        {"atari7800", {".a78"}},
        {"atari5200", {".a52"}},
        {"lynx", {".lnx"}},
        {"wonderswan", {".ws", ".wsc", ".pc2"}},
        {"ngp", {".ngp", ".ngc", ".ngpc", ".npc"}},
        {"vb", {".vb", ".vboy"}},
        {"amiga", {".adf", ".adz", ".dms", ".ipf", ".hdf", ".hdz", ".lha", ".uae"}},
        {"dos", {".dosz"}},
        {"pico8", {".p8"}},
        {"psx", {".cue", ".chd", ".pbp", ".m3u"}},
        {"n64", {".z64", ".n64", ".v64"}},
        {"zx", {".tzx", ".tap", ".z80", ".sna", ".szx", ".dsk", ".trd", ".scl"}},
        {"zxnext", {".nex"}},
        {"c64", {".d64", ".g64", ".d71", ".d81", ".t64", ".crt", ".prg", ".p00", ".x64"}},
        {"3ds", {".3ds", ".cci", ".cxi", ".3dsx"}},
        {"switch", {".nro", ".nsp", ".xci"}},
        {"psp", {".iso", ".cso"}},
        {"ps2", {}},
        {"dc", {".gdi", ".cdi"}},
        {"saturn", {}},
        {"gw", {".mgw"}},
        {"scummvm", {}},
        {"arcade", {}},
        {"flash", {".swf"}},
        {"easyrpg", {".ldb", ".easyrpg"}},
        {"mkxpz", {".mkxpz"}},
    };
    return systems;
}

inline bool is_system_name(const std::string& name) {
    for (auto& [s, _] : SYSTEMS()) {
        if (s == name) {
            return true;
        }
    }
    return false;
}

inline const std::map<std::string, std::string>& FOLDER_SYSTEMS() {
    static const std::map<std::string, std::string> folders = {{"md", "md"},
                                                               {"genesis", "md"},
                                                               {"megadrive", "md"},
                                                               {"mega drive", "md"},
                                                               {"c64", "c64"},
                                                               {"commodore", "c64"},
                                                               {"commodore 64", "c64"},
                                                               {"3ds", "3ds"},
                                                               {"switch", "switch"},
                                                               {"nintendo switch", "switch"},
                                                               {"psp", "psp"},
                                                               {"ps2", "ps2"},
                                                               {"dc", "dc"},
                                                               {"dreamcast", "dc"},
                                                               {"saturn", "saturn"},
                                                               {"sega saturn", "saturn"},
                                                               {"segasaturn", "saturn"},
                                                               {"ss", "saturn"},
                                                               {"scummvm", "scummvm"},
                                                               {"easyrpg", "easyrpg"},
                                                               {"mkxpz", "mkxpz"},
                                                               {"rpgmaker", "easyrpg"},
                                                               {"rpg maker", "easyrpg"},
                                                               {"rpg2000", "easyrpg"},
                                                               {"rpg2003", "easyrpg"},
                                                               {"rpgmaker2000", "easyrpg"},
                                                               {"rpgmaker2003", "easyrpg"},
                                                               {"segacd", "segacd"},
                                                               {"megacd", "segacd"},
                                                               {"mega cd", "segacd"},
                                                               {"mega-cd", "segacd"},
                                                               {"sega cd", "segacd"},
                                                               {"pico", "pico"},
                                                               {"sega pico", "pico"},
                                                               {"coleco", "coleco"},
                                                               {"colecovision", "coleco"},
                                                               {"intellivision", "intellivision"},
                                                               {"intv", "intellivision"},
                                                               {"msx", "msx"},
                                                               {"msx1", "msx"},
                                                               {"msx2", "msx"},
                                                               {"cpc", "cpc"},
                                                               {"amstrad", "cpc"},
                                                               {"amstrad cpc", "cpc"},
                                                               {"amstradcpc", "cpc"},
                                                               {"pce", "pce"},
                                                               {"pc engine", "pce"},
                                                               {"pcengine", "pce"},
                                                               {"tg16", "pce"},
                                                               {"turbografx", "pce"},
                                                               {"turbografx-16", "pce"},
                                                               {"pcecd", "pcecd"},
                                                               {"pce-cd", "pcecd"},
                                                               {"pc engine cd", "pcecd"},
                                                               {"tg16cd", "pcecd"},
                                                               {"turbografx-cd", "pcecd"},
                                                               {"atari", "atari"},
                                                               {"atari2600", "atari"},
                                                               {"atari 2600", "atari"},
                                                               {"2600", "atari"},
                                                               {"atari7800", "atari7800"},
                                                               {"atari 7800", "atari7800"},
                                                               {"7800", "atari7800"},
                                                               {"atari5200", "atari5200"},
                                                               {"atari 5200", "atari5200"},
                                                               {"5200", "atari5200"},
                                                               {"lynx", "lynx"},
                                                               {"atarilynx", "lynx"},
                                                               {"atari lynx", "lynx"},
                                                               {"wonderswan", "wonderswan"},
                                                               {"wonderswan color", "wonderswan"},
                                                               {"wonderswancolor", "wonderswan"},
                                                               {"ws", "wonderswan"},
                                                               {"wsc", "wonderswan"},
                                                               {"wswan", "wonderswan"},
                                                               {"ngp", "ngp"},
                                                               {"ngpc", "ngp"},
                                                               {"neogeopocket", "ngp"},
                                                               {"neo geo pocket", "ngp"},
                                                               {"neo geo pocket color", "ngp"},
                                                               {"neogeopocketcolor", "ngp"},
                                                               {"vb", "vb"},
                                                               {"virtualboy", "vb"},
                                                               {"virtual boy", "vb"},
                                                               {"amiga", "amiga"},
                                                               {"dos", "dos"},
                                                               {"msdos", "dos"},
                                                               {"ms-dos", "dos"},
                                                               {"pc", "dos"},
                                                               {"dosbox", "dos"},
                                                               {"pico8", "pico8"},
                                                               {"pico-8", "pico8"},
                                                               {"fake08", "pico8"},
                                                               {"arcade", "arcade"},
                                                               {"mame", "arcade"},
                                                               {"mame2003", "arcade"},
                                                               {"mame2003-plus", "arcade"},
                                                               {"mame2003plus", "arcade"},
                                                               {"fbneo", "arcade"},
                                                               {"fba", "arcade"},
                                                               {"finalburn", "arcade"},
                                                               {"neogeo", "arcade"},
                                                               {"cps1", "arcade"},
                                                               {"cps2", "arcade"},
                                                               {"cps3", "arcade"},
                                                               {"flash", "flash"},
                                                               {"adobe flash", "flash"},
                                                               {"flashpoint", "flash"},
                                                               {"swf", "flash"},
                                                               {"fc", "nes"},
                                                               {"sfc", "snes"},
                                                               {"ps", "psx"},
                                                               {"mdcd", "segacd"},
                                                               {"sega32x", "md"},
                                                               {"gg", "gg"},
                                                               {"a2600", "atari"},
                                                               {"a5200", "atari5200"},
                                                               {"a7800", "atari7800"},
                                                               {"famicom", "nes"},
                                                               {"superfamicom", "snes"},
                                                               {"mastersystem", "sms"},
                                                               {"gamegear", "gg"},
                                                               {"ps1", "psx"},
                                                               {"playstation", "psx"},
                                                               {"zxspectrum", "zx"},
                                                               {"zxnext", "zxnext"},
                                                               {"zxspectrumnext", "zxnext"},
                                                               {"zx spectrum next", "zxnext"},
                                                               {"pcenginecd", "pcecd"},
                                                               {"wswanc", "wonderswan"},
                                                               {"gameandwatch", "gw"}};
    return folders;
}

inline const Strings DISK_EXTENSIONS = {".d64", ".g64", ".d71", ".d81"};
inline const Strings SEGACD_DISCS = {".cue", ".chd", ".m3u", ".iso"};
inline const Strings PCECD_DISCS = {".cue", ".chd", ".m3u", ".ccd", ".toc"};

// FOLDER_EXTENSIONS; ANY_FILE is {"*"}.
inline const std::map<std::string, Strings>& FOLDER_EXTENSIONS() {
    static const std::map<std::string, Strings> e = {
        {"md", {".bin"}},
        {"c64", {".tap", ".m3u"}},
        {"3ds", {".cia"}}, // anywhere else a .cia is DSiWare
        {"psp", {".pbp", ".chd"}},
        {"ps2", {".iso", ".cso", ".isz", ".chd", ".cue", ".elf"}},
        {"dc", {".chd", ".cue", ".m3u"}},
        {"saturn", {".chd", ".cue", ".m3u", ".iso", ".ccd", ".mds"}},
        {"scummvm", {"*"}},
        {"segacd", SEGACD_DISCS},
        {"pico", {".md", ".bin", ".gen", ".smd"}},
        {"coleco", {".rom", ".bin"}},
        {"intellivision", {".rom", ".bin"}},
        {"msx", {".rom", ".dsk", ".m3u"}},
        {"cpc", {".dsk", ".sna", ".m3u"}},
        {"pcecd", PCECD_DISCS},
        {"atari", {".bin"}},
        {"atari7800", {".bin"}},
        {"atari5200", {".bin"}},
        {"vb", {".bin"}},
        {"amiga", {".m3u"}},
        {"dos", {".zip", ".iso", ".cue", ".chd", ".ins", ".img", ".ima", ".vhd", ".m3u", ".m3u8"}},
        {"pico8", {".png"}},
        {"arcade", {".zip", ".7z"}},
        {"flash", {".zip", ".spl"}},
        {"easyrpg", {".zip", ".ldb", ".easyrpg"}},
        {"mkxpz", {".zip", ".7z", ".mkxpz"}}};
    return e;
}

inline const Strings ARCADE_SETS = {"punchout", "spnchout", "spnchotj", "armwrest", "vstennis", "wrecking",
                                    "balonfgt", "vsmahjng", "vsbball",  "vsbballj", "vsbbalja", "iceclmrj"};

inline const std::map<std::string, std::string>& LIBRETRO_CORES() {
    static const std::map<std::string, std::string> c = {{"nes", "fceumm"},
                                                         {"snes", "snes9x"},
                                                         {"md", "picodrive"},
                                                         {"sms", "picodrive"},
                                                         {"gg", "picodrive"},
                                                         {"sg", "picodrive"},
                                                         {"segacd", "picodrive"},
                                                         {"pico", "picodrive"},
                                                         {"coleco", "gearcoleco"},
                                                         {"intellivision", "freeintv"},
                                                         {"msx", "bluemsx"},
                                                         {"cpc", "cap32"},
                                                         {"pce", "mednafen_pce_fast"},
                                                         {"pcecd", "mednafen_pce_fast"},
                                                         {"atari", "stella2014"},
                                                         {"atari7800", "prosystem"},
                                                         {"atari5200", "a5200"},
                                                         {"lynx", "handy"},
                                                         {"wonderswan", "mednafen_wswan"},
                                                         {"ngp", "mednafen_ngp"},
                                                         {"vb", "mednafen_vb"},
                                                         {"amiga", "puae"},
                                                         {"dos", "dosbox_pure"},
                                                         {"pico8", "fake08"},
                                                         {"psx", "pcsx_rearmed"},
                                                         {"n64", "mupen64plus_next"},
                                                         {"zx", "fuse"},
                                                         {"zxnext", "nexplay"},
                                                         {"c64", "vice_x64"},
                                                         {"psp", "ppsspp"},
                                                         {"ps2", "play"},
                                                         {"dc", "flycast"},
                                                         {"saturn", "yabasanshiro"},
                                                         {"gw", "gw"},
                                                         {"scummvm", "scummvm"},
                                                         {"arcade", "fbneo"},
                                                         {"flash", "ruffle"},
                                                         {"easyrpg", "easyrpg"},
                                                         {"mkxpz", "mkxp-z"}};
    return c;
}

inline const std::map<std::string, std::string> LIBRETRO_SYSTEM_DIRS = {{"psp", "/usr/share/libretro"},
                                                                        {"scummvm", "/usr/share/libretro"}};
inline const fs::path LIBRETRO_DIR = "/usr/lib/libretro";
inline const std::map<std::string, fs::path> SYSTEM_FILES = {{"msx", "/usr/share/libretro/bluemsx"}};
inline const Strings MGBA_SYSTEMS = {"gba", "gbc", "gb"};
inline const Strings FITS = {"sharp", "integer", "smooth", "4:3"};
inline const Strings SECONDS = {"companion", "off", "swap", "info", "keyboard"};
inline const Strings PALETTES = {"dmg", "pocket", "light", "color", "greys"};
inline const Strings CORRECTIONS = {"gbc", "gbc-dim", "vivid"};
inline const std::map<std::string, long long> SYSTEM_SHADERS = {
    {"gba", 30}, {"gb", 31}, {"gbc", 32},    {"3ds", 0},     {"psp", 0},   {"zxnext", 0},
    {"ps2", 0},  {"gw", 0},  {"scummvm", 0}, {"easyrpg", 0}, {"mkxpz", 0}, {"switch", 0}};

inline const std::map<std::string, std::set<long long>>& SCREENS() {
    static const std::map<std::string, std::set<long long>> s = {
        {"nds", {4, 6, 8, 9, 11, 12, 14, 21, 22}}, {"gba", {29, 30, 33, 34}}, {"gb", {31}}, {"gbc", {32}}};
    return s;
}

inline const std::map<std::string, std::string>& FRAMES() {
    static const std::map<std::string, std::string> f = {
        {"off", ""},
        {"dmg", "gb"},
        {"dmg-red", "gb"},
        {"dmg-yellow", "gb"},
        {"dmg-green", "gb"},
        {"dmg-blue", "gb"},
        {"dmg-black", "gb"},
        {"dmg-screen", "gb"},
        {"pocket-silver", "gb"},
        {"pocket-black", "gb"},
        {"pocket-yellow", "gb"},
        {"pocket-red", "gb"},
        {"pocket-green", "gb"},
        {"pocket-blue", "gb"},
        {"pocket-pink", "gb"},
        {"pocket-screen", "gb"},
        {"gbc-berry", "gbc"},
        {"gbc-grape", "gbc"},
        {"gbc-kiwi", "gbc"},
        {"gbc-dandelion", "gbc"},
        {"gbc-teal", "gbc"},
        {"gbc-atomic-purple", "gbc"},
        {"gbc-screen", "gbc"},
        {"indigo", "gba"},
        {"glacier", "gba"},
        {"black", "gba"},
        {"platinum", "gba"},
        {"arctic", "gba"},
        {"fuchsia", "gba"},
        {"spice", "gba"},
        {"sp-cobalt", "gba"},
        {"sp-onyx", "gba"},
        {"sp-platinum", "gba"},
        {"sp-cobalt-screen", "gba"},
        {"sp-onyx-screen", "gba"},
        {"sp-platinum-screen", "gba"},
        {"bar", "gba"},
        {"ngpc-silver", "ngp"},
        {"ngpc-black", "ngp"},
        {"wsc-white", "wonderswan"},
        {"wsc-blue", "wonderswan"},
        {"gg", "gg"},
        {"lynx", "lynx"},
        {"psp-black", "psp"},
        {"psp-white", "psp"},
        {"nes", "nes"},
        {"snes", "snes"},
        {"md", "md,segacd,pico"},
        {"sms", "sms,sg"},
        {"pce", "pce,pcecd"},
        {"neo", "neo"},
        {"psx", "psx"},
        {"n64", "n64"},
        {"saturn", "saturn"},
        {"dc", "dc"},
        {"atari", "atari"},
        {"atari7800", "atari7800"},
        {"atari5200", "atari5200"},
        {"coleco", "coleco"},
        {"intellivision", "intellivision"},
        {"msx", "msx"},
        {"cpc", "cpc"},
        {"zx", "zx"},
        {"c64", "c64"},
        {"amiga", "amiga"},
        {"pico8", "pico8"},
        {"vb", "vb"},
        {"arcade", "arcade"},
        {"mvs", "neo"},
        {"vectrex", "vectrex"},
        {"tv-grey", "nes,snes,md,segacd,pico,sms,sg,pce,pcecd,neo,psx,n64,saturn,dc,msx,cpc,zx,zxnext,c64,atari7800"},
        {"tv-wood", "nes,sms,sg,atari,atari5200,coleco,intellivision,pico"},
        {"monitor", "dos,msx,cpc,zx,zxnext,c64,amiga,scummvm,flash,easyrpg"},
        {"ctr-dark", "3ds"},
        {"ctr-cosmos", "3ds"},
        {"ctr-aqua", "3ds"},
        {"ctr-flame", "3ds"},
        {"ctr-pink", "3ds"},
        {"ctr-white", "3ds"},
        {"ctr-midnight", "3ds"}};
    return f;
}

// An app's file, or an archive of its parts (runtime/android_apk.py).
inline bool is_android_suffix(const std::string& suffix) {
    return suffix == ".apk" || suffix == ".apks" || suffix == ".xapk" || suffix == ".apkm";
}

inline std::optional<std::string> system_of_name(const std::string& name) {
    if (lower(py_name(name)) == "app.ini") {
        return std::string("apps");
    }
    auto suffix = py_suffix_lower(name);
    if (suffix == ".sh") {
        return std::string("ports");
    }
    if (is_android_suffix(suffix)) {
        return std::string("android");
    }
    for (auto& [system, suffixes] : SYSTEMS()) {
        if (contains(suffixes, suffix)) {
            return system;
        }
    }
    return std::nullopt;
}

inline std::optional<std::string> folder_system(const fs::path& folder) {
    auto name = lower(py_name(folder));
    if (name == "pico" && py_name(py_parent(folder)) == "Roms") {
        return std::string("pico8");
    }
    auto it = FOLDER_SYSTEMS().find(name);
    if (it == FOLDER_SYSTEMS().end()) {
        return std::nullopt;
    }
    return it->second;
}

inline std::optional<std::string> system_of_folder(const fs::path& rom, const std::string& name) {
    auto suffix = py_suffix_lower(name);
    for (auto& folder : py_parents(rom)) {
        auto system = folder_system(folder);
        if (!system) {
            continue;
        }
        if (*system == "md" && contains(SEGACD_DISCS, suffix)) {
            return std::string("segacd");
        }
        if (*system == "pce" && contains(PCECD_DISCS, suffix)) {
            return std::string("pcecd");
        }
        auto it = FOLDER_EXTENSIONS().find(*system);
        if (it != FOLDER_EXTENSIONS().end() &&
            ((it->second.size() == 1 && it->second[0] == "*") || contains(it->second, suffix))) {
            return system;
        }
    }
    return std::nullopt;
}

inline std::optional<std::string> system_of_games_folder(const fs::path& rom) {
    for (auto& folder : py_parents(rom)) {
        auto name = lower(py_name(folder));
        if (name == "nds") {
            return std::string("nds");
        }
        if (folder_system(folder) == std::optional<std::string>("pico8")) {
            return std::string("pico8");
        }
        if (is_system_name(name)) {
            return name;
        }
        auto it = FOLDER_SYSTEMS().find(name);
        if (it != FOLDER_SYSTEMS().end()) {
            return it->second;
        }
    }
    return std::nullopt;
}

// play_options.system_of
inline std::string system_of(const fs::path& rom) {
    if (lower(py_name(rom)) == "app.ini") {
        return "apps";
    }
    auto name = py_name(rom);
    auto system = system_of_folder(rom, name);
    if (!system) {
        system = system_of_name(name);
    }
    if (system) {
        return *system;
    }
    auto suffix = py_suffix_lower(rom);
    if (suffix == ".zip") {
        try {
            ZipReader archive(rom);
            static const Strings sheets = {".m3u", ".cue", ".ccd", ".toc", ".chd"};
            auto names = archive.namelist();
            std::stable_sort(names.begin(), names.end(), [](const std::string& a, const std::string& b) {
                return contains(sheets, py_suffix_lower(a)) && !contains(sheets, py_suffix_lower(b));
            });
            for (auto& n : names) {
                auto s = system_of_folder(rom, n);
                if (!s) {
                    s = system_of_name(n);
                }
                if (s && *s != "apps") {
                    return *s;
                }
            }
        } catch (const OsError&) {
        } catch (const BadZip&) {}
    }
    if (suffix == ".zip" || suffix == ".7z") {
        auto s = system_of_games_folder(rom);
        return s ? *s : "nds";
    }
    return "nds";
}

// play_options.engine_for
inline std::string engine_for_rom(const fs::path& rom) {
    auto system = system_of(rom);
    return system == "ports" || system == "apps" || system == "android" ? PORT_CORE
           : system != "nds"                                            ? PLAY_CORE
                                                                        : DS_CORE;
}

// play_options.disk_order
inline Strings disk_order(Strings names) {
    std::stable_sort(names.begin(), names.end(),
                     [](const std::string& a, const std::string& b) { return lower(a) < lower(b); });
    std::vector<std::pair<std::string, std::string>> kept;
    static const std::regex copy(R"(_[^_\]]+\])");
    for (auto& name : names) {
        auto key = lower(std::regex_replace(name, copy, "]"));
        bool seen = false;
        for (auto& [k, _] : kept) {
            if (k == key) {
                seen = true;
            }
        }
        if (!seen) {
            kept.emplace_back(key, name);
        }
    }
    Strings out;
    for (auto& [_, v] : kept) {
        out.push_back(v);
    }
    static const std::regex loads(R"(\b(load|boot))", std::regex::icase);
    std::stable_sort(out.begin(), out.end(), [](const std::string& a, const std::string& b) {
        return std::regex_search(a, loads) && !std::regex_search(b, loads);
    });
    return out;
}

// play_options.unpacked_disks (data: the player root)
inline fs::path unpacked_disks(const fs::path& rom, const fs::path& data) {
    if (py_suffix_lower(rom) != ".zip" || system_of(rom) != "c64") {
        return rom;
    }
    try {
        ZipReader archive(rom);
        std::map<std::string, const ZipEntry*> disks;
        for (auto& item : archive.entries) {
            if (item.is_dir() || !contains(DISK_EXTENSIONS, py_suffix_lower(item.filename))) {
                continue;
            }
            auto name = item.filename;
            std::replace(name.begin(), name.end(), '\\', '/');
            disks[py_name(name)] = &item;
        }
        if (disks.size() < 2) {
            return rom;
        }
        Strings names;
        for (auto& [n, _] : disks) {
            names.push_back(n);
        }
        auto order = disk_order(names);
        auto folder = data / "cache" / "disks" / game_key(rom);
        make_dirs(folder);
        for (auto& name : order) {
            auto target = folder / name;
            // kept once there: the game writes its high scores to its disk
            if (!is_file(target) || (uint64_t)size_of(target) != disks[name]->file_size) {
                auto pending = with_name(target, py_name(target) + ".tmp");
                write_then_replace(pending, target, archive.read(*disks[name]));
            }
        }
        auto listing = folder / (py_stem(rom) + ".m3u");
        std::string content;
        for (auto& name : order) {
            content += name + "\n";
        }
        std::ofstream(listing, std::ios::binary | std::ios::trunc) << content;
        return listing;
    } catch (const OsError&) {
        return rom;
    } catch (const BadZip&) {
        return rom;
    }
}

// play_options.shader_fits / shader_for
inline bool shader_fits(const fs::path& rom, long long shader) {
    auto system = system_of(rom);
    if (shader == 0 || shader == 1 || shader == 35 || shader == 36) {
        return true;
    }
    auto it = SCREENS().find(system);
    if (it != SCREENS().end() && it->second.count(shader)) {
        return true;
    }
    if (system != "nds" && system != "3ds" && system != "psp") {
        return false;
    }
    for (auto& [_, screens] : SCREENS()) {
        if (screens.count(shader)) {
            return false;
        }
    }
    return true;
}

inline long long shader_for(const fs::path& rom, long long own, long long fallback, long long system_choice = -1) {
    if (own >= 0 && shader_fits(rom, own)) {
        return own;
    }
    if (system_choice >= 0 && shader_fits(rom, system_choice)) {
        return system_choice;
    }
    auto it = SYSTEM_SHADERS.find(system_of(rom));
    long long chosen = it == SYSTEM_SHADERS.end() ? fallback : it->second;
    return shader_fits(rom, chosen) ? chosen : 0;
}

// play_options.libretro_core
inline std::optional<fs::path> libretro_core(const std::string& system, const fs::path& game = {}) {
    auto it = LIBRETRO_CORES().find(system);
    std::string name = it == LIBRETRO_CORES().end() ? "" : it->second;
    if (system == "arcade" && !game.empty() && contains(ARCADE_SETS, lower(py_stem(game)))) {
        name = "mame2003_plus";
    }
    if (name.empty()) {
        return std::nullopt;
    }
    if (system == "mkxpz") {
        auto prototype = fs::path("/data/rgds/engines/mkxp-z") / (name + "_libretro.so");
        if (is_file(prototype)) {
            return prototype;
        }
    }
    auto path = LIBRETRO_DIR / (name + "_libretro.so");
    return is_file(path) ? std::optional<fs::path>(path) : std::nullopt;
}

// play_options.provide_system_files
inline void provide_system_files(const std::string& system, const fs::path& bios) {
    auto it = SYSTEM_FILES.find(system);
    if (it == SYSTEM_FILES.end() || !is_dir(it->second)) {
        return;
    }
    std::vector<fs::path> paths;
    std::error_code ec;
    for (auto i = fs::recursive_directory_iterator(it->second, ec); !ec && i != fs::recursive_directory_iterator();
         i.increment(ec)) {
        paths.push_back(i->path());
    }
    std::sort(paths.begin(), paths.end(), [](const fs::path& a, const fs::path& b) { return S(a) < S(b); });
    for (auto& path : paths) {
        auto target = bios / path.lexically_relative(it->second);
        try {
            if (is_dir(path)) {
                make_dirs(target);
            } else if (!path_exists(target)) {
                make_dirs(py_parent(target));
                copy_bytes(path, target);
            }
        } catch (const OsError&) {
            // a full or read-only card: the core says what it misses
        }
    }
}

inline fs::path frames_folder(const fs::path& data, const fs::path& rom) {
    return device_root(data) / "frames" / system_of(rom);
}

inline bool frame_fits(const fs::path& data, const std::string& system, const std::string& frame) {
    auto it = FRAMES().find(frame);
    if (it != FRAMES().end() && (it->second.empty() || contains(split(it->second, ','), system))) {
        return true;
    }
    if (frame.empty() || frame.size() > 64 || frame.find('/') != std::string::npos || frame[0] == '.') {
        return false;
    }
    return is_file(device_root(data) / "frames" / system / (frame + ".png"));
}

// play_options.system_defaults: only the keys that are set and valid; "filter" as text of an int.
inline Fields system_defaults(const fs::path& data, const std::string& system) {
    auto fields = read_fields(data / "system-defaults" / (system + ".ini"));
    Fields chosen;
    auto f = [&](const char* k) {
        return get(fields, k);
    };
    if (contains(FITS, f("fit"))) {
        chosen["fit"] = f("fit");
    }
    if (contains(SECONDS, f("second"))) {
        chosen["second"] = f("second");
    }
    if (!f("frame").empty() && frame_fits(data, system, f("frame"))) {
        chosen["frame"] = f("frame");
    }
    if (contains(PALETTES, f("palette"))) {
        chosen["palette"] = f("palette");
    }
    if (contains(CORRECTIONS, f("colour"))) {
        chosen["colour"] = f("colour");
    }
    auto filter = strip(f("filter"));
    if (is_digits(filter)) {
        chosen["filter"] = std::to_string(std::stoll(filter));
    }
    return chosen;
}

inline long long defaults_filter(const Fields& chosen) {
    auto it = chosen.find("filter");
    return it == chosen.end() ? -1 : std::stoll(it->second);
}

// play_options.view: fit, second, frame, palette, colour, scale.
struct View {
    std::string fit, second, frame, palette, colour;
    std::string scale = tanuki::default_scale;
};

inline View view(const fs::path& data, const fs::path& rom) {
    auto fields = read_fields(data / "library" / game_key(rom) / "play.ini");
    auto system = system_of(rom);
    auto defaults = system_defaults(data, system);
    View v{"sharp", "companion", "off", PALETTES[0], CORRECTIONS[0], tanuki::default_scale};
    auto pick = [&](const Fields& from) {
        if (contains(FITS, get(from, "fit"))) {
            v.fit = get(from, "fit");
        }
        if (contains(SECONDS, get(from, "second"))) {
            v.second = get(from, "second");
        }
        if (from.count("frame")) {
            v.frame = get(from, "frame");
        }
        if (contains(PALETTES, get(from, "palette"))) {
            v.palette = get(from, "palette");
        }
        if (contains(CORRECTIONS, get(from, "colour"))) {
            v.colour = get(from, "colour");
        }
    };
    pick(defaults);
    auto own = fields;
    if (!get(own, "frame").empty() && !frame_fits(data, system, get(own, "frame"))) {
        own.erase("frame");
    }
    if (get(own, "frame").empty()) {
        own.erase("frame");
    }
    pick(own);
    auto scale = strip(get(fields, "scale"));
    v.scale = tanuki::valid_choice(scale) ? scale : tanuki::default_scale;
    return v;
}

inline long long index_of(const Strings& v, const std::string& s) {
    return std::find(v.begin(), v.end(), s) - v.begin();
}

// ---- emulator_profiles.py ----------------------------------------------------------------------------------------

// 25: 2.5x; 0: Automatic, the engine picks 2x to 4x while it runs.
inline const std::vector<long long> RGDS_SCALES = {0, 1, 2, 25, 3, 4, 5};

struct GameOptions {
    long long core, rgds_direct, filter, rgds_scale, rgds_smooth, rgds_2d, rgds_adaptive, integer_scale, frameskip;
};

inline long long bounded(const Fields& fields, const std::string& key, long long fallback, long long low,
                         long long high) {
    auto it = fields.find(key);
    if (it == fields.end()) {
        return fallback >= low && fallback <= high ? fallback : fallback;
    }
    auto value = parse_int(it->second);
    if (!value) {
        return fallback;
    }
    return *value >= low && *value <= high ? *value : fallback;
}

// emulator_profiles.game_options (data: the player root)
inline GameOptions game_options(const fs::path& app, const fs::path& data, const fs::path& rom) {
    auto defaults = read_fields(data / "preferences.ini");
    for (auto& [k, v] : read_fields(data / "ui.ini")) {
        defaults[k] = v;
    }
    auto folder = data / "library" / game_key(rom);
    auto local = read_fields(folder / "game.ini");
    long long shaders = (long long)shader_catalog(app).size();
    // Direct display: a game's 0/1 wins over the global choice; -1 follows it. Off by default.
    auto direct = bounded(read_fields(folder / "display.ini"), "direct", -1, -1, 1);
    if (direct < 0) {
        direct = bounded(local, "rgds_direct", -1, -1, 1);
    }
    if (direct < 0) {
        direct = bounded(read_fields(data / "display.ini"), "direct", bounded(defaults, "rgds_direct", 0, 0, 1), 0, 1);
    }
    GameOptions o{};
    o.core = bounded(local, "core", -1, -1, (long long)CORES().size() - 1);
    o.rgds_direct = direct;
    o.filter = bounded(local, "filter", bounded(defaults, "filter", 0, 0, shaders - 1), -1, shaders - 1);
    auto scale = bounded(local, "rgds_scale", 1, 0, 25);
    o.rgds_scale = std::find(RGDS_SCALES.begin(), RGDS_SCALES.end(), scale) != RGDS_SCALES.end() ? scale : 1;
    o.rgds_smooth = bounded(local, "rgds_smooth", 1, 0, 1);
    // Sharp (1) and Smooth (2) left the menu: a saved choice becomes Crisp (3).
    auto mode = bounded(local, "rgds_2d", 0, 0, 5);
    o.rgds_2d = mode == 1 || mode == 2 ? 3 : mode;
    o.rgds_adaptive = bounded(local, "rgds_adaptive", 1, 0, 1);
    o.integer_scale = bounded(local, "integer_scale", bounded(defaults, "integer_scale", 0, 0, 2), 0, 2);
    o.frameskip = bounded(local, "frameskip", 0, 0, 3);
    return o;
}

inline long long display_filter(const fs::path& app, const fs::path& data, const fs::path& rom) {
    auto choices = game_options(app, data, rom);
    if (choices.filter >= 0) {
        return choices.filter;
    }
    auto defaults = read_fields(data / "preferences.ini");
    for (auto& [k, v] : read_fields(data / "ui.ini")) {
        defaults[k] = v;
    }
    auto value = parse_int(get(defaults, "filter", "0"));
    if (!value) {
        return 0;
    }
    return *value >= 0 && *value < (long long)shader_catalog(app).size() ? *value : 0;
}

// emulator_profiles.policy: (auto load, auto save)
inline std::pair<bool, bool> policy(const fs::path& data) {
    auto fields = read_fields(data / "preferences.ini");
    return {get(fields, "auto_load", "1") != "0", get(fields, "auto_save", "1") != "0"};
}

inline const Strings LOGICAL = {"a", "b", "x", "y", "l", "r", "start", "select", "up", "down", "left", "right"};

// emulator_profiles.DS_INPUT_PROFILE
inline IniUpdates ds_input_profile() {
    IniUpdates profile;
    IniFile::Section keys;
    for (auto& name : LOGICAL) {
        keys.emplace_back(name, "none");
    }
    profile.emplace_back("keys", keys);
    profile.emplace_back("pad", IniFile::Section{{"a", "a"},
                                                 {"b", "b"},
                                                 {"x", "x"},
                                                 {"y", "y"},
                                                 {"l", "leftshoulder"},
                                                 {"r", "rightshoulder"},
                                                 {"start", "start"},
                                                 {"select", "back"},
                                                 {"up", "dpup"},
                                                 {"down", "dpdown"},
                                                 {"left", "dpleft"},
                                                 {"right", "dpright"},
                                                 {"face_fix", "off"},
                                                 {"stylus_button", "rightstick"},
                                                 {"stick_dpad", "none"},
                                                 {"stick_face", "none"},
                                                 {"stylus_axis", "right"},
                                                 {"stylus_button.alt", "none"},
                                                 {"stylus_dpad", "none"}});
    static const Strings hotkeys = {
        "quit",        "pause",       "fast_forward",    "fast_forward_toggle", "save_state", "load_state",
        "slot_next",   "slot_prev",   "volume_up",       "volume_down",         "mute",       "layout_next",
        "layout_prev", "screen_swap", "pip_corner_next", "fullscreen",          "screenshot", "lid",
        "mic",         "fps",         "modifier"};
    for (auto section : {"hotkeys", "padhotkeys"}) {
        IniFile::Section s;
        for (auto& name : hotkeys) {
            s.emplace_back(name, "none");
        }
        for (auto& name : hotkeys) {
            if (name != "modifier") {
                s.emplace_back(name + ".alt", "none");
            }
        }
        profile.emplace_back(section, s);
    }
    auto& hk = profile[2].second;
    for (auto& [k, v] : hk) {
        if (k == "save_state") {
            v = "F5";
        } else if (k == "load_state") {
            v = "F7";
        } else if (k == "fast_forward_toggle") {
            v = "Tab";
        } else if (k == "mic") {
            v = "m";
        } else if (k == "lid") {
            v = "l";
        }
    }
    for (auto& [k, v] : profile[3].second) {
        if (k == "mic") {
            v = "leftstick";
        }
    }
    return profile;
}

// emulator_profiles.dsperate_input_profile: pins RG DS Core's input aliases after the engine's per-game layers.
inline void apply_ds_profile(const fs::path& home, const fs::path& config, const fs::path& rom,
                             const IniUpdates& profile) {
    section_config(config, profile);
    auto native = home / ".config/dsperate/games";
    std::set<std::string> paths = {S(native / (py_stem(rom) + ".ini"))};
    if (is_file(rom)) {
        std::ifstream in(rom, std::ios::binary);
        in.seekg(12);
        char raw[4];
        in.read(raw, 4);
        std::string code;
        for (std::streamsize i = 0; i < in.gcount(); i++) {
            unsigned char c = static_cast<unsigned char>(raw[i]);
            code += c >= 32 && c < 127 && c != '/' ? char(c) : '_';
        }
        paths.insert(S(native / (code + ".ini")));
    }
    for (auto& path : paths) {
        if (is_file(path)) {
            section_config(path, profile);
        }
    }
}

inline void dsperate_input_profile(const fs::path& home, const fs::path& config, const fs::path& rom,
                                   const IniUpdates& extra, bool pen_stick) {
    auto profile = ds_input_profile();
    for (auto& [k, v] : profile[1].second) {
        if (k == "stylus_axis") {
            v = pen_stick ? "right" : "none";
        }
    }
    for (auto& [name, section] : extra) {
        bool replaced = false;
        for (auto& [n, s] : profile) {
            if (n == name) {
                s = section;
                replaced = true;
            }
        }
        if (!replaced) {
            profile.emplace_back(name, section);
        }
    }
    apply_ds_profile(home, config, rom, profile);
}

// ---- controls.py (the stick bindings a plan reads) ---------------------------------------------------------------

inline const Strings STICK_KEYS = {"stick_left_up",  "stick_left_down",  "stick_left_left",  "stick_left_right",
                                   "stick_right_up", "stick_right_down", "stick_right_left", "stick_right_right"};

inline Fields control_sticks(const fs::path& data, const fs::path& rom) {
    Fields profile = {{"stick_left_up", "up"},       {"stick_left_down", "down"},  {"stick_left_left", "left"},
                      {"stick_left_right", "right"}, {"stick_right_up", "none"},   {"stick_right_down", "none"},
                      {"stick_right_left", "none"},  {"stick_right_right", "none"}};
    auto merge = [&](const Fields& fields) {
        if (get(fields, "schema", "1") != "1") {
            return;
        }
        for (auto& key : STICK_KEYS) {
            auto value = get(fields, key, "\x01");
            if (contains(LOGICAL, value) || value == "none") {
                profile[key] = value;
            }
        }
    };
    merge(read_fields(device_root(data) / "controls.ini"));
    auto local = read_fields(player_root(data) / "library" / game_key(rom) / "controls.ini");
    if (get(local, "inherit", "0") != "1") {
        merge(local);
    }
    return profile;
}

inline const std::map<std::string, Strings> GAME_TRIGGERS = {{"ps2", {"l2", "r2"}},    {"dc", {"l2", "r2"}},
                                                             {"saturn", {"l2", "r2"}}, {"psx", {"l2", "r2"}},
                                                             {"amiga", {"l2", "r2"}},  {"n64", {"l2"}}};

// ---- dsiware.py --------------------------------------------------------------------------------------------------

struct DsiwareUnreadable : LaunchError {
    using LaunchError::LaunchError;
};

inline const Strings DSI_SUFFIXES = {".nds", ".dsi", ".srl", ".cia"};
inline const std::string NEEDS_BIOS = "DSiWare needs the DS and DSi BIOS files in the BIOS folder";

inline const std::vector<std::pair<std::string, std::pair<Strings, long long>>>& BIOS_FILES() {
    static const std::vector<std::pair<std::string, std::pair<Strings, long long>>> b = {
        {"bios9", {{"bios9.bin", "biosnds9.bin", "nds_bios_arm9.bin"}, 4096}},
        {"bios7", {{"bios7.bin", "biosnds7.bin", "nds_bios_arm7.bin"}, 16384}},
        {"bios9i", {{"dsi_bios9.bin", "biosdsi9.bin", "bios9i.bin", "bios9dsi.bin"}, 65536}},
        {"bios7i", {{"dsi_bios7.bin", "biosdsi7.bin", "bios7i.bin", "bios7dsi.bin"}, 65536}}};
    return b;
}

// An open game file and where the SRL sits in it.
struct Srl {
    int fd = -1;
    uint64_t offset = 0, length = 0;
    Srl() = default;
    Srl(const Srl&) = delete;
    Srl& operator=(const Srl&) = delete;

    Srl(Srl&& o) noexcept : fd(o.fd), offset(o.offset), length(o.length) { o.fd = -1; }

    ~Srl() {
        if (fd >= 0) {
            ::close(fd);
        }
    }

    std::string read(uint64_t at, size_t n) const {
        std::string out(n, '\0');
        size_t done = 0;
        while (done < n) {
            auto r = ::pread(fd, out.data() + done, n - done, off_t(at + done));
            if (r < 0) {
                if (errno == EINTR) {
                    continue;
                }
                throw_errno("read");
            }
            if (r == 0) {
                break;
            }
            done += size_t(r);
        }
        out.resize(done);
        return out;
    }
};

inline uint64_t le(const std::string& s, size_t at, size_t n) {
    uint64_t v = 0;
    for (size_t i = 0; i < n && at + i < s.size(); i++) {
        v |= uint64_t(static_cast<unsigned char>(s[at + i])) << (8 * i);
    }
    return v;
}

inline uint64_t be(const std::string& s, size_t at, size_t n) {
    uint64_t v = 0;
    for (size_t i = 0; i < n && at + i < s.size(); i++) {
        v = v << 8 | static_cast<unsigned char>(s[at + i]);
    }
    return v;
}

// dsiware.srl_span
inline void srl_span(Srl& srl, uint64_t size) {
    auto head = srl.read(0, 0x20);
    if (head.size() < 0x20 || le(head, 0, 4) != 0x2020) {
        srl.offset = 0;
        srl.length = size;
        return;
    }
    auto align = [](uint64_t v) {
        return (v + 0x3f) & ~uint64_t(0x3f);
    };
    auto word = [&](size_t at) {
        return le(head, at, 4);
    };
    uint64_t tmd = align(align(align(word(0)) + word(8)) + word(12));
    uint64_t content = align(tmd + word(16));
    uint64_t length = le(head, 24, 8);
    uint64_t signature = be(srl.read(tmd, 4), 0, 4);
    uint64_t record = signature == 0x00010001 ? tmd + 0x1e4 : tmd + 0x204 + 0x900;
    auto chunk = srl.read(record, 0x10);
    if ((signature != 0x00010001 && signature != 0x00010004) || chunk.size() < 0x10 || content + length > size) {
        throw DsiwareUnreadable("This .cia is not a DSiWare file");
    }
    if (be(chunk, 6, 2) & 1) {
        throw DsiwareUnreadable("This .cia is encrypted: copy the decrypted DSiWare file instead");
    }
    srl.offset = content;
    srl.length = std::min(length, be(chunk, 8, 8));
}

// dsiware.open_srl for a loose game file (a .zip never reaches here: resolve_rom unpacks it). nullopt: not a game.
inline std::optional<Srl> open_srl(const fs::path& path) {
    auto suffix = py_suffix_lower(path);
    if (suffix == ".zip") {
        throw Unsupported("DSiWare checks inside a .zip are not supported");
    }
    if (!contains(DSI_SUFFIXES, suffix)) {
        return std::nullopt;
    }
    Srl srl;
    srl.fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (srl.fd < 0) {
        throw_errno(S(path));
    }
    struct stat st{};
    ::fstat(srl.fd, &st);
    srl_span(srl, uint64_t(st.st_size));
    return srl;
}

// dsiware.read_header: nullopt when no DS game or too short; DsiwareUnreadable propagates.
inline std::optional<std::string> read_header(const fs::path& path, size_t length = 0x1000) {
    try {
        auto srl = open_srl(path);
        if (!srl) {
            return std::nullopt;
        }
        auto header = srl->read(srl->offset, size_t(std::min<uint64_t>(length, srl->length)));
        return header.size() == length ? std::optional<std::string>(header) : std::nullopt;
    } catch (const OsError&) {
        return std::nullopt;
    }
}

// dsiware.kind: "dsi", "both" or "" (a DS game).
inline std::string dsiware_kind(const fs::path& path) {
    std::optional<std::string> header;
    try {
        header = read_header(path);
    } catch (const DsiwareUnreadable&) {
        return "dsi";
    }
    if (!header || !((*header)[0x12] & 2)) {
        return "";
    }
    if (le(*header, 0x234, 4) != 0x00030004) {
        return ""; // a DSi-enhanced cartridge
    }
    return ((*header)[0x12] & 3) != 3 ? "both" : "dsi";
}

inline fs::path bios_folder(const Env& env) {
    auto v = env_get(env, "RGDS_BIOS_DIR");
    return v.empty() ? fs::path("/data/rgds/bios") : fs::path(v);
}

inline std::map<std::string, fs::path> console_files(const fs::path& folder) {
    std::map<std::string, fs::path> found;
    for (auto where : {folder, folder / "nds", folder / "dsi"}) {
        std::map<std::string, fs::path> names;
        std::error_code ec;
        fs::directory_iterator it(where, ec);
        if (ec) {
            continue;
        }
        for (; it != fs::directory_iterator(); it.increment(ec)) {
            if (ec) {
                break;
            }
            if (is_file(it->path())) {
                names[lower(it->path().filename().string())] = it->path();
            }
        }
        for (auto& [key, spec] : BIOS_FILES()) {
            if (found.count(key)) {
                continue;
            }
            for (auto& name : spec.first) {
                auto p = names.find(name);
                if (p != names.end() && size_of(p->second) == spec.second) {
                    found[key] = p->second;
                    break;
                }
            }
        }
    }
    return found;
}

inline Strings save_files_names(const fs::path& saves, const std::string& code) {
    if (code.empty()) {
        return {};
    }
    return {S(saves / (code + ".pub")), S(saves / (code + ".prv"))};
}

// ---- integration.py ----------------------------------------------------------------------------------------------

// select_hooks: the bridge library, unless RGDS_DISABLE_HOOKS=1.
inline std::optional<fs::path> select_bridge(const std::string& core, const fs::path& directory) {
    if (!known_core(core)) {
        throw LaunchError("Unknown emulator: " + core);
    }
    if (getenv_opt("RGDS_DISABLE_HOOKS").value_or("") == "1") {
        return std::nullopt;
    }
    auto bridge = directory / "librgdsbridge.so";
    return is_file(bridge) ? std::optional<fs::path>(bridge) : std::nullopt;
}

// engine_libraries(environment, private, stock_independent=True)
inline void engine_libraries(Env& env, const std::vector<fs::path>& private_dirs) {
    static const Strings sdl_names = {"libSDL2-2.0.so.0", "libSDL2-2.0.so", "libSDL2.so"};
    std::vector<std::string> directories;
    for (auto& p : private_dirs) {
        directories.push_back(S(p));
    }
    const std::vector<std::string> system = {"/usr/lib", "/lib", "/usr/lib/aarch64-linux-gnu",
                                             "/lib/aarch64-linux-gnu"};
    std::optional<std::string> selected;
    auto chosen = env_get(env, "RGDS_SDL_LIBRARY");
    if (!chosen.empty() && is_file(chosen)) {
        selected = S(chosen);
    }
    if (selected) {
        for (auto& path : {*selected, S(resolve(*selected))}) {
            if (starts_with(path, "/mnt/vendor/") || starts_with(path, "/mnt/ports/") || starts_with(path, "/oem/")) {
                throw LaunchError("This engine requires an OS SDL2 library or a bundled library, not a stock/ports SDL "
                                  "override.");
            }
        }
    }
    if (!selected) {
        std::vector<std::string> search = directories;
        search.insert(search.end(), system.begin(), system.end());
        for (auto& directory : search) {
            for (auto& name : sdl_names) {
                if (is_file(fs::path(directory) / name)) {
                    selected = S(fs::path(directory) / name);
                    break;
                }
            }
            if (selected) {
                break;
            }
        }
    }
    if (selected) {
        env["RGDS_SDL_LIBRARY"] = *selected;
        directories.insert(directories.begin(), S(py_parent(*selected)));
    } else {
        env.erase("RGDS_SDL_LIBRARY");
    }
    directories.insert(directories.end(), system.begin(), system.end());
    std::vector<std::string> unique;
    for (auto& d : directories) {
        if (!contains(unique, d)) {
            unique.push_back(d);
        }
    }
    env["LD_LIBRARY_PATH"] = join(unique, ":");
}

// ---- achievements.py (the sign-in an engine needs) ---------------------------------------------------------------

struct SignedIn {
    fs::path account, token, helper, badges;
    std::string python, version;
};

inline std::string python_executable() {
    // sys.executable of the python3 the launcher would have run: PATH's first python3
    auto path = getenv_opt("PATH").value_or("/usr/bin:/bin");
    for (auto& dir : split(path, ':')) {
        auto candidate = (dir.empty() ? fs::path(".") : fs::path(dir)) / "python3";
        if (::access(candidate.c_str(), X_OK) == 0 && is_file(candidate)) {
            return S(fs::absolute(candidate));
        }
    }
    return "python3";
}

inline std::optional<SignedIn> achievements_signed_in(const fs::path& app, const fs::path& data,
                                                      const fs::path& player) {
    if (get(read_fields(player / "ui.ini"), "achievements") != "1") {
        return std::nullopt;
    }
#ifdef __linux__
    fs::path folder = is_dir("/userdata") ? fs::path("/userdata/rgds/private") : data / "private";
#else
    fs::path folder = data / "private";
#endif
    auto text = read_text(folder / "retroachievements.json");
    if (!text) {
        return std::nullopt;
    }
    try {
        auto value = json_parse(*text);
        auto user = value.find("user"), token = value.find("token");
        if (!value.is_object() || !user || !user->is_string() || user->str().empty() || !token || !token->is_string() ||
            token->str().empty()) {
            return std::nullopt;
        }
    } catch (const std::exception&) {
        return std::nullopt;
    }
    SignedIn s;
    s.account = folder / "retroachievements.json";
    s.token = folder / "retroachievements.token";
    s.helper = resolve(app / "runtime/achievements.py");
    s.badges = data / "achievements/badges";
    s.python = python_executable();
    auto version = read_text(app / "VERSION");
    s.version = version ? strip(*version) : "0";
    if (s.version.empty()) {
        s.version = "0";
    }
    return s;
}

// ---- audio.py (the microphone) -----------------------------------------------------------------------------------

inline const fs::path CAPTURE_CONF = "/run/rgds/audio-capture.conf";

inline std::string capture_device() {
    return is_file(CAPTURE_CONF) ? "rgds_mic" : "plughw:0,0";
}

// audio.microphone_levels: opens the RK817's capture path on RG DS OS (mainline starts it at -95 dB).
inline void microphone_levels() {
    auto text = read_text(CAPTURE_CONF);
    if (!text) {
        return;
    }
    std::smatch m;
    static const std::regex card_re(R"(hw:(\d+),0)");
    if (!std::regex_search(*text, m, card_re)) {
        return;
    }
    auto card = m[1].str();
    auto env = current_environment();
    env.erase("LD_PRELOAD");
    env.erase("LD_LIBRARY_PATH");
    for (auto& [control, value] : std::vector<std::pair<std::string, std::string>>{{"Master Capture Volume", "255,255"},
                                                                                   {"Mic Capture Gain", "4,4"}}) {
        try {
            SpawnOptions options;
            options.env = &env;
            int null = ::open("/dev/null", O_WRONLY | O_CLOEXEC);
            options.preexec = [null]() {
                ::dup2(null, 1);
                ::dup2(null, 2);
            };
            options.pass_fds = {null};
            auto child = Child::spawn({"amixer", "-q", "-c", card, "cset", "name=" + control, value}, options);
            ::close(null);
            if (!child.wait(2)) {
                child.kill();
                child.wait();
                log_err("Microphone levels: Command timed out after 2 seconds");
            }
        } catch (const OsError& error) {
            log_err(std::string("Microphone levels: ") + error.what());
        }
    }
}

// ---- direct_display.available ------------------------------------------------------------------------------------

inline bool direct_display_available() {
    return !independent() && is_file("/etc/init.d/S49weston") && ::access("/etc/init.d/S49weston", X_OK) == 0;
}

// ---- activate.verify_engine --------------------------------------------------------------------------------------

using Stamp = std::vector<long long>;

inline Stamp file_stamp(const struct stat& st) {
#ifdef __APPLE__
    long long m = (long long)st.st_mtimespec.tv_sec * 1000000000LL + st.st_mtimespec.tv_nsec;
    long long c = (long long)st.st_ctimespec.tv_sec * 1000000000LL + st.st_ctimespec.tv_nsec;
#else
    long long m = (long long)st.st_mtim.tv_sec * 1000000000LL + st.st_mtim.tv_nsec;
    long long c = (long long)st.st_ctim.tv_sec * 1000000000LL + st.st_ctim.tv_nsec;
#endif
    return {(long long)st.st_dev, (long long)st.st_ino, (long long)st.st_mode, (long long)st.st_size, m, c};
}

inline std::optional<fs::path> verify_cache_path(const fs::path& app) {
    auto parent = py_parent(app);
    if (py_name(parent) != "releases" || !is_dir(py_parent(parent) / "userdata")) {
        return std::nullopt;
    }
    return py_parent(parent) / "userdata/cache/verified" / (py_name(app) + ".json");
}

inline Json load_verify_cache(const fs::path& app, const std::string& manifest_digest) {
    auto path = verify_cache_path(app);
    if (!path) {
        return Json::Object{};
    }
    auto text = read_text(*path);
    if (!text) {
        return Json::Object{};
    }
    try {
        auto record = json_parse(*text);
        auto schema = record.find("schema"), manifest = record.find("manifest"), files = record.find("files");
        if (!record.is_object() || !schema || !schema->is_int() || schema->integer() != 1 || !manifest ||
            !manifest->is_string() || manifest->str() != manifest_digest || !files || !files->is_object()) {
            return Json::Object{};
        }
        return record;
    } catch (const std::exception&) {
        return Json::Object{};
    }
}

inline void save_verify_cache(const fs::path& app, const std::string& manifest_digest, const Json::Object& files) {
    auto path = verify_cache_path(app);
    if (!path) {
        return;
    }
    auto previous = load_verify_cache(app, manifest_digest);
    Json merged = Json::Object{};
    if (auto old = previous.find("files")) {
        for (auto& [k, v] : old->object()) {
            merged[k] = v;
        }
    }
    for (auto& [k, v] : files) {
        merged[k] = v;
    }
    Json record;
    record["schema"] = 1;
    record["manifest"] = manifest_digest;
    record["files"] = merged;
    auto audited = previous.find("audited");
    record["audited"] = audited ? *audited : Json(0);
    auto pending = with_name(*path, py_name(*path) + "." + std::to_string(::getpid()) + ".tmp");
    try {
        make_dirs(py_parent(*path));
        write_then_replace(pending, *path, json_dumps(record, true));
    } catch (const OsError&) {
        unlink_quiet(pending); // the memo is an optimisation; a read-only card just hashes next time
    }
}

inline bool image_release(const fs::path& app) {
    return py_parent(app) == fs::path("/usr/share/rgds/releases") && !is_link(app) && read_only_filesystem(app);
}

// activate.verify_release(app, selected, cached=True)
inline void verify_release(const fs::path& app, const std::function<bool(const std::string&)>& selected) {
    auto manifest_path = app / "manifest.json";
    if (is_link(app) || is_link(manifest_path)) {
        throw LaunchError("Unsafe release directory or manifest.");
    }
    struct stat mst{};
    if (::stat(manifest_path.c_str(), &mst) != 0) {
        throw_errno(S(manifest_path));
    }
    auto manifest_stamp = file_stamp(mst);
    auto manifest_bytes = read_file(manifest_path);
    if (!manifest_bytes) {
        throw_errno(S(manifest_path));
    }
    Json manifest;
    try {
        manifest = json_parse(*manifest_bytes);
    } catch (const std::exception&) {
        throw LaunchError("Expecting value: line 1 column 1 (char 0)");
    }
    auto field = [&](const char* k) {
        return manifest.is_object() ? manifest.string_or(k, "\x01") : std::string("\x01");
    };
    auto schema = manifest.find("schema");
    if (!manifest.is_object() || field("project") != "rgds" || !schema || !schema->is_int() || schema->integer() != 1 ||
        field("target") != "aarch64-linux-gnu") {
        throw LaunchError("Wrong project, schema, or architecture.");
    }
    static const std::regex build_id(R"([a-z0-9][a-z0-9.-]{0,100})");
    if (field("build") != py_name(app) || !std::regex_match(py_name(app), build_id)) {
        throw LaunchError("Release directory does not match manifest.");
    }
    auto files = manifest.find("files");
    if (!files || !files->is_object() || !files->find("bin/rgds-launcher")) {
        throw LaunchError("Manifest has no launcher.");
    }
    static const std::regex hex64("[0-9a-f]{64}");
    std::set<std::string> listed;
    for (auto& [name, digest] : files->object()) {
        if (name.empty() || !digest.is_string()) {
            throw LaunchError("Invalid manifest file entry.");
        }
        auto parts = split(name, '/');
        bool dots = std::find(parts.begin(), parts.end(), "..") != parts.end();
        if (name[0] == '/' || dots || name.find('\\') != std::string::npos || path_text(name) != name ||
            !std::regex_match(digest.str(), hex64)) {
            throw LaunchError("Invalid manifest file entry.");
        }
        listed.insert(name);
    }
    // release_inventory: stat only what is checked; the rest by directory entry type.
    std::map<std::string, std::optional<Stamp>> inventory;
    std::vector<std::pair<fs::path, std::string>> pending = {{app, ""}};
    while (!pending.empty()) {
        auto [folder, prefix] = pending.back();
        pending.pop_back();
        std::error_code ec;
        fs::directory_iterator it(folder, ec);
        if (ec) {
            throw OsError(ec.value(),
                          "[Errno " + std::to_string(ec.value()) + "] " + ec.message() + ": '" + S(folder) + "'");
        }
        for (; it != fs::directory_iterator(); it.increment(ec)) {
            if (ec) {
                break;
            }
            auto name = prefix + it->path().filename().string();
            struct stat st{};
            if (::lstat(it->path().c_str(), &st) != 0) {
                throw_errno(S(it->path()));
            }
            if (name != "manifest.json" && !selected(name)) {
                if (S_ISDIR(st.st_mode)) {
                    pending.emplace_back(it->path(), name + "/");
                } else if (S_ISREG(st.st_mode)) {
                    inventory[name] = std::nullopt;
                } else {
                    throw LaunchError("Missing or unsafe release file: " + name);
                }
                continue;
            }
            if (S_ISDIR(st.st_mode)) {
                pending.emplace_back(it->path(), name + "/");
            } else if (S_ISREG(st.st_mode)) {
                inventory[name] = file_stamp(st);
            } else {
                throw LaunchError("Missing or unsafe release file: " + name);
            }
        }
    }
    auto m = inventory.find("manifest.json");
    if (m == inventory.end() || m->second != manifest_stamp) {
        throw LaunchError("Manifest changed during verification.");
    }
    bool cached = verify_cache_path(app).has_value();
    std::string manifest_digest;
    Json memo = Json::Object{};
    if (cached) {
        Sha256 h;
        h.update(manifest_bytes->data(), manifest_bytes->size());
        manifest_digest = h.hexdigest();
        auto record = load_verify_cache(app, manifest_digest);
        if (auto f = record.find("files")) {
            memo = *f;
        }
    }
    for (auto& name : listed) {
        if (!inventory.count(name)) {
            throw LaunchError("Missing or unsafe release file: " + name);
        }
    }
    if (inventory.size() - 1 != listed.size()) {
        throw LaunchError("Unlisted files in release.");
    }
    Json::Object learned;
    for (auto& [name, digest] : files->object()) {
        if (!selected(name)) {
            continue;
        }
        auto& stamp = *inventory[name];
        Json portable = Json::Array{};
        for (size_t i = 2; i < stamp.size(); i++) {
            portable.array().emplace_back(stamp[i]);
        }
        Json entry = Json::Array{portable, digest};
        if (cached) {
            auto known = memo.find(name);
            if (known && json_dumps(*known, true) == json_dumps(entry, true)) {
                continue;
            }
        }
        auto source = app / name;
        int fd = ::open(source.c_str(), O_RDONLY | O_CLOEXEC);
        if (fd < 0) {
            throw_errno(S(source));
        }
        Sha256 h;
        std::vector<char> buffer(1 << 20);
        while (true) {
            auto n = ::read(fd, buffer.data(), buffer.size());
            if (n < 0 && errno == EINTR) {
                continue;
            }
            if (n <= 0) {
                break;
            }
            h.update(buffer.data(), size_t(n));
        }
        struct stat st{};
        ::fstat(fd, &st);
        ::close(fd);
        if (file_stamp(st) != stamp || h.hexdigest() != digest.str()) {
            if (cached) {
                if (auto path = verify_cache_path(app)) {
                    unlink_quiet(*path);
                }
            }
            throw LaunchError("Release file failed SHA-256: " + name);
        }
        if (cached) {
            learned.emplace_back(name, entry);
        }
    }
    if (!learned.empty()) {
        save_verify_cache(app, manifest_digest, learned);
    }
    auto header = read_head(app / "bin/rgds-launcher", 20);
    if (!header) {
        throw_errno(S(app / "bin/rgds-launcher"));
    }
    if (header->size() < 20 ||
        header->compare(0, 6,
                        "\x7f"
                        "ELF\x02\x01") != 0 ||
        (*header)[18] != '\xb7' || (*header)[19] != '\0') {
        throw LaunchError("Launcher is not a Linux AArch64 ELF.");
    }
}

// activate.verify_engine
inline void verify_engine(const fs::path& app, const std::string& core) {
    if (!known_core(core)) {
        throw LaunchError("Unknown engine");
    }
    if (image_release(app)) {
        return;
    }
    verify_release(app, [&](const std::string& name) {
        // engine sources ship for rebuilds but are never loaded: full installation checks cover them
        if (name == "emulators/rgds-experimental/source.tar.gz" ||
            name == "emulators/rgds-experimental/vulkan-source.tar.gz" ||
            name == "emulators/rgds-experimental/panvk-source.tar.gz" || name == "emulators/rgds-play/source.tar.gz") {
            return false;
        }
        return starts_with(name, "runtime/") || name == "emulators/hooks/librgdsbridge.so" ||
               starts_with(name, "emulators/" + core + "/") || name == "emulators/" + core + ".ini" ||
               name == "emulators/" + core + ".cfg" || starts_with(name, "emulators/shaders/") ||
               starts_with(name, "assets/emulator-profiles/");
    });
}

} // namespace rgds::run
