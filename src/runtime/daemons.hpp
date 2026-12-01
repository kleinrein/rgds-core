#pragma once
// Long-running helpers of RG DS OS, in rgds-run instead of an interpreter each (docs/CPP_RUNTIME_PLAN.md, phase 5).
//
//   rgds-run headphones   os/buildroot/rootfs/usr/libexec/rgds/headphones.py: the speakers follow the jack.
//   rgds-run audio sync|set [PERCENT] --data DATA   runtime/audio.py's CLI (the saved volume onto the card that plays)
//   rgds-run lid-state EVENT   1 while the lid is closed, 0 open (usr/libexec/rgds/power's lid_closed)
#include "common.hpp"
#include "supervisor.hpp"

#include <glob.h>
#ifdef __linux__
#include <linux/input.h>
#include <sys/ioctl.h>
#endif

namespace rgds::run::daemons {

// ---- headphones: a port of usr/libexec/rgds/headphones.py ---------------------------------------------------------
// The jack is a switch on simple-audio-card's "… Headphones" input device. On the RG DS the "Internal Speakers"
// mixer pin is ours to turn off while something is plugged in (which also powers the AW87391 amplifiers down). The
// RG DS Plus's speakers are a card of their own (AW88166): playback changes card instead, through
// /usr/libexec/rgds/audio. Reads the jack's state first, then sleeps on its events.

inline const char* AUDIO = "/usr/libexec/rgds/audio";
inline const char* VOLUME = "/data/rgds/userdata/volume.ini";

inline std::vector<std::string> glob_sorted(const std::string& pattern) {
    std::vector<std::string> out;
    glob_t g{};
    if (::glob(pattern.c_str(), 0, nullptr, &g) == 0) {
        for (size_t i = 0; i < g.gl_pathc; i++) {
            out.push_back(g.gl_pathv[i]);
        }
    }
    ::globfree(&g);
    std::sort(out.begin(), out.end());
    return out;
}

inline std::optional<std::string> jack_device() {
#ifdef __linux__
    for (auto& path : glob_sorted("/dev/input/event*")) {
        int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
        if (fd < 0) {
            continue;
        }
        char name[64] = {};
        bool found = ::ioctl(fd, EVIOCGNAME(sizeof name), name) >= 0 &&
                     std::string(name, strnlen(name, sizeof name)).find("Headphones") != std::string::npos;
        ::close(fd);
        if (found) {
            return path;
        }
    }
#endif
    return std::nullopt;
}

inline bool plus() {
    auto text = read_file("/proc/device-tree/compatible");
    return text && text->find("anbernic,rg-ds-plus") != std::string::npos;
}

// The RG DS Plus's amplifier card, once it is there: it registers after its firmware has loaded.
inline bool speaker_card(double wait) {
    double deadline = monotonic() + wait;
    while (true) {
        if (auto cards = read_file("/proc/asound/cards")) {
            if (lower(*cards).find("aw88166") != std::string::npos) {
                return true;
            }
        }
        if (monotonic() >= deadline) {
            return false;
        }
        sleep_seconds(1);
    }
}

// A saved volume of 0 keeps the amplifiers off (runtime/audio.py, Mixer.speakers): unplugging must not wake them.
inline bool muted() {
    auto text = read_file(VOLUME);
    if (!text) {
        return false;
    }
    std::istringstream words(*text);
    std::string word;
    while (words >> word) {
        if (word == "volume=0") {
            return true;
        }
    }
    return false;
}

inline void run_quietly(const std::vector<std::string>& argv) {
    try {
        Child::spawn(argv).wait();
    } catch (const OsError& error) {
        std::cerr << "headphones: " << error.what() << std::endl;
    }
}

inline void speakers(bool on, bool separate) {
    if (separate) {
        run_quietly({AUDIO, "route", on ? "speaker" : "headphones"});
    } else {
        run_quietly({"amixer", "-q", "-c", "0", "sset", "Internal Speakers", on && !muted() ? "on" : "off"});
    }
    std::cerr << "headphones: speakers " << (on ? "on" : "off") << std::endl;
}

inline int headphones() {
#ifndef __linux__
    std::cerr << "headphones: Linux only" << std::endl;
    return 1;
#else
    ::signal(SIGPIPE, SIG_IGN);
    const bool is_plus = plus();
    const bool separate = is_plus && speaker_card(60);
    if (separate) {
        run_quietly({AUDIO, "setup"});
    } else if (is_plus) {
        std::cerr << "headphones: no AW88166 card after 60 s; the RG DS Plus plays on the codec only" << std::endl;
    }
    std::optional<std::string> path;
    while (!(path = jack_device())) {
        sleep_seconds(5);
    }
    int fd = ::open(path->c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return 1;
    }
    unsigned char state[8] = {};
    ::ioctl(fd, EVIOCGSW(sizeof state), state);
    bool plugged = state[0] & (1 << SW_HEADPHONE_INSERT);
    speakers(!plugged, separate);
    struct input_event events[16];
    while (true) {
        auto n = ::read(fd, events, sizeof events);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n < (ssize_t)sizeof(struct input_event)) {
            return 0;
        }
        for (size_t i = 0; i < size_t(n) / sizeof(struct input_event); i++) {
            auto& e = events[i];
            if (e.type == EV_SW && e.code == SW_HEADPHONE_INSERT && bool(e.value) != plugged) {
                plugged = bool(e.value);
                speakers(!plugged, separate);
            }
        }
    }
#endif
}

// ---- audio: runtime/audio.py's main() ----------------------------------------------------------------------------
// `sync` applies the saved volume (to the card that plays now: usr/libexec/rgds/audio runs it after a route change,
// the bridge when its own sync cannot), `set N` saves and applies N. Errors print "Volume control: …" and exit 1.
inline int audio(int argc, char** argv) {
    std::string command, value;
    fs::path data;
    for (int i = 2; i < argc; i++) {
        std::string arg = argv[i];
        if (arg == "--data" && i + 1 < argc) {
            data = argv[++i];
        } else if (starts_with(arg, "--data=")) {
            data = arg.substr(7);
        } else if (command.empty()) {
            command = arg;
        } else if (value.empty()) {
            value = arg;
        } else {
            std::cerr << "usage: rgds-run audio {sync,set} [value] --data DATA" << std::endl;
            return 2;
        }
    }
    if ((command != "sync" && command != "set") || data.empty()) {
        std::cerr << "usage: rgds-run audio {sync,set} [value] --data DATA" << std::endl;
        return 2;
    }
    try {
        sup::Volume volume(data);
        if (command == "set") {
            auto percent = parse_int(value);
            if (!percent) {
                throw LaunchError("invalid literal for int() with base 10: '" + value + "'");
            }
            volume.apply(int(*percent));
        } else {
            volume.apply();
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Volume control: " << error.what() << std::endl;
        return 1;
    }
}

// ---- lid-state: the lid switch of one input device (EVIOCGSW, SW_LID), as the power script's Python one-liner --------
inline int lid_state(int argc, char** argv) {
    if (argc < 3) {
        return 2;
    }
#ifdef __linux__
    int fd = ::open(argv[2], O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return 1;
    }
    unsigned char state[8] = {};
    bool ok = ::ioctl(fd, EVIOCGSW(sizeof state), state) >= 0;
    ::close(fd);
    if (!ok) {
        return 1;
    }
    std::cout << (state[0] & 1) << std::endl;
    return 0;
#else
    (void)argv;
    return 1;
#endif
}

} // namespace rgds::run::daemons
