#include "frontend/time_stretch.hpp"

#include <cstdio>
#include <cstdlib>
#include <random>

using namespace play;

static void check(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "failed: %s\n", what);
        std::exit(1);
    }
}

static std::vector<int16_t> tone(size_t frames, double hz) {
    std::vector<int16_t> s(frames * 2);
    for (size_t i = 0; i < frames; ++i) {
        s[i * 2] = s[i * 2 + 1] = int16_t(12000 * std::sin(2 * M_PI * hz * double(i) / 48000));
    }
    return s;
}

int main() {
    // at speed 1: the same samples
    std::mt19937 random(1);
    std::vector<int16_t> noise(48000 * 2), out;
    for (auto& s : noise) {
        s = int16_t(int(random() % 60000) - 30000);
    }
    TimeStretch same(48000);
    for (size_t i = 0; i < 48000; i += 800) {
        same.put(&noise[i * 2], 800);
        same.take(1, out);
    }
    check(out.size() / 2 > 45000, "speed 1 plays everything but the last piece");
    check(std::equal(out.begin(), out.end(), noise.begin()), "speed 1 changes nothing");

    // slower: longer, the same pitch, no jumps
    for (double speed : {0.6, 0.8, 0.95, 1.1}) {
        for (double hz : {110.0, 440.0, 1330.0}) {
            auto in = tone(48000 * 4, hz);
            TimeStretch slow(48000);
            out.clear();
            for (size_t i = 0; i < 48000 * 4; i += 801) {
                slow.put(&in[i * 2], std::min<size_t>(801, 48000 * 4 - i));
                slow.take(speed, out);
            }
            const double seconds = double(out.size() / 2) / 48000;
            check(std::abs(seconds - 4 / speed) < 0.12, "the length follows the speed");
            int crossings = 0, jump = 0;
            for (size_t i = 1; i < out.size() / 2; ++i) {
                crossings += out[i * 2 - 2] < 0 && out[i * 2] >= 0;
                jump = std::max(jump, std::abs(out[i * 2] - out[i * 2 - 2]));
            }
            check(std::abs(crossings / seconds - hz) < hz * 0.02 + 1, "the pitch stays");
            check(jump < 12000 * 2 * M_PI * hz / 48000 * 1.35 + 40, "no clicks at the joins");
        }
    }

    // changing speed back and forth stays in bounds, and the pace keeps a queue at every speed
    for (double game : {0.65, 0.8, 0.96, 1.0}) {
        TimeStretch stretch(48000);
        SoundPace pace(0.1);
        auto in = tone(48000 * 12, 440);
        double queued = 0, at = 0;
        size_t used = 0;
        int gaps = 0, exact = 0, passes = 0;
        double low = 1, high = 0;
        while (used + 2400 < 48000 * 12) {
            // a heavy frame and two light ones, three fields of sound in all
            for (double share : {0.7, 0.15, 0.15}) {
                const double passed = 0.05 / game * share;
                at += passed;
                queued -= passed;
                if (at > 3) {
                    low = std::min(low, queued);
                }
                if (queued < 0) {
                    gaps += at > 1.5;
                    queued = 0;
                }
                stretch.put(&in[used * 2], 800);
                used += 800;
                out.clear();
                const double speed = pace.speed(800.0 / 48000, passed, queued);
                stretch.take(speed, out);
                exact += at > 3 && speed == 1;
                passes += at > 3;
                queued += double(out.size() / 2) / 48000;
                high = std::max(high, at > 3 ? queued : 0);
                check(queued < 0.3, "sound stays on time");
            }
        }
        std::printf("game %.2f: %d gaps, %d of %d exact, queue %.0f-%.0f ms\n", game, gaps, exact, passes, low * 1000,
                    high * 1000);
        check(gaps == 0, "no gaps after the start");
        check(game < 1 || exact == passes, "a game at full speed is untouched");
    }
    std::puts("time stretch: ok");
}
