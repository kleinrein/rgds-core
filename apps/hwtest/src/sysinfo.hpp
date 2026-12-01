// SPDX-License-Identifier: GPL-3.0-or-later
// What Linux tells about the handheld: the power supplies under /sys/class/power_supply, the lid switch
// (RGDS_LID_DEV, an evdev device with SW_LID, as src/platform/system_controls.hpp reads it), the board's model
// (/proc/device-tree/model) and the kernel. On a Mac all of it is simply absent.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include <sys/utsname.h>
#ifdef __linux__
#include <fcntl.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <unistd.h>
#endif

namespace hw {

inline std::string read_text(const std::filesystem::path& p) {
    std::ifstream f(p, std::ios::binary);
    if (!f) {
        return {};
    }
    std::string s((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    while (!s.empty() && (s.back() == '\n' || s.back() == '\0' || s.back() == ' ' || s.back() == '\r')) {
        s.pop_back();
    }
    for (auto& ch : s) {
        if (ch == '\0') {
            ch = ' ';
        }
    }
    return s;
}

inline double read_number(const std::filesystem::path& p) {
    const std::string s = read_text(p);
    if (s.empty()) {
        return NAN;
    }
    char* end = nullptr;
    const double v = std::strtod(s.c_str(), &end);
    return end != s.c_str() ? v : NAN;
}

struct Supply {
    std::string name, type, status; // "Battery", "Charging"
    int online = -1;                // a charger's online, -1 unknown
    double capacity = NAN;          // %
    double volts = NAN, amps = NAN; // V, A (the driver's sign)
    double celsius = NAN;

    bool battery() const { return type == "Battery"; }
};

inline std::string power_root() {
    const char* custom = std::getenv("RGDS_HWTEST_POWER");
    return custom && *custom ? custom : "/sys/class/power_supply";
}

inline std::vector<Supply> read_supplies() {
    namespace fs = std::filesystem;
    std::vector<Supply> out;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(power_root(), ec)) {
        const fs::path d = entry.path();
        Supply s;
        s.name = d.filename().string();
        s.type = read_text(d / "type");
        s.status = read_text(d / "status");
        const double online = read_number(d / "online");
        if (!std::isnan(online)) {
            s.online = int(online);
        }
        s.capacity = read_number(d / "capacity");
        s.volts = read_number(d / "voltage_now") / 1e6;
        s.amps = read_number(d / "current_now") / 1e6;
        s.celsius = read_number(d / "temp") / 10;
        out.push_back(s);
    }
    std::sort(out.begin(), out.end(), [](const Supply& a, const Supply& b) {
        return a.battery() != b.battery() ? a.battery() : a.name < b.name;
    });
    return out;
}

struct Lid {
    std::string path;      // RGDS_LID_DEV, empty when the system keeps the lid to itself
    bool readable = false; // the switch could be read
    bool closed = false;
};

inline Lid read_lid() {
    Lid lid;
    const char* path = std::getenv("RGDS_LID_DEV");
    if (!path || !*path) {
        return lid;
    }
    lid.path = path;
#ifdef __linux__
    const int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        return lid;
    }
    unsigned char bits[8]{};
    if (ioctl(fd, EVIOCGSW(sizeof(bits)), bits) >= 0) {
        lid.readable = true;
        lid.closed = (bits[SW_LID / 8] >> (SW_LID % 8)) & 1;
    }
    close(fd);
#endif
    return lid;
}

// The headphone jack's switch (SW_HEADPHONE_INSERT on the codec's "... Headphones" input device: rk817_ext on the
// RG DS, rk817_hp on the Plus), read with EVIOCGSW: no events taken, no grab. Empty path when there is none.
struct Jack {
    std::string path;
    bool readable = false, plugged = false;
};

inline Jack read_jack() {
    Jack jack;
#ifdef __linux__
    namespace fs = std::filesystem;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator("/sys/class/input", ec)) {
        const std::string name = entry.path().filename().string();
        if (name.rfind("event", 0) != 0) {
            continue;
        }
        if (read_text(entry.path() / "device/name").find("Headphones") == std::string::npos) {
            continue;
        }
        // capabilities/sw is hex bit words; SW_HEADPHONE_INSERT is bit 2 of the last one.
        const std::string sw = read_text(entry.path() / "device/capabilities/sw");
        const auto space = sw.find_last_of(' ');
        const unsigned long bits =
            std::strtoul(sw.substr(space == std::string::npos ? 0 : space + 1).c_str(), nullptr, 16);
        if (!(bits & (1UL << SW_HEADPHONE_INSERT))) {
            continue;
        }
        jack.path = "/dev/input/" + name;
        const int fd = open(jack.path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) {
            break;
        }
        unsigned char state[8]{};
        if (ioctl(fd, EVIOCGSW(sizeof(state)), state) >= 0) {
            jack.readable = true;
            jack.plugged = (state[SW_HEADPHONE_INSERT / 8] >> (SW_HEADPHONE_INSERT % 8)) & 1;
        }
        close(fd);
        break;
    }
    if (const char* fake = std::getenv("RGDS_HWTEST_JACK")) { // tests: "in" or "out"
        jack.path = "test";
        jack.readable = true;
        jack.plugged = std::string(fake) == "in";
    }
#else
    if (const char* fake = std::getenv("RGDS_HWTEST_JACK")) {
        jack.path = "test";
        jack.readable = true;
        jack.plugged = std::string(fake) == "in";
    }
#endif
    return jack;
}

inline std::string device_model() {
    const char* custom = std::getenv("RGDS_HWTEST_MODEL");
    std::string m = read_text(custom && *custom ? custom : "/proc/device-tree/model");
    return m;
}

inline std::string kernel() {
    utsname u{};
    if (uname(&u) != 0) {
        return {};
    }
    return std::string(u.sysname) + " " + u.release + " " + u.machine;
}

} // namespace hw
