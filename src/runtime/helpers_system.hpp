#pragma once
// rgds-run system <command> [value] --data DATA [--menu-wake] [--menu-close] [--power N] [--lid N]
//
// runtime/system_controls.py in rgds-run (docs/ARCHITECTURE.md#game-runner): the launcher starts it for every volume
// and brightness step at Home, the status at boot, a power mode and lid sleep; the game supervisor for the suspend in a
// game. The same output (key=value lines), files (the recovery journal, logs/lid-sleep.ini, logs/sleep-timing.ini,
// logs/sleep-journal.jsonl), commands and exit codes (2: a cancelled sleep; 1: "System control: ..." on stderr). Every
// persistent hardware change is journalled before it is written, so the session guardian can put stock back.
//
// Test seams (never set on a handheld; each stands for a patch the Python tests make): RGDS_SYSTEM_SYSFS (Hardware's
// sysfs argument), RGDS_SYSTEM_SUSPEND_HELPER (Hardware.suspend_helper), RGDS_SYSTEM_FAKE_VOLUME (audio.Volume),
// RGDS_SYSTEM_FAKE_CUES (sleep_sounds.play), RGDS_SYSTEM_NO_GRACE (Hardware.wait_closed), RGDS_SYSTEM_RUNTIME
// (suspend_linux's runtime folder), RGDS_HELPERS_LINUX (sys.platform).
#include "common.hpp"
#include "helpers_screenshots.hpp"
#include "supervisor.hpp"

#include <array>
#include <csignal>
#include <set>

namespace rgds::run::helpers::system {

using sup::glob_sorted;

// ---- Python's spellings ------------------------------------------------------------------------------------------

// round(x, n) / round(x): Python rounds half to even on the exact binary value; printf does the same.
inline double py_round(double x, int digits) {
    char buffer[64];
    std::snprintf(buffer, sizeof buffer, "%.*f", digits, x);
    return std::strtod(buffer, nullptr);
}

inline long long py_round(double x) {
    return (long long)std::nearbyint(x);
}

inline std::string py_repr(const std::string& s) {
    bool single = s.find('\'') != std::string::npos && s.find('"') == std::string::npos;
    char q = single ? '"' : '\'';
    std::string out(1, q);
    for (char c : s) {
        if (c == '\\' || c == q) {
            out += '\\';
        }
        out += c;
    }
    return out + q;
}

inline std::string py_list(const std::vector<std::string>& items) {
    std::string out = "[";
    for (size_t i = 0; i < items.size(); i++) {
        out += (i ? ", " : "") + py_repr(items[i]);
    }
    return out + "]";
}

inline std::string signal_name(int sig) {
    static const char* names[] = {"",        "SIGHUP",  "SIGINT",    "SIGQUIT", "SIGILL",  "SIGTRAP", "SIGABRT",
                                  "SIGBUS",  "SIGFPE",  "SIGKILL",   "SIGUSR1", "SIGSEGV", "SIGUSR2", "SIGPIPE",
                                  "SIGALRM", "SIGTERM", "SIGSTKFLT", "SIGCHLD", "SIGCONT", "SIGSTOP", "SIGTSTP"};
    return sig > 0 && sig < int(sizeof names / sizeof *names) ? names[sig] : "SIG" + std::to_string(sig);
}

// subprocess.CalledProcessError, as str() gives it.
struct CalledProcessError : std::runtime_error {
    using std::runtime_error::runtime_error;

    static CalledProcessError of(const std::vector<std::string>& command, int code) {
        if (code < 0) {
            return CalledProcessError("Command '" + py_list(command) + "' died with <Signals." + signal_name(-code) +
                                      ": " + std::to_string(-code) + ">.");
        }
        return CalledProcessError("Command '" + py_list(command) + "' returned non-zero exit status " +
                                  std::to_string(code) + ".");
    }
};

// shutil.which(name, path=...)
inline std::optional<std::string> which(const std::string& name, const std::string& path) {
    for (auto& dir : split(path, ':')) {
        auto candidate = (dir.empty() ? std::string(".") : dir) + "/" + name;
        if (is_file(candidate) && ::access(candidate.c_str(), X_OK) == 0) {
            return candidate;
        }
    }
    return std::nullopt;
}

// power.clean_environment: the OS helpers run without our preloads or RG DS Core's variables.
inline Env power_clean_environment() {
    auto env = current_environment();
    if (env_get(env, "RGDS_SHARED_AUDIO") == "1") {
        env.erase("ALSA_CONFIG_PATH");
    }
    for (auto it = env.begin(); it != env.end();) {
        static const std::vector<std::string> drop = {"LD_PRELOAD",
                                                      "LD_LIBRARY_PATH",
                                                      "SDL_VIDEODRIVER",
                                                      "SDL_TOUCH_MOUSE_EVENTS",
                                                      "SDL_MOUSE_TOUCH_EVENTS",
                                                      "SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS"};
        if (starts_with(it->first, "RGDS_") || std::find(drop.begin(), drop.end(), it->first) != drop.end()) {
            it = env.erase(it);
        } else {
            ++it;
        }
    }
    env["PATH"] = "/usr/sbin:/usr/bin:/sbin:/bin";
    return env;
}

// subprocess.run(command, env=clean_environment(), cwd="/", stdin=DEVNULL, check=True)
inline void run_checked(const std::vector<std::string>& command) {
    auto env = power_clean_environment();
    SpawnOptions options;
    options.cwd = "/";
    options.env = &env;
    options.preexec = [] {
        int null = ::open("/dev/null", O_RDONLY);
        if (null >= 0) {
            ::dup2(null, 0);
            if (null > 0) {
                ::close(null);
            }
        }
    };
    auto child = Child::spawn(command, options);
    int code = child.wait().value_or(0);
    if (code != 0) {
        throw CalledProcessError::of(command, code);
    }
}

// uuid.uuid4().hex
inline std::string uuid4_hex() {
    unsigned char bytes[16] = {};
    auto random = read_head("/dev/urandom", 16);
    if (random && random->size() == 16) {
        std::memcpy(bytes, random->data(), 16);
    } else {
        for (auto& b : bytes) {
            b = static_cast<unsigned char>(std::rand());
        }
    }
    bytes[6] = (bytes[6] & 0x0f) | 0x40;
    bytes[8] = (bytes[8] & 0x3f) | 0x80;
    char out[33];
    for (int i = 0; i < 16; i++) {
        std::snprintf(out + 2 * i, 3, "%02x", bytes[i]);
    }
    return out;
}

inline fs::path runtime_folder() {
    return getenv_opt("RGDS_SYSTEM_RUNTIME").value_or("/run/rgds");
}

inline const fs::path RGDS_OS_POWER = "/usr/libexec/rgds/power";
inline const fs::path SLEEP_HOOK = "/usr/lib/systemd/system-sleep/90-rgds-resume";

// system_controls.suspend_linux: wait for this request's post-resume acknowledgement, not just the helper's exit.
inline void suspend_linux(const std::vector<std::string>& command, const fs::path& runtime = runtime_folder()) {
    if (!is_dir(runtime)) {
        throw LaunchError("OS sleep acknowledgement is unavailable");
    }
    auto request = runtime / "suspend-request", state = runtime / "suspend-state";
    auto token = uuid4_hex();
    write_then_replace(runtime / "suspend-request.pending", request, token + "\n");

    struct Clear {
        fs::path request;
        std::string token;

        ~Clear() {
            auto text = read_text(request);
            if (text && strip(*text) == token) {
                unlink_quiet(request);
            }
        }
    } clear{request, token};

    run_checked(command);
    double deadline = monotonic() + 15;
    bool started = false;
    while (true) {
        auto fields = read_fields(state);
        if (get(fields, "token") == token) {
            if (get(fields, "phase") == "post") {
                return;
            }
            if (get(fields, "phase") == "pre") {
                started = true;
            }
        }
        if (!started && monotonic() >= deadline) {
            throw LaunchError("The OS did not acknowledge suspend; check its sleep log");
        }
        // Monotonic time stops while suspended: once pre is seen, the owner's sleep is not bounded.
        sleep_seconds(.1);
    }
}

// linux_platform.system_command("suspend")
inline std::vector<std::string> suspend_command() {
    if (rgds_os()) {
        return {RGDS_OS_POWER.string(), "suspend"};
    }
    auto binary = which("systemctl", "/usr/bin:/bin");
    if (!binary) {
        throw LaunchError("Standalone systemd control is unavailable");
    }
    return {*binary, "suspend"};
}

// ---- sleep diagnostics: sleep_snapshot and journal_sleep ---------------------------------------------------------

inline const std::vector<std::string>& WAKE_IRQS() {
    static const std::vector<std::string> irqs = {"rk805_pwrkey_fall", "rk805_pwrkey_rise", "hall switch", "RTC alarm",
                                                  "rk817_plug_in",     "rk817_plug_out",    "rk817",       "gt9xx",
                                                  "rockchip_usb2phy"};
    return irqs;
}

inline bool wake_irq(const std::string& name) {
    return std::find(WAKE_IRQS().begin(), WAKE_IRQS().end(), name) != WAKE_IRQS().end();
}

// A JSON object with its keys sorted (json.dumps(sort_keys=True)), recursively.
inline Json sorted_json(const Json& j) {
    if (j.is_array()) {
        Json::Array a;
        for (auto& v : j.array()) {
            a.push_back(sorted_json(v));
        }
        return a;
    }
    if (!j.is_object()) {
        return j;
    }
    auto items = j.object();
    std::stable_sort(items.begin(), items.end(), [](auto& a, auto& b) { return a.first < b.first; });
    Json::Object out;
    for (auto& [k, v] : items) {
        out.emplace_back(k, sorted_json(v));
    }
    return out;
}

// Battery, suspend counters and wake-capable IRQ counts around a sleep. CLOCK_BOOTTIME counts suspended time and
// CLOCK_MONOTONIC does not, so their deltas give the real time in deep sleep.
inline Json sleep_snapshot(const fs::path& sysfs, const fs::path& proc = "/proc") {
    auto read = [](const fs::path& p) -> std::optional<std::string> {
        auto t = read_text(p);
        if (!t) {
            return std::nullopt;
        }
        return strip(*t);
    };
    Json snapshot;
    snapshot["time"] = py_round(wall_time(), 1);
    snapshot["monotonic"] = py_round(monotonic(), 3);
#ifdef CLOCK_BOOTTIME
    struct timespec ts{};
    if (::clock_gettime(CLOCK_BOOTTIME, &ts) == 0) {
        snapshot["boottime"] = py_round(double(ts.tv_sec) + ts.tv_nsec / 1e9, 3);
    }
#endif
    for (auto supply : {"battery", "cw2015-battery"}) {
        for (auto field : {"capacity", "voltage_now", "charge_now", "current_now", "status"}) {
            if (auto v = read(sysfs / "class/power_supply" / supply / field)) {
                snapshot[std::string(supply) + "." + field] = *v;
            }
        }
    }
    for (auto field : {"success", "fail"}) {
        if (auto v = read(sysfs / "power/suspend_stats" / field)) {
            snapshot[std::string("suspend_") + field] = *v;
        }
    }
    Json irqs = Json::Object{};
    if (auto text = read_text(proc / "interrupts")) {
        auto lines = split_lines(*text);
        auto words = [](const std::string& s) {
            std::istringstream in(s);
            std::vector<std::string> out;
            std::string w;
            while (in >> w) {
                out.push_back(w);
            }
            return out;
        };
        size_t cpus = lines.empty() ? 0 : words(lines[0]).size();
        for (size_t i = 1; i < lines.size(); i++) {
            auto parts = words(lines[i]);
            if (parts.size() < cpus + 2 || !ends_with(parts[0], ":")) {
                continue;
            }
            auto pair = parts[parts.size() - 2] + " " + parts.back();
            auto name = wake_irq(pair) ? pair : parts.back();
            if (!wake_irq(name)) {
                continue;
            }
            long long sum = 0;
            for (size_t k = 1; k < 1 + cpus; k++) {
                if (is_digits(parts[k])) {
                    sum += std::strtoll(parts[k].c_str(), nullptr, 10);
                }
            }
            auto existing = irqs.find(name);
            irqs[name] = (existing ? existing->integer() : 0) + sum;
        }
    }
    snapshot["irqs"] = irqs;
    return snapshot;
}

// One sleep record appended to logs/sleep-journal.jsonl; the newest 300 kept. Never stops a sleep.
inline void journal_sleep(const fs::path& data, const Json& before, const Json& after, bool lid,
                          std::optional<bool> lid_closed_after) {
    try {
        Json entry;
        entry["before"] = before;
        entry["after"] = after;
        entry["lid"] = lid;
        entry["lid_closed_after"] = lid_closed_after ? Json(*lid_closed_after) : Json();
        if (before.find("boottime") && after.find("boottime")) {
            entry["asleep_seconds"] =
                py_round((after.find("boottime")->number() - before.find("boottime")->number()) -
                             (after.find("monotonic")->number() - before.find("monotonic")->number()),
                         1);
        }
        Json::Array woke;
        std::vector<std::string> names;
        if (auto a = after.find("irqs"); a && a->is_object()) {
            for (auto& [name, count] : a->object()) {
                auto b = before.find("irqs");
                auto earlier = b ? b->find(name) : nullptr;
                if (count.integer() > (earlier ? earlier->integer() : count.integer())) {
                    names.push_back(name);
                }
            }
        }
        std::sort(names.begin(), names.end());
        for (auto& n : names) {
            woke.emplace_back(n);
        }
        entry["woke_by"] = woke;
        auto path = data / "logs/sleep-journal.jsonl";
        make_dirs(path.parent_path());
        std::vector<std::string> lines;
        if (auto text = read_text(path)) {
            auto all = split_lines(*text);
            size_t from = all.size() > 299 ? all.size() - 299 : 0;
            lines.assign(all.begin() + long(from), all.end());
        }
        lines.push_back(json_dumps(sorted_json(entry)));
        write_then_replace(fs::path(path.string() + ".pending"), path, join(lines, "\n") + "\n");
    } catch (const std::exception&) {
        // Diagnostics must never prevent sleep or recovery.
    }
}

// ---- system_controls.battery_status ------------------------------------------------------------------------------

inline OrderedFields battery_status(const fs::path& sysfs) {
    long long battery_level = -1;
    int charging = 0, external = 0;
    std::optional<fs::path> battery;
    std::vector<bool> online;
    for (auto& folder : glob_sorted(sysfs / "class/power_supply", "")) {
        auto kind = read_text(folder / "type");
        if (!kind) {
            continue;
        }
        auto k = strip(*kind);
        if (k == "Battery" && !battery) {
            battery = folder;
        } else if (k == "Mains" || k == "Wireless" || starts_with(k, "USB")) {
            auto value = read_text(folder / "online");
            if (!value) {
                continue;
            }
            auto v = strip(*value);
            if (v == "0" || v == "1") {
                online.push_back(v == "1");
            }
        }
    }
    if (battery) {
        auto status_text = read_text(*battery / "status");
        std::string status = status_text ? strip(*status_text) : "Unknown";
        bool plugged = !online.empty() ? std::any_of(online.begin(), online.end(), [](bool b) { return b; })
                                       : (status == "Charging" || status == "Full");
        charging = status == "Charging" && plugged;
        external = plugged;
        auto capacity_text = read_text(*battery / "capacity");
        auto capacity = capacity_text ? parse_int(*capacity_text) : std::nullopt;
        if (capacity) {
            if (*capacity >= 0 && *capacity <= 100) {
                battery_level = *capacity;
            }
        } else {
            // Some power-supply drivers give counters rather than a capacity.
            for (auto name : {"charge", "energy"}) {
                auto now_text = read_text(*battery / (std::string(name) + "_now"));
                auto full_text = read_text(*battery / (std::string(name) + "_full"));
                auto now = now_text ? parse_int(*now_text) : std::nullopt;
                auto full = full_text ? parse_int(*full_text) : std::nullopt;
                if (now && full && *full > 0 && 0 <= *now && *now <= *full) {
                    battery_level = py_round(double(*now) * 100 / double(*full));
                    break;
                }
            }
        }
    }
    return {{"battery", std::to_string(battery_level)},
            {"charging", std::to_string(charging)},
            {"external_power", std::to_string(external)}};
}

// ---- the power modes ---------------------------------------------------------------------------------------------

struct PowerMode {
    long long cpu_floor, cpu_ceiling, gpu_floor, gpu_ceiling;
    bool fixed;
    std::optional<std::pair<long long, long long>> trips;
};

inline const std::map<int, PowerMode>& POWER_MODES() {
    static const std::map<int, PowerMode> modes = {
        {1, {408000, 1416000, 300000000, 600000000, false, std::nullopt}},
        {2, {1104000, 1608000, 400000000, 800000000, false, std::nullopt}},
        {3, {1992000, 1992000, 800000000, 800000000, true, std::make_pair(80000LL, 85000LL)}},
    };
    return modes;
}

constexpr int BALANCED = 2;

// Balanced while an upscaled DS game runs (launch_impl.hpp PowerBoost writes the marker): GPU held at its top clock,
// CPU free to reach its top one. Mario Kart DS 2x, DS Classic, on the Plus (docs/PERFORMANCE.md#balanced-game-boost):
// simple_ondemand kept the Mali at 400 MHz, so the compose waited on the 3D image; trips stay Balanced's.
inline const PowerMode& BALANCED_BOOST() {
    static const PowerMode mode = {1104000, 1992000, 800000000, 800000000, false, std::nullopt};
    return mode;
}

inline fs::path power_boost_marker(const fs::path& data) {
    return data / "session/power-boost";
}

inline long long clock_step(const std::vector<long long>& frequencies, long long wanted) {
    long long best = 0;
    bool found = false;
    for (auto f : frequencies) {
        if (f <= wanted && (!found || f > best)) {
            best = f;
            found = true;
        }
    }
    return found ? best : frequencies.front();
}

// ---- audio.Volume and sleep_sounds.play, with their test stand-ins ------------------------------------------------

inline std::optional<fs::path> fake_volume() {
    auto v = getenv_opt("RGDS_SYSTEM_FAKE_VOLUME");
    return v && !v->empty() ? std::optional<fs::path>(*v) : std::nullopt;
}

inline void append_line(const fs::path& path, const std::string& line) {
    std::ofstream out(path, std::ios::app);
    out << line << "\n";
}

inline int volume_apply(const fs::path& data, std::optional<int> percent) {
    if (auto fake = fake_volume()) {
        append_line(*fake, "apply " + (percent ? std::to_string(*percent) : std::string("None")));
        return 50;
    }
    return sup::Volume(data).apply(percent);
}

// audio.Volume.status: queried even when saved, so an absent codec is reported as unavailable.
inline int volume_status(const fs::path& data) {
    if (fake_volume()) {
        return 50;
    }
    sup::Volume volume(data);
    int percent = volume.mixer->query();
    if (auto saved = volume.saved()) {
        return *saved;
    }
    return percent ? volume.initial() : 0;
}

inline bool play(const fs::path& data, const std::string& cue) {
    if (auto fake = getenv_opt("RGDS_SYSTEM_FAKE_CUES"); fake && !fake->empty()) {
        append_line(*fake, cue);
        return true;
    }
    return screenshots::play_cue(data, screenshots::own_app() / "assets/sounds", cue);
}

// ---- system_controls.Hardware --------------------------------------------------------------------------------------

class Hardware : public sup::Hardware {
public:
    std::string sleep_mode = "deep";

    explicit Hardware(fs::path data_, fs::path sysfs_ = getenv_opt("RGDS_SYSTEM_SYSFS").value_or("/sys"))
        : sup::Hardware(std::move(data_), std::move(sysfs_)) {}

    // ---- @serialized: one writer at a time across processes, re-entrant inside this one ----
    class Transaction {
        Hardware& h;
        bool outer = false;

    public:
        explicit Transaction(Hardware& hardware) : h(hardware) {
            if (h.depth++) {
                return;
            }
            outer = true;
            try {
                make_dirs(h.journal.parent_path());
                auto lock = sup::with_suffix(h.journal, ".lock");
                h.lock_fd = ::open(lock.c_str(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
                if (h.lock_fd < 0) {
                    throw_errno(lock.string());
                }
                double deadline = monotonic() + 2;
                while (::flock(h.lock_fd, LOCK_EX | LOCK_NB) != 0) {
                    if (monotonic() >= deadline) {
                        throw LaunchError("Hardware change is still in progress; try again shortly.");
                    }
                    sleep_seconds(.02);
                }
            } catch (...) {
                release();
                throw;
            }
        }

        void release() {
            if (h.lock_fd >= 0) {
                ::flock(h.lock_fd, LOCK_UN);
                ::close(h.lock_fd);
                h.lock_fd = -1;
            }
            h.depth = 0;
            outer = false;
        }

        ~Transaction() {
            if (outer) {
                release();
            } else if (h.depth > 0) {
                h.depth--;
            }
        }
    };

    // Hardware.suspend_helper
    static std::optional<std::string> suspend_helper() {
        if (auto forced = getenv_opt("RGDS_SYSTEM_SUSPEND_HELPER")) {
            if (forced->empty()) {
                return std::nullopt;
            }
            return forced;
        }
        if (rgds_os()) {
            return ::access(RGDS_OS_POWER.c_str(), X_OK) == 0 ? std::optional<std::string>(RGDS_OS_POWER.string())
                                                              : std::nullopt;
        }
        if (independent()) {
            return which("systemctl", "/usr/bin:/bin");
        }
        // pm-utils runs the installed vendor hooks around a kernel suspend; a raw /sys/power/state write skips them
        return which("pm-suspend", "/usr/sbin:/usr/bin:/sbin:/bin");
    }

    bool real_sysfs() const { return path_text(sysfs) == "/sys"; }

    std::vector<std::pair<fs::path, long long>> backlights() const {
        std::vector<std::pair<fs::path, long long>> result;
        for (auto& folder : glob_sorted(sysfs / "class/backlight", "")) {
            auto text = read_text(folder / "max_brightness");
            auto maximum = text ? parse_int(*text) : std::nullopt;
            if (maximum && *maximum > 0 && writable(folder / "brightness")) {
                result.emplace_back(folder / "brightness", *maximum);
            }
        }
        return result;
    }

    std::vector<std::array<fs::path, 2>> passive_trips() const {
        std::vector<std::array<fs::path, 2>> result;
        for (auto& zone : glob_sorted(sysfs / "class/thermal", "thermal_zone")) {
            auto type = read_text(zone / "type");
            if (!type || (strip(*type) != "cpu-thermal" && strip(*type) != "gpu-thermal")) {
                continue;
            }
            std::array<fs::path, 2> trips = {zone / "trip_point_0_temp", zone / "trip_point_1_temp"};
            bool passive = true;
            for (int n : {0, 1}) {
                auto t = read_text(zone / ("trip_point_" + std::to_string(n) + "_type"));
                if (!t) {
                    passive = false; // an OSError skips the zone
                    break;
                }
                if (strip(*t) != "passive") {
                    passive = false;
                }
            }
            if (passive && writable(trips[0]) && writable(trips[1])) {
                result.push_back(trips);
            }
        }
        return result;
    }

    bool sleep_supported() const {
        auto path = sysfs / "power/state";
        // RG DS OS's own suspend script acknowledges pre and post itself (no systemd, no sleep hook).
        if (independent() && !rgds_os() && real_sysfs() &&
            !(is_file(SLEEP_HOOK) && ::access(SLEEP_HOOK.c_str(), X_OK) == 0)) {
            return false;
        }
        if (!suspend_helper() || !writable(path)) {
            return false;
        }
        auto text = read_text(path);
        if (!text) {
            return false;
        }
        auto words = split_ws(strip(*text));
        return std::find(words.begin(), words.end(), "mem") != words.end();
    }

    bool lid_supported() const {
        if (independent()) {
            auto device = getenv_opt("RGDS_LID_DEV").value_or(""), wake = getenv_opt("RGDS_LID_WAKEUP").value_or("");
            return !device.empty() && !wake.empty() && starts_with(path_text(wake), path_text(sysfs) + "/") &&
                   path_exists(device) && writable(wake) && sleep_supported();
        }
        auto wake = sysfs / "devices/platform/anbernic_misc/power/wakeup";
        return sleep_supported() && sup::lid_snapshot().first.has_value() && writable(wake);
    }

    OrderedFields status() const {
        OrderedFields result = {{"brightness_supported", std::to_string(int(!backlights().empty()))}};
        bool power = false;
        for (auto& c : clocks()) {
            if (c.cpu_policy) {
                power = true;
            }
        }
        result.emplace_back("power_supported", std::to_string(int(power)));
        result.emplace_back("sleep_supported", std::to_string(int(sleep_supported())));
        result.emplace_back("lid_supported", std::to_string(int(lid_supported())));
        result.emplace_back("brightness", "60");
        result.emplace_back("battery", "-1");
        result.emplace_back("charging", "0");
        result.emplace_back("volume_supported", "0");
        result.emplace_back("volume", "0");
        auto set = [&](const std::string& key, const std::string& value) {
            for (auto& [k, v] : result) {
                if (k == key) {
                    v = value;
                    return;
                }
            }
            result.emplace_back(key, value);
        };
        set("poweroff_supported",
            std::to_string(int(real_sysfs() && which("poweroff", getenv_opt("PATH").value_or("")).has_value())));
        if (real_sysfs()) {
            try {
                set("volume", std::to_string(volume_status(data)));
                set("volume_supported", "1");
            } catch (const std::exception&) {}
        }
        std::vector<long long> levels;
        for (auto& [path, maximum] : backlights()) {
            auto text = read_text(path);
            auto value = text ? parse_int(*text) : std::nullopt;
            if (value) {
                levels.push_back(py_round(double(*value) * 100 / double(maximum)));
            }
        }
        if (!levels.empty()) {
            double sum = 0;
            for (auto l : levels) {
                sum += double(l);
            }
            set("brightness", std::to_string(std::max(5LL, std::min(100LL, py_round(sum / double(levels.size()))))));
        }
        for (auto& [k, v] : battery_status(sysfs)) {
            set(k, v);
        }
        return result;
    }

    // Hardware.change: journal first (the guardian restores it), then write; a failed write puts back what changed.
    void change(const std::vector<std::pair<fs::path, std::string>>& writes) {
        Transaction t(*this);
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
            auto name = fs::path(path_text(path)).lexically_relative(fs::path(path_text(sysfs))).string();
            auto value = read(path);
            bool seen = false;
            for (auto& [k, v] : previous) {
                if (k == name) {
                    v = value;
                    seen = true;
                }
            }
            if (!seen) {
                previous.emplace_back(name, value);
            }
        }
        auto saved_values = saved();
        for (auto& entry : previous) {
            const auto& name = entry.first;
            if (std::none_of(saved_values.begin(), saved_values.end(), [&](auto& kv) { return kv.first == name; })) {
                saved_values.emplace_back(name, original(sysfs / name, entry.second));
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

    using sup::Hardware::restore_values;
    using sup::Hardware::saved;

    void brightness(long long percent) {
        if (percent < 5 || percent > 100) {
            throw LaunchError("Brightness must be 5–100 percent");
        }
        std::vector<std::pair<fs::path, std::string>> writes;
        for (auto& [path, maximum] : backlights()) {
            writes.emplace_back(path, std::to_string(std::max(1LL, (maximum * percent + 50) / 100)));
        }
        change(writes);
    }

    void volume(std::optional<long long> percent) {
        volume_apply(data, percent ? std::optional<int>(int(*percent)) : std::nullopt);
    }

    void power(long long mode) {
        Transaction t(*this);
        if (mode == 0) {
            mode = BALANCED; // settings from when there was a Stock mode
        }
        auto found = POWER_MODES().find(int(mode));
        if (found == POWER_MODES().end()) {
            throw LaunchError("Invalid power mode");
        }
        auto clock_list = clocks();
        if (std::none_of(clock_list.begin(), clock_list.end(), [](auto& c) { return c.cpu_policy; })) {
            throw LaunchError("Power profiles unavailable");
        }
        const auto& profile = mode == BALANCED && is_file(power_boost_marker(data)) ? BALANCED_BOOST() : found->second;
        std::vector<std::pair<fs::path, std::string>> writes;
        for (auto& c : clock_list) {
            long long floor = c.cpu_policy ? profile.cpu_floor : profile.gpu_floor;
            long long ceiling = clock_step(c.frequencies, c.cpu_policy ? profile.cpu_ceiling : profile.gpu_ceiling);
            // The floor down first: a new ceiling may be under the old floor.
            writes.emplace_back(c.minimum, std::to_string(c.frequencies.front()));
            writes.emplace_back(c.maximum, std::to_string(ceiling));
            writes.emplace_back(c.minimum, std::to_string(std::min(clock_step(c.frequencies, floor), ceiling)));
            writes.emplace_back(c.governor, profile.fixed ? std::string("performance") : c.dynamic);
        }
        auto trips = passive_trips();
        if (profile.trips) {
            for (auto& pair : trips) { // from the top, so the first is never over the second
                writes.emplace_back(pair[1], std::to_string(profile.trips->second));
                writes.emplace_back(pair[0], std::to_string(profile.trips->first));
            }
        }
        change(writes);
        if (!profile.trips) {
            std::set<std::string> names;
            for (auto& pair : trips) {
                for (auto& trip : pair) {
                    names.insert(fs::path(path_text(trip)).lexically_relative(fs::path(path_text(sysfs))).string());
                }
            }
            OrderedFields restore;
            for (auto& [k, v] : saved()) {
                if (names.count(k)) {
                    restore.emplace_back(k, v);
                }
            }
            restore_values(restore);
        }
    }

    void lid(bool enabled) {
        Transaction t(*this);
        if (enabled) {
            if (!lid_supported()) {
                throw LaunchError("Lid sleep unavailable");
            }
            fs::path path = independent() ? fs::path(getenv_opt("RGDS_LID_WAKEUP").value_or(""))
                                          : sysfs / "devices/platform/anbernic_misc/power/wakeup";
            change({{path, "enabled"}});
        } else {
            OrderedFields restore;
            for (auto& [k, v] : saved()) {
                if (fs::path(k).filename() == "wakeup") {
                    restore.emplace_back(k, v);
                }
            }
            restore_values(restore);
        }
    }

    // True after the grace period, false on open, nullopt if the position is lost.
    std::optional<bool> wait_closed(double deadline) {
        if (getenv_opt("RGDS_SYSTEM_NO_GRACE").value_or("") == "1") {
            return lid_closed();
        }
        while (true) {
            auto closed = lid_closed();
            if (closed != std::optional<bool>(true)) {
                return closed;
            }
            double remaining = deadline - monotonic();
            if (remaining <= 0) {
                return true;
            }
            sleep_seconds(std::min(.02, remaining));
        }
    }

    void record(const std::string& state, const OrderedFields& extra = {}) {
        std::cout << "Lid sleep: " << state << std::endl;
        try {
            OrderedFields f = {{"state", state}, {"time", python_float(wall_time())}};
            f.insert(f.end(), extra.begin(), extra.end());
            write_fields(data / "logs/lid-sleep.ini", f, false);
        } catch (const OsError&) {
            // Diagnostics must never prevent a suspend or recovery.
        }
    }

    bool sleep_lid(bool wake_sound, bool close_sound) {
        Transaction t(*this);
        // Recheck after queued controls finish: opening the lid cancels a pending request. Enable and journal the wake
        // source before the stock hooks run.
        if (lid_closed() != std::optional<bool>(true)) {
            return false;
        }
        try {
            lid(true);
            if (lid_closed() != std::optional<bool>(true)) {
                record("cancelled-lid-open");
                return false;
            }
            record("helper-requested");
            if (!system_sleep(true, wake_sound, close_sound)) {
                record("cancelled-lid-open");
                return false;
            }
            record("helper-returned", {{"mode", sleep_mode}});
            return true;
        } catch (const std::exception& error) {
            record("failed", {{"error", error.what()}});
            throw;
        }
    }

    // Hardware.sleep (named apart from sup::Hardware::sleep, the supervisor's way of starting this command)
    bool system_sleep(bool lid_sleep, bool wake_sound, bool close_sound) {
        Transaction t(*this);
        if (!sleep_supported()) {
            throw LaunchError(independent() ? "System sleep helper unavailable"
                                            : "Stock system sleep helper unavailable");
        }
        std::vector<std::string> command =
            independent() ? suspend_command() : std::vector<std::string>{*suspend_helper()};
        auto sync_volume = [&] {
            try {
                volume_apply(data, std::nullopt);
            } catch (const std::exception& error) {
                // An unavailable codec must not prevent sleep or hide a failed suspend helper.
                std::cerr << "Sleep volume restore: " << error.what() << std::endl;
            }
        };
        OrderedFields timings;
        auto mark = [&](const std::string& phase) {
            timings.emplace_back(phase, python_float(wall_time()));
            try {
                write_fields(data / "logs/sleep-timing.ini", timings, false);
            } catch (const OsError&) {}
        };
        sleep_mode = "cancelled";
        // A brief close is a screen-off pause. Do not carry brightness 0 into a kernel suspend: pwm-backlight would
        // restore that zero on resume, keeping the panels dark until userspace and Wi-Fi are back.
        OrderedFields panels;
        if (lid_sleep) {
            for (auto& [path, _] : backlights()) {
                panels.emplace_back(fs::path(path_text(path)).lexically_relative(fs::path(path_text(sysfs))).string(),
                                    read(path));
            }
        }
        // The menu dimmed the panels itself before starting this (system_controls.hpp) and says what to put back.
        auto pre_dimmed = getenv_opt("RGDS_SLEEP_BRIGHTNESS").value_or("");
        if (lid_sleep && !pre_dimmed.empty()) {
            panels.clear();
            for (auto& item : split(pre_dimmed, ';')) {
                auto at = item.find('=');
                auto node = item.substr(0, at), value = at == std::string::npos ? "" : item.substr(at + 1);
                if (starts_with(node, path_text(sysfs) + "/") && is_digits(value)) {
                    panels.emplace_back(fs::path(node).lexically_relative(fs::path(path_text(sysfs))).string(), value);
                }
            }
        }
        double started = monotonic();
        mark("requested");
        bool lost = false;
        try {
            if (!panels.empty() && pre_dimmed.empty()) {
                std::vector<std::pair<fs::path, std::string>> dark;
                for (auto& [name, _] : panels) {
                    dark.emplace_back(sysfs / name, "0");
                }
                change(dark);
            }
            mark("screen_off");
            sync_volume();
            if (close_sound) {
                play(data, "lid-close");
            }
            mark("close_cue_finished");
            std::optional<bool> held = lid_sleep ? wait_closed(started + 5) : std::optional<bool>(true);
            if (!held) {
                lost = true;
            } else if (*held) {
                // The normal brightness back to the driver before deep sleep, so it lights the panels as it resumes.
                if (!panels.empty()) {
                    restore_values(panels);
                }
                mark("deep_sleep_requested");
                sleep_mode = "deep";
                auto before = sleep_snapshot(sysfs);
                auto after_sleep = [&] {
                    mark("deep_helper_returned");
                    auto after = sleep_snapshot(sysfs);
                    journal_sleep(data, before, after, lid_sleep, lid_sleep ? lid_closed() : std::nullopt);
                    sync_volume();
                };
                // Every vendor hook kept; never a raw kernel fallback.
                try {
                    if (independent()) {
                        suspend_linux(command);
                    } else {
                        run_checked(command);
                    }
                } catch (...) {
                    after_sleep();
                    throw;
                }
                after_sleep();
            } else {
                sleep_mode = "quick";
                mark("quick_open");
            }
        } catch (...) {
            if (!panels.empty()) {
                restore_values(panels);
            }
            mark("screen_restored");
            throw;
        }
        if (!panels.empty()) {
            restore_values(panels);
        }
        mark("screen_restored");
        if (lost) {
            return false;
        }
        // Native menus play their cached wake cue after repainting; games keep this shared owner.
        if (wake_sound) {
            play(data, "lid-open");
        }
        return true;
    }

    void restore() {
        Transaction t(*this);
        restore_values(saved());
        unlink_missing_ok(journal);
    }

    // Hardware.session_start: what a new session applies, in one process, then the status the menu shows. A control
    // that fails leaves the others and the status, and is named <control>_failed=1.
    OrderedFields session_start(long long brightness_value, long long power_mode, bool lid_on) {
        OrderedFields failed;
        auto attempt = [&](const std::string& name, const std::function<void()>& control) {
            try {
                control();
            } catch (const std::exception& error) {
                std::cerr << "System control: " << error.what() << std::endl;
                failed.emplace_back(name + "_failed", "1");
            }
        };
        // A new session has no game running: a boost marker left by a crashed runner goes.
        attempt("power-boost", [&] { unlink_missing_ok(power_boost_marker(data)); });
        attempt("volume", [&] { volume(std::nullopt); });
        if (!backlights().empty()) {
            attempt("brightness", [&] { brightness(brightness_value); });
        }
        if (power_mode > 0) {
            attempt("power", [&] { power(power_mode); });
        }
        if (lid_on) {
            attempt("lid", [&] { lid(true); });
        }
        auto result = status();
        for (auto& [k, v] : failed) {
            bool seen = false;
            for (auto& [rk, rv] : result) {
                if (rk == k) {
                    rv = v;
                    seen = true;
                }
            }
            if (!seen) {
                result.emplace_back(k, v);
            }
        }
        return result;
    }

private:
    int depth = 0, lock_fd = -1;
};

// ---- the command line, as system_controls.main parses it ---------------------------------------------------------

inline int main(int argc, char** argv) {
    static const std::vector<std::string> commands = {"status", "session-start", "brightness", "volume", "power",
                                                      "lid",    "sleep",         "sleep_lid",  "restore"};
    std::string command;
    std::optional<long long> value;
    std::optional<fs::path> data;
    bool menu_wake = false, menu_close = false;
    long long power_mode = 0, lid_value = 0;
    for (int i = 2; i < argc; i++) {
        std::string arg = argv[i];
        auto number = [&](const std::string& text) {
            auto n = parse_int(text);
            if (!n) {
                throw Fallback("not an int: " + text); // argparse says so, exit 2
            }
            return *n;
        };
        auto take = [&](const std::string& name) -> std::string {
            if (starts_with(arg, name + "=")) {
                return arg.substr(name.size() + 1);
            }
            if (i + 1 >= argc) {
                throw Fallback(name + " needs a value");
            }
            return argv[++i];
        };
        if (arg == "--data" || starts_with(arg, "--data=")) {
            data = take("--data");
        } else if (arg == "--menu-wake") {
            menu_wake = true;
        } else if (arg == "--menu-close") {
            menu_close = true;
        } else if (arg == "--power" || starts_with(arg, "--power=")) {
            power_mode = number(take("--power"));
        } else if (arg == "--lid" || starts_with(arg, "--lid=")) {
            lid_value = number(take("--lid"));
        } else if (starts_with(arg, "-") && !(arg.size() > 1 && std::isdigit(static_cast<unsigned char>(arg[1])))) {
            throw Fallback("unknown option " + arg);
        } else if (command.empty()) {
            if (std::find(commands.begin(), commands.end(), arg) == commands.end()) {
                throw Fallback("unknown command");
            }
            command = arg;
        } else if (!value) {
            value = number(arg);
        } else {
            throw Fallback("unrecognized arguments");
        }
    }
    if (command.empty() || !data) {
        throw Fallback("missing arguments"); // argparse's usage error
    }
    try {
        if (!host_linux()) {
            throw LaunchError("Hardware controls require Linux");
        }
        Hardware hardware(*data);
        if (command == "status") {
            for (auto& [k, v] : hardware.status()) {
                std::cout << k << "=" << v << "\n";
            }
        } else if (command == "session-start") {
            if (!value) {
                throw LaunchError("Control value missing");
            }
            for (auto& [k, v] : hardware.session_start(*value, power_mode, lid_value == 1)) {
                std::cout << k << "=" << v << "\n";
            }
        } else if (command == "brightness" || command == "volume" || command == "power" || command == "lid") {
            if (!value && command != "volume") {
                throw LaunchError("Control value missing");
            }
            if (command == "lid" && *value != 0 && *value != 1) {
                throw LaunchError("Invalid lid setting");
            }
            if (command == "brightness") {
                hardware.brightness(*value);
            } else if (command == "volume") {
                hardware.volume(value);
            } else if (command == "power") {
                hardware.power(*value);
            } else {
                hardware.lid(*value != 0);
            }
        } else if (command == "sleep" || command == "sleep_lid") {
            bool slept = command == "sleep" ? hardware.system_sleep(false, !menu_wake, !menu_close)
                                            : hardware.sleep_lid(!menu_wake, !menu_close);
            std::cout.flush();
            if (!slept) {
                return 2; // a cancelled close is not a successful wake cue
            }
        } else {
            hardware.restore();
        }
        std::cout.flush();
        return 0;
    } catch (const std::exception& error) {
        std::cout.flush();
        std::cerr << "System control: " << error.what() << std::endl;
        return 1;
    }
}

} // namespace rgds::run::helpers::system
