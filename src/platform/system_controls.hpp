#pragma once
#include "launcher/model.hpp"
#include "launcher/runtime_helper.hpp"
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <fcntl.h>
#include <limits>
#include <optional>
#include <signal.h>
#include <sstream>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#ifdef __linux__
#include <sys/prctl.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#endif

namespace rgds {
struct SystemStatus {
    bool brightness = false, power = false, sleep = false, lid = false, charging = false, external_power = false;
    int brightness_percent = 60, battery = -1;
    bool volume = false;
    int volume_percent = 25;
    bool poweroff = false;
    // from session-start: a saved control that did not apply
    bool brightness_failed = false, volume_failed = false, power_failed = false, lid_failed = false;
};

struct ControlUpdate {
    std::string command;
    int value;
    bool success;
};

struct BrightnessUpdate {
    int value;
    bool success;
    // More recent values may have arrived while this value was applying.
    bool settled;
};

struct VolumeUpdate {
    int value;
    bool success;
    bool settled;
};

struct SystemStatusUpdate {
    SystemStatus value;
    bool success;
};

class SystemControls {
    int lid_device = -1;
    std::vector<std::pair<fs::path, long>> dimmed_levels;
    std::thread dim_fade;
    std::atomic<bool> dim_fade_stop{false};
    std::optional<unsigned long long> lid_sequence;
    bool preview;
    fs::path app, data;
    using Clock = std::chrono::steady_clock;
    pid_t brightness_child = -1;
    int active_brightness = 60;
    bool last_brightness_ok = true;
    std::optional<int> pending_brightness;
    std::optional<BrightnessUpdate> completed_brightness;
    pid_t volume_child = -1;
    int active_volume = 25;
    bool last_volume_ok = true, prefer_volume = false;
    std::optional<int> pending_volume;
    std::optional<VolumeUpdate> completed_volume;
    pid_t control_child = -1;
    std::string active_control;
    int active_control_value = 0;
    std::vector<std::pair<std::string, int>> pending_controls;
    std::optional<ControlUpdate> completed_control;
    Clock::time_point next_control = Clock::time_point::min();
    pid_t status_child = -1;
    int status_pipe = -1;
    bool status_cancelled = false, status_output_failed = false, status_applying = false;
    std::string status_output;
    SystemStatus cached_status;
    std::optional<SystemStatusUpdate> completed_status;

    pid_t launch(const std::string& command, std::optional<int> value, int output_fd = -1, int close_fd = -1,
                 bool own_group = false, bool menu_close = false, const std::vector<std::string>& extra = {}) {
        if (app.empty() || data.empty()) {
            return -1;
        }
        // rgds-run system when the release has it (launcher/runtime_helper.hpp), else the Python script.
        std::vector<std::string> args = runtime_helper(app, "system", "system_controls.py");
        args.push_back(command);
        if (value) {
            args.push_back(std::to_string(*value));
        }
        if (command == "sleep" || command == "sleep_lid") {
            args.push_back("--menu-wake");
        }
        if (menu_close) {
            args.push_back("--menu-close");
        }
        args.insert(args.end(), extra.begin(), extra.end());
        args.push_back("--data");
        args.push_back(data.string());
        std::vector<char*> argv;
        for (auto& arg : args) {
            argv.push_back(arg.data());
        }
        argv.push_back(nullptr);
        const auto parent = getpid();
        auto child = fork();
        if (child == 0) {
            if (own_group && setpgid(0, 0) != 0) {
                _exit(127);
            }
#ifdef __linux__
            // Helpers must not outlive a killed launcher and race guardian recovery.
            if (prctl(PR_SET_PDEATHSIG, SIGTERM) != 0 || getppid() != parent) {
                _exit(127);
            }
#else
            (void)parent;
#endif
            if (close_fd >= 0) {
                close(close_fd);
            }
            if (output_fd >= 0) {
                if (dup2(output_fd, STDOUT_FILENO) < 0) {
                    _exit(127);
                }
                close(output_fd);
            }
            execvp(argv[0], argv.data());
            _exit(127);
        }
        if (child > 0 && own_group) {
            setpgid(child, child);
        }
        return child;
    }

    int invoke(const std::string& command, std::optional<int> value, std::string* output = nullptr,
               bool menu_close = false) {
        if (preview) {
            return 0;
        }
        int pipe_fd[2];
        if (pipe(pipe_fd) != 0) {
            return 1;
        }
        auto child = launch(command, value, pipe_fd[1], pipe_fd[0], false, menu_close);
        close(pipe_fd[1]);
        std::string result;
        char buffer[512];
        ssize_t count;
        while ((count = read(pipe_fd[0], buffer, sizeof(buffer))) != 0) {
            if (count > 0) {
                result.append(buffer, count);
            } else if (errno != EINTR) {
                break;
            }
        }
        close(pipe_fd[0]);
        if (child < 0) {
            return 1;
        }
        int status = 0;
        while (waitpid(child, &status, 0) < 0) {
            if (errno != EINTR) {
                return 1;
            }
        }
        if (output) {
            *output = result;
        }
        return WIFEXITED(status) ? WEXITSTATUS(status) : 1;
    }

    void collect_brightness(bool wait) {
        if (brightness_child <= 0) {
            return;
        }
        int status = 0;
        pid_t result;
        do {
            result = waitpid(brightness_child, &status, wait ? 0 : WNOHANG);
        } while (result < 0 && errno == EINTR);
        if (result == 0) {
            return;
        }
        brightness_child = -1;
        last_brightness_ok = result > 0 && WIFEXITED(status) && WEXITSTATUS(status) == 0;
        if (last_brightness_ok) {
            cached_status.brightness_percent = active_brightness;
        }
        completed_brightness = BrightnessUpdate{active_brightness, last_brightness_ok, false};
    }

    // One helper at a time, and none beside session-start: a slider's newest value must land after its saved one.
    bool helper_busy() const {
        return brightness_child > 0 || volume_child > 0 || control_child > 0 || status_writing();
    }

    bool status_writing() const { return status_applying && status_child > 0; }

    void begin_brightness() {
        if (!pending_brightness || helper_busy()) {
            return;
        }
        active_brightness = *pending_brightness;
        pending_brightness.reset();
        // Launch at most once per 80 ms, with no hardware access on the UI thread.
        // Keep the helper: it journals both panels before applying their levels.
        next_control = Clock::now() + std::chrono::milliseconds(80);
        prefer_volume = true;
        if (preview) {
            last_brightness_ok = true;
            cached_status.brightness_percent = active_brightness;
            completed_brightness = BrightnessUpdate{active_brightness, true, false};
            return;
        }
        brightness_child = launch("brightness", active_brightness);
        if (brightness_child < 0) {
            last_brightness_ok = false;
            completed_brightness = BrightnessUpdate{active_brightness, false, false};
        }
    }

    void collect_volume(bool wait) {
        if (volume_child <= 0) {
            return;
        }
        int status = 0;
        pid_t result;
        do {
            result = waitpid(volume_child, &status, wait ? 0 : WNOHANG);
        } while (result < 0 && errno == EINTR);
        if (result == 0) {
            return;
        }
        volume_child = -1;
        last_volume_ok = result > 0 && WIFEXITED(status) && WEXITSTATUS(status) == 0;
        if (last_volume_ok) {
            cached_status.volume_percent = active_volume;
        }
        completed_volume = VolumeUpdate{active_volume, last_volume_ok, false};
    }

    void begin_volume() {
        if (!pending_volume || helper_busy()) {
            return;
        }
        active_volume = *pending_volume;
        pending_volume.reset();
        next_control = Clock::now() + std::chrono::milliseconds(80);
        prefer_volume = false;
        if (preview) {
            last_volume_ok = true;
            cached_status.volume_percent = active_volume;
            completed_volume = VolumeUpdate{active_volume, true, false};
            return;
        }
        // The existing helper owns the mixer lock and persistent volume.ini.
        volume_child = launch("volume", active_volume);
        if (volume_child < 0) {
            last_volume_ok = false;
            completed_volume = VolumeUpdate{active_volume, false, false};
        }
    }

    void collect_control(bool wait) {
        if (control_child <= 0) {
            return;
        }
        int status = 0;
        pid_t result;
        do {
            result = waitpid(control_child, &status, wait ? 0 : WNOHANG);
        } while (result < 0 && errno == EINTR);
        if (result == 0) {
            return;
        }
        control_child = -1;
        completed_control = ControlUpdate{active_control, active_control_value,
                                          result > 0 && WIFEXITED(status) && WEXITSTATUS(status) == 0};
    }

    void begin_control() {
        if (pending_controls.empty() || helper_busy()) {
            return;
        }
        active_control = pending_controls.front().first;
        active_control_value = pending_controls.front().second;
        pending_controls.erase(pending_controls.begin());
        next_control = Clock::now() + std::chrono::milliseconds(80);
        if (preview) {
            completed_control = ControlUpdate{active_control, active_control_value, true};
            return;
        }
        control_child = launch(active_control, active_control_value);
        if (control_child < 0) {
            completed_control = ControlUpdate{active_control, active_control_value, false};
        }
    }

    void collect_controls(bool wait) {
        collect_brightness(wait);
        collect_volume(wait);
        collect_control(wait);
    }

    void begin_next_control(bool force = false) {
        if (helper_busy() || (!force && Clock::now() < next_control)) {
            return;
        }
        if (pending_volume && (prefer_volume || !pending_brightness)) {
            begin_volume();
        } else if (pending_brightness) {
            begin_brightness();
        } else {
            begin_control();
        }
    }

    static std::optional<SystemStatus> parse_status(const std::string& output) {
        SystemStatus status;
        std::istringstream stream(output);
        std::string line;
        bool brightness_seen = false, battery_seen = false;
        while (std::getline(stream, line)) {
            auto separator = line.find('=');
            if (separator == std::string::npos) {
                continue;
            }
            const auto key = line.substr(0, separator), number = line.substr(separator + 1);
            char* end = nullptr;
            errno = 0;
            long parsed = std::strtol(number.c_str(), &end, 10);
            if (end == number.c_str() || !end || *end || errno == ERANGE || parsed < std::numeric_limits<int>::min() ||
                parsed > std::numeric_limits<int>::max()) {
                return std::nullopt;
            }
            int value = int(parsed);
            if (key == "brightness_supported") {
                status.brightness = value == 1;
                brightness_seen = true;
            } else if (key == "power_supported") {
                status.power = value == 1;
            } else if (key == "sleep_supported") {
                status.sleep = value == 1;
            } else if (key == "lid_supported") {
                status.lid = value == 1;
            } else if (key == "brightness") {
                status.brightness_percent = std::clamp(value, 5, 100);
            } else if (key == "battery") {
                status.battery = value >= 0 && value <= 100 ? value : -1;
                battery_seen = true;
            } else if (key == "charging") {
                status.charging = value == 1;
            } else if (key == "external_power") {
                status.external_power = value == 1;
            } else if (key == "volume_supported") {
                status.volume = value == 1;
            } else if (key == "volume") {
                status.volume_percent = std::clamp(value, 0, 100);
            } else if (key == "poweroff_supported") {
                status.poweroff = value == 1;
            } else if (key == "brightness_failed") {
                status.brightness_failed = value == 1;
            } else if (key == "volume_failed") {
                status.volume_failed = value == 1;
            } else if (key == "power_failed") {
                status.power_failed = value == 1;
            } else if (key == "lid_failed") {
                status.lid_failed = value == 1;
            }
        }
        return brightness_seen && battery_seen ? std::optional<SystemStatus>(status) : std::nullopt;
    }

    void close_status_pipe() {
        if (status_pipe >= 0) {
            close(status_pipe);
            status_pipe = -1;
        }
    }

    void cancel_status() {
        if (status_applying) {
            return; // session-start writes: it finishes, and its result is delivered
        }
        completed_status.reset();
        if (status_child <= 0) {
            return;
        }
        // Status is read-only. Kill its group, including an outstanding mixer
        // query, rather than letting slow reads delay an interactive write.
        kill(-status_child, SIGKILL);
        kill(status_child, SIGKILL);
        status_cancelled = true;
        close_status_pipe();
    }

    void drain_status() {
        if (status_pipe < 0) {
            return;
        }
        char buffer[512];
        ssize_t count;
        while ((count = read(status_pipe, buffer, sizeof(buffer))) != 0) {
            if (count > 0) {
                if (status_output.size() + size_t(count) > 8192) {
                    status_output_failed = true;
                    cancel_status();
                    return;
                }
                status_output.append(buffer, size_t(count));
            } else if (errno == EINTR) {
                continue;
            } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
                return;
            } else {
                status_output_failed = true;
                close_status_pipe();
                return;
            }
        }
        close_status_pipe();
    }

    void collect_status() {
        if (status_child <= 0) {
            return;
        }
        drain_status();
        int status = 0;
        pid_t result;
        do {
            result = waitpid(status_child, &status, WNOHANG);
        } while (result < 0 && errno == EINTR);
        if (result == 0) {
            return;
        }
        status_child = -1;
        drain_status();
        close_status_pipe();
        auto value =
            result > 0 && WIFEXITED(status) && WEXITSTATUS(status) == 0 && !status_cancelled && !status_output_failed
                ? parse_status(status_output)
                : std::nullopt;
        if (value) {
            cached_status = *value;
        }
        completed_status = SystemStatusUpdate{cached_status, value.has_value()};
        status_output.clear();
    }

    // A lifecycle boundary waits this long for session-start, then kills it: its writes can be repeated, and a mixer
    // stuck on a lock must not hold up sleep or power off. A killed one is reported as failed, so it is tried again.
    void settle_session_start(std::chrono::milliseconds limit) {
        if (!status_writing()) {
            return;
        }
        const auto end = Clock::now() + limit;
        while (status_child > 0 && Clock::now() < end) {
            collect_status();
            if (status_child > 0) {
                usleep(2000);
            }
        }
        if (status_child <= 0) {
            return;
        }
        kill(-status_child, SIGKILL);
        kill(status_child, SIGKILL);
        status_cancelled = true;
        close_status_pipe();
        while (status_child > 0) {
            collect_status();
            if (status_child > 0) {
                usleep(1000);
            }
        }
    }

public:
    SystemControls(bool fake, fs::path application, fs::path userdata)
        : preview(fake), app(std::move(application)), data(std::move(userdata)) {}

    SystemControls(const SystemControls&) = delete;
    SystemControls& operator=(const SystemControls&) = delete;

    void finish() {
        if (lid_device >= 0) {
            close(lid_device);
            lid_device = -1;
        }
        settle_session_start(std::chrono::milliseconds(0));
        status_applying = false;
        cancel_status();
        if (status_child > 0) {
            while (waitpid(status_child, nullptr, 0) < 0 && errno == EINTR) {}
            status_child = -1;
        }
        close_status_pipe();
        flush_controls();
        if (!preview && !std::getenv("RGDS_SYSTEM_MANAGED")) {
            invoke("restore", std::nullopt);
        }
    }

    ~SystemControls() {
        stop_dim_fade();
        finish();
    }

    SystemStatus status() {
        if (preview) {
            cached_status = {true, true, true, true, false, false, 60, 82, true, 25, true};
            return cached_status;
        }
        cancel_status();
        std::string output;
        if (invoke("status", std::nullopt, &output) == 0) {
            if (auto value = parse_status(output)) {
                cached_status = *value;
            }
        }
        return cached_status;
    }

    // The charge as runtime/system_controls.py reads it, without a helper, for a first frame that already shows it.
    static void read_battery(SystemStatus& status, const fs::path& sysfs = "/sys") {
        const auto text = [](const fs::path& path) {
            std::string value;
            std::ifstream(path) >> value;
            return value;
        };
        std::vector<fs::path> supplies;
        std::error_code ec;
        for (const auto& entry : fs::directory_iterator(sysfs / "class/power_supply", ec)) {
            supplies.push_back(entry);
        }
        std::sort(supplies.begin(), supplies.end());
        fs::path battery;
        bool online = false, reported = false;
        for (const auto& supply : supplies) {
            const auto kind = text(supply / "type");
            if (kind == "Battery" && battery.empty()) {
                battery = supply;
            } else if (kind == "Mains" || kind == "Wireless" || kind.rfind("USB", 0) == 0) {
                const auto value = text(supply / "online");
                if (value == "0" || value == "1") {
                    reported = true;
                    online = online || value == "1";
                }
            }
        }
        if (battery.empty()) {
            return;
        }
        const auto state = text(battery / "status");
        const bool plugged = reported ? online : state == "Charging" || state == "Full";
        status.charging = state == "Charging" && plugged;
        status.external_power = plugged;
        const auto number = [](const std::string& value) {
            const bool digits =
                !value.empty() && value.size() <= 12 &&
                std::all_of(value.begin(), value.end(), [](unsigned char c) { return std::isdigit(c); });
            return digits ? std::stoll(value) : -1LL;
        };
        const auto capacity = number(text(battery / "capacity"));
        if (capacity >= 0) {
            if (capacity <= 100) {
                status.battery = int(capacity);
            }
            return;
        }
        // Some power-supply drivers expose counters rather than capacity.
        for (const char* name : {"charge", "energy"}) {
            const auto now = number(text(battery / (std::string(name) + "_now"))),
                       full = number(text(battery / (std::string(name) + "_full")));
            if (full > 0 && now >= 0 && now <= full) {
                status.battery = int((now * 200 + full) / (2 * full));
                return;
            }
        }
    }

    // A new session's saved controls and its first status, from one helper off the input thread. Nothing cancels it.
    void request_session_start(int brightness, int power, bool lid) {
        if (preview) {
            return;
        }
        status_applying = true;
        start_status("session-start", std::clamp(brightness, 5, 100),
                     {"--power", std::to_string(power), "--lid", lid ? "1" : "0"});
    }

    // Periodic status belongs off the input thread: mixer reads can take seconds.
    bool request_status() {
        if (status_child > 0 || completed_status || brightness_pending() || volume_pending() || control_pending()) {
            return false;
        }
        if (preview) {
            completed_status = SystemStatusUpdate{cached_status, true};
            return true;
        }
        return start_status("status", std::nullopt, {});
    }

    bool start_status(const std::string& command, std::optional<int> value, const std::vector<std::string>& extra) {
        int channel[2];
        if (pipe(channel) != 0) {
            completed_status = SystemStatusUpdate{cached_status, false};
            return false;
        }
        if (fcntl(channel[0], F_SETFL, O_NONBLOCK) < 0 || fcntl(channel[0], F_SETFD, FD_CLOEXEC) < 0 ||
            fcntl(channel[1], F_SETFD, FD_CLOEXEC) < 0) {
            close(channel[0]);
            close(channel[1]);
            completed_status = SystemStatusUpdate{cached_status, false};
            return false;
        }
        status_output.clear();
        status_cancelled = status_output_failed = false;
        status_child = launch(command, value, channel[1], channel[0], true, false, extra);
        close(channel[1]);
        if (status_child < 0) {
            close(channel[0]);
            completed_status = SystemStatusUpdate{cached_status, false};
            return false;
        }
        status_pipe = channel[0];
        return true;
    }

    std::optional<SystemStatusUpdate> poll_status() {
        collect_status();
        auto result = completed_status;
        completed_status.reset();
        if (result) {
            status_applying = false;
        }
        return result;
    }

    bool status_pending() const { return status_child > 0; }

    void discard_status() { cancel_status(); }

    SystemStatus cached() const { return cached_status; }

    // Paint the requested value immediately; poll to reconcile hardware success.
    // Queue size stays at one even when a touchscreen produces many motions.
    void request_brightness(int value) {
        cancel_status();
        stop_dim_fade();
        dimmed_levels.clear(); // the new level replaces whatever an idle dim would have put back
        value = std::clamp(value, 5, 100);
        if (brightness_child > 0 && value == active_brightness) {
            pending_brightness.reset();
        } else {
            pending_brightness = value;
        }
    }

    std::optional<BrightnessUpdate> poll_brightness() {
        collect_controls(false);
        auto result = completed_brightness;
        completed_brightness.reset();
        begin_next_control();
        if (!result) {
            result = completed_brightness;
            completed_brightness.reset();
        }
        if (result) {
            result->settled = !brightness_pending() && !completed_brightness;
        }
        return result;
    }

    bool brightness_pending() const { return brightness_child > 0 || pending_brightness.has_value(); }

    void request_volume(int value) {
        cancel_status();
        value = std::clamp(value, 0, 100);
        if (volume_child > 0 && value == active_volume) {
            pending_volume.reset();
        } else {
            pending_volume = value;
        }
    }

    std::optional<VolumeUpdate> poll_volume() {
        collect_controls(false);
        auto result = completed_volume;
        completed_volume.reset();
        begin_next_control();
        if (!result) {
            result = completed_volume;
            completed_volume.reset();
        }
        if (result) {
            result->settled = !volume_pending() && !completed_volume;
        }
        return result;
    }

    bool volume_pending() const { return volume_child > 0 || pending_volume.has_value(); }

    // Power mode or lid wake from a menu row: applied by a helper off the input thread, in order, with the newest
    // value of a row replacing one still waiting. A failure comes back from poll_control.
    void request_control(const std::string& command, int value) {
        cancel_status();
        auto found = std::find_if(pending_controls.begin(), pending_controls.end(),
                                  [&](const auto& item) { return item.first == command; });
        if (found != pending_controls.end()) {
            found->second = value;
        } else {
            pending_controls.push_back({command, value});
        }
    }

    std::optional<ControlUpdate> poll_control() {
        collect_controls(false);
        begin_next_control();
        auto result = completed_control;
        completed_control.reset();
        return result;
    }

    bool control_pending() const { return control_child > 0 || !pending_controls.empty(); }

    // Lifecycle boundary only: finish the newest value before suspend, starting
    // another journalled control, handing off to a game, or restoring stock.
    bool flush_controls() {
        settle_session_start(std::chrono::seconds(3));
        cancel_status();
        while (brightness_pending() || volume_pending() || control_pending()) {
            collect_controls(true);
            begin_next_control(true);
        }
        return last_brightness_ok && last_volume_ok;
    }

    bool flush_brightness() {
        flush_controls();
        return last_brightness_ok;
    }

    bool flush_volume() {
        flush_controls();
        return last_volume_ok;
    }

    bool set(const std::string& command, int value) {
        flush_controls();
        if (command == "brightness") {
            stop_dim_fade();
            dimmed_levels.clear();
        }
        bool success = invoke(command, value) == 0;
        if (success) {
            if (command == "brightness") {
                cached_status.brightness_percent = std::clamp(value, 5, 100);
                last_brightness_ok = true;
            } else if (command == "volume") {
                cached_status.volume_percent = std::clamp(value, 0, 100);
                last_volume_ok = true;
            }
        }
        return success;
    }

    bool sync_volume() {
        flush_controls();
        return invoke("volume", std::nullopt) == 0;
    }

    std::optional<unsigned long long> lid_generation() const { return lid_sequence; }

    // Idle dimming: each panel to `percent` of its current level straight through sysfs (no helper, nothing saved);
    // undim_panels puts back exactly what was there. A dimmed level never reaches the saved brightness. 0 is dark:
    // the music player's panels under a closed lid. With fade_ms the level slides down on a small thread (even
    // steps to the eye: a geometric ramp, eased at both ends) so the screen settles instead of snapping darker;
    // undim_panels stops the slide and lights the panels at once.
    bool panels_dimmed() const { return !dimmed_levels.empty(); }

    void dim_panels(int percent, int fade_ms = 0) {
        if (preview || !dimmed_levels.empty()) {
            return;
        }
        std::vector<std::pair<fs::path, std::pair<long, long>>> ramps; // node, (from, to)
        std::error_code ec;
        for (const auto& entry : fs::directory_iterator("/sys/class/backlight", ec)) {
            const fs::path node = entry.path() / "brightness";
            std::ifstream in(node);
            long value = 0;
            if (!(in >> value) || value <= 1) {
                continue;
            }
            const long target = percent > 0 ? std::max(1L, value * percent / 100) : 0L;
            if (fade_ms <= 0 || target <= 0) {
                std::ofstream out(node);
                if (out << target) {
                    dimmed_levels.emplace_back(node, value);
                }
            } else {
                dimmed_levels.emplace_back(node, value);
                ramps.push_back({node, {value, target}});
            }
        }
        if (ramps.empty()) {
            return;
        }
        dim_fade_stop = false;
        dim_fade = std::thread([this, ramps = std::move(ramps), fade_ms] {
            constexpr int step_ms = 25;
            const int steps = std::max(1, fade_ms / step_ms);
            std::vector<long> last(ramps.size(), -1);
            for (int i = 1; i <= steps && !dim_fade_stop; ++i) {
                double t = double(i) / steps;
                t = t * t * (3.0 - 2.0 * t);
                for (size_t n = 0; n < ramps.size(); ++n) {
                    const auto [from, to] = ramps[n].second;
                    const long level = i == steps ? to : std::lround(double(from) * std::pow(double(to) / from, t));
                    if (level == last[n]) {
                        continue;
                    }
                    std::ofstream out(ramps[n].first);
                    out << level;
                    last[n] = level;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(step_ms));
            }
        });
    }

    void stop_dim_fade() {
        dim_fade_stop = true;
        if (dim_fade.joinable()) {
            dim_fade.join();
        }
    }

    void undim_panels() {
        stop_dim_fade();
        for (const auto& [node, value] : dimmed_levels) {
            std::ofstream out(node);
            out << value;
        }
        dimmed_levels.clear();
    }

    bool sleep(bool lid = false, bool menu_close = false) {
        undim_panels();
        flush_controls();
        // A closed lid: the panels go dark here, before the Python helper even starts (its start-up is most of the
        // second between the close and a dark screen). The helper gets the levels to put back (RGDS_SLEEP_BRIGHTNESS)
        // instead of reading the zeros it would otherwise restore.
        std::string levels;
        if (lid) {
            std::error_code ec;
            for (const auto& entry : fs::directory_iterator("/sys/class/backlight", ec)) {
                const fs::path node = entry.path() / "brightness";
                std::ifstream in(node);
                std::string value;
                if (!(in >> value)) {
                    continue;
                }
                std::ofstream out(node);
                if (!(out << "0")) {
                    continue;
                }
                levels += (levels.empty() ? "" : ";") + node.string() + "=" + value;
            }
        }
        if (!levels.empty()) {
            setenv("RGDS_SLEEP_BRIGHTNESS", levels.c_str(), 1);
        }
        const bool ok = invoke(lid ? "sleep_lid" : "sleep", std::nullopt, nullptr, menu_close) == 0;
        if (!levels.empty()) {
            unsetenv("RGDS_SLEEP_BRIGHTNESS");
            // Whatever the helper managed: the levels come back (a cancelled sleep included).
            for (size_t at = 0; at < levels.size();) {
                const size_t end = levels.find(';', at), eq = levels.find('=', at);
                if (eq == std::string::npos || eq > end) {
                    break;
                }
                std::ofstream out(levels.substr(at, eq - at));
                out << levels.substr(eq + 1, (end == std::string::npos ? levels.size() : end) - eq - 1);
                if (end == std::string::npos) {
                    break;
                }
                at = end + 1;
            }
        }
        return ok;
    }

    static std::optional<bool> read_lid_state(const fs::path& path,
                                              std::optional<unsigned long long>* generation = nullptr) {
        if (generation) {
            generation->reset();
        }
        std::ifstream file(path);
        double stamp;
        int value;
        double now = std::chrono::duration<double>(Clock::now().time_since_epoch()).count();
        if (file >> stamp >> value && now >= stamp && now - stamp <= 3 && (value == 0 || value == 1)) {
            file >> std::ws;
            if (file.eof()) {
                return value == 1;
            }
            unsigned long long sequence;
            if (file.peek() < '0' || file.peek() > '9') {
                return std::nullopt;
            }
            if (file >> sequence) {
                file >> std::ws;
                if (file.eof()) {
                    if (generation) {
                        *generation = sequence;
                    }
                    return value == 1;
                }
            }
        }
        return std::nullopt;
    }

    std::optional<bool> lid_closed() {
        lid_sequence.reset();
#ifdef __linux__
        if (!preview) {
            const char* platform = std::getenv("RGDS_SESSION_PLATFORM");
            if (platform && std::string(platform) == "independent") {
                const char* path = std::getenv("RGDS_LID_DEV");
                if (!path) {
                    return std::nullopt;
                }
                if (lid_device < 0) {
                    lid_device = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
                }
                if (lid_device < 0) {
                    return std::nullopt;
                }
                unsigned char bits[8]{};
                if (ioctl(lid_device, EVIOCGSW(sizeof(bits)), bits) < 0) {
                    close(lid_device);
                    lid_device = -1;
                    return std::nullopt;
                }
                return (bits[SW_LID / 8] & (1u << (SW_LID % 8))) != 0;
            }
        }
#endif
        const char* state = std::getenv("RGDS_LID_STATE");
        return preview || !state ? std::nullopt : read_lid_state(state, &lid_sequence);
    }
};
}
