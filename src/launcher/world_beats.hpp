#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <vector>

namespace rgds {
// An eighth-note sequencer driven by the device sample clock. Generate the
// four one-shots off the callback thread, lazily, on first playback.
class WorldBeats {
    std::array<std::vector<float>, 4> bank;
    std::array<unsigned, 4> pattern{};
    int bpm = 120, sample = 0, column = 0;
    float gain = 0;
    std::atomic<int> visible{-1};

public:
    void prepare() {
        if (!bank[0].empty()) {
            return;
        }
        constexpr double tau = 6.283185307179586;
        for (auto& channel : bank) {
            channel.resize(9600);
        }
        uint32_t seed = 32487;
        double previous = 0;
        for (size_t i = 0; i < bank[0].size(); ++i) {
            const double t = i / 48000.;
            seed = 1664525u * seed + 1013904223u;
            const double noise = double(seed >> 8) / 8388608. - 1;
            const double edge = std::min(1., std::min(i, bank[0].size() - 1 - i) / 75.);
            // Kick, brushed snare, closed hat and an electric piano chord.
            bank[0][i] =
                float(edge * .68 * std::exp(-19 * t) * std::sin(tau * (83 * t + 2.3 * (1 - std::exp(-75 * t)))));
            bank[1][i] = float(edge * std::exp(-28 * t) * (.23 * std::sin(tau * 196 * t) + .42 * noise));
            bank[2][i] = float(edge * .18 * std::exp(-54 * t) * (noise - previous));
            bank[3][i] = float(edge * .13 * std::exp(-14 * t) *
                               (std::sin(tau * 329.63 * t) + std::sin(tau * 493.88 * t) + std::sin(tau * 587.33 * t)));
            previous = noise;
        }
    }

    int step() const { return visible.load(std::memory_order_relaxed); }

    void stop() {
        gain = 0;
        visible.store(-1, std::memory_order_relaxed);
    }

    void set(const std::array<unsigned, 4>& notes, int tempo, int level) {
        if (!gain) {
            column = 0;
            sample = 0;
        }
        bpm = std::clamp(tempo, 75, 150);
        pattern = notes;
        gain = .006f * level;
    }

    bool mix(float* out, size_t frames, int rate) {
        if (!gain) {
            return false;
        }
        const int period = rate * 30 / bpm;
        for (size_t i = 0; i < frames; ++i) {
            if (sample >= period) {
                sample = 0;
                column = (column + 1) % 8;
            }
            const auto index = size_t(int64_t(sample++) * 48000 / rate);
            if (index >= bank[0].size()) {
                continue;
            }
            float value = 0;
            for (int row = 0; row < 4; ++row) {
                if (pattern[row] & (1u << column)) {
                    value += bank[row][index];
                }
            }
            out[i * 2] += gain * value;
            out[i * 2 + 1] += gain * value;
        }
        visible.store(column, std::memory_order_relaxed);
        return true;
    }
};
}
