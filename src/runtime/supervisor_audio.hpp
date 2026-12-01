#pragma once
// runtime/audio.py while a game runs: Mixer, Amplifier, Volume and VolumeWatch (the volume keys), and
// clean_environment. The RK817's DAC/Master is read and set through ALSA control ioctls (what `amixer sget/sset`
// does, without a process every two seconds); the "Internal Speakers" pin, the RG DS Plus's AW88166 amplifiers and
// a Bluetooth headset still go through amixer / bt-audio, as audio.py does.
#include "supervisor_util.hpp"

#include <atomic>
#include <cmath>
#include <regex>
#include <thread>
#ifdef __linux__
#include <sound/asound.h>
#endif

namespace rgds::run::sup {

// audio.clean_environment: this process's environment without engine preloads.
inline Env clean_environment() {
    auto env = current_environment();
    env.erase("LD_PRELOAD");
    env.erase("LD_LIBRARY_PATH");
    return env;
}

inline int dac_percent(int level) {
    return level == 0 ? 0 : 30 + int(std::nearbyint(70.0 * (level - 1) / 99));
}

// subprocess.run(..., stdout=PIPE, timeout=2): (exit code, stdout). Exit -1 when it could not run.
inline std::pair<int, std::string> run_capture(const std::vector<std::string>& argv, double timeout = 2) {
    Env env = clean_environment();
    Child child;
    try {
        SpawnOptions options;
        options.env = &env;
        options.capture_stdout = true;
        child = Child::spawn(argv, options);
    } catch (const OsError&) {
        return {-1, ""};
    }
    std::string out;
    double deadline = rgds::run::monotonic() + timeout;
    ::fcntl(child.stdout_fd, F_SETFL, O_NONBLOCK);
    while (true) {
        struct pollfd p{child.stdout_fd, POLLIN, 0};
        int left = int(std::max(0.0, deadline - rgds::run::monotonic()) * 1000);
        if (poll_retry(&p, 1, left) <= 0) {
            break; // a signal (the runner's SIGCHLD) is not the end of the output
        }
        auto data = read_some(child.stdout_fd, 4096);
        if (!data || data->empty()) {
            break;
        }
        out += *data;
    }
    ::close(child.stdout_fd);
    child.stdout_fd = -1;
    auto code = child.wait(std::max(0.0, deadline - rgds::run::monotonic()));
    if (!code) {
        child.kill();
        child.wait();
        return {-1, out};
    }
    return {*code, out};
}

// audio.mixer_target: (card, "rk817" | "aw88166")
inline std::pair<int, std::string> mixer_target(const fs::path& path = "/run/rgds/audio-mixer") {
    auto text = read_text(path);
    if (text) {
        std::istringstream in(*text);
        std::string card, kind;
        if (in >> card >> kind) {
            if (auto n = parse_int(card)) {
                return {int(*n), kind};
            }
        }
    }
    return {0, "rk817"};
}

#ifdef __linux__
// The percentages amixer prints for "<name> Playback Volume", one per channel; nullopt when the control is not there.
inline std::optional<std::vector<int>> control_percents(int card, const std::string& control) {
    auto device = "/dev/snd/controlC" + std::to_string(card);
    int fd = ::open(device.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return std::nullopt;
    }
    snd_ctl_elem_info info{};
    info.id.iface = SNDRV_CTL_ELEM_IFACE_MIXER;
    auto name = control + " Playback Volume";
    std::strncpy(reinterpret_cast<char*>(info.id.name), name.c_str(), sizeof(info.id.name) - 1);
    std::optional<std::vector<int>> result;
    if (::ioctl(fd, SNDRV_CTL_IOCTL_ELEM_INFO, &info) == 0 && info.type == SNDRV_CTL_ELEM_TYPE_INTEGER &&
        info.count > 0 && info.count <= 128) {
        snd_ctl_elem_value value{};
        value.id = info.id;
        if (::ioctl(fd, SNDRV_CTL_IOCTL_ELEM_READ, &value) == 0) {
            long min = info.value.integer.min, max = info.value.integer.max, range = max - min;
            std::vector<int> percents;
            for (unsigned i = 0; i < info.count; i++) {
                percents.push_back(
                    range == 0 ? int(min)
                               : int(std::nearbyint(double(value.value.integer.value[i] - min) / double(range) * 100)));
            }
            result = percents;
        }
    }
    ::close(fd);
    return result;
}

inline bool control_set_percent(int card, const std::string& control, int percent) {
    auto device = "/dev/snd/controlC" + std::to_string(card);
    int fd = ::open(device.c_str(), O_RDWR | O_CLOEXEC);
    if (fd < 0) {
        return false;
    }
    snd_ctl_elem_info info{};
    info.id.iface = SNDRV_CTL_ELEM_IFACE_MIXER;
    auto name = control + " Playback Volume";
    std::strncpy(reinterpret_cast<char*>(info.id.name), name.c_str(), sizeof(info.id.name) - 1);
    bool ok = ::ioctl(fd, SNDRV_CTL_IOCTL_ELEM_INFO, &info) == 0 && info.type == SNDRV_CTL_ELEM_TYPE_INTEGER &&
              info.count > 0 && info.count <= 128;
    if (ok) {
        long min = info.value.integer.min, max = info.value.integer.max;
        long raw =
            long(std::ceil(percent * (max - min) * 0.01 + min)); // as src/platform/alsa_mixer.hpp, amixer's rounding
        snd_ctl_elem_value value{};
        value.id = info.id;
        for (unsigned i = 0; i < info.count; i++) {
            value.value.integer.value[i] = raw;
        }
        ok = ::ioctl(fd, SNDRV_CTL_IOCTL_ELEM_WRITE, &value) >= 0;
    }
    ::close(fd);
    return ok;
}
#else
inline std::optional<std::vector<int>> control_percents(int, const std::string&) {
    return std::nullopt;
}

inline bool control_set_percent(int, const std::string&, int) {
    return false;
}
#endif

// audio.Mixer (and audio.Amplifier for the RG DS Plus), behind an interface tests replace.
class Mixer {
public:
    virtual ~Mixer() = default;
    std::optional<std::string> control;
    std::optional<int> card;
    std::optional<std::pair<int, bool>> speakers_on;
    std::function<std::pair<int, std::string>()> target = [] {
        return mixer_target();
    };

    virtual void speakers(int level) {
        auto [c, kind] = target();
        std::pair<int, bool> state{c, level > 0};
        if (kind != "rk817" || speakers_on == state) {
            return;
        }
        std::string pin = "off";
        if (level > 0) {
            auto jack = run_capture({"amixer", "-c", std::to_string(c), "cget", "iface=CARD,name=Headphones Jack"});
            if (jack.first == -1 && jack.second.empty() && !has_amixer()) {
                warn("Speakers: amixer unavailable");
                return;
            }
            pin = jack.second.find("values=on") != std::string::npos ? "off" : "on";
        }
        auto r = run_capture({"amixer", "-q", "-c", std::to_string(c), "sset", "Internal Speakers", pin});
        if (r.first == -1 && !has_amixer()) {
            warn("Speakers: amixer unavailable");
            return;
        }
        speakers_on = state;
    }

    virtual int query() {
        auto [c, kind] = target();
        if (card != c) {
            card = c;
            control.reset();
        }
        if (kind == "aw88166") {
            return dac_percent(amplifier_level(c));
        }
        std::vector<std::string> names =
            control ? std::vector<std::string>{*control} : std::vector<std::string>{"DAC", "Master"};
        for (auto& name : names) {
            if (auto percents = control_percents(c, name)) {
                control = name;
                return *std::max_element(percents->begin(), percents->end());
            }
            // No control device (or not this name there): amixer, as audio.py runs it.
            auto [code, out] = run_capture({"amixer", "-c", std::to_string(c), "sget", name});
            std::vector<int> levels;
            static const std::regex playback(R"(Playback \d+ \[(\d+)%\])"), any(R"(\[(\d+)%\])");
            for (std::sregex_iterator it(out.begin(), out.end(), playback), end; it != end; ++it) {
                levels.push_back(std::stoi((*it)[1]));
            }
            if (levels.empty() && out.find("Capture") == std::string::npos) {
                for (std::sregex_iterator it(out.begin(), out.end(), any), end; it != end; ++it) {
                    levels.push_back(std::stoi((*it)[1]));
                }
            }
            if (code == 0 && !levels.empty()) {
                control = name;
                return *std::max_element(levels.begin(), levels.end());
            }
        }
        throw LaunchError("DAC playback mixer unavailable");
    }

    virtual void set(int level) {
        auto [c, kind] = target();
        if (kind == "aw88166") {
            amplifier_set(c, level);
            return;
        }
        if (!control || card != c) {
            query();
        }
        if (control_set_percent(c, *control, dac_percent(level))) {
            return;
        }
        auto [code, _] = run_capture({"amixer", "-q", "-c", std::to_string(c), "sset", *control, "playback",
                                      std::to_string(dac_percent(level)) + "%"});
        if (code != 0) {
            throw OsError(EIO, "amixer sset " + *control + " exited " + std::to_string(code));
        }
    }

private:
    static bool has_amixer() {
        for (auto dir : {"/usr/bin", "/bin", "/usr/sbin", "/sbin"}) {
            if (is_file(fs::path(dir) / "amixer")) {
                return true;
            }
        }
        return false;
    }

    static std::optional<int> amplifier_get(int c, const std::string& name) {
        auto [code, out] = run_capture({"amixer", "-c", std::to_string(c), "sget", name});
        static const std::regex raw(R"(Playback (\d+) \[)");
        std::smatch m;
        if (code == 0 && std::regex_search(out, m, raw)) {
            return std::stoi(m[1]);
        }
        return std::nullopt;
    }

    static std::vector<std::string> amplifier_controls(int c) {
        for (auto names : {std::vector<std::string>{"Left PCM", "Right PCM"}, std::vector<std::string>{"PCM"}}) {
            if (amplifier_get(c, names[0])) {
                return names;
            }
        }
        throw LaunchError("AW88166 playback control unavailable");
    }

    static int amplifier_level(int c) {
        auto value = amplifier_get(c, amplifier_controls(c)[0]);
        if (!value) {
            throw LaunchError("AW88166 playback control unavailable");
        }
        return *value >= 1023 ? 0 : std::max(1, std::min(100, int(std::nearbyint(100 - *value * 3.0 / 16))));
    }

    static void amplifier_set(int c, int level) {
        int raw = level <= 0 ? 1023 : int(std::nearbyint((100 - std::min(100, level)) * 16.0 / 3));
        for (auto& name : amplifier_controls(c)) {
            auto [code, _] = run_capture({"amixer", "-q", "-c", std::to_string(c), "sset", name, std::to_string(raw)});
            if (code != 0) {
                throw OsError(EIO, "amixer sset " + name + " exited " + std::to_string(code));
            }
        }
    }
};

// audio.headset_volume
inline void headset_volume(int level) {
    if (is_file("/run/rgds/bt-sink") && is_file("/usr/libexec/rgds/bt-audio")) {
        run_capture({"/usr/libexec/rgds/bt-audio", "volume", std::to_string(level)}, 5);
    }
}

// audio.Volume: one saved level (volume.ini) for the menu and every engine.
class Volume {
public:
    fs::path data, path;
    std::unique_ptr<Mixer> mixer;

    explicit Volume(fs::path d, std::unique_ptr<Mixer> m = nullptr)
        : data(std::move(d)), path(data / "volume.ini"), mixer(m ? std::move(m) : std::make_unique<Mixer>()) {}

    std::optional<int> saved() const {
        auto f = read_fields(path);
        if (!f.count("volume")) {
            return std::nullopt;
        }
        auto v = parse_int(f["volume"]);
        if (!v || get(f, "schema") != "1" || *v < 0 || *v > 100) {
            return std::nullopt;
        }
        return int(*v);
    }

    int initial() {
        int percent = mixer->query();
        if (percent < 30) {
            return 0;
        }
        int level = std::max(1, std::min(100, 1 + int(std::nearbyint((percent - 30) * 99.0 / 70))));
        if (independent()) {
            return std::min(25, level);
        }
        for (auto p : {"/.config/retroarch/retroarch_volume.cfg", "/root/.config/retroarch/retroarch_volume.cfg"}) {
            auto text = read_text(p);
            if (!text) {
                continue;
            }
            static const std::regex volume(R"re(audio_volume\s*=\s*"?(-?\d+(?:\.\d+)?))re");
            std::smatch m;
            if (std::regex_search(*text, m, volume)) {
                double db = std::stod(m[1]);
                if (std::isfinite(db)) {
                    level = std::min(level,
                                     db <= -60 ? 0 : int(std::nearbyint(100 * std::pow(10.0, std::min(0.0, db) / 20))));
                }
                break;
            }
        }
        return std::min(25, level);
    }

    int apply(std::optional<int> value = std::nullopt, int delta = 0) {
        if (value && (*value < 0 || *value > 100)) {
            throw LaunchError("Volume must be 0–100 percent");
        }
        FileLock lock(data / "session/volume.lock");
        auto current = saved();
        int previous = current ? *current : initial();
        int target = value ? *value : std::max(0, std::min(100, previous + delta));
        int expected = dac_percent(target);
        if (std::abs(mixer->query() - expected) > 1) {
            mixer->set(target);
        }
        mixer->speakers(target);
        if (current != target) {
            try {
                write_fields(path, OrderedFields{{"schema", "1"}, {"volume", std::to_string(target)}});
            } catch (const OsError&) {
                mixer->set(previous);
                mixer->speakers(previous);
                throw;
            }
            headset_volume(target);
        }
        return target;
    }
};

// audio.volume_inputs: devices advertising KEY_VOLUMEUP / KEY_VOLUMEDOWN; never grabbed.
inline std::vector<int> volume_inputs(const fs::path& directory = "/dev/input") {
    std::vector<int> fds;
    for (auto& path : event_nodes(directory)) {
        int fd = ::open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) {
            continue;
        }
        unsigned char bits[96] = {};
        if (ioctl_bytes(fd, EVIOCGBIT_KEY_96, bits) && (bit_set(bits, 114) || bit_set(bits, 115))) {
            fds.push_back(fd);
        } else {
            ::close(fd);
        }
    }
    return fds;
}

// audio.VolumeWatch: the volume keys while a game runs, on its own thread for the runner's lifetime. It sleeps in
// poll() until a key, a repeat or the next mixer check is due (Python woke every 100 ms to find out).
class VolumeWatch {
public:
    std::unique_ptr<Volume> volume;
    std::vector<int> descriptors;
    std::map<int, std::pair<double, double>> held; // code -> (pressed at, next repeat)

    explicit VolumeWatch(const fs::path& data, std::unique_ptr<Volume> v = nullptr)
        : volume(v ? std::move(v) : std::make_unique<Volume>(data)) {}

    VolumeWatch(const VolumeWatch&) = delete;
    VolumeWatch& operator=(const VolumeWatch&) = delete;

    ~VolumeWatch() { close(); }

    // Applies the saved level first (throws when the mixer cannot be controlled: the game must not start then).
    void start(std::optional<std::vector<int>> inputs = std::nullopt) {
        unlink_ok(volume->data / "session/volume-hud.ini");
        volume->apply();
        descriptors = inputs ? *inputs : volume_inputs();
        if (::pipe(stop_pipe) != 0) {
            throw_errno("pipe");
        }
        ::fcntl(stop_pipe[0], F_SETFD, FD_CLOEXEC);
        ::fcntl(stop_pipe[1], F_SETFD, FD_CLOEXEC);
        thread = std::thread([this] {
            block_runner_signals();
            watch();
        });
    }

    bool has_descriptors() const { return !descriptors.empty(); }

    void step(int code) {
        int level = volume->apply(std::nullopt, code == 115 ? 5 : -5);
        write_fields(volume->data / "session/volume-hud.ini",
                     OrderedFields{{"schema", "1"},
                                   {"volume", std::to_string(level)},
                                   {"token", std::to_string(::getpid()) + "-" + std::to_string(monotonic_ns())}},
                     false);
    }

    void handle(const std::string& data, double t) {
        for (auto& e : events(data)) {
            if (e.type != 1 || (e.code != 114 && e.code != 115)) {
                continue;
            }
            if (e.value == 0) {
                held.erase(e.code);
            } else if (e.value == 1) {
                held[e.code] = {t, t + .35};
                step(e.code);
            }
        }
    }

    void repeat(double t) {
        for (auto it = held.begin(); it != held.end();) {
            auto& [pressed, next] = it->second;
            if (t - pressed > 15) {
                it = held.erase(it);
                continue;
            }
            if (t >= next) {
                double h = t - pressed;
                next = t + (h > 1.5 ? .04 : h > .8 ? .065 : .1);
                step(it->first);
            }
            ++it;
        }
    }

    void close() {
        if (stop_pipe[1] >= 0) {
            char c = 1;
            (void)!::write(stop_pipe[1], &c, 1);
        }
        if (thread.joinable()) {
            thread.join();
        }
        for (int fd : {stop_pipe[0], stop_pipe[1]}) {
            if (fd >= 0) {
                ::close(fd);
            }
        }
        stop_pipe[0] = stop_pipe[1] = -1;
        for (int fd : descriptors) {
            ::close(fd);
        }
        descriptors.clear();
    }

private:
    std::thread thread;
    int stop_pipe[2] = {-1, -1};

    void watch() {
        double started = rgds::run::monotonic(), retry = 0;
        while (true) {
            double t = rgds::run::monotonic();
            // When the next thing is due: a repeat (20 ms granularity while held), else the next mixer check.
            double due = held.empty() ? retry - t : .02;
            std::vector<struct pollfd> fds = {{stop_pipe[0], POLLIN, 0}};
            for (int fd : descriptors) {
                fds.push_back({fd, POLLIN, 0});
            }
            int timeout = int(std::max(0.0, std::min(due, 2.0)) * 1000);
            int n = poll_retry(fds.data(), fds.size(), timeout);
            if (n > 0 && fds[0].revents) {
                return;
            }
            try {
                if (n > 0) {
                    for (size_t i = 1; i < fds.size(); i++) {
                        if (fds[i].revents & POLLIN) {
                            auto data = read_some(fds[i].fd, EVENT_SIZE * 32);
                            if (data) {
                                handle(*data, rgds::run::monotonic());
                            }
                        }
                    }
                }
                repeat(rgds::run::monotonic());
                // Also repair resets during startup/resume. Identical writes are skipped.
                if (held.empty() && rgds::run::monotonic() >= retry) {
                    volume->apply();
                    retry = rgds::run::monotonic() + (rgds::run::monotonic() - started < 8 ? .4 : 2);
                }
            } catch (const std::exception& error) {
                warn(std::string("Volume control: ") + error.what());
                struct pollfd stop{stop_pipe[0], POLLIN, 0};
                if (poll_retry(&stop, 1, 500) > 0) {
                    return;
                }
            }
        }
    }
};

} // namespace rgds::run::sup
