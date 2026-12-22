#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>

namespace rgds {
// A signature reveals native pixels along the short edge of each strip.
// A single interval per strip bounds rendering work and doubles as the touch mask.
struct ThemeMotion {
    enum class Shape {
        Core, Tide, Express, Shutter, Ripple, Petals, Race, Envelope, Curtains, Crown,
        Pixels, Groove, Orbit, Peaks, Leaves, Binding, Neon, Splash, Scan
    };
    std::string_view id;
    const char* title;
    Shape shape;
    bool horizontal = false;

    std::string_view key() const { return id.empty() ? "core" : id; }

    struct Band {
        int first, last;
    };

    Band band(double u, double progress, bool back, double bias = 0) const {
        const int length = horizontal ? 640 : 480;
        const double p = back ? 1 - progress : progress;
        // Pull the crest gently towards the input without moving the end points.
        const double position = u + bias * u * (1 - u);
        const double d = std::abs(2 * position - 1);
        constexpr double turn = 6.283185307179586;
        const int lane = int(u * 10);
        // Give each strip its own launch and landing. A positive bow leads
        // through the middle of the stroke, a negative one gathers speed.
        double launch = 0, early = 0, bow = 0, origin = 0;
        using S = Shape;
        switch (shape) {
        case S::Core: // The point opens at the hinge and rounds off at the sides.
            launch = .37 * d;
            early = .19 * (1 - d);
            bow = .4 * (1 - d);
            break;
        case S::Tide:
            origin = 1;
            launch = .12 * (1 + std::sin(turn * position));
            early = .1 * (1 + std::cos(turn * position));
            bow = .28 * std::sin(2 * turn * position);
            break;
        case S::Express: // A rounded nose followed by a level carriage.
            launch = .28 * d * d + .035 * (lane % 2);
            early = .16 * (1 - d);
            bow = .32;
            break;
        case S::Shutter:
            origin = lane % 2;
            launch = .26 * d;
            early = .2 * d;
            bow = -.28;
            break;
        case S::Ripple:
            origin = .5;
            launch = .39 * d;
            early = .18 * (1 - d);
            bow = .32 * std::cos(3 * turn * d);
            break;
        case S::Petals: {
            const double bloom = .5 + .5 * std::cos(5 * turn * position);
            origin = .5 + .1 * std::sin(turn * position);
            launch = .26 * bloom + .12 * d;
            early = .13 * (1 - bloom);
            bow = .52;
            break;
        }
        case S::Race:
            origin = 1;
            launch = .19 * (lane % 2) + .14 * position;
            early = .18 * (1 - position);
            bow = -.54;
            break;
        case S::Envelope:
            launch = .42 * (1 - d);
            early = .2 * (1 - d);
            bow = .58 * d;
            break;
        case S::Curtains:
            origin = .5;
            launch = .24 * position * position;
            early = .14 * (1 - position);
            bow = .32 * std::sin(turn * position);
            break;
        case S::Crown:
            origin = 1;
            launch = .32 * std::abs(std::sin(1.5 * turn * position)) + .12 * d;
            early = .19 * (1 - d);
            bow = .36;
            break;
        case S::Pixels:
            launch = .043 * ((lane * 7) % 10);
            early = .025 * ((lane * 3) % 7);
            origin = 1;
            break;
        case S::Groove: // A record opens in chords, with fine concentric grooves.
            origin = .5;
            launch = .43 * d * d;
            early = .21 * (1 - d * d);
            bow = .12 * std::sin(6 * turn * d);
            break;
        case S::Orbit:
            origin = .5 + .29 * std::sin(turn * position);
            launch = .19 * position;
            early = .19 * (1 - position);
            bow = .44 * std::cos(turn * position);
            break;
        case S::Peaks:
            origin = 1;
            launch = .29 * d + .15 * std::abs(std::sin(2.5 * turn * position));
            early = .18 * (1 - d);
            bow = -.3;
            break;
        case S::Leaves:
            launch = .26 * position + .12 * std::abs(std::cos(2 * turn * position));
            origin = position < .5 ? 0 : 1;
            bow = .44 * std::sin(3 * turn * position);
            break;
        case S::Binding: // Lift from the bottom corner and roll toward the spine.
            origin = 1;
            launch = .28 * (1 - position) * (1 - position);
            early = .24 * position * position;
            bow = .54 * (1 - d * d);
            break;
        case S::Neon:
            origin = .5;
            launch = .36 * (1 - d);
            early = .22 * d;
            bow = -.24;
            break;
        case S::Splash:
            origin = 1;
            launch = .24 * d + .1 * (1 - std::cos(4 * turn * position));
            early = .1 * (1 + std::cos(2 * turn * position));
            bow = .5 * (1 - d);
            break;
        case S::Scan:
            launch = .38 * position;
            early = .28 * (1 - position);
            break;
        }
        launch = std::max(0., launch + .11 * bias * (u - .5));
        const double t = std::clamp((p - launch) / (1 - launch - early), 0., 1.);
        // Shape the boundary only. These curves stay monotone so a revealed
        // control cannot disappear under a second wave during the same tap.
        double width = t + bow * t * (1 - t);
        if (shape == S::Pixels || shape == S::Scan) {
            const double steps = shape == S::Pixels ? 12 : 24;
            width -= .9 * std::sin(turn * steps * t) / (turn * steps);
        } else if (shape == S::Ripple || shape == S::Tide || shape == S::Splash) {
            width += .09 * t * (1 - t) * std::sin(turn * (2 * t - 3 * d));
        }
        const int size = int(std::lround(width * length));
        const int start = int(std::lround((length - size) * origin));
        return {start, start + size};
    }
};

using MotionShape = ThemeMotion::Shape;
inline constexpr std::array<ThemeMotion, 19> theme_motions{{
    {"", "Core Pulse", MotionShape::Core},
    {"crystal", "Rising Tide", MotionShape::Tide},
    {"express", "Passing Train", MotionShape::Express, true},
    {"film", "Shutter", MotionShape::Shutter, true},
    {"koi", "Pond Ripples", MotionShape::Ripple},
    {"pals", "Petal Pop", MotionShape::Petals},
    {"pit", "Starting Grid", MotionShape::Race, true},
    {"post", "Envelope Fold", MotionShape::Envelope},
    {"room", "Curtains", MotionShape::Curtains, true},
    {"royal", "Coronation", MotionShape::Crown},
    {"shell", "Pixel Steps", MotionShape::Pixels},
    {"sideb", "Vinyl Groove", MotionShape::Groove, true},
    {"stars", "Orbit", MotionShape::Orbit},
    {"summit", "Ridgeline", MotionShape::Peaks},
    {"sunfruit", "Falling Leaves", MotionShape::Leaves},
    {"tactile", "Page Turn", MotionShape::Binding, true},
    {"violet", "Neon Split", MotionShape::Neon, true},
    {"yuzu", "Pool Splash", MotionShape::Splash},
    {"zerotrace", "Data Scan", MotionShape::Scan, true},
}};

inline const ThemeMotion& theme_motion(std::string_view id) {
    for (const auto& motion : theme_motions) {
        if (motion.id == id) {
            return motion;
        }
    }
    return theme_motions.front();
}
}
