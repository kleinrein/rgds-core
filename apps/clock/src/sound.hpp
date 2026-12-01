// SPDX-License-Identifier: GPL-3.0-or-later
// Clock's chimes, made here and played through the kit's sound (App::play_sound): a soft two-note bell for alarms,
// three short pips for the timer. Bell partials (the fundamental with a few inharmonic overtones, each fading at its
// own rate) rather than plain beeps, so the room is woken, not alarmed.
#pragma once
#include "rgds/appkit.hpp"

#include <algorithm>
#include <cmath>

namespace clockapp {

namespace chime {

inline void bell(std::vector<float>& mix, double at, double hz, double level, double length = 1.6) {
    static const double partials[][3] = {{1, 1, 1.0}, {2.0, .38, 1.8}, {2.76, .22, 2.6}, {5.4, .09, 4.0}};
    const int rate = rgds::appkit::audio_rate, start = int(at * rate), n = int(length * rate);
    for (int i = 0; i < n && start + i < int(mix.size()); i++) {
        const double t = double(i) / rate;
        const double attack = std::min(1.0, t / .004);
        double v = 0;
        for (const auto& p : partials) {
            v += p[1] * std::sin(2 * M_PI * hz * p[0] * t) * std::exp(-t * 2.4 * p[2]);
        }
        mix[size_t(start + i)] += float(v * level * attack);
    }
}

inline rgds::appkit::Sound finish(std::vector<float> mix) {
    for (auto& v : mix) {
        v = float(std::tanh(v * 1.1) * .6); // a soft ceiling well below full scale
    }
    rgds::appkit::Sound s;
    s.samples = std::move(mix);
    s.channels = 1;
    return s;
}

// E6 then C6, twice, the second time softer: a calm doorbell rather than a siren. About 2.2 s.
inline rgds::appkit::Sound alarm() {
    std::vector<float> a(size_t(rgds::appkit::audio_rate * 2.2), 0.f);
    bell(a, 0, 1318.5, .42);
    bell(a, .32, 1046.5, .42);
    bell(a, .9, 1318.5, .3);
    bell(a, 1.22, 1046.5, .3);
    return finish(std::move(a));
}

// Three quick pips on A6. About 1.4 s.
inline rgds::appkit::Sound timer() {
    std::vector<float> t(size_t(rgds::appkit::audio_rate * 1.4), 0.f);
    for (int i = 0; i < 3; i++) {
        bell(t, i * .18, 1760, .36, .5);
    }
    return finish(std::move(t));
}

} // namespace chime

} // namespace clockapp
