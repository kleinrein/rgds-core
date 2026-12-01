#pragma once
// `rgds-run screenshots`: runtime/screenshots.py (the Album on disk; docs/CPP_RUNTIME_PLAN.md, phase 4), included
// from helpers.hpp, plus one command of its own for the in-game supervisor:
//
//   rgds-run screenshots save|index|delete|view|cover|screens --data DATA [...]    as screenshots.py
//   rgds-run screenshots game-shot DATA TOP BOTTOM COMBINED ROM CORE MENU          game_menu.save_shot's job
//
// game-shot is what GameMenu.save_shot ran as Python: the shutter click (not for a picture the menu asked for), the
// picture saved under the game's key and the index written, "RGDS screenshot: <path>" on stdout (or the error on
// stderr, exit 3), and the captures removed whatever happened. An empty argument is a panel that was not captured.
#include "png.hpp"
#include "supervisor.hpp"

#include <dirent.h>
#include <regex>

namespace rgds::run::helpers::screenshots {

using png::Picture;
inline const char* LAUNCHER = "launcher";
constexpr int THUMB_WIDTH = 160;

inline fs::path album_root(const fs::path& data) {
    return sup::look_root(data) / "screenshots";
}

inline std::string screens(const fs::path& data) {
    auto value = get(read_fields(album_root(data) / "settings.ini"), "screens", "both");
    return value == "both" || value == "top" || value == "bottom" ? value : "both";
}

inline void set_screens(const fs::path& data, const std::string& value) {
    if (value != "both" && value != "top" && value != "bottom") {
        throw LaunchError("Unknown screens choice");
    }
    auto root = album_root(data);
    make_dirs(root);
    auto fields = sup::read_dict(root / "settings.ini");
    fields.set("screens", value);
    write_fields(root / "settings.ini", fields.items);
}

// screenshots.title_for: a readable name from the file.
inline std::string title_for(const fs::path& rom) {
    std::string stem = fs::path(path_text(rom)).filename().string();
    for (int i = 0; i < 2; i++) {
        auto dot = stem.rfind('.');
        if (dot != std::string::npos) {
            stem = stem.substr(0, dot);
        }
    }
    static const std::regex tags(R"(\s*[\(\[][^\)\]]*[\)\]])");
    auto clean = strip(std::regex_replace(stem, tags, ""));
    return clean.empty() ? stem : clean;
}

inline std::optional<Picture> compose(const std::optional<Picture>& top, const std::optional<Picture>& bottom,
                                      const std::string& choice) {
    if (choice == "top" && top) {
        return top;
    }
    if (choice == "bottom" && bottom) {
        return bottom;
    }
    if (top && bottom) {
        return png::stack(*top, *bottom);
    }
    return top ? top : bottom;
}

inline Picture thumbnail(const Picture& p) {
    int height = std::max(1, int(std::nearbyint(double(p.height) * THUMB_WIDTH / p.width)));
    return png::scale(p, THUMB_WIDTH, std::min(height, THUMB_WIDTH * 2));
}

inline std::string local_stamp(std::optional<double> now = std::nullopt) {
    time_t t = now ? time_t(*now) : ::time(nullptr);
    struct tm tm{};
    ::localtime_r(&t, &tm);
    char buffer[32];
    std::strftime(buffer, sizeof buffer, "%Y%m%d-%H%M%S", &tm);
    return buffer;
}

// screenshots.save: one screenshot from capture files; the PNG's path. Missing panels are skipped.
inline fs::path save(const fs::path& data, const std::string& top, const std::string& bottom,
                     const std::string& combined, const std::string& key, const std::string& title,
                     const std::string& system, const std::string& rom, const std::string& choice) {
    std::optional<Picture> pictures[3];
    const std::string* paths[3] = {&top, &bottom, &combined};
    for (int i = 0; i < 3; i++) {
        if (!paths[i]->empty() && is_file(*paths[i])) {
            pictures[i] = png::read_bmp(*paths[i]);
        }
    }
    if (pictures[2]) {
        auto [t, b] = png::split_combined(*pictures[2]);
        pictures[0] = t;
        pictures[1] = b;
    }
    auto picture = compose(pictures[0], pictures[1], choice.empty() ? screens(data) : choice);
    if (!picture) {
        throw LaunchError("Nothing was captured");
    }
    if (key.empty() || key.find('/') != std::string::npos || key[0] == '.') {
        throw LaunchError("Bad album key");
    }
    auto folder = album_root(data) / key;
    make_dirs(folder);
    auto info = sup::read_dict(folder / "album.ini");
    OrderedFields fresh;
    for (auto& [k, v] :
         OrderedFields{{"title", title}, {"system", system}, {"rom", rom.empty() ? "" : path_text(rom)}}) {
        if (!v.empty()) {
            fresh.emplace_back(k, v);
        }
    }
    bool changed = false;
    for (auto& [k, v] : fresh) {
        if (!info.has(k) || info.get(k) != v) {
            changed = true;
        }
    }
    if (changed) {
        for (auto& [k, v] : fresh) {
            info.set(k, v);
        }
        write_fields(folder / "album.ini", info.items);
    }
    auto stamp = local_stamp();
    auto name = stamp;
    for (int n = 1; path_exists(folder / (name + ".png"));) {
        name = stamp + "-" + std::to_string(++n);
    }
    auto target = folder / (name + ".png");
    png::write_bmp(folder / (name + ".thumb.bmp"), thumbnail(*picture));
    png::atomic_write(target, png::encode_png(*picture));
    return target;
}

// Directory entries in the order the file system gives them (Python's iterdir/glob use the same).
inline std::vector<std::string> listing(const fs::path& folder) {
    std::vector<std::string> names;
    DIR* dir = ::opendir(folder.c_str());
    if (!dir) {
        throw_errno(folder.string());
    }
    while (auto* e = ::readdir(dir)) {
        std::string name = e->d_name;
        if (name != "." && name != "..") {
            names.push_back(name);
        }
    }
    ::closedir(dir);
    return names;
}

struct Entry {
    fs::path path;
    std::string key, title, system, date;
};

// screenshots.entries: every picture, newest first.
inline std::vector<Entry> entries(const fs::path& data) {
    auto root = album_root(data);
    std::vector<Entry> result;
    if (!is_dir(root)) {
        return result;
    }
    for (auto& name : listing(root)) {
        auto folder = root / name;
        if (!is_dir(folder) || name[0] == '.') {
            continue;
        }
        auto info = read_fields(folder / "album.ini");
        for (auto& file : listing(folder)) {
            if (ends_with(file, ".png") && file[0] != '.') {
                result.push_back({folder / file, name, get(info, "title"), get(info, "system"), file.substr(0, 8)});
            }
        }
    }
    std::stable_sort(result.begin(), result.end(), [](const Entry& a, const Entry& b) {
        return a.path.filename().string() > b.path.filename().string();
    });
    return result;
}

// screenshots.write_index: album.tsv for the launcher.
inline fs::path write_index(const fs::path& data, const std::string& destination = "") {
    auto root = album_root(data);
    make_dirs(root);
    std::string content;
    for (auto& e : entries(data)) {
        auto title = e.title;
        std::replace(title.begin(), title.end(), '\t', ' ');
        content += path_text(e.path) + "\t" + e.key + "\t" + title + "\t" + e.system + "\t" + e.date + "\n";
    }
    fs::path target = destination.empty() ? root / "album.tsv" : fs::path(destination);
    png::atomic_write(target, content);
    return target;
}

inline fs::path inside_album(const fs::path& data, const std::string& path) {
    auto resolved = resolve(path), root = resolve(album_root(data));
    auto r = path_text(root), p = path_text(resolved);
    bool below = r == "/" ? p != "/" : starts_with(p, r + "/");
    if (!below || py_suffix(resolved) != ".png") {
        throw LaunchError("Not an album picture");
    }
    return resolved;
}

inline void remove(const fs::path& data, const std::string& path) {
    auto picture = inside_album(data, path);
    unlink_missing_ok(picture);
    unlink_missing_ok(picture.parent_path() / (py_stem(picture) + ".thumb.bmp"));
    auto folder = picture.parent_path();
    bool pictures = false;
    for (auto& name : listing(folder)) {
        if (ends_with(name, ".png")) {
            pictures = true;
        }
    }
    if (!pictures) {
        for (auto& name : listing(folder)) {
            unlink_missing_ok(folder / name);
        }
        if (::rmdir(folder.c_str()) != 0) {
            throw_errno(folder.string());
        }
    }
}

inline std::pair<Picture, std::optional<Picture>> screens_of(const Picture& p) {
    if (p.height >= p.width * 3 / 2) {
        return png::split_combined(p);
    }
    return {p, std::nullopt};
}

inline Picture read_png(const fs::path& path) {
    auto bytes = read_file(path);
    if (!bytes) {
        throw_errno(path.string());
    }
    return png::decode_png(*bytes);
}

// screenshots.view: the two panels' BMPs for the launcher's viewer.
inline void view(const fs::path& data, const std::string& path, const std::string& top_out,
                 const std::string& bottom_out) {
    auto [top, bottom] = screens_of(read_png(inside_album(data, path)));
    png::write_bmp(top_out, png::fit(top, 640, 480));
    if (bottom) {
        png::write_bmp(bottom_out, png::fit(*bottom, 640, 480));
    } else {
        unlink_missing_ok(bottom_out);
    }
}

// screenshots.cover: the picture's upper screen as the game's box art; the art it replaces kept once.
inline fs::path cover(const fs::path& data, const std::string& path) {
    auto picture = inside_album(data, path);
    auto key = picture.parent_path().filename().string();
    if (key == LAUNCHER) {
        throw LaunchError("A menu picture has no game");
    }
    auto [top, _] = screens_of(read_png(picture));
    auto folder = device_root(data) / "library" / key;
    make_dirs(folder);
    auto target = folder / "box.bmp", backup = folder / "box.before-screenshot.bmp";
    if (is_file(target) && !path_exists(backup)) {
        copy_file_with_times(target, backup);
    }
    png::write_bmp(target, png::fit(top, 640, 480));
    return target;
}

// ---- the shutter: sleep_sounds.play(data, 'shutter') -------------------------------------------------------------

struct AudioSpec {
    int freq;
    uint16_t format;
    uint8_t channels, silence;
    uint16_t samples, padding;
    uint32_t size;
    void* callback;
    void* userdata;
};

// sleep_sounds.play(data, cue, assets): best effort, bounded to one short cue; mute/off never opens audio. False when
// nothing played. Cues: lid-close, lid-open, shutter (assets/sounds/<cue>.wav).
inline bool play_cue(const fs::path& data, const fs::path& assets, const std::string& cue) {
    uint32_t device = 0;
    void* sdl = nullptr;
    bool initialized = false;
    using Init = int (*)(uint32_t);
    using Quit = void (*)(uint32_t);
    using Open = uint32_t (*)(const char*, int, const AudioSpec*, AudioSpec*, int);
    using Close = void (*)(uint32_t);
    using Pause = void (*)(uint32_t, int);
    using Queue = int (*)(uint32_t, const void*, uint32_t);
    using Queued = uint32_t (*)(uint32_t);
    using Error = const char* (*)();
    Close close_device = nullptr;
    Quit quit = nullptr;
    auto finish = [&] {
        if (device && close_device) {
            close_device(device);
        }
        if (initialized && quit) {
            quit(0x10);
        }
    };
    try {
        if (cue != "lid-close" && cue != "lid-open" && cue != "shutter") {
            throw LaunchError("Unknown sleep cue");
        }
        int level = sup::effects_volume(data);
        sup::Volume volume(data);
        if (!level || volume.saved() == std::optional<int>(0)) {
            return false;
        }
        auto wav = read_file(assets / (cue + ".wav"));
        if (!wav) {
            throw_errno((assets / (cue + ".wav")).string());
        }
        auto& w = *wav;
        // RIFF/WAVE: fmt (PCM, mono, 16-bit, 32 kHz) and data.
        if (w.size() < 12 || w.compare(0, 4, "RIFF") != 0 || w.compare(8, 4, "WAVE") != 0) {
            throw LaunchError("file does not start with RIFF id");
        }
        size_t at = 12;
        int channels = 0, width = 0, rate = 0;
        std::string samples_bytes;
        bool have_data = false;
        while (at + 8 <= w.size()) {
            auto id = w.substr(at, 4);
            size_t size = png::le32(w, at + 4);
            if (id == "fmt " && size >= 16) {
                channels = png::le16(w, at + 10);
                rate = int(png::le32(w, at + 12));
                width = png::le16(w, at + 22) / 8;
            } else if (id == "data") {
                samples_bytes = w.substr(at + 8, std::min(size, w.size() - at - 8));
                have_data = true;
                break;
            }
            at += 8 + size + (size & 1);
        }
        size_t frames = channels && width ? samples_bytes.size() / size_t(channels * width) : 0;
        if (!have_data || channels != 1 || width != 2 || rate != 32000 || frames < 1 || frames > 19200) {
            throw LaunchError("Invalid sleep sound");
        }
        std::vector<int16_t> pcm;
        pcm.reserve(frames * 2);
        for (size_t i = 0; i < frames; i++) {
            int16_t value = int16_t(png::le16(samples_bytes, i * 2));
            auto out = int16_t(std::nearbyint(double(value) * level / 100 * .65));
            pcm.push_back(out);
            pcm.push_back(out);
        }
        std::vector<std::string> names;
        if (auto custom = getenv_opt("RGDS_SDL_LIBRARY"); custom && !custom->empty()) {
            names.push_back(*custom);
        }
        for (auto n :
             {"libSDL2-2.0.so.0", "libSDL2.so", "/opt/homebrew/lib/libSDL2.dylib", "/usr/local/lib/libSDL2.dylib"}) {
            names.push_back(n);
        }
        for (auto& n : names) {
            if ((sdl = ::dlopen(n.c_str(), RTLD_NOW | RTLD_LOCAL))) {
                break;
            }
        }
        if (!sdl) {
            throw OsError(0, "SDL audio is unavailable");
        }
        auto sym = [&](const char* name) {
            void* f = ::dlsym(sdl, name);
            if (!f) {
                throw OsError(0, std::string("undefined symbol: ") + name);
            }
            return f;
        };
        auto init = reinterpret_cast<Init>(sym("SDL_InitSubSystem"));
        quit = reinterpret_cast<Quit>(sym("SDL_QuitSubSystem"));
        auto open = reinterpret_cast<Open>(sym("SDL_OpenAudioDevice"));
        close_device = reinterpret_cast<Close>(sym("SDL_CloseAudioDevice"));
        auto pause = reinterpret_cast<Pause>(sym("SDL_PauseAudioDevice"));
        auto queue = reinterpret_cast<Queue>(sym("SDL_QueueAudio"));
        auto queued = reinterpret_cast<Queued>(sym("SDL_GetQueuedAudioSize"));
        auto error = reinterpret_cast<Error>(sym("SDL_GetError"));
        if (init(0x10) != 0) {
            throw OsError(0, std::string("Cannot initialize sleep audio: ") + error());
        }
        initialized = true;
        AudioSpec wanted{32000, 0x8010, 2, 0, 512, 0, 0, nullptr, nullptr}, obtained{};
        device = open(nullptr, 0, &wanted, &obtained, 0);
        if (!device) {
            throw OsError(0, std::string("Cannot open sleep audio: ") + error());
        }
        // A fresh sink can reset the RK817 DAC: the saved level back before unpausing.
        if (volume.apply() == 0) {
            finish();
            return false;
        }
        if (queue(device, pcm.data(), uint32_t(pcm.size() * 2)) != 0) {
            throw OsError(0, std::string("Cannot queue sleep audio: ") + error());
        }
        pause(device, 0);
        double deadline = monotonic() + double(frames) / 32000 + .3;
        while (queued(device)) {
            if (monotonic() >= deadline) {
                throw OsError(0, "Sleep audio timed out");
            }
            sleep_seconds(.005);
        }
        sleep_seconds(.04); // the final hardware buffer leaves the DAC
        finish();
        return true;
    } catch (const std::exception& error) {
        std::cerr << "Sleep sound: " << error.what() << std::endl;
        finish();
        return false;
    }
}

inline bool shutter(const fs::path& data, const fs::path& assets) {
    return play_cue(data, assets, "shutter");
}

// The release folder this binary belongs to (<app>/bin/rgds-run).
inline fs::path own_app() {
#ifdef __linux__
    char buffer[PATH_MAX];
    auto n = ::readlink("/proc/self/exe", buffer, sizeof buffer - 1);
    if (n > 0) {
        buffer[n] = '\0';
        return fs::path(buffer).parent_path().parent_path();
    }
#endif
    return fs::current_path();
}

inline int game_shot(int argc, char** argv) {
    if (argc != 10) {
        throw Fallback("game-shot takes 7 arguments");
    }
    fs::path data = argv[3];
    std::string top = argv[4], bottom = argv[5], combined = argv[6], rom = argv[7], core = argv[8], menu = argv[9];
    if (menu != "1") {
        shutter(data, own_app() / "assets/sounds"); // the click right away, with the flash
    }
    int code = 0;
    try {
        auto saved = save(data, top, bottom, combined, game_key(rom), title_for(rom), core, rom, "");
        write_index(data);
        std::cout << "RGDS screenshot: " << path_text(saved) << std::endl;
    } catch (const std::exception& error) {
        std::cerr << "RGDS screenshot: " << error.what() << std::endl;
        code = 3;
    }
    for (auto* name : {&top, &bottom, &combined}) {
        if (!name->empty()) {
            ::unlink(name->c_str());
        }
    }
    return code;
}

// screenshots.main, with argparse's spelling; anything it would refuse goes to Python, which says so.
inline int main(int argc, char** argv) {
    if (argc >= 3 && std::string(argv[2]) == "game-shot") {
        return game_shot(argc, argv);
    }
    std::string command;
    std::map<std::string, std::string> options;
    static const std::vector<std::string> known = {"--data", "--top",   "--bottom",  "--combined",
                                                   "--key",  "--title", "--system",  "--rom",
                                                   "--path", "--value", "--screens", "--out"};
    for (int i = 2; i < argc; i++) {
        std::string arg = argv[i];
        if (starts_with(arg, "--")) {
            auto eq = arg.find('=');
            auto name = arg.substr(0, eq);
            if (std::find(known.begin(), known.end(), name) == known.end()) {
                throw Fallback("unknown option");
            }
            if (eq != std::string::npos) {
                options[name] = arg.substr(eq + 1);
            } else if (i + 1 < argc && !starts_with(argv[i + 1], "-")) {
                options[name] = argv[++i];
            } else {
                throw Fallback("option without a value");
            }
        } else if (command.empty() && !starts_with(arg, "-")) {
            command = arg;
        } else {
            throw Fallback("unexpected argument");
        }
    }
    static const std::vector<std::string> commands = {"save", "index", "delete", "view", "cover", "screens"};
    if (std::find(commands.begin(), commands.end(), command) == commands.end() || !options.count("--data")) {
        throw Fallback("usage");
    }
    if (options.count("--screens") && options["--screens"] != "both" && options["--screens"] != "top" &&
        options["--screens"] != "bottom") {
        throw Fallback("bad --screens");
    }
    auto opt = [&](const char* name, const std::string& fallback = "") {
        auto it = options.find(name);
        return it == options.end() ? fallback : it->second;
    };
    // Commands that need a path Python would get as None (and fail on with a traceback) are Python's to report.
    if ((command == "delete" || command == "view" || command == "cover") && !options.count("--path")) {
        throw Fallback("no --path");
    }
    if (command == "view" && (!options.count("--top") || !options.count("--bottom"))) {
        throw Fallback("no outputs");
    }
    fs::path data = path_text(opt("--data"));
    try {
        if (command == "save") {
            std::cout << path_text(save(data, opt("--top"), opt("--bottom"), opt("--combined"), opt("--key", LAUNCHER),
                                        opt("--title"), opt("--system"), opt("--rom"), opt("--screens")))
                      << std::endl;
            write_index(data);
        } else if (command == "index") {
            std::cout << path_text(write_index(data, opt("--out"))) << std::endl;
        } else if (command == "delete") {
            remove(data, opt("--path"));
            write_index(data);
        } else if (command == "view") {
            view(data, opt("--path"), opt("--top"), opt("--bottom"));
        } else if (command == "cover") {
            std::cout << path_text(cover(data, opt("--path"))) << std::endl;
        } else {
            if (!opt("--value").empty()) {
                set_screens(data, opt("--value"));
            }
            std::cout << screens(data) << std::endl;
        }
    } catch (const Unsupported&) {
        throw Fallback("no zlib");
    } catch (const OsError& error) {
        std::cerr << "Screenshot: " << error.what() << std::endl;
        return 1;
    } catch (const LaunchError& error) {
        std::cerr << "Screenshot: " << error.what() << std::endl;
        return 1;
    }
    return 0;
}

} // namespace rgds::run::helpers::screenshots
