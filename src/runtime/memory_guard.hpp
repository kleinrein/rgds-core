#pragma once
// When a game has to be saved and closed because the handheld runs out of memory (GameMenu::poll_memory). Waiting for
// the kernel instead costs everything since the last save point.
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

namespace rgds::run {

// -1: this kernel does not say.
struct MemorySample {
    long available_kib = -1, swap_total_kib = -1, swap_free_kib = -1;
    double full_avg10 = -1; // percent of the last 10 s in which nothing could run for want of memory
};

inline MemorySample read_memory(const std::filesystem::path& proc = "/proc") {
    MemorySample sample;
    std::string name;
    std::ifstream info(proc / "meminfo");
    for (long value; info >> name >> value; info.ignore(64, '\n')) {
        if (name == "MemAvailable:") {
            sample.available_kib = value;
        } else if (name == "SwapTotal:") {
            sample.swap_total_kib = value;
        } else if (name == "SwapFree:") {
            sample.swap_free_kib = value;
        }
    }
    std::ifstream pressure(proc / "pressure/memory");
    for (std::string line; std::getline(pressure, line);) {
        if (line.rfind("full avg10=", 0) == 0) {
            sample.full_avg10 = std::strtod(line.c_str() + 11, nullptr);
        }
    }
    return sample;
}

class MemoryGuard {
    // The save itself needs room, for the pictures and the compressor.
    static constexpr long ENOUGH_KIB = 128 * 1024;
    static constexpr double SETTLE = 20, AGAIN = 60, APART = .25, GAP = 1;
    // After an alarm the game may go on, because it could not be saved. The next alarm waits until there was room
    // again, or until half of what was left then is gone: each one stops the game.
    static constexpr long RECOVERED_KIB = 192 * 1024;
    static constexpr int IN_A_ROW = 3;
    double quiet_until, sampled = -1e18;
    int seen = 0, recovering = 0;
    long alarmed_kib = -1; // available at the last alarm, -1 since there was room

public:
    explicit MemoryGuard(double started) : quiet_until(started + SETTLE) {}

    // Is it time for the next sample?
    bool due(double now) const { return now >= quiet_until && now - sampled >= APART; }

    bool low(const MemorySample& sample, double now) {
        if (now < quiet_until) {
            return false;
        }
        if (now - sampled > GAP) {
            seen = recovering = 0; // the handheld slept, or a request held the loop
        }
        sampled = now;
        const bool short_of_swap = sample.swap_total_kib <= 0 || sample.swap_free_kib < ENOUGH_KIB;
        const bool low_now =
            sample.available_kib >= 0 && sample.available_kib < ENOUGH_KIB && (short_of_swap || sample.full_avg10 > 20);
        recovering = sample.available_kib >= RECOVERED_KIB ? recovering + 1 : 0;
        if (recovering >= IN_A_ROW) {
            alarmed_kib = -1;
        }
        const bool told = alarmed_kib >= 0 && sample.available_kib * 2 > alarmed_kib;
        seen = low_now && !told ? seen + 1 : 0;
        if (seen < IN_A_ROW) {
            return false;
        }
        seen = 0;
        quiet_until = now + AGAIN;
        alarmed_kib = sample.available_kib;
        return true;
    }
};

} // namespace rgds::run
