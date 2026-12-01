#pragma once
// `rgds-run media`: runtime/media.py (docs/CPP_RUNTIME_PLAN.md, phase 3). RG DS Media (play/src/media) from Home's
// Media tile: the launcher hands both panels over as for a game (the display-handoff socket: 'R' when this side is
// ready, 'C' once the launcher has let go), rgds-media runs until Back or Home leaves it, and the launcher comes back.
// The volume keys keep working (the supervisor's VolumeWatch); rgds-media's touch sliders ask for levels through
// RGDS_MEDIA_CONTROL and read what is set from RGDS_MEDIA_LEVELS (MediaControls below).
//
//   rgds-run media launch --app APP --data USERDATA [--open FILE] [--display-handoff-fd N]
//   rgds-run media plan --app APP --data USERDATA      the command and folders, as JSON
//
// Arguments this parser does not take go to media.py itself, in this process.
#include "common.hpp"
#include "supervisor.hpp"

#include <poll.h>
#include <sys/socket.h>

namespace rgds::run::media {

inline const char* BINARY = "emulators/rgds-media/rgds-media";
inline const char* SYSTEM_BINARY = "/usr/bin/rgds-media";

struct Fallback : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// media.py's OSError/ValueError: "RG DS Media: <message>", exit 1.
struct Failure : std::runtime_error {
    using std::runtime_error::runtime_error;
};

inline std::vector<std::pair<std::string, fs::path>> roots() {
    fs::path base = rgds_os() ? "/data" : "/mnt/mmc";
    return {{"videos", base / "videos"}, {"books", base / "books"}, {"music", base / "music"}};
}

inline std::optional<fs::path> find_binary(const fs::path& app) {
    for (auto& candidate : {app / BINARY, fs::path(SYSTEM_BINARY)}) {
        if (is_file(candidate) && ::access(candidate.c_str(), X_OK) == 0) {
            return candidate;
        }
    }
    return std::nullopt;
}

struct MediaPlan {
    std::vector<std::string> command;
    Env env;
    std::vector<std::pair<std::string, fs::path>> folders;
    fs::path state;
};

inline MediaPlan plan(const fs::path& app, const fs::path& data, const std::string& open_file) {
    auto binary = find_binary(app);
    if (!binary) {
        throw Failure("RG DS Media is not installed");
    }
    MediaPlan p;
    p.folders = roots();
    auto state = getenv_opt("RGDS_MEDIA_STATE").value_or("");
    p.state = state.empty() ? data / "media" : fs::path(state);
    auto preferences = getenv_opt("RGDS_MEDIA_PREFERENCES").value_or("");
    if (preferences.empty()) {
        preferences = (data / "preferences.ini").string();
    }
    auto folder = [&](const char* name) {
        for (auto& [k, v] : p.folders) {
            if (k == name) {
                return path_text(v);
            }
        }
        return std::string();
    };
    p.command = {path_text(*binary),
                 "--videos",
                 folder("videos"),
                 "--books",
                 folder("books"),
                 "--state",
                 path_text(p.state),
                 "--music",
                 folder("music"),
                 "--fonts",
                 path_text(app / "assets/fonts"),
                 "--locales",
                 path_text(app / "assets/locales"),
                 "--preferences",
                 preferences};
    if (getenv_opt("RGDS_MEDIA_MUSIC_TAB").value_or("") == "1") {
        p.command.push_back("--music-tab");
    }
    if (!open_file.empty()) {
        p.command.push_back("--open");
        p.command.push_back(path_text(open_file));
    }
    p.env = current_environment();
    if (rgds_os()) {
        // No compositor on RG DS OS: rgds-media opens both panels on KMS, the top one first, and reads touch itself.
        p.env["SDL_VIDEODRIVER"] = "KMSDRM";
        try {
            auto found = sup::discover_touch();
            if (found.touch) {
                p.env["RGDS_TOUCH_DEV"] = *found.touch;
            }
        } catch (const std::exception&) {}
    }
    p.env["RGDS_MEDIA_VOLUME_HUD"] = path_text(data / "session/volume-hud.ini");
    p.env["RGDS_MEDIA_CONTROL"] = path_text(data / "session/media-control.ini");
    p.env["RGDS_MEDIA_LEVELS"] = path_text(data / "session/media-levels.ini");
    return p;
}

// media.save_brightness: the brightness line of the launcher's system.ini (the rest kept), written atomically.
inline bool save_brightness(const fs::path& system_ini, int percent) {
    auto text = read_text(system_ini);
    if (!text) {
        if (!path_exists(system_ini)) {
            return false;
        }
        throw_errno(system_ini.string());
    }
    std::vector<std::string> out;
    bool found = false;
    for (auto& line : split_lines(*text)) {
        if (starts_with(line, "brightness=")) {
            out.push_back("brightness=" + std::to_string(percent));
            found = true;
        } else {
            out.push_back(line);
        }
    }
    if (!found) {
        return false; // not a system.ini the launcher wrote: leave it alone
    }
    write_then_replace(fs::path(system_ini.string() + ".media"), system_ini, join(out, "\n") + "\n");
    return true;
}

// system_controls.Hardware's backlights, brightness() and status()['brightness'], on the supervisor's Hardware.
inline std::vector<std::pair<fs::path, long long>> backlights(const fs::path& sysfs = "/sys") {
    std::vector<std::pair<fs::path, long long>> result;
    std::vector<fs::path> folders;
    std::error_code ec;
    for (auto& e : fs::directory_iterator(sysfs / "class/backlight", ec)) {
        folders.push_back(e.path());
    }
    std::sort(folders.begin(), folders.end());
    for (auto& folder : folders) {
        auto text = read_text(folder / "max_brightness");
        auto maximum = text ? parse_int(*text) : std::nullopt;
        if (maximum && *maximum > 0 && is_file(folder / "brightness") &&
            ::access((folder / "brightness").c_str(), W_OK) == 0) {
            result.emplace_back(folder / "brightness", *maximum);
        }
    }
    return result;
}

inline int brightness_status() {
    std::vector<long long> levels;
    for (auto& [path, maximum] : backlights()) {
        auto text = read_text(path);
        auto value = text ? parse_int(*text) : std::nullopt;
        if (value) {
            levels.push_back((long long)std::nearbyint(double(*value) * 100 / double(maximum)));
        }
    }
    if (levels.empty()) {
        return 60;
    }
    double sum = 0;
    for (auto l : levels) {
        sum += double(l);
    }
    return std::max(5, std::min(100, int(std::nearbyint(sum / double(levels.size())))));
}

inline void set_brightness(const fs::path& data, int percent) {
    if (percent < 5 || percent > 100) {
        throw LaunchError("Brightness must be 5–100 percent");
    }
    std::vector<std::pair<fs::path, std::string>> writes;
    for (auto& [path, maximum] : backlights()) {
        writes.emplace_back(path, std::to_string(std::max(1LL, (maximum * percent + 50) / 100)));
    }
    sup::Hardware(data).change(writes);
}

// audio.Volume.status: the saved level, else what the codec plays now (0 when nothing answers).
inline int volume_status(sup::Volume& volume) {
    int percent = volume.mixer->query();
    if (auto saved = volume.saved()) {
        return *saved;
    }
    return percent ? volume.initial() : 0;
}

// media.MediaControls: levels asked for by rgds-media's sliders, checked every 40 ms while it runs.
class MediaControls {
public:
    fs::path data, request, levels, system_ini;
    sup::Volume& volume;
    std::optional<int> brightness, brightness_saved;
    double brightness_at = 0;

    MediaControls(const fs::path& d, sup::Volume& v)
        : data(d), request(d / "session/media-control.ini"), levels(d / "session/media-levels.ini"),
          system_ini(d / "system.ini"), volume(v) {}

    void publish() {
        OrderedFields fields{{"schema", "1"}, {"volume", std::to_string(volume_status(volume))}};
        if (brightness) {
            fields.emplace_back("brightness", std::to_string(*brightness));
        }
        write_fields(levels, fields, false);
    }

    void start() {
        unlink_missing_ok(request);
        try {
            brightness = brightness_status();
        } catch (const std::exception&) {
            brightness.reset();
        }
        try {
            publish();
        } catch (const std::exception& error) {
            std::cerr << "Media controls: " << error.what() << std::endl;
        }
        brightness_saved = brightness;
    }

    void step() {
        try {
            Fields fields;
            if (path_exists(request)) {
                fields = read_fields(request);
            }
            if (!fields.empty()) {
                unlink_missing_ok(request);
            }
            if (fields.count("volume")) {
                auto v = parse_int(fields["volume"]);
                if (!v) {
                    throw LaunchError("invalid literal for int() with base 10: '" + fields["volume"] + "'");
                }
                volume.apply(int(std::max(0LL, std::min(100LL, *v))));
            }
            if (fields.count("brightness") && brightness) {
                auto b = parse_int(fields["brightness"]);
                if (!b) {
                    throw LaunchError("invalid literal for int() with base 10: '" + fields["brightness"] + "'");
                }
                brightness = int(std::max(5LL, std::min(100LL, *b)));
                set_brightness(data, *brightness);
                brightness_at = monotonic();
            }
            if (!fields.empty()) {
                publish();
            }
        } catch (const std::exception& error) {
            std::cerr << "Media controls: " << error.what() << std::endl;
        }
        // Saved once the slider rests, not on every step of a drag.
        if (brightness && brightness != brightness_saved && monotonic() - brightness_at > .6) {
            try {
                save_brightness(system_ini, *brightness);
            } catch (const std::exception& error) {
                std::cerr << "Media controls: " << error.what() << std::endl;
            }
            brightness_saved = brightness;
        }
    }
};

inline void release_launcher_display(int fd) {
    if (fd < 0) {
        return;
    }
    struct timeval tv{10, 0};
    ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    char r = 'R';
    if (::send(fd, &r, 1, 0) != 1) {
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            throw Failure("timed out");
        }
        throw_errno("display handoff");
    }
    char c = 0;
    auto n = ::recv(fd, &c, 1, 0);
    if (n < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            throw Failure("timed out");
        }
        throw_errno("display handoff");
    }
    if (n != 1 || c != 'C') {
        throw Failure("Launcher closed before display handoff");
    }
}

inline int signal_pipe[2] = {-1, -1};

inline void on_signal(int sig) {
    char c = char(sig);
    auto unused = ::write(signal_pipe[1], &c, 1);
    (void)unused;
}

inline int launch(const fs::path& app, const fs::path& data, const std::string& open_file, int handoff_fd) {
    auto p = plan(app, data, open_file);
    for (auto& [_, folder] : p.folders) {
        std::error_code ec;
        fs::create_directories(folder, ec); // a read-only card: the shelves say they are empty
    }
    make_dirs(p.state);
    sup::VolumeWatch volume(data);
    // Its own Volume: the key thread polls its Mixer, which is not shared across threads (one GIL kept Python safe).
    sup::Volume slider_volume(data);
    MediaControls controls(data, slider_volume);
    std::optional<Child> child;
    if (::pipe(signal_pipe) != 0) {
        throw_errno("pipe");
    }
    ::fcntl(signal_pipe[0], F_SETFD, FD_CLOEXEC);
    ::fcntl(signal_pipe[1], F_SETFD, FD_CLOEXEC);
    ::fcntl(signal_pipe[1], F_SETFL, O_NONBLOCK);
    struct sigaction action{};
    action.sa_handler = on_signal;
    // SIGTERM only, restarting what it interrupts: the volume key thread's amixer reads must not see EINTR. The child
    // is checked every 40 ms with the sliders, as media.py's loop does, so no SIGCHLD handler.
    action.sa_flags = SA_RESTART;
    ::sigaction(SIGTERM, &action, nullptr);
    auto finish = [&] {
        controls.step(); // a level asked for in the last moment, and an unsaved brightness
        volume.close();
    };
    try {
        volume.start();
        controls.start();
        release_launcher_display(handoff_fd); // the socket stays open until the end, as media.py's `with` keeps it
        SpawnOptions options;
        options.env = &p.env;
        int log = -1;
        if (is_dir(data / "logs")) {
            log = ::open((data / "logs/rgds-media.log").c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
        }
        if (log >= 0) {
            options.pass_fds = {log};
            options.preexec = [log] {
                ::dup2(log, 1);
                ::dup2(log, 2);
                ::close(log);
            };
        }
        child.emplace(Child::spawn(p.command, options));
        if (log >= 0) {
            ::close(log);
        }
        bool terminated = false;
        while (!child->poll()) {
            struct pollfd fd{signal_pipe[0], POLLIN, 0};
            if (::poll(&fd, 1, 40) > 0) {
                char buffer[16];
                auto n = ::read(signal_pipe[0], buffer, sizeof buffer);
                for (ssize_t i = 0; i < n; i++) {
                    if (buffer[i] == char(SIGTERM)) {
                        terminated = true;
                    }
                }
            }
            if (terminated) {
                break;
            }
            controls.step();
        }
        int code;
        if (terminated) {
            if (!child->poll()) {
                child->terminate();
                if (!child->wait(5)) {
                    child->kill();
                }
            }
            code = 0;
        } else {
            code = *child->poll();
        }
        finish();
        // Popen.wait()'s negative code for a signal; sys.exit(-n) exits 256-n, as Python does.
        return code;
    } catch (...) {
        try {
            finish();
        } catch (...) {}
        throw;
    }
}

// media.main with argparse's spelling; anything else is media.py's to answer.
inline int main(int argc, char** argv) {
    std::string action, app, data, open_file;
    int handoff = -1;
    for (int i = 2; i < argc; i++) {
        std::string arg = argv[i];
        auto value = [&](const std::string& name) {
            if (arg.size() > name.size() && arg[name.size()] == '=') {
                return arg.substr(name.size() + 1);
            }
            if (i + 1 >= argc) {
                throw Fallback("no value");
            }
            return std::string(argv[++i]);
        };
        auto is = [&](const std::string& name) {
            return arg == name || starts_with(arg, name + "=");
        };
        if (is("--app")) {
            app = value("--app");
        } else if (is("--data")) {
            data = value("--data");
        } else if (is("--open")) {
            open_file = value("--open");
        } else if (is("--display-handoff-fd")) {
            auto n = parse_int(value("--display-handoff-fd"));
            if (!n) {
                throw Fallback("bad fd");
            }
            handoff = int(*n);
        } else if (!starts_with(arg, "-") && action.empty()) {
            action = arg;
        } else {
            throw Fallback("unexpected argument");
        }
    }
    if ((action != "launch" && action != "plan") || app.empty() || data.empty()) {
        throw Fallback("usage");
    }
    try {
        auto app_path = resolve(app), data_path = resolve(data);
        if (action == "plan") {
            auto p = plan(app_path, data_path, open_file);
            Json j;
            Json::Array command;
            for (auto& part : p.command) {
                command.emplace_back(part);
            }
            j["command"] = command;
            Json folders = Json::Object{};
            for (auto& [k, v] : p.folders) {
                folders[k] = path_text(v);
            }
            j["folders"] = folders;
            std::cout << json_dumps(j, false, 2) << std::endl;
            return 0;
        }
        return launch(app_path, data_path, open_file, handoff);
    } catch (const Failure& error) {
        std::cerr << "RG DS Media: " << error.what() << std::endl;
        return 1;
    } catch (const OsError& error) {
        std::cerr << "RG DS Media: " << error.what() << std::endl;
        return 1;
    } catch (const LaunchError& error) {
        std::cerr << "RG DS Media: " << error.what() << std::endl;
        return 1;
    }
}

// rgds-run media …: media.py's own arguments; what this does not take runs media.py in this process.
inline int dispatch(int argc, char** argv) {
    if (getenv_opt("RGDS_PYTHON_MEDIA").value_or("") != "1") {
        try {
            return main(argc, argv);
        } catch (const Fallback&) {}
    }
    if (getenv_opt("RGDS_HELPERS_NO_PYTHON").value_or("") == "1") {
        std::cerr << "rgds-run: media would run Python here" << std::endl;
        std::_Exit(99);
    }
    {
        fs::path app;
        for (int i = 2; i < argc; i++) {
            std::string arg = argv[i];
            if (arg == "--app" && i + 1 < argc) {
                app = argv[i + 1];
            } else if (starts_with(arg, "--app=")) {
                app = arg.substr(6);
            }
        }
        std::vector<std::string> args = {"python3", (app / "runtime/media.py").string()};
        for (int i = 2; i < argc; i++) {
            args.push_back(argv[i]);
        }
        std::vector<char*> cargv;
        for (auto& s : args) {
            cargv.push_back(s.data());
        }
        cargv.push_back(nullptr);
        std::cout.flush();
        std::cerr.flush();
        ::execvp("python3", cargv.data());
        std::cerr << "rgds-run: python3: " << std::strerror(errno) << std::endl;
        std::_Exit(127);
    }
}

} // namespace rgds::run::media
