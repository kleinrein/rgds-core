#pragma once
// The handheld while a game runs: lid_sleep (LidSleep, PowerKey), lid_sensor.read_snapshot, idle_watch (IdleWatch,
// PanelDim, timers), game_clocks.GameClocks with the parts of system_controls.Hardware they use, input_devices
// .discover's touch choice, shared_audio.stop_outside_mixer and sleep_sounds.effects_volume.
// The sleep itself (Hardware.sleep_lid / sleep: sounds, the OS helper, the sleep journal) stays in
// runtime/system_controls.py, run as a process for the moment it takes; nothing else here is Python.
#include "supervisor_util.hpp"

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>
#ifdef __linux__
#include <sys/ipc.h>
#include <sys/sem.h>
#endif

namespace rgds::run::sup {

// ---- input_devices -----------------------------------------------------------------------------------------------

// input_devices.bits: sysfs prints unpadded 64-bit words, highest first.
struct Bits {
    std::vector<uint64_t> words; // lowest first

    bool test(int bit) const {
        size_t w = size_t(bit) / 64;
        return w < words.size() && (words[w] >> (bit % 64)) & 1;
    }
};

inline Bits read_bits(const fs::path& path) {
    Bits b;
    auto text = read_text(path);
    if (!text) {
        return b;
    }
    std::istringstream in(*text);
    std::string word;
    std::vector<uint64_t> high_first;
    while (in >> word) {
        char* end = nullptr;
        errno = 0;
        auto v = std::strtoull(word.c_str(), &end, 16);
        if (errno || *end) {
            return Bits{};
        }
        high_first.push_back(v);
    }
    b.words.assign(high_first.rbegin(), high_first.rend());
    return b;
}

struct TouchChoice {
    std::optional<std::string> touch;
    bool ambiguous = false;
};

// The touch part of input_devices.discover() (all game_menu.menu_environment reads).
inline TouchChoice discover_touch(const fs::path& sysfs = "/sys/class/input", const fs::path& devices = "/dev/input") {
    std::vector<std::string> touch;
    for (auto& entry : glob_sorted(sysfs, "event")) {
        auto node = devices / entry.filename();
        if (!path_exists(node)) {
            continue;
        }
        auto device = entry / "device";
        if (!read_text(device / "name")) {
            continue;
        }
        auto absolute = read_bits(device / "capabilities/abs"), keys = read_bits(device / "capabilities/key"),
             properties = read_bits(device / "properties");
        bool direct = properties.test(1);
        bool xy = absolute.test(0) && absolute.test(1);
        bool mt = absolute.test(53) && absolute.test(54);
        bool touchscreen = direct || (keys.test(330) && !keys.test(325));
        if (touchscreen && (xy || mt)) {
            touch.push_back(node.string());
        }
    }
    TouchChoice c;
    if (touch.size() == 1) {
        c.touch = touch[0];
    }
    c.ambiguous = touch.size() > 1;
    return c;
}

// ---- lid_sensor.read_snapshot ------------------------------------------------------------------------------------

inline std::pair<std::optional<int>, std::optional<unsigned long long>>
lid_snapshot(std::optional<std::string> path = {}) {
    if (!path) {
        path = getenv_opt("RGDS_LID_STATE");
    }
    if (!path || path->empty()) {
        return {std::nullopt, std::nullopt};
    }
    auto text = read_text(*path);
    if (!text) {
        return {std::nullopt, std::nullopt};
    }
    std::istringstream in(*text);
    std::vector<std::string> fields;
    std::string f;
    while (in >> f) {
        fields.push_back(f);
    }
    if (fields.size() != 2 && fields.size() != 3) {
        return {std::nullopt, std::nullopt};
    }
    auto stamp = parse_float(fields[0]);
    auto value = parse_int(fields[1]);
    if (!stamp || !value) {
        return {std::nullopt, std::nullopt};
    }
    std::optional<unsigned long long> generation;
    if (fields.size() == 3) {
        if (!is_digits(fields[2]) || fields[2].size() > 20) {
            return {std::nullopt, std::nullopt};
        }
        errno = 0;
        auto g = std::strtoull(fields[2].c_str(), nullptr, 10);
        if (errno) {
            return {std::nullopt, std::nullopt};
        }
        generation = g;
    }
    double age = rgds::run::monotonic() - *stamp;
    if (0 <= age && age <= 3 && (*value == -1 || *value == 0 || *value == 1)) {
        return {int(*value), generation};
    }
    return {std::nullopt, std::nullopt};
}

// ---- system_controls.Hardware, the parts the supervisor uses -----------------------------------------------------

class Hardware {
public:
    fs::path data, sysfs, journal;
    std::optional<unsigned long long> lid_generation;

    explicit Hardware(fs::path data_, fs::path sysfs_ = "/sys")
        : data(std::move(data_)), sysfs(std::move(sysfs_)), journal(data / "session/system-hardware.json") {}

    virtual ~Hardware() = default;

    // None (nullopt) means unreadable/unknown, never an open edge.
    virtual std::optional<bool> lid_closed() {
        lid_generation.reset();
        if (independent()) {
            auto path = getenv_opt("RGDS_LID_DEV");
            if (!path || path->empty()) {
                return std::nullopt;
            }
            int fd = ::open(path->c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
            if (fd < 0) {
                return std::nullopt;
            }
            unsigned char bits[8] = {};
            bool ok = ioctl_bytes(fd, EVIOCGSW_8, bits);
            ::close(fd);
            if (!ok) {
                return std::nullopt;
            }
            return bool(bits[0] & 1);
        }
        auto [value, generation] = lid_snapshot();
        lid_generation = generation;
        if (value && (*value == 0 || *value == 1)) {
            return bool(*value);
        }
        return std::nullopt;
    }

    // Hardware.sleep_lid() / sleep(): runtime/system_controls.py does them (sounds, the OS helper, the journal).
    // Throws LaunchError like the Python method raised; false when the sleep was cancelled (exit 2).
    virtual bool sleep(bool lid, const fs::path& app) {
        // rgds-run system when the release has it (helpers_system.hpp), else the Python script: same arguments.
        const auto run = app / "bin/rgds-run";
        const bool native = is_file(run) && ::access(run.c_str(), X_OK) == 0;
        auto child = native
                         ? Child::spawn({run.string(), "system", lid ? "sleep_lid" : "sleep", "--data", data.string()})
                         : Child::spawn({"python3", "-B", python_script(app, "system_controls.py"),
                                         lid ? "sleep_lid" : "sleep", "--data", data.string()});
        auto code = child.wait().value_or(1);
        if (code == 2) {
            return false;
        }
        if (code != 0) {
            throw LaunchError("system_controls.py " + std::string(lid ? "sleep_lid" : "sleep") + " exited " +
                              std::to_string(code));
        }
        return true;
    }

    static std::string read(const fs::path& path) {
        auto text = read_text(path);
        if (!text) {
            throw_errno(path.string());
        }
        return strip(*text);
    }

    static bool writable(const fs::path& path) { return is_file(path) && ::access(path.c_str(), W_OK) == 0; }

    struct Clock {
        fs::path minimum, maximum, governor;
        std::vector<long long> frequencies;
        std::string dynamic;
        bool cpu_policy;
    };

    std::vector<Clock> clocks() const {
        auto cpu = sysfs / "devices/system/cpu";
        auto folders = glob_sorted(cpu / "cpufreq", "policy");
        if (folders.empty()) {
            for (auto& c : glob_sorted(cpu, "cpu")) {
                if (is_dir(c / "cpufreq")) {
                    folders.push_back(c / "cpufreq");
                }
            }
        }
        for (auto& p : glob_sorted(sysfs / "class/devfreq", "")) {
            if (p.filename().string().find("gpu") != std::string::npos || p.filename() == "dmc") {
                folders.push_back(p);
            }
        }
        std::vector<Clock> result;
        std::set<std::string> seen;
        for (auto& folder : folders) {
            auto real = resolve(folder).string();
            if (seen.count(real)) {
                continue;
            }
            seen.insert(real);
            bool cpu_policy = false;
            for (const auto& part : folder) {
                if (part == "cpufreq") {
                    cpu_policy = true;
                }
            }
            std::string prefix = cpu_policy ? "scaling_" : "";
            Clock c{folder / (prefix + "min_freq"),
                    folder / (prefix + "max_freq"),
                    folder / (prefix + "governor"),
                    {},
                    "",
                    cpu_policy};
            try {
                std::set<long long> freqs;
                for (auto& v : split_ws(
                         read(folder / (cpu_policy ? "scaling_available_frequencies" : "available_frequencies")))) {
                    auto n = parse_int(v);
                    if (!n) {
                        throw LaunchError("frequency");
                    }
                    freqs.insert(*n);
                }
                auto governors =
                    split_ws(read(folder / (cpu_policy ? "scaling_available_governors" : "available_governors")));
                c.frequencies.assign(freqs.begin(), freqs.end());
                if (c.frequencies.empty() || c.frequencies[0] <= 0 || governors.empty()) {
                    continue;
                }
                if (!writable(c.minimum) || !writable(c.maximum) || !writable(c.governor)) {
                    continue;
                }
                for (auto g : {"schedutil", "ondemand", "simple_ondemand", "conservative"}) {
                    if (std::find(governors.begin(), governors.end(), g) != governors.end()) {
                        c.dynamic = g;
                        break;
                    }
                }
                if (!c.dynamic.empty() &&
                    std::find(governors.begin(), governors.end(), "performance") != governors.end()) {
                    result.push_back(c);
                }
            } catch (const std::exception&) {
                continue;
            }
        }
        return result;
    }

    static std::vector<std::string> split_ws(const std::string& s) {
        std::istringstream in(s);
        std::vector<std::string> out;
        std::string w;
        while (in >> w) {
            out.push_back(w);
        }
        return out;
    }

    // Hardware.change: journal what is there first (the session guardian restores it), then write; serialised with
    // every other hardware writer through the journal's lock.
    // What the journal keeps for a control. A clock's ceiling reads low while the kernel throttles, and restoring that
    // reading would leave the ceiling low for good: keep the clock's top step instead.
    static std::string original(const fs::path& path, const std::string& value) {
        auto name = path.filename().string();
        if (name != "scaling_max_freq" && name != "max_freq") {
            return value;
        }
        auto list =
            path.parent_path() / (name == "max_freq" ? "available_frequencies" : "scaling_available_frequencies");
        long long top = 0;
        if (auto text = read_text(list)) {
            for (auto& step : split_ws(*text)) {
                top = std::max(top, parse_int(step).value_or(0));
            }
        }
        return top > 0 ? std::to_string(top) : value;
    }

    void change(const std::vector<std::pair<fs::path, std::string>>& writes) {
        make_dirs(journal.parent_path());
        auto lock_path = with_suffix(journal, ".lock");
        int fd = ::open(lock_path.c_str(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
        if (fd < 0) {
            throw_errno(lock_path.string());
        }
        double deadline = rgds::run::monotonic() + 2;
        while (::flock(fd, LOCK_EX | LOCK_NB) != 0) {
            if (rgds::run::monotonic() >= deadline) {
                ::close(fd);
                throw LaunchError("Hardware change is still in progress; try again shortly.");
            }
            sleep_seconds(.02);
        }

        struct Unlock {
            int fd;

            ~Unlock() {
                ::flock(fd, LOCK_UN);
                ::close(fd);
            }
        } unlock{fd};

        if (writes.empty()) {
            throw LaunchError("Hardware control unavailable");
        }
        for (auto& [path, _] : writes) {
            if (!writable(path)) {
                throw LaunchError("Hardware control unavailable");
            }
        }
        OrderedFields previous;
        for (auto& [path, _] : writes) {
            previous.emplace_back(fs::path(path).lexically_relative(sysfs).string(), read(path));
        }
        auto saved_values = saved();
        for (auto& [name, value] : previous) {
            bool present = false;
            for (auto& [k, _] : saved_values) {
                if (k == name) {
                    present = true;
                }
            }
            if (!present) {
                saved_values.emplace_back(name, original(sysfs / name, value));
            }
        }
        save_journal(saved_values);
        try {
            for (auto& [path, value] : writes) {
                write_value(path, value);
            }
        } catch (const OsError&) {
            restore_values(previous);
            throw;
        }
    }

protected: // helpers_system.hpp's full Hardware builds on these
    static void write_value(const fs::path& path, const std::string& value) {
        int fd = ::open(path.c_str(), O_WRONLY | O_TRUNC | O_CLOEXEC);
        if (fd < 0) {
            throw_errno(path.string());
        }
        auto text = value + "\n";
        auto n = ::write(fd, text.data(), text.size());
        int code = errno;
        ::close(fd);
        if (n < 0) {
            throw_errno(path.string(), code);
        }
    }

    static std::optional<std::string> boot_id() {
        auto text = read_text("/proc/sys/kernel/random/boot_id");
        if (!text || strip(*text).empty()) {
            return std::nullopt;
        }
        return strip(*text);
    }

    OrderedFields saved() const {
        auto text = read_text(journal);
        if (!text) {
            return {};
        }
        Json values;
        try {
            values = json_parse(*text);
        } catch (const std::exception&) {
            throw LaunchError("Invalid hardware recovery journal");
        }
        if (!values.is_object()) {
            throw LaunchError("Invalid hardware recovery journal");
        }
        const Json* table = &values;
        if (values.find("schema")) {
            auto schema = values.find("schema"), inner = values.find("values"), boot = values.find("boot_id");
            if (!schema->is_int() || schema->integer() != 2 || !inner || !inner->is_object() ||
                !(boot == nullptr || boot->is_null() || boot->is_string())) {
                throw LaunchError("Invalid hardware recovery journal");
            }
            auto current = boot_id();
            if (current && boot && boot->is_string() && !boot->str().empty() && boot->str() != *current) {
                return {};
            }
            table = inner;
        }
        static const std::vector<std::string> names = {
            "brightness", "scaling_min_freq", "scaling_max_freq", "scaling_governor",  "min_freq",
            "max_freq",   "governor",         "wakeup",           "trip_point_0_temp", "trip_point_1_temp"};
        OrderedFields out;
        for (auto& [name, value] : table->object()) {
            fs::path path(name);
            bool dotdot = false;
            for (const auto& part : path) {
                if (part == "..") {
                    dotdot = true;
                }
            }
            if (path.is_absolute() || dotdot || !value.is_string()) {
                throw LaunchError("Invalid hardware recovery entry");
            }
            if (std::find(names.begin(), names.end(), path.filename().string()) == names.end()) {
                throw LaunchError("Unknown hardware recovery control");
            }
            out.emplace_back(name, value.str());
        }
        return out;
    }

    void save_journal(const OrderedFields& values) {
        Json record;
        record["schema"] = 2;
        auto boot = boot_id();
        record["boot_id"] = boot ? Json(*boot) : Json();
        Json table = Json::Object{};
        for (auto& [k, v] : values) {
            table[k] = v;
        }
        record["values"] = table;
        auto pending = with_suffix(journal, ".tmp");
        {
            int fd = ::open(pending.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
            if (fd < 0) {
                throw_errno(pending.string());
            }
            auto text = json_dumps(record);
            auto n = ::write(fd, text.data(), text.size());
            ::fsync(fd);
            ::close(fd);
            if (n < 0) {
                throw_errno(pending.string());
            }
        }
        replace_file(pending, journal);
        fsync_dir(journal.parent_path());
    }

    void restore_values(const OrderedFields& values) {
        std::vector<std::string> errors;
        auto is_min = [](const std::string& name) {
            auto n = fs::path(name).filename().string();
            return n == "min_freq" || n == "scaling_min_freq";
        };
        for (auto& [name, value] : values) {
            if (is_min(name)) {
                try {
                    auto current = parse_int(read(sysfs / name));
                    auto wanted = parse_int(value);
                    if (!current || !wanted) {
                        throw LaunchError("invalid literal");
                    }
                    write_value(sysfs / name, std::to_string(std::min(*wanted, *current)));
                } catch (const std::exception& e) {
                    errors.push_back(name + ": " + e.what());
                }
            }
        }
        for (bool minimums : {false, true}) {
            for (auto& [name, value] : values) {
                if (is_min(name) == minimums) {
                    try {
                        write_value(sysfs / name, value);
                    } catch (const std::exception& e) {
                        errors.push_back(name + ": " + e.what());
                    }
                }
            }
        }
        if (!errors.empty()) {
            throw OsError(EIO, "Hardware recovery incomplete: " + join(errors, "; "));
        }
    }
};

// game_clocks.GameClocks: the GPU and memory clock floors at their ceilings while a 2x-5x game runs.
class GameClocks {
public:
    Hardware hardware;
    std::vector<std::pair<fs::path, std::string>> previous;

    explicit GameClocks(const fs::path& data, const fs::path& sysfs = "/sys") : hardware(data, sysfs) {}

    static bool wanted(const Env& environment, const fs::path& data) {
        if (env_get(environment, "RGDS_GPU_FLOOR") == "0" || env_get(environment, "DS_GPU3D") != "1") {
            return false;
        }
        auto scale = parse_int(env_get(environment, "RGDS_ACTIVE_SCALE", "1")).value_or(1);
        if (scale <= 1) {
            return false;
        }
        return get(read_fields(data / "performance.ini"), "gpu_floor", "1") != "0";
    }

    std::vector<std::string> hold() {
        std::vector<std::pair<fs::path, std::string>> writes, before;
        for (auto& clock : hardware.clocks()) {
            if (clock.cpu_policy) {
                continue;
            }
            std::optional<long long> floor, ceiling;
            try {
                floor = parse_int(Hardware::read(clock.minimum));
                ceiling = parse_int(Hardware::read(clock.maximum));
            } catch (const OsError&) {
                continue;
            }
            if (!floor || !ceiling) {
                continue;
            }
            auto target = std::min(clock.frequencies.back(), *ceiling);
            if (*floor >= target) {
                continue;
            }
            writes.emplace_back(clock.minimum, std::to_string(target));
            before.emplace_back(clock.minimum, std::to_string(*floor));
        }
        if (!writes.empty()) {
            hardware.change(writes);
            previous.insert(previous.end(), before.begin(), before.end());
        }
        std::vector<std::string> names;
        for (auto& [path, _] : writes) {
            names.push_back(path.parent_path().filename().string());
        }
        return names;
    }

    void release() {
        auto held = std::move(previous);
        previous.clear();
        if (!held.empty()) {
            hardware.change(held);
        }
    }
};

// ---- lid_sleep ---------------------------------------------------------------------------------------------------

inline std::optional<fs::path> power_key_node(const fs::path& sysfs = "/sys/class/input",
                                              const fs::path& devices = "/dev/input") {
    for (auto& entry : glob_sorted(sysfs, "event")) {
        auto name = read_text(entry / "device/name");
        if (name && strip(*name) == "rk805 pwrkey") {
            auto node = devices / entry.filename();
            return path_exists(node) ? std::optional<fs::path>(node) : std::nullopt;
        }
    }
    return std::nullopt;
}

// lid_sleep.PowerKey: a short press sleeps, a two-second hold powers off.
class PowerKey {
public:
    static constexpr double HOLD_LIMIT = 2, WAKE_QUIET = 1;
    int fd = -1;
    bool armed = false;
    std::optional<std::string> wanted;
    double pressed_at = 0, ignore_until = -1e18;

    PowerKey() {
        if (auto node = power_key_node()) {
            fd = ::open(node->c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        }
    }

    explicit PowerKey(int adopted) : fd(adopted) {}

    // Nothing timed is in flight: no press being measured, no action waiting (the runner may sleep longer).
    bool quiet() const { return !armed && !wanted; }

    PowerKey(const PowerKey&) = delete;
    PowerKey& operator=(const PowerKey&) = delete;

    ~PowerKey() { close(); }

    void feed(int value, double now) {
        if (value == 1) {
            armed = now >= ignore_until;
            pressed_at = now;
        } else if (value == 0) {
            if (armed) {
                wanted = now - pressed_at < HOLD_LIMIT ? "sleep" : "poweroff";
            }
            armed = false;
        }
    }

    void tick(double now) {
        if (armed && now - pressed_at >= HOLD_LIMIT) {
            wanted = "poweroff";
            armed = false;
        }
    }

    std::optional<std::string> take(bool ready) {
        if (!ready) {
            return std::nullopt;
        }
        auto press = wanted;
        wanted.reset();
        return press;
    }

    std::string read() {
        auto data = read_some(fd, EVENT_SIZE * 32);
        return data ? *data : std::string();
    }

    std::optional<std::string> poll(bool ready = true) {
        if (fd >= 0) {
            double t = now();
            while (true) {
                auto payload = read();
                if (payload.empty()) {
                    break;
                }
                for (auto& e : events(payload)) {
                    if (e.type == 1 && e.code == 116) {
                        feed(e.value, t);
                    } else if (e.type == 0 && e.code == 3) {
                        armed = false;
                    }
                }
            }
            tick(t);
        }
        return take(ready);
    }

    void after_sleep() {
        if (fd >= 0) {
            while (!read().empty()) {}
        }
        armed = false;
        wanted.reset();
        ignore_until = now() + WAKE_QUIET;
    }

    void close() {
        if (fd >= 0) {
            ::close(fd);
            fd = -1;
        }
    }
};

// lid_sleep.LidSleep: a closed lid seen twice 50 ms apart, once per close.
class LidSleep {
public:
    fs::path preferences;
    std::unique_ptr<Hardware> hardware;
    double polled = -1e18;
    std::optional<bool> candidate;
    int samples = 0;
    bool handled = false;
    std::optional<unsigned long long> generation;

    explicit LidSleep(const fs::path& data, std::unique_ptr<Hardware> hw = nullptr)
        : preferences(data / "system.ini"), hardware(hw ? std::move(hw) : std::make_unique<Hardware>(data)) {}

    bool poll(bool ready = true) {
        double t = now();
        if (t - polled < .05) {
            return false;
        }
        polled = t;
        auto closed = hardware->lid_closed();
        auto gen = hardware->lid_generation;
        if (closed && gen && generation != gen) {
            generation = gen;
            handled = false;
            candidate.reset();
            samples = 0;
        }
        if (!closed) {
            candidate.reset();
            samples = 0;
            return false;
        }
        if (candidate != closed) {
            candidate = closed;
            samples = 1;
        } else {
            samples = std::min(2, samples + 1);
        }
        if (samples < 2) {
            return false;
        }
        if (!*closed) {
            handled = false;
            return false;
        }
        if (!ready || handled) {
            return false;
        }
        auto f = read_fields(preferences);
        if (get(f, "schema") == "1" && get(f, "lid") == "0") {
            return false;
        }
        handled = true;
        return true;
    }
};

// ---- idle_watch --------------------------------------------------------------------------------------------------

// (dim seconds, game sleep seconds) from system.ini; 0 is never.
inline std::pair<int, int> idle_timers(const fs::path& data) {
    auto f = read_fields(data / "system.ini");
    auto pick = [&](const std::string& key, const std::vector<int>& table, int fallback) {
        auto raw = f.count(key) ? parse_int(f[key]) : std::optional<long long>(fallback);
        long long index = raw ? *raw : fallback;
        return 0 <= index && index < (long long)table.size() ? table[size_t(index)] : table[size_t(fallback)];
    };
    return {pick("dim", {0, 30, 60, 120, 300}, 2), pick("game_sleep", {0, 10, 20, 30, 60}, 0) * 60};
}

// idle_watch.IdleWatch: the time of the last real input on every device, read without grabbing.
class IdleWatch {
public:
    double last;
    std::map<int, std::map<int, std::pair<double, double>>> devices; // fd -> abs code -> (centre, quarter)

    explicit IdleWatch(const fs::path& directory = "/dev/input", bool scan = true) : last(now()) {
        if (!scan) {
            return;
        }
        for (auto& path : event_nodes(directory)) {
            int fd = ::open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
            if (fd < 0) {
                continue;
            }
            std::map<int, std::pair<double, double>> sticks;
            for (int code = 0; code < 6; code++) {
                int32_t info[6] = {};
                if (!ioctl_bytes(fd, eviocgabs(code), info)) {
                    continue;
                }
                int low = info[1], high = info[2];
                if (high > low) {
                    sticks[code] = {(low + high) / 2.0, (high - low) / 4.0};
                }
            }
            devices[fd] = sticks;
        }
    }

    IdleWatch(const IdleWatch&) = delete;
    IdleWatch& operator=(const IdleWatch&) = delete;

    ~IdleWatch() { close(); }

    void add(int fd, std::map<int, std::pair<double, double>> sticks = {}) { devices[fd] = std::move(sticks); }

    void close() {
        for (auto& [fd, _] : devices) {
            ::close(fd);
        }
        devices.clear();
    }

    void touch() { last = now(); }

    bool counts(int fd, int kind, int code, int value) const {
        if (kind == 1) {
            return true;
        }
        if (kind != 3) {
            return false;
        }
        if (code >= 0x2f) {
            return true;
        }
        if (0x10 <= code && code <= 0x17) {
            return value != 0;
        }
        auto d = devices.find(fd);
        if (d == devices.end()) {
            return false;
        }
        auto s = d->second.find(code);
        if (s == d->second.end()) {
            return false;
        }
        return std::abs(value - s->second.first) > s->second.second;
    }

    std::vector<int> fds() const {
        std::vector<int> out;
        for (auto& [fd, _] : devices) {
            out.push_back(fd);
        }
        return out;
    }

    double idle() {
        for (int fd : readable(fds())) {
            auto data = read_some(fd, EVENT_SIZE * 64);
            if (!data) {
                if (errno == EAGAIN || errno == EWOULDBLOCK) {
                    continue;
                }
                devices.erase(fd);
                ::close(fd);
                continue;
            }
            for (auto& e : events(*data)) {
                if (counts(fd, e.type, e.code, e.value)) {
                    last = now();
                }
            }
        }
        return now() - last;
    }
};

// idle_watch.PanelDim: every backlight to a share of its level over a short slide; put back exactly at once.
class PanelDim {
public:
    fs::path root;
    std::vector<std::pair<fs::path, long long>> levels;

    explicit PanelDim(const fs::path& sysfs = "/sys") : root(sysfs / "class/backlight") {}

    ~PanelDim() { stop_fade(); }

    bool dimmed() const { return !levels.empty(); }

    void dim(int percent = 25, double fade = 2.0) {
        if (!levels.empty()) {
            return;
        }
        std::vector<std::tuple<fs::path, long long, long long>> ramps;
        for (auto& folder : glob_sorted(root, "")) {
            auto node = folder / "brightness";
            auto text = read_text(node);
            if (!text) {
                continue;
            }
            auto value = parse_int(*text);
            if (!value || *value <= 1) {
                continue;
            }
            long long target = std::max(1LL, *value * percent / 100);
            if (fade <= 0) {
                if (!write_level(node, target)) {
                    continue;
                }
            } else {
                ramps.emplace_back(node, *value, target);
            }
            levels.emplace_back(node, *value);
        }
        if (!ramps.empty()) {
            stop_fade();
            {
                std::lock_guard<std::mutex> g(mutex);
                stopping = false;
            }
            fader = std::thread([this, ramps, fade] {
                block_runner_signals();
                slide(ramps, fade);
            });
        }
    }

    void restore() {
        stop_fade();
        for (auto& [node, value] : levels) {
            write_level(node, value);
        }
        levels.clear();
    }

private:
    std::thread fader;
    std::mutex mutex;
    std::condition_variable wake;
    bool stopping = false;

    static bool write_level(const fs::path& node, long long level) {
        int fd = ::open(node.c_str(), O_WRONLY | O_TRUNC | O_CLOEXEC);
        if (fd < 0) {
            return false;
        }
        auto text = std::to_string(level);
        bool ok = ::write(fd, text.data(), text.size()) >= 0;
        ::close(fd);
        return ok;
    }

    void stop_fade() {
        {
            std::lock_guard<std::mutex> g(mutex);
            stopping = true;
        }
        wake.notify_all();
        if (fader.joinable()) {
            fader.join();
        }
    }

    void slide(std::vector<std::tuple<fs::path, long long, long long>> ramps, double fade) {
        const double step = 0.025;
        int steps = std::max(1, int(std::nearbyint(fade / step)));
        std::map<std::string, long long> last_written;
        for (int i = 1; i <= steps; i++) {
            {
                std::unique_lock<std::mutex> lock(mutex);
                if (wake.wait_for(lock, std::chrono::duration<double>(i > 1 ? step : 0), [this] { return stopping; })) {
                    return;
                }
            }
            double t = double(i) / steps;
            t = t * t * (3 - 2 * t);
            for (auto& [node, start, target] : ramps) {
                long long level =
                    i == steps ? target : (long long)std::nearbyint(start * std::pow(double(target) / start, t));
                auto it = last_written.find(node.string());
                if (it != last_written.end() && it->second == level) {
                    continue;
                }
                if (!write_level(node, level)) {
                    continue;
                }
                last_written[node.string()] = level;
            }
        }
    }
};

// ---- shared_audio ------------------------------------------------------------------------------------------------

constexpr long MIXER_KEY = 1380402259;

// Pid inside the shared mixer's critical section; 0 when free; nullopt with no shared mixer (or not Linux).
inline std::optional<long> mixer_holder_key(long key) {
#ifdef __linux__
    int semid = ::semget(key_t(key + long(::getuid())), 0, 0);
    if (semid < 0) {
        return std::nullopt;
    }
    int value = ::semctl(semid, 0, GETVAL, 0), pid = ::semctl(semid, 0, GETPID, 0);
    if (value < 0 || pid < 0) {
        return std::nullopt;
    }
    return value > 0 ? long(pid) : 0L;
#else
    (void)key;
    return std::nullopt;
#endif
}

inline std::optional<long> mixer_holder() {
    std::vector<std::optional<long>> found = {mixer_holder_key(MIXER_KEY), mixer_holder_key(MIXER_KEY + 1)};
    for (auto& pid : found) {
        if (pid && *pid) {
            return pid;
        }
    }
    for (auto& pid : found) {
        if (pid && *pid == 0) {
            return 0L;
        }
    }
    return std::nullopt;
}

inline bool threads_stopped(long pid) {
    std::error_code ec;
    fs::directory_iterator it(fs::path("/proc") / std::to_string(pid) / "task", ec);
    if (ec) {
        return true;
    }
    for (auto& task : it) {
        auto stat = read_file(task.path() / "stat");
        if (!stat) {
            continue;
        }
        auto close = stat->rfind(')');
        if (close == std::string::npos || close + 2 >= stat->size()) {
            continue;
        }
        char state = (*stat)[close + 2];
        if (state != 'T' && state != 't' && state != 'Z' && state != 'X') {
            return false;
        }
    }
    return true;
}

// shared_audio.stop_outside_mixer: SIGSTOP, but never while the process holds the shared mixer's semaphore.
inline bool stop_outside_mixer(Proc& process, const std::function<std::optional<long>()>& holder = mixer_holder,
                               const std::function<bool(long)>& settled = threads_stopped, int retries = 50,
                               double delay = .002) {
    for (int attempt = 0; attempt <= retries; attempt++) {
        process.send_signal(SIGSTOP);
        double deadline = rgds::run::monotonic() + .1;
        while (!settled(process.pid()) && rgds::run::monotonic() < deadline) {
            sleep_seconds(.001);
        }
        if (holder() != std::optional<long>(process.pid())) {
            return true;
        }
        if (attempt == retries) {
            return false;
        }
        process.send_signal(SIGCONT);
        sleep_seconds(delay);
    }
    return false;
}

// ---- sleep_sounds.effects_volume ---------------------------------------------------------------------------------

inline fs::path look_root(const fs::path& data) {
    try {
        return player_root(data);
    } catch (const ProfileError&) {
        return device_root(data);
    }
}

inline int effects_volume(const fs::path& data) {
    auto fields = read_fields(look_root(data) / "preferences.ini");
    for (auto& [k, v] : read_fields(look_root(data) / "ui.ini")) {
        fields[k] = v;
    }
    if (get(fields, "menu_sounds") != "1") {
        return 0;
    }
    auto raw = get(fields, "sound_volume", "55");
    auto value = parse_int(raw);
    if (!value) {
        return 55;
    }
    auto s = strip(raw);
    if (!s.empty() && s[0] == '+') {
        s = s.substr(1);
    }
    return is_digits(s) && 0 <= *value && *value <= 100 ? int(*value) : 55;
}

} // namespace rgds::run::sup
