#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <map>
#include <iomanip>
#include <sstream>
#include <vector>
#include "launcher/kinetics.hpp"

namespace rgds {
// Half-second samples from the visible part of the Sound banner, then a smooth
// return. The signed minor axis crosses zero as the back of the disc comes into view.
struct BreezeDisc {
    double ratio, roll, glint, strength, lift;

    static BreezeDisc at(double seconds) {
        static constexpr BreezeDisc poses[] = {
            {.85, -30, 55, .96, 0},      {.83, -49, 56, 1, 4},       {.74, -79, 53, .86, 8},
            {.56, -96, 55, .57, 9},      {.30, -106, 60, .19, 3},    {0, -111, 64, 0, -7},
            {-.24, -117, 72, .69, -16},  {-.44, -124, 83, .94, -21}, {-.61, -139, 95, .86, -18},
            {-.72, -155, 110, .73, -14}, {-.78, -163, 115, .73, -9}, {-.81, -165, 124, .91, -4},
            {-.74, -150, 129, 1, 1},     {-.56, -126, 125, .66, 6},  {-.30, -108, 118, .28, 7},
            {0, -97, 105, 0, 3},         {.28, -87, 91, .34, -4},    {.53, -69, 74, .65, -10},
            {.71, -46, 63, .83, -9},     {.81, -29, 57, .92, -5}};
        constexpr int count = sizeof(poses) / sizeof(*poses);
        const double frame = std::fmod(seconds * 2, double(count));
        const int n = int(frame);
        const double t = frame - n;
        auto curve = [&](double BreezeDisc::* field) {
            auto get = [&](int i) {
                return poses[(n + i + count) % count].*field;
            };
            const double a = get(-1), b = get(0), c = get(1), d = get(2);
            return b + .5 * t * (c - a + t * (2 * a - 5 * b + 4 * c - d + t * (3 * (b - c) + d - a)));
        };
        return {curve(&BreezeDisc::ratio), curve(&BreezeDisc::roll), curve(&BreezeDisc::glint),
                std::clamp(curve(&BreezeDisc::strength), 0., 1.), curve(&BreezeDisc::lift)};
    }
};

// The HOME settings preview passes five objects through the front in ten
// seconds. The nearer faces grow and sink a few pixels as they approach.
struct BreezeOrbit {
    double x, y, size, angle, z;

    static BreezeOrbit at(int slot, double seconds) {
        const double a = (seconds - slot * 2.) * .6283185307179586;
        const double z = std::cos(a), lens = 1. / (1. - .225 * z);
        return {-158 * std::sin(a) * lens, 265 + 7 * z, 72 * lens, a, z};
    }
};

// Classic handheld titles hold the face, then turn once every five seconds.
// Frame samples at 6 Hz, from the first departure to the next front pose.
inline double breeze_cartridge_angle(double seconds) {
    constexpr double key[] = {0., .71, 1.43, 1.65, 3.14159265, 4.63, 4.85, 5.57, 6.28318530718};
    const double frame = std::fmod(seconds, 5.) * 6 - 20;
    if (frame <= 0 || frame >= 8) {
        return 0.;
    }
    const int n = int(frame);
    const double t = frame - n;
    const double a = key[std::max(0, n - 1)], b = key[n], c = key[n + 1], d = key[std::min(8, n + 2)];
    // Harmonic mean tangents keep the slow edge-on sections monotonic.
    const double m = 2 * (b - a) * (c - b) / (c - a);
    const double k = 2 * (d - c) * (c - b) / (d - b);
    return b + t * (m + t * (3 * (c - b) - 2 * m - k + t * (m + k - 2 * (c - b))));
}

struct BreezeGame {
    double x, y, roll, yaw, scale;

    static BreezeGame at(std::string_view name, double seconds) {
        uint32_t key = 2166136261u;
        for (unsigned char c : name) {
            key = (key ^ c) * 16777619u;
        }
        const double t = std::max(0., seconds - .28) * (1.25 + ((key >> 8) & 255) / 256.);
        const double wave = std::sin(t), side = (key & 4) ? wave : -wave;
        const double hop = std::max(0., std::sin(2 * t));
        switch (key % 4) {
        case 0: // Bank from side to side
            return {19 * side, -8 * wave * wave, 11 * side, .68 * side, 1};
        case 1: // Hop, then tuck on landing
            return {0, -28 * hop * hop, 8 * side * hop, .32 * side, 1 + .07 * hop};
        case 2: // Sweep forward from the back of an orbit
            return {26 * side, -9 * std::sin(2 * t), -6 * side, -.48 * side, 1 - .09 * (1 - std::cos(t))};
        default: // Rock around the vertical axis
            return {0, -6 * wave, 0, 1.08 * side, 1 + .04 * wave};
        }
    }
};

// Optional per-title choreography. The renderer never opens a game or a theme
// file to read motion. Malformed tracks fall back to the procedural poses.
struct BreezeTrack {
    struct Key {
        int ms;
        BreezeGame pose;
    };

    std::vector<Key> keys;

    static std::map<std::string, BreezeTrack> read(std::istream& input) {
        std::map<std::string, BreezeTrack> tracks;
        std::string line, name;
        for (int n = 0; n < 4096 && std::getline(input, line); ++n) {
            if (line.empty() || line[0] == '#') {
                continue;
            }
            std::istringstream row(line);
            int ms, x, y, roll, yaw, scale;
            if (!(row >> std::quoted(name)) || name.empty() || name.size() > 255) {
                continue;
            }
            auto& keys = tracks[name].keys;
            if (!(row >> ms >> x >> y >> roll >> yaw >> scale) || !(row >> std::ws).eof() || ms < 0 || ms > 60000 ||
                (keys.empty() ? ms != 0 : ms <= keys.back().ms) || x < -90 || x > 90 || y < -24 || y > 12 ||
                roll < -180 || roll > 180 || yaw < -75 || yaw > 75 || scale < 50 || scale > 110 || keys.size() >= 128) {
                // Keep an invalid sentinel so later rows cannot revive a partial track.
                keys = {{60001, {}}};
                continue;
            }
            keys.push_back({ms, {double(x), double(y), double(roll), yaw * .0174532925199433, scale * .01}});
        }
        for (auto it = tracks.begin(); it != tracks.end();) {
            if (it->second.keys.size() < 2) {
                it = tracks.erase(it);
            } else {
                ++it;
            }
        }
        return tracks;
    }

    BreezeGame at(double seconds) const {
        const double ms = std::fmod(std::max(0., seconds - .28) * 1000, keys.back().ms);
        const auto next =
            std::upper_bound(keys.begin(), keys.end(), ms, [](double t, const Key& key) { return t < key.ms; });
        const auto& prev = *(next - 1);
        const double u = (ms - prev.ms) / (next->ms - prev.ms);
        const double w = u * u * (3 - 2 * u);
        auto mix = [&](double BreezeGame::* field) {
            return prev.pose.*field * (1 - w) + next->pose.*field * w;
        };
        return {mix(&BreezeGame::x), mix(&BreezeGame::y), mix(&BreezeGame::roll), mix(&BreezeGame::yaw),
                mix(&BreezeGame::scale)};
    }
};

// The 3DS single row has three focus stops. The cursor changes stops immediately.
// Past the outer stop the strip travels one pitch in roughly ten 60 Hz ticks.
struct BreezeMotion {
    static constexpr int pitch = 168, tile = 140, row = 322;
    static constexpr unsigned travel = 167;
    int first = 0, distance = 0;
    unsigned began = 0;
    size_t previous = 0;
    int previous_bar = -1;

    int window(int active, int count) const {
        return std::clamp(first, std::max(0, active - 2), std::min(active, std::max(0, count - 3)));
    }

    int offset(unsigned now) const {
        const unsigned elapsed = now - began;
        return elapsed >= travel ? 0 : int(std::lround(distance * (1. - double(elapsed) / travel)));
    }

    static int center(int slot, int count) {
        return 320 + slot * pitch - std::min(count - 1, 2) * pitch / 2;
    }

    void select(int from, int to, int count, size_t old_tile, int bar, unsigned now) {
        const int origin = window(from, count);
        first = origin;
        first = window(to, count);
        // Retain the on-screen position during repeats. A wrap jumps to the other end.
        const int shift = first - origin;
        distance = std::abs(shift) > 1 ? 0 : offset(now) + shift * pitch;
        previous = old_tile;
        previous_bar = bar;
        began = now;
    }

    unsigned age(unsigned now) const {
        if (!began) {
            return 1000;
        }
        const unsigned elapsed = now - began;
        return elapsed - std::min(elapsed, distance ? travel : 0u);
    }
};

// The DSi scroll bar: square arrow buttons, a recessed tick track between them
// and a glass grabber over the ticks, all `top` px down the bottom panel's rail.
struct RailGeometry {
    // `control` is the square end button, `grab` the wider glass grabber.
    static constexpr int control = 64, grab = 64, top = 424, height = 56, left = 64, width = 512;
    int window_left, window_width, thumb_left, thumb_width, marker;

    static RailGeometry at(size_t count, double position) {
        double fraction = count > 1 ? std::clamp(position / (count - 1), 0.0, 1.0) : .5;
        int thumb = grab;
        int thumb_x = left + int(std::lround(fraction * (width - thumb))); // flush with the arrow blocks at the ends
        int window = std::clamp(width * 3 / std::max(1, int(count)), thumb + 8, width);
        int window_x = std::clamp(thumb_x + thumb / 2 - window / 2, left, left + width - window);
        return {window_x, window, thumb_x, thumb, left + int(std::lround(fraction * (width - 4)))};
    }
};

// Interruptible press/release easing. The control stays still once settled.
struct RailPress {
    bool held = false;
    double from = 0;
    unsigned began = 0;

    double value(unsigned now, bool animations = true) const {
        if (!animations) {
            return held ? 1 : 0;
        }
        double t = std::min(1.0, (now - began) / (held ? 100.0 : 180.0));
        return from + ((held ? 1.0 : 0.0) - from) * (1 - std::pow(1 - t, 3));
    }

    bool set(bool next, unsigned now, bool animations) {
        if (next == held) {
            return false;
        }
        from = value(now, animations);
        held = next;
        began = now;
        if (held) {
            from = std::max(.18, from); // Visible on the very first touch frame.
        }
        return true;
    }

    bool animating(unsigned now, bool animations) const {
        return animations && now - began < (held ? 100u : 180u) && std::abs(from - (held ? 1 : 0)) > .001;
    }
};

struct Carousel {
    double position = 0, from = 0, target = 0;
    unsigned began = 0;
    bool moving = false, dragging = false, moved = false, range = false;
    int start_x = 0, last_x = 0, start_y = 0;
    double range_left = 106;
    int range_width = 428;
    double start_position = 0;
    static constexpr double spacing = 136;
    double item_spacing = spacing;
    // Items that come round again without an end (Home with enough tiles), or 0. The position may then run past either
    // end while it moves; it is brought back into the list once it rests.
    int loop = 0;
    static constexpr size_t loop_from = 6; // fewer would show the same tile twice

    size_t item(long index) const { return loop ? size_t((index % loop + loop) % loop) : size_t(std::max(0L, index)); }

    // How far an item is from the middle, the short way round.
    double distance(double index) const {
        const double away = index - position;
        return loop ? away - loop * std::round(away / loop) : away;
    }

    double place() const { return loop ? position - loop * std::floor(position / loop) : position; }

    // A tween's length grows with the distance, so a hard flick across many items reads as a coast.
    unsigned duration = 190;
    FingerSpeed speed; // items per ms while a finger drags

    void reset(size_t selected) {
        position = from = target = static_cast<double>(selected);
        moving = false;
    }

    void select(size_t selected, unsigned now) {
        if (!moving) {
            position = place();
        }
        from = position;
        target = loop ? position + distance(double(selected)) : static_cast<double>(selected);
        began = now;
        duration = 190 + 40 * unsigned(std::clamp(std::abs(from - target) - 1, 0.0, 8.0));
        moving = std::abs(from - target) > 0.001;
    }

    bool update(unsigned now) {
        if (!moving) {
            return false;
        }
        double t = std::min(1.0, (now - began) / double(duration));
        position = from + (target - from) * (1 - std::pow(1 - t, 3));
        if (t >= 1) {
            position = target;
            position = target = place();
            moving = false;
        }
        return true;
    }

    void sync_input(unsigned now) {
        if (!dragging) {
            update(now);
        }
    }

    void down(int x, int y, bool seek, unsigned now, int seek_left = 106, int seek_width = 428) {
        // Input can arrive after a stalled frame. Advance wall-clock animation
        // before freezing its position for hit testing or the start of a drag.
        sync_input(now);
        dragging = true;
        moved = false;
        range = seek;
        range_left = seek_left;
        range_width = std::max(1, seek_width);
        start_x = last_x = x;
        start_y = y;
        start_position = position;
        moving = false;
        speed.reset();
        speed.add(now, position);
    }

    // After a drag moved `position`: remembers where the finger has it, for the flick at the lift.
    void sample(unsigned now) { speed.add(now, position); }

    // Where a lifted finger leaves the carousel: the nearest item, unless it was a hard flick, which coasts on.
    size_t flick_target(unsigned now, size_t count) const {
        if (!count) {
            return 0;
        }
        const double pixels = range ? 0 : speed.estimate(now) * item_spacing; // px per ms
        double landing = position;
        if (std::abs(pixels) > FingerSpeed::hard_flick) {
            double coast = 1.5 + (std::min(std::abs(pixels), 8.0) - FingerSpeed::hard_flick) * 2;
            if (loop) {
                coast = std::min(coast, loop / 2.0 - 1); // select() goes the short way round
            }
            landing += std::copysign(coast, pixels);
        }
        if (loop) {
            return item(std::llround(landing));
        }
        return static_cast<size_t>(std::llround(std::clamp(landing, 0.0, double(count - 1))));
    }

    void seek_down(int x, int y, size_t count, unsigned now) {
        sync_input(now);
        position = place();
        const auto rail = RailGeometry::at(count, position);
        const int travel = RailGeometry::width - rail.thumb_width;
        // Retain the exact grab point, including subpixel position, so touching
        // either edge of the thumb does not change the current selection.
        const bool grabbed = x >= rail.thumb_left && x < rail.thumb_left + rail.thumb_width;
        down(x, y, true, now, RailGeometry::left + rail.thumb_width / 2, travel);
        if (grabbed) {
            range_left = x - (count > 1 ? position / (count - 1) : 0) * travel;
        }
    }

    size_t drag(int x, size_t count) {
        last_x = x;
        moved = moved || std::abs(x - start_x) > 8;
        if (!count) {
            return 0;
        }
        if (loop && !range) {
            position = start_position + (start_x - x) / item_spacing;
            return item(std::llround(position));
        }
        position = range
                       ? std::clamp((x - range_left) / double(range_width), 0.0, 1.0) * (count - 1)
                       : std::clamp(start_position + (start_x - x) / item_spacing, 0.0, static_cast<double>(count - 1));
        return static_cast<size_t>(std::llround(position));
    }

    size_t tapped(int x, size_t count) const {
        if (!count) {
            return 0;
        }
        auto index = static_cast<long>(std::llround(position + (x - 320) / item_spacing));
        return loop ? item(index) : static_cast<size_t>(std::clamp(index, 0L, static_cast<long>(count) - 1));
    }
};
}
