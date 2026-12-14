#pragma once
// Stick calibration: the stored file, handing it to whatever produces the pad (rgds-pad on the RG DS, the kernel
// joypad driver on the RG DS Plus) and working one out from what the sticks did. The screen is stick_screen.hpp.
#include "launcher/model.hpp"
#include "launcher/profile_store.hpp"
#include "pad/rgds_stick_cal.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace rgds {
struct StickCalibration {
    enum Step {
        Idle,
        Centre,
        Sweep
    };

    Step step = Idle;
    rgds_stick_cal saved{}; // what is stored, and applied outside the two steps
    // The inner deadzone picked on its row. saved.inner can be more, to cover a resting offset (measured()); the next
    // calibration starts from this one again, so a bad one does not leave its deadzone behind.
    int chosen = 0;
    std::array<int, 4> live{}; // left X, left Y, right X, right Y as the pad reports them
    std::array<int, 4> centre{}, low{}, high{};
    std::string notice;

    static constexpr int min_reach = 1080; // each way, 60 % of the range: less is a stick not pushed to its edge
    // How far off centre a released stick may read (15 %): more is a stick being held. Below rest_noise it needs no
    // deadzone.
    static constexpr int max_rest = 270, rest_noise = 36;
    // Time for the pad to report the sticks uncalibrated (rgds-pad looks every 250 ms): a second A sooner than this
    // would take the centre from calibrated values.
    static constexpr unsigned settle_ms = 500;
    unsigned began_at = 0;

    StickCalibration() { rgds_stick_cal_reset(&saved); }

    // SDL's -32768..32767 in the pad's own units.
    static int units(int sdl) {
        return std::clamp(int(std::lround(sdl * double(RGDS_STICK_MAX) / 32767)), -RGDS_STICK_MAX, RGDS_STICK_MAX);
    }

    void move(int axis, int sdl) {
        if (axis < 0 || axis >= 4) {
            return;
        }
        live[size_t(axis)] = units(sdl);
        if (step == Sweep) {
            low[size_t(axis)] = std::min(low[size_t(axis)], live[size_t(axis)]);
            high[size_t(axis)] = std::max(high[size_t(axis)], live[size_t(axis)]);
        }
    }

    static std::string text(const rgds_stick_cal& c) {
        std::ostringstream out;
        out << c.inner << ' ' << c.outer;
        for (const auto& a : c.axis) {
            out << ' ' << a.center << ' ' << a.neg << ' ' << a.pos;
        }
        out << '\n';
        return out.str();
    }

    // The stored file: the line the pad reads, then the chosen inner deadzone.
    void load(const fs::path& file) {
        rgds_stick_cal_reset(&saved);
        chosen = 0;
        std::ifstream in(file);
        std::string line;
        if (in && std::getline(in, line) && rgds_stick_cal_parse(line.c_str(), &saved)) {
            int picked = 0;
            chosen = in >> picked && picked >= 0 && picked <= saved.inner ? picked : saved.inner;
        }
    }

    bool store(const fs::path& file, const rgds_stick_cal& c, int picked) {
        if (!profile_write(file, text(c) + std::to_string(picked) + "\n")) {
            return false;
        }
        saved = c;
        chosen = picked;
        return true;
    }

    // Replaced whole, so a reader never sees half a file.
    static bool write(const fs::path& file, const std::string& content) {
        std::error_code error;
        auto pending = file;
        pending += ".pending";
        {
            std::ofstream out(pending);
            out << content;
            out.close();
            if (!out) {
                return false;
            }
        }
        fs::rename(pending, file, error);
        return !error;
    }

    static constexpr const char* driver = "/sys/devices/platform/rocknix-singleadc-joypad/stick_calibration";

    // RGDS_STICK_LIVE names one file to write instead (tests).
    static void apply(const rgds_stick_cal& c, bool preview) {
        if (const char* test = std::getenv("RGDS_STICK_LIVE")) {
            write(test, text(c));
            return;
        }
        std::error_code error;
        if (preview) {
            return;
        }
        if (fs::is_directory("/run/rgds", error)) {
            write("/run/rgds/stick-calibration", text(c));
        }
        if (fs::exists(driver, error)) {
            std::ofstream(driver) << text(c); // a sysfs attribute cannot be renamed over
        }
    }

    // Whether something on this system reads what apply() writes.
    static bool supported(bool preview) {
        std::error_code error;
        return preview || std::getenv("RGDS_STICK_LIVE") || fs::exists("/run/rgds/pad-ready", error) ||
               fs::exists(driver, error);
    }

    // The sticks as they come, to measure them: nothing applied until a new one is saved or cancel().
    void begin(bool preview, unsigned now) {
        rgds_stick_cal plain;
        rgds_stick_cal_reset(&plain);
        apply(plain, preview);
        step = Centre;
        began_at = now;
        notice.clear();
    }

    void cancel(bool preview) {
        step = Idle;
        apply(saved, preview);
    }

    // The centre step: false while a stick is clearly being held over.
    bool take_centre() {
        for (size_t i = 0; i < 4; i += 2) {
            if (rgds_stick_isqrt(live[i] * live[i] + live[i + 1] * live[i + 1]) > max_rest) {
                return false;
            }
        }
        centre = low = high = live;
        step = Sweep;
        return true;
    }

    // The sweep step: the calibration it gives, or false while a direction has not been reached. A little short of the
    // furthest reading, so full deflection still reads full on a day the stick stops a hair earlier.
    //
    // The centres stay 0: the pad zeroes the sticks itself at every start, and a worn stick does not come back to the
    // same spot each time, so an offset subtracted here would be drift whenever it rests at zero again. An offset seen
    // on the centre step is covered by the inner deadzone instead, which reads 0 at either spot.
    bool measured(rgds_stick_cal& out) const {
        out = saved;
        out.inner = chosen;
        for (size_t i = 0; i < 4; i++) {
            const int neg = -low[i], pos = high[i];
            if (neg < min_reach || pos < min_reach) {
                return false;
            }
            out.axis[i] = {0, std::clamp(neg * 97 / 100, RGDS_STICK_TRAVEL_MIN, RGDS_STICK_TRAVEL_MAX),
                           std::clamp(pos * 97 / 100, RGDS_STICK_TRAVEL_MIN, RGDS_STICK_TRAVEL_MAX)};
        }
        for (size_t i = 0; i < 4; i += 2) {
            const int x = rgds_stick_stretch(&out.axis[i], centre[i]);
            const int y = rgds_stick_stretch(&out.axis[i + 1], centre[i + 1]);
            const int rest = rgds_stick_isqrt(x * x + y * y);
            if (rest > rest_noise) { // that far in percent, rounded up, and one deadzone step to spare
                const int percent = (rest * 100 + RGDS_STICK_MAX - 1) / RGDS_STICK_MAX;
                out.inner = std::max(out.inner, std::min((percent + 3) / 2 * 2, RGDS_STICK_DEADZONE_MAX));
            }
        }
        return true;
    }
};
} // namespace rgds
