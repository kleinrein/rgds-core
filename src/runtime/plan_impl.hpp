#pragma once
// Launch plans: runtime/emulators.py's engine adapters (launch_plan, tanuki_plan, resolve_rom and their helpers) and
// pocket_native.native_plan. Every function says which Python function it is; the plan JSON they make is compared
// with Python's by tests/test_rgds_run_plan.py.
#include "plan_options.hpp"
#include "ps2_engine.hpp"
#include "../platform/ctr_wireless.hpp"
#include "../platform/switch_game.hpp"
#include "../launcher/pocket_native.hpp"

#include <poll.h>
#include <sys/mman.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

namespace rgds::run {

// ---- small helpers from emulators.py -----------------------------------------------------------------------------

// emulators.play_together_ticket: Nearby's one-off two-console session for this ROM, fresh for two minutes.
inline bool play_together_ticket(const fs::path& data, const fs::path& rom, bool take = true) {
    auto ticket = data / "session" / "play-together.ini";
    auto text = read_text(ticket);
    if (!text) {
        return false;
    }
    Fields fields;
    for (auto& line : split_lines(*text)) {
        auto at = line.find('=');
        if (at != std::string::npos) {
            fields[line.substr(0, at)] = line.substr(at + 1);
        }
    }
    auto at = parse_float(get(fields, "at", "0"));
    if (!at) {
        return false;
    }
    double age = wall_time() - *at;
    bool fresh = age >= 0 && age < 120;
    bool same = S(resolve(get(fields, "rom", ""))) == S(resolve(rom));
    if (take && same) {
        unlink_quiet(ticket);
    }
    return fresh && same;
}

// emulators.play_together_friend: the friend's Nearby key in the ticket, for the direct link; "" if none (a Join).
inline std::string play_together_friend(const fs::path& data) {
    auto friend_key = get(read_fields(data / "session" / "play-together.ini"), "friend");
    bool hex = friend_key.size() == 64 && friend_key.find_first_not_of("0123456789abcdef") == std::string::npos;
    return hex ? friend_key : std::string();
}

// emulators.aarch64_binary: stock ARM32 binaries never get the AArch64 bridge.
inline bool aarch64_binary(const fs::path& path) {
    // only the 20-byte header, as Python reads it: an engine is 8 MB on the card
    std::string head(20, '\0');
    {
        std::ifstream in(path, std::ios::binary);
        if (!in) {
            throw_errno(S(path));
        }
        in.read(head.data(), 20);
        head.resize(size_t(in.gcount()));
    }
    if (head.compare(0, 4,
                     "\x7f"
                     "ELF") != 0) {
        return true; // host scripts and development adapters
    }
    return head.size() == 20 && head.compare(4, 2, "\x02\x01") == 0 && head[18] == '\xb7' && head[19] == '\0';
}

inline bool executable_file(const fs::path& p) {
    return is_file(p) && ::access(p.c_str(), X_OK) == 0;
}

inline std::optional<fs::path> find_binary(const std::string& core, const fs::path& app) {
    if (independent()) {
        // each engine is an explicit application payload: never a vendor OS or a stale override
        auto candidate = app / "emulators" / core / core;
        if (is_link(candidate)) {
            throw LaunchError("Independent engine binaries must be regular packaged files");
        }
        if (executable_file(candidate) && aarch64_binary(candidate)) {
            return resolve(candidate);
        }
        return std::nullopt;
    }
    std::string upper;
    for (char c : core) {
        upper += char(std::toupper(static_cast<unsigned char>(c)));
    }
    std::vector<fs::path> candidates;
    if (auto override = getenv_opt((upper + "_BIN").c_str()); override && !override->empty()) {
        candidates.push_back(*override);
    }
    candidates.push_back(app / "emulators" / core / core);
    for (auto& p : candidates) {
        if (executable_file(p) && aarch64_binary(p)) {
            return resolve(p);
        }
    }
    return std::nullopt;
}

// emulators.copy_missing
inline void copy_missing(const std::optional<fs::path>& source, const fs::path& destination) {
    if (!source || (is_file(destination) && size_of(destination) > 0)) {
        return;
    }
    make_dirs(py_parent(destination));
    auto pending = with_name(destination, py_name(destination) + ".partial");
    try {
        copy_bytes(*source, pending);
        replace_file(pending, destination);
    } catch (...) {
        unlink_quiet(pending);
        throw;
    }
    unlink_quiet(pending);
}

// emulators.same_file_content
inline bool same_file_content(const fs::path& source, const fs::path& destination) {
    if (!is_file(destination) || size_of(source) != size_of(destination)) {
        return false;
    }
    std::ifstream a(source, std::ios::binary), b(destination, std::ios::binary);
    if (!a || !b) {
        throw_errno(S(source));
    }
    std::vector<char> x(256 * 1024), y(256 * 1024);
    while (true) {
        a.read(x.data(), std::streamsize(x.size()));
        b.read(y.data(), std::streamsize(y.size()));
        auto n = a.gcount(), m = b.gcount();
        if (n != m || std::memcmp(x.data(), y.data(), size_t(n)) != 0) {
            return false;
        }
        if (n == 0) {
            return true;
        }
    }
}

// emulators.dscore_cheat_database: a usrcheat.dat beside the game wins, else the engine's own, seeded once.
inline std::optional<fs::path> dscore_cheat_database(const fs::path& data, const fs::path& rom, bool prepare,
                                                     const fs::path& app) {
    auto beside = py_parent(rom) / "usrcheat.dat";
    if (is_file(beside) && size_of(beside) > 0) {
        return beside;
    }
    auto own = data / "emulators/rgds-experimental/cheats/usrcheat.dat";
    if (prepare && !is_file(own)) {
        std::optional<fs::path> source;
        if (!app.empty()) {
            auto s = app / "emulators/cheats/usrcheat.dat";
            if (is_file(s) && size_of(s) > 0) {
                source = s;
            }
        }
        copy_missing(source, own);
    }
    return is_file(own) && size_of(own) > 0 ? std::optional<fs::path>(own) : std::nullopt;
}

// DS_STATE_FORMATS: OLDEST_READABLE_VERSION and FORMAT_VERSION in dscore/src/core/state/state.h.
constexpr uint32_t DS_STATE_OLDEST = 4, DS_STATE_NEWEST = 4;

inline bool valid_game_code(const std::string& raw) {
    if (raw.size() != 4) {
        return false;
    }
    for (unsigned char c : raw) {
        if (!(c > 32 && c < 127) || c == '/' || c == '\\') {
            return false;
        }
    }
    return true;
}

// emulators.dsperate_resume_state: the latest automatic state, never rolling back a newer battery save.
inline std::optional<fs::path> dsperate_resume_state(const fs::path& data, const fs::path& rom,
                                                     const fs::path& identity, const std::string& core) {
    auto root = data / "emulators" / core;
    std::vector<fs::path> candidates = {data / "library" / game_key(identity.empty() ? rom : identity) /
                                        ("auto-" + core + ".dss")};
    if (!is_file(rom)) {
        return std::nullopt;
    }
    // DSiWare in a .cia: the engine names and hashes the SRL inside it, not the wrapper
    auto srl = open_srl(rom);
    if (!srl) {
        throw LaunchError("DSperate game header has no valid game code");
    }
    auto header = srl->read(srl->offset, 0x160);
    auto rom_size = srl->length;
    std::string raw = header.size() >= 16 ? header.substr(12, 4) : std::string();
    if (!valid_game_code(raw)) {
        throw LaunchError("DSperate game header has no valid game code");
    }
    auto code = raw;
    // pinned core nds.cpp::rom_identity, without hashing the whole ROM
    uint64_t identity_hash = 1469598103934665603ull;
    for (unsigned char byte : header) {
        identity_hash = (identity_hash ^ byte) * 1099511628211ull;
    }
    identity_hash ^= rom_size;
    candidates.push_back(root / "states" / (code + ".auto.dss"));
    auto matches = [&](const fs::path& path) {
        if (!is_file(path)) {
            return false;
        }
        auto size = size_of(path);
        std::ifstream in(path, std::ios::binary);
        if (!in) {
            return false;
        }
        std::string state(64, '\0');
        in.read(state.data(), 64);
        if (in.gcount() != 64 || size < 64 || size > 128LL * 1024 * 1024) {
            return false;
        }
        auto word = [&](size_t at) {
            return uint32_t(le(state, at, 4));
        };
        // the reviewed writer/reader: v4 and a 128x96 HEAD thumbnail; identity and bounds, not a full load
        uint32_t head_size = 52 + 128 * 96 * 2;
        return state.compare(0, 4, "DSST") == 0 && word(4) >= DS_STATE_OLDEST && word(4) <= DS_STATE_NEWEST &&
               state.compare(8, 4, "HEAD") == 0 && word(12) == head_size && size >= 16 + (long long)head_size &&
               word(56) == 128 && word(60) == 96 && state.compare(16, 4, header, 12, 4) == 0 &&
               le(state, 20, 8) == identity_hash;
    };
    std::vector<fs::path> found;
    for (auto& c : candidates) {
        if (matches(c)) {
            found.push_back(c);
        }
    }
    if (found.empty()) {
        return std::nullopt;
    }
    // canonical wins ties; a newer native autosave may hold later progress
    auto state = found[0];
    for (auto& c : found) {
        if (mtime_ns(c) > mtime_ns(state)) {
            state = c;
        }
    }
    std::vector<fs::path> batteries = {root / "saves" / (py_stem(rom) + ".sav")};
    if (!dsiware_kind(rom).empty()) {
        batteries.clear();
        for (auto& f : save_files_names(root / "saves", code)) {
            batteries.push_back(f); // DSiWare saves by game code
        }
    }
    for (auto& b : batteries) {
        if (is_file(b) && mtime_ns(b) > mtime_ns(state)) {
            return std::nullopt;
        }
    }
    return state;
}

// The release this program is part of (APP/bin/rgds-run), as Python's runtime finds its own (Path(__file__)).
inline fs::path own_app() {
    char buffer[PATH_MAX] = {0};
#ifdef __APPLE__
    uint32_t size = sizeof buffer;
    if (_NSGetExecutablePath(buffer, &size) != 0) {
        return {};
    }
#else
    auto n = ::readlink("/proc/self/exe", buffer, sizeof buffer - 1);
    if (n <= 0) {
        return {};
    }
    buffer[n] = 0;
#endif
    return py_parent(py_parent(resolve(buffer)));
}

// emulators.unpacked_7z: RG DS Play's --unpack (the image's only 7z reader), into the zip cache, one game at a time.
inline fs::path unpacked_7z(const fs::path& rom, const fs::path& data, const fs::path& app) {
    auto player = app / "emulators/rgds-play/rgds-play";
    if (!is_file(player)) {
        throw LaunchError("This build cannot open .7z games: unpack it or zip it instead.");
    }
    auto env = current_environment();
    auto existing = env_get(env, "LD_LIBRARY_PATH");
    env["LD_LIBRARY_PATH"] = S(py_parent(player) / "lib") + (existing.empty() ? "" : ":" + existing);
    int out[2], err[2];
    if (::pipe(out) != 0 || ::pipe(err) != 0) {
        throw_errno("pipe");
    }
    SpawnOptions options;
    options.env = &env;
    options.pass_fds = {out[1], err[1]};
    int o = out[1], e = err[1];
    options.preexec = [o, e]() {
        ::dup2(o, 1);
        ::dup2(e, 2);
    };
    Child child;
    try {
        child =
            Child::spawn({S(player), "--unpack", S(rom), S(data / "cache/roms-7z"), join(DSI_SUFFIXES, ",")}, options);
    } catch (const OsError&) {
        ::close(out[0]);
        ::close(out[1]);
        ::close(err[0]);
        ::close(err[1]);
        throw LaunchError("The .7z game could not be unpacked.");
    }
    ::close(out[1]);
    ::close(err[1]);
    std::string stdout_text, stderr_text;
    double deadline = monotonic() + 300;
    struct pollfd fds[2] = {{out[0], POLLIN, 0}, {err[0], POLLIN, 0}};
    int open_count = 2;
    while (open_count > 0) {
        int wait = int(std::max(0.0, deadline - monotonic()) * 1000);
        if (wait == 0) {
            child.kill();
            child.wait();
            ::close(out[0]);
            ::close(err[0]);
            throw LaunchError("The .7z game could not be unpacked.");
        }
        if (::poll(fds, 2, wait) < 0 && errno != EINTR) {
            break;
        }
        for (int i = 0; i < 2; i++) {
            if (fds[i].fd < 0 || !(fds[i].revents & (POLLIN | POLLHUP | POLLERR))) {
                continue;
            }
            char buffer[4096];
            auto n = ::read(fds[i].fd, buffer, sizeof buffer);
            if (n > 0) {
                (i == 0 ? stdout_text : stderr_text).append(buffer, size_t(n));
            } else if (n == 0 || errno != EINTR) {
                ::close(fds[i].fd);
                fds[i].fd = -1;
                open_count--;
            }
        }
    }
    auto code = child.wait();
    fs::path game = code && *code == 0 ? fs::path(strip(stdout_text)) : fs::path();
    if (game.empty() || !is_file(game)) {
        auto message = strip(stderr_text);
        auto at = message.rfind("rgds-play: ");
        if (at != std::string::npos) {
            message = message.substr(at + 11);
        }
        throw LaunchError(message.empty() ? "The .7z game could not be unpacked." : message);
    }
    return game;
}

// emulators.dsiware_arguments: DSiWare that needs a DSi gets the owner's four BIOS dumps and an SD folder.
inline std::vector<std::string> dsiware_arguments(const fs::path& rom, const fs::path& root, const Env& env,
                                                  bool prepare) {
    if (dsiware_kind(rom) != "dsi") {
        return {};
    }
    open_srl(rom); // an encrypted or broken .cia says so before anything else
    auto files = console_files(bios_folder(env));
    std::vector<std::string> missing;
    for (auto& [key, _] : BIOS_FILES()) {
        if (!files.count(key)) {
            missing.push_back(key);
        }
    }
    if (!missing.empty()) {
        log_err("DSiWare: missing " + join(missing, ", ") + " in " + S(bios_folder(env)));
        throw DsiwareUnreadable(NEEDS_BIOS);
    }
    auto sd = root / "dsi-sd";
    if (prepare) {
        make_dirs(sd);
    }
    std::vector<std::string> arguments;
    for (auto& [key, _] : BIOS_FILES()) {
        arguments.push_back("--" + key);
        arguments.push_back(S(files[key]));
    }
    arguments.push_back("--dsi-sd");
    arguments.push_back(S(sd));
    return arguments;
}

// emulators.ds_firmware_user: the DS profile's birthday and favourite colour (the launcher's accent).
inline IniFile::Section ds_firmware_user(const fs::path& player) {
    IniFile::Section user;
    auto birthday = split(get(read_fields(player / "ds.ini"), "birthday"), '-');
    if (birthday.size() == 2) {
        auto month = parse_int(birthday[0]), day = parse_int(birthday[1]);
        static const int days[] = {31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
        if (month && day && *month >= 1 && *month <= 12 && *day >= 1 && *day <= days[*month - 1]) {
            user.emplace_back("birthday_month", std::to_string(*month));
            user.emplace_back("birthday_day", std::to_string(*day));
        }
    }
    // ui.ini may hold accent= more than once (appended): the last one holds
    std::string accent;
    if (auto text = read_file(player / "ui.ini")) {
        for (auto& line : split_lines(*text)) {
            if (starts_with(line, "accent=")) {
                accent = strip(line.substr(7));
            }
        }
    }
    if (is_digits(accent) && accent.size() < 6 && std::stoi(accent) <= 15) {
        user.emplace_back("colour", std::to_string(std::stoi(accent)));
    }
    return user;
}

inline const Strings DS_LANGUAGES = {"ja", "en", "fr", "de", "it", "es"};

// emulators.ds_profile_language: ds.ini language=0-5, else the menu language where the DS has it, else English.
inline int ds_profile_language(const fs::path& player) {
    auto chosen = get(read_fields(player / "ds.ini"), "language");
    if (is_digits(chosen) && chosen.size() < 6 && std::stoi(chosen) <= 5) {
        return std::stoi(chosen);
    }
    std::string menu;
    if (auto text = read_file(player / "ui.ini")) {
        for (auto& line : split_lines(*text)) {
            if (starts_with(line, "language=")) {
                menu = strip(line.substr(9));
            }
        }
    }
    auto code = lower(split(menu, '-')[0]);
    auto at = std::find(DS_LANGUAGES.begin(), DS_LANGUAGES.end(), code);
    return at == DS_LANGUAGES.end() ? 1 : int(at - DS_LANGUAGES.begin());
}

inline int ds_game_language(const fs::path& player, const Fields& ds_input) {
    auto own = get(ds_input, "language");
    if (is_digits(own)) {
        return own.size() > 6 ? 5 : std::min(5, std::stoi(own));
    }
    return ds_profile_language(player);
}

// emulators.rumble_setting (player root): the strength, "0" when off.
inline std::string rumble_setting(const fs::path& player) {
    auto ui = read_fields(player / "ui.ini");
    auto value = parse_int(get(ui, "rumble_strength", "80"));
    long long strength = value ? std::max(10LL, std::min(100LL, *value)) : 80;
    return std::to_string(get(ui, "game_rumble", "1") != "0" ? strength : 0);
}

// emulators.rewind_setting (player root): Settings > Library > Rewind, off unless the player turned it on. A DS
// moment is the whole machine copied on the emulation thread every 2 s (8-17 ms on the handheld, December 2026): a
// late frame and an audio crackle every 2 s in heavy games like Mario Kart DS, so it is opt-in.
inline bool rewind_setting(const fs::path& player) {
    return get(read_fields(player / "ui.ini"), "rewind") == "1";
}

// emulators.base_environment: each engine gets its own preload and HOME; never another engine's hook.
inline Env base_environment() {
    auto env = current_environment();
    env.erase("RGDS_STATE_ATOMIC_REPLACE");
    static const Strings exact = {"LD_PRELOAD",
                                  "LD_LIBRARY_PATH",
                                  "SDL_VIDEO_DOUBLE_BUFFER",
                                  "RGDS_TOUCH_LIBRARY",
                                  "RGDS_CORE",
                                  "RGDS_CONTROL_FILE",
                                  "RGDS_STATE_DIR",
                                  "RGDS_STATE_SLOT",
                                  "RGDS_AUTOSTATE_FILE",
                                  "RGDS_AUTOLOAD",
                                  "RGDS_NATIVE_AUTOLOAD",
                                  "RGDS_THREADED_3D",
                                  "RGDS_AUTOSAVE",
                                  "RGDS_SHARED_MENU",
                                  "RGDS_MENU_LIVE",
                                  "RGDS_MENU_EXTERNAL",
                                  "RGDS_OVERLAY_FILE",
                                  "RGDS_GAME_KEYBOARD",
                                  "RGDS_MANUAL_ROM",
                                  "RGDS_MANUAL_ART",
                                  "RGDS_MANUAL_FONTS",
                                  "RGDS_MANUAL_PREFERENCES",
                                  "RGDS_MANUAL_SETTINGS",
                                  "RGDS_NO_CHECKPOINTS",
                                  "RGDS_ENGINE_3DS",
                                  "RGDS_CTR_CONTENT",
                                  "RGDS_CTR_PLAIN",
                                  "RGDS_CHEAT_DB",
                                  "RGDS_CHEAT_DIR",
                                  "RGDS_CHEAT_SHARED",
                                  "RGDS_CHEATS",
                                  "RGDS_3DS_SCALE",
                                  "RGDS_3DS_AUTO",
                                  "RGDS_3DS_AUTO_FILE",
                                  "RGDS_DS_AUTO",
                                  "RGDS_DS_AUTO_FILE",
                                  "RGDS_PLAYER_NAME"};
    for (auto it = env.begin(); it != env.end();) {
        auto& key = it->first;
        if (starts_with(key, "DSFLIP_") || starts_with(key, "DSHOOK_") || starts_with(key, "RAST") ||
            starts_with(key, "RGDS_SD_") || contains(exact, key)) {
            it = env.erase(it);
        } else {
            ++it;
        }
    }
    env["PATH"] = "/usr/sbin:/usr/bin:/sbin:/bin";
    env["SDL_TOUCH_MOUSE_EVENTS"] = "0";
    env["SDL_MOUSE_TOUCH_EVENTS"] = "0";
    env["SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS"] = "1";
    if (!env_get(env, "WAYLAND_DISPLAY").empty()) {
        env["SDL_VIDEODRIVER"] = "wayland";
    }
    return env;
}

inline const fs::path RGDS_OS_PANVK = "/usr/lib/rgds-panvk/libvulkan_panfrost.so";
inline const std::string RGDS_OS_PAD =
    "19009b4d4b4800000111000000010000,retrogame_joypad,a:b1,b:b0,x:b2,y:b3,back:b8,guide:b10,start:b9,"
    "leftstick:b11,rightstick:b12,leftshoulder:b4,rightshoulder:b5,dpup:b13,dpdown:b14,dpleft:b15,dpright:b16,"
    "leftx:a0,lefty:a1,rightx:a2,righty:a3,lefttrigger:b6,righttrigger:b7,platform:Linux,";
inline const std::string STOCK_PAD =
    "1900b655010000000100000000010000,ANBERNIC-rk3568-keys,a:b0,b:b1,x:b3,y:b2,back:b6,guide:b8,start:b7,"
    "leftstick:b9,rightstick:b12,leftshoulder:b4,rightshoulder:b5,dpup:h0.1,dpleft:h0.8,dpdown:h0.4,dpright:h0.2,"
    "leftx:a0,lefty:a1,rightx:a2,righty:a3,lefttrigger:b10,righttrigger:b11,platform:Linux,";

// ---- unicode for the DS nickname ---------------------------------------------------------------------------------

inline std::vector<uint32_t> code_points(const std::string& s) {
    std::vector<uint32_t> out;
    for (size_t i = 0; i < s.size();) {
        unsigned char c = s[i];
        int n = c < 0x80 ? 0 : (c >> 5) == 6 ? 1 : (c >> 4) == 14 ? 2 : 3;
        uint32_t cp = n == 0 ? c : n == 1 ? c & 0x1f : n == 2 ? c & 0x0f : c & 0x07;
        for (int k = 1; k <= n && i + k < s.size(); k++) {
            cp = cp << 6 | (static_cast<unsigned char>(s[i + k]) & 0x3f);
        }
        out.push_back(cp);
        i += size_t(n) + 1;
    }
    return out;
}

// str.isprintable for one character: not a control, format, separator (but space), surrogate or private use.
inline bool printable(uint32_t c) {
    if (c < 0x20 || (c >= 0x7f && c <= 0xa0) || c == 0xad) {
        return false;
    }
    if (c == 0x1680 || (c >= 0x2000 && c <= 0x200f) || (c >= 0x2028 && c <= 0x202f) || (c >= 0x205f && c <= 0x206f)) {
        return false;
    }
    if (c == 0x3000 || c == 0xfeff || (c >= 0xfff9 && c <= 0xfffb) || c == 0x061c || c == 0x180e) {
        return false;
    }
    if ((c >= 0xd800 && c <= 0xf8ff) || (c >= 0xf0000)) {
        return false;
    }
    return true;
}

inline std::string ds_nickname(const std::string& chosen) {
    std::string out;
    int units = 0;
    for (auto cp : code_points(chosen)) {
        if (!printable(cp)) {
            continue;
        }
        int need = cp >= 0x10000 ? 2 : 1;
        if (units + need > 10) {
            break;
        }
        units += need;
        JsonParser::put_utf8(out, cp);
    }
    return out;
}

// ---- 3DS: Pocket Native and Tanuki3DS ----------------------------------------------------------------------------

// pocket_native.native_plan: the plan for a 3DS game that plays its Pocket Native build, or nullopt for Tanuki3DS.
inline std::optional<Plan> native_plan(const fs::path& data, const fs::path& rom, const fs::path& identity_in,
                                       bool prepare, Env env) {
    auto identity = identity_in.empty() ? rom : identity_in;
    auto player = player_root(data);
    long long wanted = -1;
    if (auto v = parse_int(get(read_fields(player / "library" / game_key(identity) / "game.ini"), "engine_3ds"))) {
        wanted = *v == -1 || *v == 0 || *v == 1 ? *v : -1;
    }
    if (wanted == 0) {
        return std::nullopt;
    }
    auto title = pocket_native_title(rom);
    auto build = pocket_build_for(rom, title);
    if (!build && S(identity) != S(rom)) {
        build = pocket_build_for(identity, title);
    }
    std::optional<fs::path> engine;
    for (auto folder :
         {fs::path("/data/rgds/engines/pocket-native"), fs::path("/usr/share/rgds/engines/pocket-native")}) {
        if (is_file(folder / "pocket-native")) {
            engine = folder;
            break;
        }
    }
    if (!build || !engine) {
        if (wanted == 1) {
            throw LaunchError(!build
                                  ? "This game has no Pocket Native build here. Build it with the Pocket Native kit "
                                    "and copy it to the 3DS folder, or choose Tanuki3DS in its options."
                                  : "Pocket Native is not installed on this handheld. Choose Tanuki3DS in the game's "
                                    "options.");
        }
        return std::nullopt;
    }
    // the game's saves and settings are the player's; the GPU's built programs are the handheld's
    auto saves = player / "emulators/pocket-native" / title;
    auto cache = device_root(player) / "cache/pocket-native";
    auto config = player / "emulators/pocket-native/config";
    if (prepare) {
        for (auto& folder : {saves, cache, config}) {
            make_dirs(folder);
        }
    }
    for (auto key : {"XDG_DATA_HOME", "SDL_VIDEODRIVER", "SDL_RENDER_DRIVER", "SDL_KMSDRM_FIRST", "LD_PRELOAD"}) {
        env.erase(key);
    }
    env["ZAKURO_FAST"] = "1";
    env["ZAKURO_KMS"] = "1";
    env["ZAKURO_ROOT"] =
        S(build->parent_path().filename() == "games" ? build->parent_path().parent_path() : build->parent_path());
    env["ZAKURO_DATA"] = S(saves);
    env["ZAKURO_RECOMPILED"] = S(*build / "title.so");
    env["ZAKURO_SHADER_MANIFEST"] = S(saves / "shaders.txt");
    env["ZAKURO_VERTEX_LIST"] = S(*build / "vertex/vertex.txt");
    env["POCKET_NATIVE_TITLES"] = S(*engine / "titles");
    env["POCKET_NATIVE_POWER"] = S(*engine / "power.sh");
    env["POCKET_NATIVE_CONFIG"] = S(config);
    env["XDG_CACHE_HOME"] = S(cache);
    env["HOME"] = S(saves);
    env["MESA_SHADER_CACHE_MAX_SIZE"] = "1G";
    // the shared game menu: Home, the switcher, captures; no checkpoints (the games save themselves)
    env["RGDS_CORE"] = "rgds-play";
    env["RGDS_ENGINE_3DS"] = "pocket-native";
    env["RGDS_CONTROL_FILE"] = S(data / "session/emulator.control");
    env["RGDS_AUTOSAVE"] = "0";
    env["RGDS_NO_CHECKPOINTS"] = "1";
    env["RGDS_SHARED_MENU"] = "1";
    env["RGDS_MENU_LIVE"] = "1";
    // pocket_native.touch_place: the bus place of the touch screen's event device (fe5e0000.i2c)
    auto device = env_get(env, "RGDS_TOUCH_DEV");
    if (!device.empty()) {
        auto place = resolve(fs::path("/sys/class/input") / py_name(device) / "device");
        for (auto& part : split(S(place), '/')) {
            if (ends_with(part, ".i2c")) {
                env["ZAKURO_TOUCH_BOTTOM"] = part;
                break;
            }
        }
    }
    if (is_file(*build / "drops.txt")) {
        auto drops = read_text(*build / "drops.txt");
        if (!drops) {
            throw_errno(S(*build / "drops.txt"));
        }
        env["ZAKURO_DROP_DRAWS"] = strip(*drops);
    }
    Plan plan;
    plan.command = {"nice", "-n", "-5", S(*engine / "pocket-native"), S(rom)};
    plan.cwd = S(*build); // the build's sysdata (system font, Mii parts) is read from beside it
    plan.env = env;
    return plan;
}

// emulators.seed_tanuki: a new profile's shader and block lists and the DSP firmware, copied when missing.
inline void seed_tanuki(const fs::path& owner_home, const fs::path& home) {
    std::string share = ".local/share/Tanuki3DS";
    for (auto folder : {share + "/shaders", share + "/jit"}) {
        std::vector<fs::path> items;
        std::error_code ec;
        for (fs::directory_iterator it(owner_home / folder, ec); !ec && it != fs::directory_iterator();
             it.increment(ec)) {
            if (ends_with(it->path().filename().string(), ".list")) {
                items.push_back(it->path());
            }
        }
        std::sort(items.begin(), items.end());
        for (auto& item : items) {
            copy_missing(item, home / folder / item.filename());
        }
    }
    auto firmware = share + "/3ds/sdmc/3ds/dspfirm.cdc";
    if (is_file(owner_home / firmware)) {
        copy_missing(owner_home / firmware, home / firmware);
    }
}

// emulators.check_3ds_file: refuse a 3DS game whose copy to the card was cut short. Tanuki3DS answers one with a game
// list of its own, which the handheld's buttons cannot leave.
inline void check_3ds_file(const fs::path& rom) {
    auto head = read_head(rom, 0x200);
    if (!head) {
        return; // a missing card has its own words
    }
    auto size = std::uint64_t(size_of(rom));
    auto units = [&](size_t at) {
        return at + 4 <= head->size() ? std::uint64_t(le(*head, at, 4)) * 0x200 : 0;
    };
    auto magic = [&](size_t at, const char* want) {
        return head->size() >= at + 4 && !head->compare(at, 4, want);
    };
    auto suffix = lower(S(rom.extension()));
    std::optional<ctr_content::Cia> cia;
    if (suffix == ".cia") {
        cia = ctr_content::read_cia(rom);
        if (cia && cia->fault == ctr_content::Fault::Encrypted) {
            throw LaunchError("This file is encrypted. Copy the decrypted file instead.");
        }
    }
    bool whole = suffix == ".cci" || suffix == ".3ds" ? magic(0x100, "NCSD") && units(0x120) + units(0x124) <= size
                 : suffix == ".cxi"                   ? magic(0x100, "NCCH") && units(0x104) <= size
                 : suffix == ".cia"
                     ? cia && cia->kind == ctr_content::Kind::Game && cia->fault == ctr_content::Fault::None
                     : magic(0, "3DSX");
    if (!whole) {
        throw LaunchError("This 3DS game file is damaged or incomplete: copy it to the card again");
    }
}

// emulators.wireless_3ds: does this start take a friend along (a fresh ticket from Nearby, and a profile that may)?
inline bool wireless_3ds(const fs::path& data, const fs::path& rom, bool take) {
    const bool friend_there = !play_together_friend(data).empty();
    if (!play_together_ticket(data, rom, take) || !friend_there) {
        return false;
    }
    const auto limits = read_fields(player_root(data) / "profile.ini");
    const auto id = ctr_wireless::game_id(rom);
    const auto engine = ctr_content::engine_folder();
    return !id.empty() && (get(limits, "restricted") != "1" || get(limits, "wireless") == "1") &&
           (ctr_wireless::tested(id) || (engine && ctr_content::engine_has(*engine, "wireless-any")));
}

// emulators.loads_resume_point: does this start want to go on from the point where the player left off?
inline bool loads_resume_point(const fs::path& player, bool fresh_start) {
    return !fresh_start && (getenv_opt("RGDS_FORCE_AUTOLOAD").value_or("") == "1" || policy(player).first);
}

// emulators.asks_nothing: a Little kid's profile, which the launcher starts games on without a question.
inline bool asks_nothing(const fs::path& player) {
    return get(read_fields(player / "profile.ini"), "simple") == "1";
}

// emulators.chosen_3ds_set: the update, extra content and mods this start uses. A point made with others is continued
// with those, or not at all (a Little kid starts over, with no one to ask). run_once asks too, before save_guard::protect: the same files give the same answer.
inline ctr_content::Set chosen_3ds_set(const fs::path& data, const fs::path& rom, const fs::path& identity,
                                       bool fresh_start, bool wireless) {
    const auto engine = ctr_content::engine_folder();
    if (!engine || !ctr_content::engine_has(*engine, "content") || getenv_opt("RGDS_CTR_PLAIN").value_or("") == "1") {
        return {};
    }
    const auto player = player_root(data);
    const auto library = player / "library" / game_key(identity);
    auto choices = ctr_content::read_choices(library / "addons.ini");
    if (wireless) {
        choices.mods_on.clear(); // both sides must be the same game
    }
    auto set = ctr_content::choose(ctr_content::find(rom, data / "cache/3ds-content.tsv"), choices);
    const auto point = library / ("auto-" + PLAY_CORE + ".dss");
    if (wireless || !loads_resume_point(player, fresh_start) || !ctr_content::differs(point, set)) {
        return set;
    }
    const auto text = ctr_content::state_text(point);
    if (!text) {
        ctr_content::Set plain;
        plain.extra = set.extra;
        return plain;
    }
    const auto made = ctr_content::parse(*text, nullptr);
    if (!made || !ctr_content::still_there(*made)) {
        if (asks_nothing(player)) {
            return set;
        }
        throw LaunchError("This game's update or mods are missing. Open Updates & mods in Game options.");
    }
    return *made;
}

// emulators.settled_scale: what Automatic starts with, the scale it settled on last time.
inline std::string settled_scale(const fs::path& file) {
    const auto quarters = parse_int(get(read_fields(file), "quarters", "8"));
    return quarters && *quarters >= 4 && *quarters < 4 + (long long)tanuki::scales.size()
               ? tanuki::scales[size_t(*quarters - 4)]
               : "2";
}

// emulators.settled_ds_scale: the same for a DS game (dscore's auto_scale_host.h writes it).
inline long long settled_ds_scale(const fs::path& file) {
    const auto halves = parse_int(get(read_fields(file), "halves", "4"));
    return halves == 5 ? 25 : halves == 6 ? 3 : halves == 8 ? 4 : 2;
}

// emulators.tanuki_plan: 3DS games on Tanuki3DS (SDL3, not on the bridge; it speaks the shared menu's files itself).
inline Plan tanuki_plan(const fs::path& app, const fs::path& data, const fs::path& rom, bool prepare,
                        const fs::path& identity_in, bool fresh_start) {
    check_3ds_file(rom);
    const auto engine = ctr_content::engine_folder();
    // an engine from before .cia games answers one with its own game list
    if (!engine || (lower(S(rom.extension())) == ".cia" && !ctr_content::engine_has(*engine, "content"))) {
        throw LaunchError("No emulator for 3DS games is installed on this handheld.");
    }
    auto identity = identity_in.empty() ? rom : identity_in;
    auto player = player_root(data);
    // its settings and the games' saves stay under userdata: /root is RAM on RG DS OS
    auto home = player / "emulators/rgds-play/3ds";
    auto settings = home / ".local/share/Tanuki3DS";
    if (prepare) {
        make_dirs(settings);
        if (!is_owner(player)) {
            seed_tanuki(device_root(player) / "emulators/rgds-play/3ds", home);
        }
        if (!is_file(settings / "ctremu.ini") && is_file(*engine / "ctremu.ini")) {
            copy_bytes(*engine / "ctremu.ini", settings / "ctremu.ini");
        }
    }
    auto env = base_environment();
    for (auto key : {"XDG_DATA_HOME", "SDL_VIDEODRIVER", "SDL_RENDER_DRIVER", "SDL_KMSDRM_FIRST"}) {
        env.erase(key);
    }
    // the renderer on its own thread, each screen on its panel, the patched Mesa
    env["HOME"] = S(home);
    env["SPIKE_NOGUI"] = "1";
    env["SPIKE_PANELS"] = "1";
    env["SPIKE_PIN"] = "1";
    env["MESA_NEW"] = "1";
    auto auto_load = loads_resume_point(player, fresh_start), auto_save = policy(player).second;
    const auto friend_key = play_together_friend(data);
    env.erase("RGDS_CTR_WIRELESS");
    const bool wireless = wireless_3ds(data, rom, prepare);
    const auto set = chosen_3ds_set(data, rom, identity, fresh_start, wireless);
    if (wireless) {
        env["RGDS_CTR_WIRELESS"] = ctr_wireless::game_id(rom, set.update ? set.update->version : 0);
        env["RGDS_NO_CHECKPOINTS"] = "1";
        env["RGDS_PLAY_LINK"] = friend_key;
        env["RGDS_PLAY_LINK_FOLDER"] = S(player / "nearby");
        env.erase("RGDS_NATIVE_AUTOLOAD");
        auto_load = auto_save = false;
        const auto name = ds_nickname(get(read_fields(player / "ds.ini"), "nickname"));
        env["RGDS_PLAYER_NAME"] = name.empty() ? "RG DS Core" : name;
    }
    const auto content = data / "session/ctr-content.tsv";
    if (prepare) {
        unlink_missing_ok(content);
    }
    if (!set.empty()) {
        env["RGDS_CTR_CONTENT"] = S(content);
        if (prepare) {
            atomic_write(content, ctr_content::text(set, ctr_content::game_title(rom)), false);
        }
    }
    if (ctr_content::engine_has(*engine, "cheats")) {
        const fs::path codes = "emulators/rgds-play/cheats/3ds";
        const auto limits = read_fields(player / "profile.ini");
        if (is_file(*engine / "cheats.db")) {
            env["RGDS_CHEAT_DB"] = S(*engine / "cheats.db");
        }
        env["RGDS_CHEAT_DIR"] = S(player / codes);
        if (!is_owner(player)) {
            env["RGDS_CHEAT_SHARED"] = S(device_root(player) / codes);
        }
        if (wireless || (get(limits, "restricted") == "1" && get(limits, "cheats") != "1")) {
            env["RGDS_CHEATS"] = "0";
        }
    }
    auto autostate = player / "library" / game_key(identity) / "auto-rgds-play.dss";
    env["RGDS_CORE"] = "rgds-play";
    env["RGDS_CONTROL_FILE"] = S(data / "session/emulator.control");
    env["RGDS_AUTOSTATE_FILE"] = S(autostate);
    env["RGDS_AUTOSAVE"] = auto_save ? "1" : "0";
    env["RGDS_SHARED_MENU"] = "1";
    env["RGDS_MENU_LIVE"] = "1";
    if (auto_load && is_file(autostate) && !ctr_content::differs(autostate, set)) {
        env["RGDS_NATIVE_AUTOLOAD"] = "1";
    }
    // the game's Graphics page, the volume bar and the FPS counter
    auto shown = view(player, identity);
    auto own = strip(get(read_fields(player / "library" / game_key(identity) / "game.ini"), "filter", "-1"));
    auto own_value = parse_int(own);
    bool own_ok = !own.empty() && is_digits(own[0] == '-' ? own.substr(1) : own);
    auto shader =
        shader_for(identity, own_ok && own_value ? *own_value : -1, 0, defaults_filter(system_defaults(player, "3ds")));
    if (!app.empty()) {
        env["RGDS_SHADER_DIR"] = S(app / "emulators/shaders");
        env["RGDS_GAME_KEYBOARD"] = S(app);
    }
    env["RGDS_VOLUME_DATA"] = S(data);
    env["RGDS_UI_FILE"] = S(player / "ui.ini");
    env["RGDS_FPS"] = get(read_fields(data / "performance.ini"), "fps") == "1" ? "1" : "0";
    env["RGDS_3DS_VIEW"] = std::to_string(index_of(FITS, shown.fit)) + " " +
                           std::to_string(index_of(SECONDS, shown.second)) + " " + std::to_string(shader) + " " +
                           shown.frame;
    env["RGDS_3DS_SCALE"] = shown.scale;
    if (shown.scale == "auto") {
        const auto settled = player / "library" / game_key(identity) / "scale.auto";
        const bool able = ctr_content::engine_has(*engine, "auto-scale");
        env["RGDS_3DS_SCALE"] = able ? settled_scale(settled) : "1";
        if (able) {
            env["RGDS_3DS_AUTO"] = "1";
            env["RGDS_3DS_AUTO_FILE"] = S(settled);
        }
    }
    Plan plan;
    plan.command = {"nice", "-n", "-5", "sh", S(*engine / "run.sh"), S(rom)};
    plan.cwd = S(home);
    plan.env = env;
    return plan;
}

namespace ports { // plan_ports.hpp
inline std::pair<long long, long long> panel_size(const fs::path& drm);
}

// The Switch engine (tools/eden): a development copy on the data partition first, else the image's. RGDS_SWITCH_ENGINE
// names one in tests.
inline std::optional<fs::path> switch_engine() {
    std::vector<fs::path> folders = {"/data/rgds/engines/eden", "/usr/share/rgds/engines/eden"};
    if (const auto named = getenv_opt("RGDS_SWITCH_ENGINE")) {
        folders = {*named};
    }
    for (const auto& folder : folders) {
        if (is_file(folder / "run.sh")) {
            return folder;
        }
    }
    return std::nullopt;
}

// Switch games on Eden: like Tanuki3DS a program of its own that speaks the shared menu's files itself. It keeps no
// checkpoints (play_options.NO_CHECKPOINTS). Its settings, console storage and SD card belong to the profile.
inline Plan switch_plan(const fs::path& app, const fs::path& data, const fs::path& rom, const fs::path& identity,
                        bool prepare) {
    const auto engine = switch_engine();
    if (!engine) {
        throw LaunchError("No emulator for Switch games is installed on this handheld.");
    }
    const auto player = player_root(data);
    const auto home = player / "emulators/rgds-play/switch";
    if (py_suffix_lower(rom) != ".nro" && !is_file(home / "share/eden/keys/prod.keys")) {
        throw LaunchError("This game needs the keys from your own Switch. Homebrew (.nro) plays without them.");
    }
    // Homebrew keeps its files on the SD card it came as; a game from the shop gets a card of the profile's own
    const auto card = py_suffix_lower(rom) == ".nro" ? switch_game::card_folder(rom) : home / "sdmc";
    if (prepare) {
        make_dirs(card);
        make_dirs(home); // the plan's working folder
    }
    auto env = base_environment();
    for (auto key : {"XDG_DATA_HOME", "XDG_CONFIG_HOME", "XDG_CACHE_HOME", "SDL_VIDEODRIVER", "SDL_RENDER_DRIVER",
                     "SDL_KMSDRM_FIRST"}) {
        env.erase(key);
    }
    env["HOME"] = S(home);
    env["SDL_AUDIODRIVER"] = "alsa";
    env["RGDS_CORE"] = "rgds-play";
    env["RGDS_CONTROL_FILE"] = S(data / "session/emulator.control");
    env["RGDS_AUTOSAVE"] = "0";
    env["RGDS_SHARED_MENU"] = "1";
    env["RGDS_MENU_LIVE"] = "1";
    env["RGDS_NO_CHECKPOINTS"] = "1";
    env["RGDS_FPS"] = get(read_fields(data / "performance.ini"), "fps") == "1" ? "1" : "0";
    const auto [width, height] = ports::panel_size("/sys/class/drm");
    env["RGDS_PANEL_WIDTH"] = std::to_string(width);
    env["RGDS_PANEL_HEIGHT"] = std::to_string(height);
    env["RGDS_SWITCH_CARD"] = S(card);
    const auto chosen = read_fields(player / "library" / game_key(identity) / switch_game::settings_file);
    env["RGDS_SWITCH_SIZE"] =
        std::to_string(switch_game::sizes[switch_game::size_index(get(chosen, "size", ""))].setting);
    // the shared keyboard (rgds-launcher --game-keyboard) for a game's text entry
    env["RGDS_APP"] = S(app);
    env["RGDS_DATA"] = S(data);
    Plan plan;
    plan.command = {"nice", "-n", "-5", "bash", S(*engine / "run.sh"), S(rom)};
    plan.cwd = S(home);
    plan.env = env;
    return plan;
}

// ---- emulators.resolve_rom ---------------------------------------------------------------------------------------

inline fs::path resolve_rom(const fs::path& rom_in, const fs::path& data, const std::string& core) {
    auto rom = resolve_strict(rom_in);
    if (core == PORT_CORE) {
        return rom; // a port's script, or the PortMaster entry
    }
    if (core == PLAY_CORE) {
        if (system_of(rom) == "nds") {
            throw LaunchError("RG DS Play opens Game Boy and Game Boy Advance games.");
        }
        // it opens other archives itself; a C64 game writes high scores to its unpacked disks, so they are the player's
        return unpacked_disks(rom, player_root(data));
    }
    if (system_of(rom) != "nds") {
        throw LaunchError("This game is played with RG DS Play, not a DS engine.");
    }
    auto suffix = py_suffix_lower(rom);
    if (contains(DSI_SUFFIXES, suffix)) {
        return rom;
    }
    if (suffix == ".7z") {
        return unpacked_7z(rom, data, own_app());
    }
    if (suffix != ".zip") {
        throw LaunchError("Choose an .nds, .dsi, .srl, .cia, .zip or .7z game.");
    }
    // hash, validate and extract the same file: a replaced ZIP cannot mix one file's identity with another's ROM
    int fd = ::open(rom.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        throw_errno(S(rom));
    }
    struct stat before{};
    ::fstat(fd, &before);
    auto identity = [](const struct stat& st) {
        auto s = file_stamp(st);
        return std::vector<long long>{s[0], s[1], s[3], s[4], s[5]};
    };
    auto unchanged = [&]() {
        struct stat now{};
        ::fstat(fd, &now);
        if (identity(now) != identity(before)) {
            throw LaunchError("The game archive changed while being read. Try launching it again.");
        }
    };

    struct Closer {
        int fd;

        ~Closer() { ::close(fd); }
    } closer{fd};

    Sha256 digest;
    std::vector<char> buffer(1 << 20);
    while (true) {
        auto n = ::read(fd, buffer.data(), buffer.size());
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n < 0) {
            throw_errno(S(rom));
        }
        if (n == 0) {
            break;
        }
        digest.update(buffer.data(), size_t(n));
    }
    unchanged();
    ZipReader archive(fs::path("/dev/fd") / std::to_string(fd));
    std::vector<const ZipEntry*> games;
    for (auto& info : archive.entries) {
        auto& name = info.filename;
        auto parts = split(name, '/');
        uint32_t mode = info.external_attr >> 16;
        if ((!name.empty() && name[0] == '/') || std::find(parts.begin(), parts.end(), "..") != parts.end() ||
            name.find('\\') != std::string::npos || S_ISLNK(mode)) {
            throw LaunchError("Archive contains an unsafe path or symlink.");
        }
        if (!info.is_dir() && contains(DSI_SUFFIXES, py_suffix_lower(name))) {
            games.push_back(&info);
        }
    }
    if (games.size() != 1) {
        throw LaunchError("A ZIP must contain exactly one DS game.");
    }
    auto& member = *games[0];
    if (member.file_size > 1024ULL * 1024 * 1024) {
        throw LaunchError("Archived game exceeds the 1 GiB development limit.");
    }
    auto output = data / "cache" / "roms" / digest.hexdigest() / py_name(member.filename);
    if (is_file(output) && (uint64_t)size_of(output) == member.file_size) {
        unchanged();
        return output;
    }
    make_dirs(py_parent(output));
    auto temporary = with_name(output, py_name(output) + ".partial");
    try {
        int out = ::open(temporary.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
        if (out < 0) {
            throw_errno(S(temporary));
        }
        try {
            archive.extract(member, [&](const char* p, size_t n) {
                size_t done = 0;
                while (done < n) {
                    auto w = ::write(out, p + done, n - done);
                    if (w < 0) {
                        if (errno == EINTR) {
                            continue;
                        }
                        throw_errno(S(temporary));
                    }
                    done += size_t(w);
                }
            });
            ::fsync(out);
        } catch (...) {
            ::close(out);
            throw;
        }
        ::close(out);
        unchanged();
        replace_file(temporary, output);
    } catch (...) {
        if (path_exists(temporary)) {
            unlink_quiet(temporary);
        }
        throw;
    }
    return output;
}

// ---- emulators.launch_plan ---------------------------------------------------------------------------------------

#include "plan_ports.hpp"

inline const Strings INTEGER_SCALES = {"off", "under", "over"};

inline Plan launch_plan(const std::string& core, const fs::path& app, const fs::path& data, const fs::path& rom,
                        bool prepare, const fs::path& identity_in, bool fresh_start) {
    if (!known_core(core)) {
        throw LaunchError("Unknown emulator: " + core);
    }
    auto identity = identity_in.empty() ? rom : identity_in;
    if (core == PLAY_CORE && system_of(identity) == "3ds") {
        // A paired launch needs the same wireless protocol on both sides.
        if (play_together_ticket(data, rom, false) && !play_together_friend(data).empty() &&
            !ctr_wireless::game_id(rom).empty()) {
            return tanuki_plan(app, data, rom, prepare, identity_in, fresh_start);
        }
        // a game the owner built with Pocket Native plays that build (docs/3DS.md#pocket-native)
        if (auto native = native_plan(data, rom, identity_in, prepare, base_environment())) {
            return *native;
        }
        return tanuki_plan(app, data, rom, prepare, identity_in, fresh_start);
    }
    if (core == PLAY_CORE && system_of(identity) == "switch") {
        return switch_plan(app, data, rom, identity, prepare);
    }
    if (retired_core(core)) {
        throw LaunchError(core + " is retired; DSCore plays DS games.");
    }
    if (core == PORT_CORE) {
        // A PortMaster port: a script and its process tree, run by port_runner (no engine, no bridge).
        return ports::launch_plan(app, data, rom, base_environment(), prepare);
    }
    if (prepare && is_file(app / "manifest.json")) {
        verify_engine(app, core);
    }
    auto found = find_binary(core, app);
    if (!found) {
        throw LaunchError(independent() ? core + " is missing. Install its verified application payload."
                                        : core + " is missing. Copy the supplied local emulator payload.");
    }
    auto binary = *found;
    auto env = base_environment();
    auto player = player_root(data);
    auto key = game_key(identity);
    auto filter_choice = display_filter(app, player, identity);
    if (core == PLAY_CORE) {
        // a game on Default gets its system's screen (GBA screen for the GBA), never a DS screen
        auto own = strip(get(read_fields(player / "library" / key / "game.ini"), "filter", "-1"));
        bool own_ok = !own.empty() && is_digits(own[0] == '-' ? own.substr(1) : own);
        filter_choice = shader_for(rom, own_ok ? *parse_int(own) : -1, filter_choice,
                                   defaults_filter(system_defaults(player, system_of(identity))));
    }
    auto tuning = game_options(app, player, identity);
    std::string display = "wayland";
    if (core == DS_CORE) {
        // direct display: DSCore presents on KMS itself while Weston is stopped
        if (rgds_os()) {
            display = "kms"; // no compositor at all: the menu is the bridge's overlay
        } else if (tuning.rgds_direct && !env_get(env, "WAYLAND_DISPLAY").empty()) {
            if (direct_display_available()) {
                display = "kms";
            }
        }
        long long scale;
        if (env_has(env, "RGDS_VK_SCALE")) {
            auto v = parse_int(env_get(env, "RGDS_VK_SCALE"));
            scale = v ? *v : 1;
        } else {
            scale = tuning.rgds_scale;
        }
        if (std::find(RGDS_SCALES.begin(), RGDS_SCALES.end(), scale) == RGDS_SCALES.end()) {
            scale = std::max(1LL, std::min(5LL, scale));
        }
        const bool automatic = scale == 0;
        const auto settled = player / "library" / key / "scale.auto";
        if (automatic) {
            scale = settled_ds_scale(settled);
        }
        // a two-console session runs native: the hidden copy draws in software and must not part from this one
        if (play_together_ticket(data, rom, false)) {
            scale = 1;
        }
        env["RGDS_3D_SMOOTH"] = std::to_string(tuning.rgds_smooth);
        env["RGDS_2D_FILTER"] = std::to_string(tuning.rgds_2d);
        env["RGDS_ACTIVE_SCALE"] = std::to_string(scale);
        auto candidate = with_name(binary, "rgds-experimental-vulkan");
        fs::path driver = py_parent(binary) / "lib/libvulkan_panfrost.so";
        if (rgds_os() && is_file(RGDS_OS_PANVK)) {
            // RG DS OS runs panfrost with upstream PanVK, which lists Bifrost only on request
            driver = RGDS_OS_PANVK;
            env["PAN_I_WANT_A_BROKEN_VULKAN_DRIVER"] = "1";
        }
        bool live_graphics = scale > 1 && is_file(candidate) && is_file(driver);
        if (automatic && scale > 1 && !live_graphics) {
            scale = 1; // nobody asked for high resolution by name
            env["RGDS_ACTIVE_SCALE"] = "1";
        }
        if (scale > 1 && !live_graphics) {
            throw LaunchError(
                "DSCore high-resolution renderer is missing. Install the verified Vulkan payload or select "
                "Native.");
        }
        if (live_graphics) {
            // native runs the lean GCC + PGO binary; 2x-5x the Vulkan one
            binary = candidate;
            auto icd = data / "emulators/rgds-experimental/panvk.json";
            if (prepare) {
                make_dirs(py_parent(icd));
                Json content;
                content["file_format_version"] = "1.0.0";
                Json icd_entry;
                icd_entry["library_path"] = S(driver);
                icd_entry["api_version"] = "1.3.0";
                content["ICD"] = icd_entry;
                write_then_replace(with_name(icd, py_stem(icd) + ".pending"), icd, json_dumps(content) + "\n");
            }
            // tested on the standard RG DS (Mali-G52, kbase JM 11.47): 56-byte atoms, no context warm-up
            env["RGDS_VK_SCALE"] = std::to_string(scale);
            env["DS_GPU3D"] = scale > 1 ? "1" : "0";
            env["VK_ICD_FILENAMES"] = S(icd);
            env["PANVK_ATOM_STRIDE"] = "56";
            env["PANVK_KBASE_DVFS"] = "none";
            env["PANVK_KBASE_WARMUP_MS"] = "0";
            // the file is there for a game switched to Automatic while it runs, too
            env["RGDS_DS_AUTO_FILE"] = S(settled);
            if (automatic) {
                env["RGDS_DS_AUTO"] = "1";
            }
            // adaptive 2x drops heavy 3D stretches to native to hold 60 fps; an explicit DS_ADAPTIVE wins
            if (!env_has(env, "DS_ADAPTIVE")) {
                env["DS_ADAPTIVE"] = std::to_string(tuning.rgds_adaptive);
            }
        }
        // DSCore paces itself: stock's SDL_RENDER_VSYNC=1 would make every swap wait for the display
        env["SDL_RENDER_VSYNC"] = "0";
    }

    auto ds_input = read_fields(player / "library" / key / "ds-input.ini");
    auto ds_language = ds_game_language(player, ds_input);
    bool ds_microphone = get(ds_input, "microphone", "1") != "0";
    // local wireless: DSCore's net.mode twin, each handheld running both consoles
    // (docs/NETWORK.md#two-console-netplay); only a Nearby Play or Join starts one (its ticket), a game's old
    // wireless=1 no longer does (1 Dec 2026)
    auto friend_key = play_together_friend(data);
    bool together = play_together_ticket(data, rom, prepare);
    std::string ds_wireless = together ? "twin" : "off";
    // a Kid profile is on no one's network unless the owner said so
    auto limits = read_fields(player / "profile.ini");
    // online play: Nintendo WFC through a fan-run service; exclusive with local wireless
    auto online = get(ds_input, "online", "0");
    std::string ds_online = online == "1" ? "wiimmfi" : online == "2" ? "wiilink" : "";
    if (!ds_online.empty() && together) {
        ds_online = ""; // a session asked for now wins over the game's setting
    }
    if (!ds_online.empty()) {
        ds_wireless = "internet";
    }
    if (get(limits, "restricted") == "1" && get(limits, "wireless") != "1") {
        ds_wireless = "off";
        ds_online = "";
    }
    // while the engine looks for the other handheld it keeps this file; Nearby shows Join only then
    auto twin_waiting = data / "session" / "twin-waiting";
    if (prepare) {
        unlink_quiet(twin_waiting); // one left by an engine that ended mid-wait
    }
    if (ds_wireless == "twin") {
        env["DS_TWIN_WAITING_FILE"] = S(twin_waiting);
    }
    if (ds_wireless == "twin" && !friend_key.empty()) {
        env["RGDS_PLAY_LINK"] = friend_key;
        env["RGDS_PLAY_LINK_FOLDER"] = S(player / "nearby");
    }
    auto nickname_source = get(ds_input, "nickname");
    if (nickname_source.empty()) {
        nickname_source = get(read_fields(player / "ds.ini"), "nickname");
    }
    if (nickname_source.empty()) {
        nickname_source = core == DS_CORE ? "RG DS Core" : "DSperate";
    }
    auto nickname = ds_nickname(nickname_source);
    if (nickname.empty()) {
        nickname = "RG DS Core";
    }
    auto ds_user = ds_firmware_user(player);
    env["RGDS_DS_LANGUAGE"] = std::to_string(ds_language);
    env["RGDS_MICROPHONE"] = ds_microphone ? "1" : "0";

    if (!shader_supported(app, core, filter_choice)) {
        auto& shaders = shader_catalog(app);
        if (filter_choice < 0 || filter_choice >= (long long)shaders.size()) {
            throw LaunchError("tuple index out of range");
        }
        log_err(shaders[size_t(filter_choice)].name + " is unavailable in " + core + "; using Off.");
        filter_choice = 0;
    }
    env["RGDS_VOLUME_HELPER"] = S(app / "runtime/audio.py");
    env["RGDS_VOLUME_DATA"] = S(data);
    env["RGDS_VOLUME_KEYS"] = "1";
    env["RGDS_UI_FILE"] = S(player / "ui.ini");
    env["RGDS_SHADER"] = std::to_string(filter_choice);
    env["RGDS_FPS"] =
        env_get(env, "RGDS_FPS") == "1" || get(read_fields(data / "performance.ini"), "fps") == "1" ? "1" : "0";
    env["RGDS_SHADER_DIR"] = S(app / "emulators/shaders");
    env["RGDS_RUMBLE"] = rumble_setting(player);
    if (!rewind_setting(player) && !env_has(env, "DS_REWIND")) {
        env["DS_REWIND"] = "0"; // an explicit DS_REWIND (benchmark runs) wins
    }
    env["RGDS_CONTROLS_GLOBAL"] = S(device_root(data) / "controls.ini");
    env["RGDS_CONTROLS_FILE"] = S(player_root(data) / "library" / key / "controls.ini");
    // the triggers this system's games use: the bridge hands a fast-forward button among them to the game
    auto triggers = GAME_TRIGGERS.find(system_of(identity));
    env["RGDS_GAME_TRIGGERS"] = triggers == GAME_TRIGGERS.end() ? "" : join(triggers->second, ",");
    env["RGDS_ENGINE_BINARY"] = S(binary);
    env["RGDS_OWN_FF_HUD"] = core == DS_CORE ? "1" : "0";
    env["TZ"] = timezone_value(read_fields(data / "system.ini"));
    std::vector<std::string> command = {S(binary)};
    fs::path cwd = py_parent(binary);
    auto bridge = select_bridge(core, app / "emulators/hooks");
    fs::path config;
    if (dsperate_core(core)) {
        auto root = player / "emulators" / core;
        auto home = root / "home";
        config = root / "config.ini";
        bool auto_load = false;
        if (prepare) {
            make_dirs(home / ".config/dsperate/games");
            auto profile = app / "assets/emulator-profiles/dsperate.ini";
            if (!is_file(profile)) {
                profile = app / "emulators/dsperate.ini";
            }
            copy_missing(is_file(profile) ? std::optional<fs::path>(profile) : std::nullopt, config);
            bool auto_save;
            std::tie(auto_load, auto_save) = policy(player);
            if (getenv_opt("RGDS_FORCE_AUTOLOAD").value_or("") == "1") {
                auto_load = true;
            }
            if (fresh_start) {
                auto_load = false;
            }
            // an empty cheats path leaves DSCore its own lookup (beside the game, then its config folder)
            std::optional<fs::path> cheats;
            if (core == DS_CORE) {
                cheats = dscore_cheat_database(data, rom, true, app);
            }
            IniFile::Section keys, pad;
            for (auto name : {"a", "b", "x", "y", "l", "r", "start", "select", "up", "down", "left", "right"}) {
                keys.emplace_back(name, "none");
            }
            section_config(config, IniUpdates{{"emu",
                                               {{"autoload", auto_load ? "true" : "false"},
                                                {"autosave", auto_save ? "true" : "false"},
                                                {"frameskip", std::to_string(tuning.frameskip)}}},
                                              {"paths",
                                               {{"saves", S(root / "saves")},
                                                {"states", S(root / "states")},
                                                {"cheats", cheats ? S(*cheats) : ""}}},
                                              {"hotkeys",
                                               {{"pause", "none"},
                                                {"pause.alt", "none"},
                                                {"save_state", "F5"},
                                                {"load_state", "F7"},
                                                {"volume_up", "none"},
                                                {"volume_down", "none"},
                                                {"mute", "none"},
                                                {"fast_forward", "none"},
                                                {"fast_forward_toggle", "Tab"}}},
                                              {"padhotkeys",
                                               {{"modifier", "none"},
                                                {"pause", "none"},
                                                {"quit", "none"},
                                                {"save_state", "none"},
                                                {"load_state", "none"},
                                                {"volume_up", "none"},
                                                {"volume_down", "none"},
                                                {"fast_forward", "none"},
                                                {"fast_forward_toggle", "none"}}},
                                              {"keys", keys},
                                              {"pad",
                                               {{"a", "a"},
                                                {"b", "b"},
                                                {"x", "x"},
                                                {"y", "y"},
                                                {"l", "leftshoulder"},
                                                {"r", "rightshoulder"},
                                                {"start", "start"},
                                                {"select", "back"},
                                                {"face_fix", "off"}}},
                                              {"audio", {{"volume", "100"}, {"driver", "alsa"}}},
                                              {"video",
                                               {{"sink", "renderer"},
                                                {"linear", "false"},
                                                {"lcd_grid", "0"},
                                                {"integer_scale", INTEGER_SCALES[size_t(tuning.integer_scale)]}}}});
            for (auto folder : {"saves", "states"}) {
                make_dirs(root / folder);
            }
            if (ds_microphone) {
                microphone_levels();
            }
            IniFile::Section user = {{"language", std::to_string(ds_language)}, {"nickname", nickname}};
            for (auto& item : ds_user) {
                user.push_back(item);
            }
            // the right stick is the pen until Controls gives one of its directions a button
            bool pen_stick = true;
            for (auto& [k, v] : control_sticks(data, identity)) {
                if (starts_with(k, "stick_right_") && v != "none") {
                    pen_stick = false;
                }
            }
            dsperate_input_profile(
                home, config, rom,
                IniUpdates{{"user", user},
                           {"net", {{"mode", ds_wireless}, {"dns", ds_online.empty() ? "wiimmfi" : ds_online}}},
                           {"audio",
                            {{"mic", ds_microphone ? "true" : "false"},
                             {"mic_dev", capture_device()},
                             {"mic_gain", "1.0"},
                             {"mic_gate", "2.0"}}}},
                pen_stick);
        }
        env["HOME"] = S(home);
        cwd = root;
        env["XDG_CONFIG_HOME"] = S(home / ".config");
        engine_libraries(env, {py_parent(binary) / "lib", py_parent(binary) / "libs"});
        env["SDL_RENDER_DRIVER"] = "opengles2";
        env["SDL_GAMECONTROLLERCONFIG"] = STOCK_PAD;
        for (auto part :
             {S(rom), std::string("--dual-window"), std::string("--fullscreen"), std::string("--config"), S(config)}) {
            command.push_back(part);
        }
        // the native automatic slot is keyed by game code; select explicitly so a stale one cannot win
        command.push_back("--no-autoload");
        // a two-console session boots fresh on both handhelds
        if (prepare && auto_load && ds_wireless != "twin") {
            if (auto resume = dsperate_resume_state(player, rom, identity_in, core)) {
                command.push_back("--load-state");
                command.push_back(S(*resume));
            }
        }
        if (independent()) {
            auto top = env_get(env, "RGDS_TOP_DISPLAY", "\x01"), bottom = env_get(env, "RGDS_BOTTOM_DISPLAY", "\x01");
            if (env_has(env, "RGDS_TOP_DISPLAY") && env_has(env, "RGDS_BOTTOM_DISPLAY") && is_digits(top) &&
                is_digits(bottom) && top != bottom) {
                env["DS_DUAL_SCREENS"] = "upper=" + top + ",lower=" + bottom;
            }
        }
        // the source-built engine has FreeBIOS and makes its firmware; empty values override stale stock paths
        for (auto part : {"--bios7", "", "--bios9", "", "--firmware", ""}) {
            command.push_back(part);
        }
        for (auto& part : dsiware_arguments(rom, root, env, prepare)) {
            command.push_back(part);
        }
        // RetroAchievements: the launcher's token, rcheevos's requests through achievements.py
        if (auto signed_in = achievements_signed_in(app, data, player)) {
            for (auto part : {std::string("--cheevos-token"), S(signed_in->token), std::string("--cheevos-helper"),
                              S(signed_in->helper), std::string("--cheevos-badges"), S(signed_in->badges),
                              std::string("--cheevos-list"), S(player / "library" / key / "achievements.tsv")}) {
                command.push_back(part);
            }
            env["RGDS_RA_PYTHON"] = signed_in->python;
            env["RGDS_VERSION"] = signed_in->version;
        }
    } else if (core == PLAY_CORE) {
        // RG DS Play: every system but the DS; saves and states under userdata/emulators/rgds-play
        env["RGDS_APP"] = S(app);
        if (rgds_os()) {
            display = "kms"; // the bridge draws the menu over the player's own frames
        }
        auto root = player / "emulators/rgds-play";
        if (prepare) {
            for (auto folder : {"home", "states"}) {
                make_dirs(root / folder);
            }
        }
        env["HOME"] = S(root / "home");
        cwd = root;
        engine_libraries(env, {py_parent(binary) / "lib"});
        env["SDL_RENDER_DRIVER"] = "opengles2";
        // RG DS OS's ROCKNIX pad too, sticks included
        env["SDL_GAMECONTROLLERCONFIG"] = STOCK_PAD + "\n" + RGDS_OS_PAD;
        if (!rewind_setting(player) && !env_has(env, "RGDS_PLAY_REWIND")) {
            env["RGDS_PLAY_REWIND"] = "0"; // Settings > Library > Rewind is off: no moments taken
        }
        auto shown = view(player, identity);
        for (auto part : {std::string("--rom"), S(rom), std::string("--data"), S(root), std::string("--fonts"),
                          S(app / "assets/fonts")}) {
            command.push_back(part);
        }
        // a save beside the game is the owner's: another profile's first start of it is a new game
        if (!is_owner(player)) {
            for (auto part :
                 {std::string("--no-save-import"), std::string("--shared-cheats"), S(data / "emulators/rgds-play")}) {
                command.push_back(part);
            }
        }
        auto system = system_of(identity);
        if (system == "ps2" || system == "zxnext") {
            // A PS2 state takes seconds (ARMSX2) or 40 MiB (Play!): never several a minute. nexplay has no state API.
            env["RGDS_PLAY_REWIND"] = "0";
            if (system == "zxnext" || !ps2_engine(rom)) {
                env["RGDS_NO_CHECKPOINTS"] = "1";
            }
        }
        if (system == "ps2") {
            env["XDG_CONFIG_HOME"] = env["HOME"];
        }
        // Threaded cores would inherit a single CPU for both emulation and rendering.
        if (rgds_os() && system != "ps2" && system != "psp" && system != "n64" && system != "dc" &&
            system != "saturn") {
            if (!env_has(env, "RGDS_PLAY_CPU")) {
                env["RGDS_PLAY_CPU"] = "3";
            }
        }
        if (!contains(MGBA_SYSTEMS, system)) {
            // another system: a libretro core, installed by RG DS OS (its BIOS files under /data/rgds/bios)
            auto ps2 = system == "ps2" ? ps2_engine(rom) : std::nullopt;
            auto library = ps2 ? std::optional<fs::path>(*ps2 / "core.so") : libretro_core(system, identity);
            if (!library) {
                throw LaunchError("No emulator for " + system + " games is installed on this handheld.");
            }
            for (auto part : {std::string("--core"), S(*library), std::string("--system"), system}) {
                command.push_back(part);
            }
            auto bios_it = LIBRETRO_SYSTEM_DIRS.find(system);
            std::string bios = bios_it == LIBRETRO_SYSTEM_DIRS.end() ? "/data/rgds/bios" : bios_it->second;
            if (ps2) {
                ps2_environment(env, *ps2);
                bios = S(ps2_system(*ps2, data, player, rom, player / "library" / key, prepare));
            } else if (prepare) {
                provide_system_files(system, bios);
            }
            command.push_back("--system-dir");
            command.push_back(bios);
        }
        // the launcher's Theme & display (and language, time format) for the second screen
        command.push_back("--preferences");
        command.push_back(S(player / "preferences.ini"));
        for (auto s :
             {"gba", "gb", "nes", "snes", "sms", "md", "n64", "zx", "zxnext", "c64", "gw", "scummvm", "arcade"}) {
            command.push_back("--profiles");
            command.push_back(S(py_parent(binary) / "profiles" / s));
        }
        for (auto part :
             {std::string("--fit"), shown.fit, std::string("--second"), shown.second, std::string("--frame"),
              shown.frame, std::string("--palette"), shown.palette, std::string("--colour"), shown.colour,
              std::string("--frames"), S(frames_folder(data, rom)), std::string("--art"), S(data / "library" / key)}) {
            command.push_back(part);
        }
        // the game menu's Frameskip (Emulator) for a PSP game; -1 (never chosen) keeps the player's own default
        if (system == "psp") {
            auto skip = parse_int(strip(get(read_fields(player / "library" / key / "game.ini"), "frameskip", "-1")));
            if (skip && *skip >= 0 && *skip <= 3) {
                command.push_back("--frameskip");
                command.push_back(std::to_string(*skip));
            }
        }
        if (auto signed_in = achievements_signed_in(app, data, player)) {
            for (auto part :
                 {std::string("--achievements"), S(signed_in->account), std::string("--achievements-helper"),
                  S(signed_in->helper), std::string("--achievements-badges"), S(signed_in->badges),
                  std::string("--achievements-list"), S(player / "library" / key / "achievements.tsv")}) {
                command.push_back(part);
            }
            env["RGDS_RA_PYTHON"] = signed_in->python;
            env["RGDS_VERSION"] = signed_in->version;
        }
    }
    if (bridge) {
        env["SDL_VIDEO_MINIMIZE_ON_FOCUS_LOSS"] = "0";
        env["LD_PRELOAD"] = S(*bridge);
        auto [auto_load, auto_save] = policy(player);
        if (getenv_opt("RGDS_FORCE_AUTOLOAD").value_or("") == "1") {
            auto_load = true;
        }
        if (fresh_start) {
            auto_load = false;
        }
        if (get(env, "RGDS_NO_CHECKPOINTS") == "1") {
            auto_load = auto_save = false;
        }
        auto state_dir = player / "emulators" / core / "states";
        auto autostate = player / "library" / key / ("auto-" + core + ".dss");
        env["RGDS_CORE"] = dsperate_core(core) ? "dsperate" : core;
        env["RGDS_CONTROL_FILE"] = S(data / "session/emulator.control");
        env["RGDS_STATE_DIR"] = S(state_dir);
        env["RGDS_AUTOSTATE_FILE"] = S(autostate);
        env["RGDS_AUTOSAVE"] = auto_save ? "1" : "0";
        env["RGDS_AUTOLOAD"] = "0";
        env["RGDS_SHARED_MENU"] = "1";
        env["RGDS_MENU_LIVE"] = "0";
        auto slot_name = py_stem(rom) + "_8.dss";
        if (dsperate_core(core) && prepare) {
            std::ifstream in(rom, std::ios::binary);
            if (!in) {
                throw_errno(S(rom));
            }
            in.seekg(12);
            std::string code(4, '\0');
            in.read(code.data(), 4);
            code.resize(size_t(in.gcount()));
            if (!valid_game_code(code)) {
                throw LaunchError("DSperate game header has no valid game code");
            }
            slot_name = code + ".0.dss";
        }
        env["RGDS_STATE_SLOT"] = S(state_dir / slot_name);
        if (core == DS_CORE) {
            // DS reading mode: the bridge finds the manual where the launcher's book badge does, and keeps
            // the page in this player's library folder
            env["RGDS_MANUAL_ROM"] = S(identity);
            env["RGDS_MANUAL_ART"] = S(player / "library" / key);
            env["RGDS_MANUAL_FONTS"] = S(app / "assets/fonts");
            env["RGDS_MANUAL_PREFERENCES"] = S(player / "preferences.ini");
            env["RGDS_MANUAL_SETTINGS"] = S(player / "manual.ini");
        }
        if (prepare && !dsperate_core(core) && auto_load && is_file(autostate)) {
            auto destination = state_dir / slot_name;
            make_dirs(py_parent(destination));
            if (is_file(destination) && !same_file_content(destination, autostate)) {
                // loading the automatic snapshot uses an engine slot: keep the manual state that was there
                auto digest = sha256_file(destination, 256 * 1024).substr(0, 16);
                auto backup = py_parent(autostate) / "manual-state-backups" / core /
                              (py_stem(destination) + "-" + digest + py_suffix(destination));
                copy_missing(destination, backup);
            }
            copy_file_with_times(autostate, destination);
            env["RGDS_NATIVE_AUTOLOAD"] = "1"; // RG DS Play loads it before its first frame
        }
    }
    if (dsperate_core(core)) {
        // a host sleep freezes the engine; DSCore's own hinge pulse on resume left games asleep
        env["DS_LID_PULSE"] = "0";
        // frames end where VBlank begins: the answer to a press lands a refresh sooner
        if (!env_has(env, "DS_FRAME_EDGE")) {
            env["DS_FRAME_EDGE"] = "vblank";
        }
    }
    Plan plan;
    plan.command = command;
    plan.cwd = S(cwd);
    plan.env = env;
    if (display == "kms" && bridge) {
        // no compositor for a paused-menu window: the engine keeps presenting, the bridge draws the menu
        plan.display = "kms";
        for (auto k : {"WAYLAND_DISPLAY", "SDL_VIDEODRIVER", "RGDS_MENU_LIVE"}) {
            plan.wayland[k] = env_has(env, k) ? std::optional<std::string>(env_get(env, k)) : std::nullopt;
        }
        plan.wayland_command = command;
        plan.env.erase("WAYLAND_DISPLAY");
        plan.env["SDL_VIDEODRIVER"] = "KMSDRM";
        plan.env["RGDS_MENU_LIVE"] = "1";
    }
    if (display == "kms" && bridge && dsperate_core(core)) {
        // DSCore counts panels in the kernel's order in its direct present, so its SDL windows must too
        plan.env.erase("SDL_KMSDRM_FIRST");
        if (rgds_os()) {
            plan.env["RGDS_DSCORE_UNSWAPPED"] = "1";
        }
        // RG DS OS's panels keep a clean 60.00 Hz grid: DSCore's display phase lock pays off there
        if (rgds_os() && !env_has(plan.env, "DS_PACE")) {
            plan.env["DS_PACE"] = "display";
        }
        // a screen filter or HD 2D is a GPU pass in the renderer's draw: it keeps the renderer sink on KMS. Not a
        // filter DSCore draws on its direct present: through the renderer, DS Classic took Mario Kart DS at 3x from
        // 60 to 43-53 fps on the RG DS Plus (13 Dec 2026)
        bool gpu_pass = (filter_choice != 0 && !dscore_cpu_filter(filter_choice)) ||
                        env_get(plan.env, "RGDS_2D_FILTER") == "4" || env_get(plan.env, "RGDS_2D_FILTER") == "5";
        if (prepare) {
            auto sink = getenv_opt("DS_RGDS_SINK").value_or("");
            if (sink.empty()) {
                sink = gpu_pass ? "renderer" : "auto";
            }
            section_config(config, IniUpdates{{"video", {{"sink", sink}, {"gpu_present", "false"}}}});
        }
        if (gpu_pass) {
            plan.env["DS_DIRECT_PRESENT"] = "0";
        }
        // stock: keep DSCore's window order and swap the windows' contents
        if (env_get(plan.env, "RGDS_TOP_DISPLAY", "DSI-1") == "DSI-1" && !rgds_os()) {
            plan.command.push_back("--screen");
            plan.command.push_back("bottom");
        }
    }
    return plan;
}

// ---- what the runner asks besides the plan -----------------------------------------------------------------------

inline std::string engine_for(const fs::path& rom, const std::string&) {
    return engine_for_rom(rom);
}

inline int game_options_core(const fs::path& player, const fs::path& rom) {
    // the runner's app folder is where this binary's release lives; the shader count only bounds "filter"
    auto o = read_fields(player / "library" / game_key(rom) / "game.ini");
    return int(bounded(o, "core", -1, -1, (long long)CORES().size() - 1));
}

} // namespace rgds::run
