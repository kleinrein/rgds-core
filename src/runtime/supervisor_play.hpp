#pragma once
#include "../platform/tanuki_scale.hpp"
// What the supervisor asks of runtime/play_options.py, controls.py, emulator_profiles.py and shaders.py. TWINS: the
// plan port (plan_*.hpp) has its own play_options/emulator_profiles; these copies live in rgds::run::sup until the two
// are merged into one header (docs/ARCHITECTURE.md#game-runner).
#include "supervisor_util.hpp"

namespace rgds::run::sup {

// ---- play_options ------------------------------------------------------------------------------------------------

inline const std::vector<std::pair<std::string, std::vector<std::string>>>& SYSTEMS() {
    static const std::vector<std::pair<std::string, std::vector<std::string>>> table = {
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
    return table;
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
    static const std::map<std::string, std::string> table = {{"md", "md"},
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
    return table;
}

inline const std::map<std::string, std::vector<std::string>>& FOLDER_EXTENSIONS() {
    static const std::vector<std::string> segacd = {".cue", ".chd", ".m3u", ".iso"},
                                          pcecd = {".cue", ".chd", ".m3u", ".ccd", ".toc"};
    static const std::map<std::string, std::vector<std::string>> table = {
        {"md", {".bin"}},
        {"c64", {".tap", ".m3u"}},
        {"3ds", {".cia"}}, // anywhere else a .cia is DSiWare
        {"psp", {".pbp", ".chd"}},
        {"ps2", {".iso", ".cso", ".isz", ".chd", ".cue", ".elf"}},
        {"dc", {".chd", ".cue", ".m3u"}},
        {"saturn", {".chd", ".cue", ".m3u", ".iso", ".ccd", ".mds"}},
        {"scummvm", {"*"}},
        {"segacd", segacd},
        {"pico", {".md", ".bin", ".gen", ".smd"}},
        {"coleco", {".rom", ".bin"}},
        {"intellivision", {".rom", ".bin"}},
        {"msx", {".rom", ".dsk", ".m3u"}},
        {"cpc", {".dsk", ".sna", ".m3u"}},
        {"pcecd", pcecd},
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
    return table;
}

// FOLDER_DISCS
inline std::optional<std::pair<std::string, std::vector<std::string>>> folder_discs(const std::string& system) {
    if (system == "md") {
        return std::make_pair(std::string("segacd"), std::vector<std::string>{".cue", ".chd", ".m3u", ".iso"});
    }
    if (system == "pce") {
        return std::make_pair(std::string("pcecd"), std::vector<std::string>{".cue", ".chd", ".m3u", ".ccd", ".toc"});
    }
    return std::nullopt;
}

inline bool contains(const std::vector<std::string>& v, const std::string& s) {
    return std::find(v.begin(), v.end(), s) != v.end();
}

// Path(name).suffix, lower-cased (Python's rule: the last dot of the last part, not a leading dot).
inline std::string py_suffix(const std::string& name) {
    auto base = name.substr(name.find_last_of('/') == std::string::npos ? 0 : name.find_last_of('/') + 1);
    auto dot = base.rfind('.');
    if (dot == std::string::npos || dot == 0 || dot == base.size() - 1) {
        return "";
    }
    return lower(base.substr(dot));
}

inline std::string py_name(const std::string& name) {
    auto t = path_text(name);
    auto slash = t.find_last_of('/');
    return slash == std::string::npos ? t : t.substr(slash + 1);
}

// Path(rom).parents: every ancestor, nearest first.
inline std::vector<fs::path> parents(const fs::path& rom) {
    std::vector<fs::path> out;
    auto text = path_text(rom);
    while (true) {
        auto slash = text.find_last_of('/');
        if (slash == std::string::npos) {
            if (text != ".") {
                out.push_back(".");
            }
            break;
        }
        text = slash == 0 ? "/" : text.substr(0, slash);
        out.push_back(text);
        if (text == "/") {
            break;
        }
    }
    return out;
}

inline std::string folder_name(const fs::path& folder) {
    auto t = path_text(folder);
    return t == "/" || t == "." ? "" : py_name(t);
}

// An app's file, or an archive of its parts (runtime/android_apk.py).
inline bool is_android_suffix(const std::string& suffix) {
    return suffix == ".apk" || suffix == ".apks" || suffix == ".xapk" || suffix == ".apkm";
}

inline std::optional<std::string> system_of_name(const std::string& name) {
    if (lower(py_name(name)) == "app.ini") {
        return std::string("apps");
    }
    auto suffix = py_suffix(name);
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
    auto name = folder_name(folder);
    if (lower(name) == "pico" && folder_name(fs::path(path_text(folder)).parent_path()) == "Roms") {
        return std::string("pico8");
    }
    auto it = FOLDER_SYSTEMS().find(lower(name));
    if (it == FOLDER_SYSTEMS().end()) {
        return std::nullopt;
    }
    return it->second;
}

inline std::optional<std::string> system_of_folder(const fs::path& rom, const std::string& name) {
    auto suffix = py_suffix(name);
    for (auto& folder : parents(rom)) {
        auto system = folder_system(folder);
        if (!system) {
            continue;
        }
        if (auto discs = folder_discs(*system); discs && contains(discs->second, suffix)) {
            return discs->first;
        }
        auto it = FOLDER_EXTENSIONS().find(*system);
        if (it != FOLDER_EXTENSIONS().end() &&
            (it->second == std::vector<std::string>{"*"} || contains(it->second, suffix))) {
            return system;
        }
    }
    return std::nullopt;
}

inline std::optional<std::string> system_of_games_folder(const fs::path& rom) {
    for (auto& folder : parents(rom)) {
        auto name = lower(folder_name(folder));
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
    auto name = py_name(rom.string());
    if (lower(name) == "app.ini") {
        return "apps";
    }
    auto system = system_of_folder(rom, name);
    if (!system) {
        system = system_of_name(name);
    }
    if (system) {
        return *system;
    }
    auto suffix = py_suffix(name);
    if (suffix == ".zip") {
        if (auto names = zip_names(rom)) {
            static const std::vector<std::string> sheets = {".m3u", ".cue", ".ccd", ".toc", ".chd"};
            auto sorted = *names;
            std::stable_sort(sorted.begin(), sorted.end(), [](const std::string& a, const std::string& b) {
                return !contains(sheets, py_suffix(a)) < !contains(sheets, py_suffix(b));
            });
            for (auto& inner : sorted) {
                auto s = system_of_folder(rom, inner);
                if (!s) {
                    s = system_of_name(inner);
                }
                if (s && *s != "apps") {
                    return *s;
                }
            }
        }
    }
    if (suffix == ".zip" || suffix == ".7z") {
        return system_of_games_folder(rom).value_or("nds");
    }
    return "nds";
}

inline const std::vector<std::string>& NO_CHECKPOINTS() {
    static const std::vector<std::string> v = {"zxnext", "gw", "scummvm", "flash", "easyrpg", "mkxpz", "switch"};
    return v;
}

// play_options.engine_for
inline std::string engine_for(const fs::path& rom) {
    auto system = system_of(rom);
    return system == "ports" || system == "apps" || system == "android" ? "portmaster"
           : system != "nds"                                            ? "rgds-play"
                                                                        : "rgds-experimental";
}

inline const std::vector<std::string>& FITS() {
    static const std::vector<std::string> v = {"sharp", "integer", "smooth", "4:3"};
    return v;
}

inline const std::vector<std::string>& SECONDS() {
    static const std::vector<std::string> v = {"companion", "off", "swap", "info", "keyboard"};
    return v;
}

inline const std::vector<std::string>& PALETTES() {
    static const std::vector<std::string> v = {"dmg", "pocket", "light", "color", "greys"};
    return v;
}

inline const std::vector<std::string>& CORRECTIONS() {
    static const std::vector<std::string> v = {"gbc", "gbc-dim", "vivid"};
    return v;
}

inline const std::vector<int>& SCALES() {
    static const std::vector<int> v = {1, 2, 3};
    return v;
}

inline const std::map<std::string, std::string>& FRAMES() {
    static const std::map<std::string, std::string> table = {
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
    return table;
}

inline fs::path play_ini(const fs::path& data, const fs::path& rom) {
    return data / "library" / game_key(rom) / "play.ini";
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

inline bool frame_known(const fs::path& data, const fs::path& rom, const std::string& frame) {
    return frame_fits(data, system_of(rom), frame);
}

inline Dict system_defaults(const fs::path& data, const std::string& system) {
    auto f = read_fields(data / "system-defaults" / (system + ".ini"));
    Dict chosen;
    if (contains(FITS(), get(f, "fit"))) {
        chosen.set("fit", get(f, "fit"));
    }
    if (contains(SECONDS(), get(f, "second"))) {
        chosen.set("second", get(f, "second"));
    }
    if (!get(f, "frame").empty() && frame_fits(data, system, get(f, "frame"))) {
        chosen.set("frame", get(f, "frame"));
    }
    if (contains(PALETTES(), get(f, "palette"))) {
        chosen.set("palette", get(f, "palette"));
    }
    if (contains(CORRECTIONS(), get(f, "colour"))) {
        chosen.set("colour", get(f, "colour"));
    }
    auto filter = strip(get(f, "filter"));
    if (is_digits(filter)) {
        chosen.set("filter", std::to_string(std::stoll(filter)));
    }
    return chosen;
}

inline Dict view_defaults(const fs::path& data, const std::string& system) {
    Dict d;
    d.set("fit", "sharp");
    d.set("second", "companion");
    d.set("frame", "off");
    d.set("palette", PALETTES()[0]);
    d.set("colour", CORRECTIONS()[0]);
    for (auto& [k, v] : system_defaults(data, system).items) {
        if (d.has(k)) {
            d.set(k, v);
        }
    }
    return d;
}

inline void save_scale(const fs::path& data, const fs::path& rom, const std::string& scale) {
    if (!tanuki::valid_choice(scale)) {
        throw LaunchError("unknown scale");
    }
    auto path = play_ini(data, rom);
    auto fields = read_dict(path);
    fields.set("schema", "1");
    fields.set("scale", scale); // the default too: what it is may change, the player's choice does not
    make_dirs(path.parent_path());
    write_fields(path, fields.items);
}

inline void keep_differences(const fs::path& data, const fs::path& rom, Dict& fields,
                             const std::vector<std::pair<std::string, std::string>>& chosen) {
    auto base = view_defaults(data, system_of(rom));
    fields.set("schema", "1");
    for (auto& [key, value] : chosen) {
        if (value == base.get(key)) {
            fields.erase(key);
        } else {
            fields.set(key, value);
        }
    }
}

inline void save_view(const fs::path& data, const fs::path& rom, int fit, int second, const std::string& frame) {
    auto path = play_ini(data, rom);
    auto fields = read_dict(path);
    keep_differences(data, rom, fields,
                     {{"fit", FITS().at(size_t(fit))}, {"second", SECONDS().at(size_t(second))}, {"frame", frame}});
    make_dirs(path.parent_path());
    write_fields(path, fields.items);
}

inline void save_colour(const fs::path& data, const fs::path& rom, int palette, int correction) {
    auto path = play_ini(data, rom);
    auto fields = read_dict(path);
    keep_differences(data, rom, fields,
                     {{"palette", PALETTES().at(size_t(palette))}, {"colour", CORRECTIONS().at(size_t(correction))}});
    make_dirs(path.parent_path());
    write_fields(path, fields.items);
}

// ---- emulator_profiles / shaders ----------------------------------------------------------------------------------

inline const std::vector<int>& RGDS_SCALES() {
    static const std::vector<int> v = {0, 1, 2, 25, 3, 4, 5}; // 0: Automatic
    return v;
}

inline bool rgds_scale(long long v) {
    return std::find(RGDS_SCALES().begin(), RGDS_SCALES().end(), v) != RGDS_SCALES().end();
}

// emulator_profiles.policy: (auto load, auto save)
inline std::pair<bool, bool> policy(const fs::path& player) {
    auto f = read_fields(player / "preferences.ini");
    return {get(f, "auto_load", "1") != "0", get(f, "auto_save", "1") != "0"};
}

// len(shaders.SHADERS), from the release's catalog (the same file shaders.py reads).
inline int shader_count(const fs::path& app) {
    static std::map<std::string, int> cache;
    auto key = app.string();
    auto it = cache.find(key);
    if (it != cache.end()) {
        return it->second;
    }
    int count = 0;
    if (auto text = read_text(app / "assets/shaders/catalog.tsv")) {
        for (auto& line : split_lines(*text)) {
            if (!line.empty() && line[0] != '#') {
                count++;
            }
        }
    }
    return cache[key] = count;
}

// shaders.supported
inline bool shader_supported(const fs::path& app, const std::string& core, long long choice) {
    return known_core(core) && 0 <= choice && choice < shader_count(app);
}

// ---- controls ----------------------------------------------------------------------------------------------------

inline const std::vector<std::string>& LOGICAL() {
    static const std::vector<std::string> v = {"a",     "b",      "x",  "y",    "l",    "r",
                                               "start", "select", "up", "down", "left", "right"};
    return v;
}

inline const std::vector<std::string>& SOURCES() {
    static const std::vector<std::string> v = {"a",    "b",    "x",     "y",  "l",  "r",  "start", "select", "up",
                                               "down", "left", "right", "l2", "r2", "l3", "r3",    "none"};
    return v;
}

inline const OrderedFields& STICK() {
    static const OrderedFields v = {{"stick_left_up", "up"},      {"stick_left_down", "down"},
                                    {"stick_left_left", "left"},  {"stick_left_right", "right"},
                                    {"stick_right_up", "none"},   {"stick_right_down", "none"},
                                    {"stick_right_left", "none"}, {"stick_right_right", "none"}};
    return v;
}

// controls.ACTION_BUTTONS: the buttons that drive the handheld instead of the game.
inline const std::vector<std::string>& ACTION_BUTTONS() {
    static const std::vector<std::string> v = {"fast_forward_button", "save_state_button", "load_state_button"};
    return v;
}

// controls.LOAD_HOLD: loading needs the button held, so a stray press cannot throw away progress.
inline constexpr double load_hold = .5;

inline std::vector<std::string> game_triggers(const std::string& system) {
    if (system == "ps2" || system == "dc" || system == "saturn" || system == "psx" || system == "amiga") {
        return {"l2", "r2"};
    }
    if (system == "n64") {
        return {"l2"};
    }
    return {};
}

// controls.evdev_source
inline std::optional<std::string> evdev_source(int kind, int code, int value = 1, bool mainline = false) {
    if (mainline && kind == 1) {
        static const std::map<int, std::string> table = {{305, "a"},  {304, "b"},    {307, "x"},     {308, "y"},
                                                         {310, "l"},  {311, "r"},    {315, "start"}, {314, "select"},
                                                         {544, "up"}, {545, "down"}, {546, "left"},  {547, "right"},
                                                         {312, "l2"}, {313, "r2"},   {317, "l3"},    {318, "r3"}};
        auto it = table.find(code);
        return it == table.end() ? std::nullopt : std::optional<std::string>(it->second);
    }
    if (kind == 1) {
        static const std::map<int, std::string> joystick = {{0, "a"},  {1, "b"},   {2, "y"},      {3, "x"},
                                                            {4, "l"},  {5, "r"},   {6, "select"}, {7, "start"},
                                                            {9, "l3"}, {10, "l2"}, {11, "r2"},    {12, "r3"}};
        auto it = joystick.find(code - 304);
        return it == joystick.end() ? std::nullopt : std::optional<std::string>(it->second);
    }
    if (kind == 3 && code == 16) {
        return value < 0   ? std::optional<std::string>("left")
               : value > 0 ? std::optional<std::string>("right")
                           : std::nullopt;
    }
    if (kind == 3 && code == 17) {
        return value < 0   ? std::optional<std::string>("up")
               : value > 0 ? std::optional<std::string>("down")
                           : std::nullopt;
    }
    return std::nullopt;
}

// controls.paths: (the handheld's controls.ini, the game's or none)
inline std::pair<fs::path, std::optional<fs::path>> control_paths(const fs::path& data,
                                                                  const std::optional<fs::path>& rom) {
    auto global = device_root(data) / "controls.ini";
    if (!rom) {
        return {global, std::nullopt};
    }
    return {global, player_root(data) / "library" / game_key(*rom) / "controls.ini"};
}

inline Dict control_preset(const std::string& name = "default") {
    std::map<std::string, std::string> mapping;
    for (auto& l : LOGICAL()) {
        mapping[l] = l;
    }
    if (name == "ab-swap") {
        mapping["a"] = "b";
        mapping["b"] = "a";
    } else if (name == "left-handed") {
        mapping = {{"a", "right"}, {"b", "down"}, {"x", "up"},        {"y", "left"},
                   {"up", "x"},    {"down", "b"}, {"left", "y"},      {"right", "a"},
                   {"l", "r"},     {"r", "l"},    {"start", "start"}, {"select", "select"}};
    }
    Dict d;
    d.set("schema", "1");
    d.set("preset", name);
    d.set("shortcut", "start+menu");
    d.set("shortcut_action", "home");
    d.set("fast_forward_button", "r2");
    d.set("fast_forward_mode", "hold");
    d.set("save_state_button", "none");
    d.set("load_state_button", "none");
    for (auto& l : LOGICAL()) {
        d.set("bind_" + l, mapping[l]);
    }
    for (auto& [k, v] : STICK()) {
        d.set(k, v);
    }
    return d;
}

inline void control_merge(Dict& profile, const Fields& fields) {
    if (get(fields, "schema", "1") != "1") {
        return;
    }
    auto name = fields.count("preset") ? std::optional<std::string>(get(fields, "preset")) : std::nullopt;
    bool named = name && (*name == "default" || *name == "ab-swap" || *name == "left-handed");
    if (named) {
        for (auto& [k, v] : control_preset(*name).items) {
            if (starts_with(k, "bind_")) {
                profile.set(k, v);
            }
        }
        profile.set("preset", *name);
    } else if (name && *name == "custom") {
        profile.set("preset", *name);
    }
    for (auto& l : LOGICAL()) {
        auto key = "bind_" + l;
        if (fields.count(key) && contains(SOURCES(), get(fields, key))) {
            profile.set(key, get(fields, key));
        }
    }
    static const std::vector<std::string> targets = {"a",      "b",  "x",    "y",    "l",     "r",   "start",
                                                     "select", "up", "down", "left", "right", "none"};
    for (auto& [key, _] : STICK()) {
        if (fields.count(key) && contains(targets, get(fields, key))) {
            profile.set(key, get(fields, key));
        }
    }
    static const std::vector<std::string> modes = {"anbernic", "start+menu", "startthenmenu"},
                                          actions = {"menu", "home"};
    if (fields.count("shortcut") && contains(modes, get(fields, "shortcut"))) {
        profile.set("shortcut", get(fields, "shortcut"));
    }
    if (fields.count("shortcut_action") && contains(actions, get(fields, "shortcut_action"))) {
        profile.set("shortcut_action", get(fields, "shortcut_action"));
    }
    for (auto& action : ACTION_BUTTONS()) {
        if (fields.count(action) && contains(SOURCES(), get(fields, action))) {
            profile.set(action, get(fields, action));
        }
    }
    if (get(fields, "fast_forward_mode") == "hold" || get(fields, "fast_forward_mode") == "toggle") {
        profile.set("fast_forward_mode", get(fields, "fast_forward_mode"));
    }
    if (named) {
        std::vector<std::string> bound;
        for (auto& l : LOGICAL()) {
            bound.push_back(profile.get("bind_" + l));
        }
        for (auto& action : ACTION_BUTTONS()) {
            if (!fields.count(action) && contains(bound, profile.get(action))) {
                profile.set(action, "none");
            }
        }
    }
}

// controls.load_profile
inline Dict load_control_profile(const fs::path& data, const std::optional<fs::path>& rom) {
    auto [global, local] = control_paths(data, rom);
    auto result = control_preset();
    control_merge(result, read_fields(global));
    if (local) {
        auto fields = read_fields(*local);
        if (get(fields, "inherit", "0") != "1") {
            control_merge(result, fields);
        }
    }
    return result;
}

inline bool fast_forward_chorded(const Dict& profile, const std::string& system) {
    return contains(game_triggers(system), profile.get("fast_forward_button", "none"));
}

// controls.action_chorded
inline bool action_chorded(const std::string& system, const std::string& source) {
    return contains(game_triggers(system), source);
}

// controls.StateButtons: save acts on the press, load once the button has been held for load_hold seconds.
struct StateButtons {
    std::string save = "none", load = "none";
    std::set<std::pair<std::string, int>> held;
    std::map<std::pair<std::string, int>, double> loading;

    void configure(const Dict& profile) {
        auto s = profile.get("save_state_button", "none"), l = profile.get("load_state_button", "none");
        if (s != save || l != load) {
            cancel();
        }
        save = s;
        load = l;
    }

    std::optional<std::string> feed(const std::optional<std::string>& from, bool down, double now, int device = 0) {
        if (!from || *from == "none" || (*from != save && *from != load)) {
            return std::nullopt;
        }
        auto key = std::make_pair(*from, device);
        if (!down) {
            held.erase(key);
            loading.erase(key);
            return std::nullopt;
        }
        if (!held.insert(key).second) {
            return std::nullopt;
        }
        if (*from == save) {
            return std::string("save-state");
        }
        loading[key] = now;
        return std::nullopt;
    }

    std::optional<std::string> poll(double now) {
        for (auto& [key, began] : loading) {
            if (now - began >= load_hold) {
                loading.clear();
                return std::string("load-state");
            }
        }
        return std::nullopt;
    }

    void release(int device) {
        for (auto it = held.begin(); it != held.end();) {
            if (it->second == device) {
                loading.erase(*it);
                it = held.erase(it);
            } else {
                ++it;
            }
        }
    }

    // A menu or sleep came in between: a load still being held never fires.
    void cancel() {
        held.clear();
        loading.clear();
    }
};

// controls.FastForwardButton: one action per press; hold mode releases on menu/profile changes.
struct FastForwardButton {
    std::string source = "none", mode = "hold";
    std::set<int> held;
    bool suppressed = false;

    std::optional<std::string> configure(const Dict& profile) {
        auto s = profile.get("fast_forward_button", "none"), m = profile.get("fast_forward_mode", "hold");
        bool changed = s != source || m != mode;
        bool stop = changed && source != "none";
        if (changed) {
            held.clear();
            suppressed = true;
        }
        source = s;
        mode = m;
        if (stop) {
            return std::string("fast-forward-off");
        }
        return std::nullopt;
    }

    std::optional<std::string> feed(const std::optional<std::string>& from, bool down, int device = 0) {
        if (!from || *from != source || *from == "none") {
            return std::nullopt;
        }
        bool before = !held.empty();
        if (down) {
            held.insert(device);
        } else {
            held.erase(device);
        }
        bool after = !held.empty();
        if (suppressed) {
            if (!before) {
                suppressed = false;
            } else if (!after) {
                suppressed = false;
                return std::nullopt;
            } else {
                return std::nullopt;
            }
        }
        if (before == after) {
            return std::nullopt;
        }
        if (mode == "toggle") {
            return after ? std::optional<std::string>("fast-forward-toggle") : std::nullopt;
        }
        return std::string(after ? "fast-forward-on" : "fast-forward-off");
    }

    std::optional<std::string> pause() {
        if (mode == "hold" && !held.empty()) {
            suppressed = true;
            return std::string("fast-forward-off");
        }
        return std::nullopt;
    }
};

// controls.Shortcut: delay a lone Menu briefly, recognising either order of a chord.
struct Shortcut {
    std::string mode = "start+menu", action = "home";
    bool start = false, menu = false, latched = false;
    std::optional<double> pending;
    double started = -100, last = -100;
    Shortcut() = default;

    Shortcut(std::string m, std::string a) : mode(std::move(m)), action(std::move(a)) {}

    std::optional<std::string> fire(const std::string& what, double now) {
        if (now - last < .25) {
            return std::nullopt;
        }
        last = now;
        return what;
    }

    std::optional<std::string> feed(const std::optional<std::string>& source, bool down, double now) {
        if (!source || (*source != "start" && *source != "menu")) {
            return std::nullopt;
        }
        bool& slot = *source == "start" ? start : menu;
        bool before = slot;
        slot = down;
        if (!start && !menu) {
            latched = false;
        }
        if (before == down || !down) {
            return std::nullopt;
        }
        if (*source == "start") {
            started = now;
        }
        if (latched) {
            return std::nullopt;
        }
        if (mode == "anbernic" && *source == "menu") {
            return fire(action, now);
        }
        if (mode == "start+menu" && start && menu) {
            pending.reset();
            latched = true;
            return fire(action, now);
        }
        if (mode == "startthenmenu" && *source == "menu" && 0 <= now - started && now - started <= .65) {
            pending.reset();
            latched = true;
            return fire(action, now);
        }
        if (*source == "menu") {
            pending = now;
        }
        return std::nullopt;
    }

    void chord() {
        pending.reset();
        latched = true;
    }

    std::optional<std::string> poll(double now) {
        if (pending && now - *pending >= .15 && (!menu || now - *pending >= .6)) {
            pending.reset();
            return fire("menu", now);
        }
        return std::nullopt;
    }
};

} // namespace rgds::run::sup
