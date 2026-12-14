#pragma once
// The Control Center's own symbols. Each is a shape in a 24 x 24 box, described once as a distance (the way
// music_glyphs.hpp does it): the rich icon style paints it smooth at the panel's pixels, the pixel style reads a 12 x
// 12 grid from it, with a hand-drawn grid where sampling alone cannot keep a detail. Until 2026-12-07 the shade
// borrowed Settings' symbols, so a chip stood for Settings, a download arrow for USB and a sparkle for menu sounds,
// and the same pictures meant other things a page away. These belong to the shade only. Solid bodies with details
// punched out, the same weight throughout. No SDL: the launcher turns coverage into textures.
#include "launcher/music_glyphs.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace rgds {
enum class CcGlyph {
    Bell,          // Mute, off: sounds play
    BellOff,       // Mute, on: a bell struck through
    Moon,          // Dark look: a crescent and a star
    GaugeSaver,    // Power modes: one gauge, its needle and lit arc by mode
    GaugeBalanced, //
    GaugePerform,  //
    Airplane,      // nose up and to the right
    Sharing,       // File sharing: a folder carrying a Wi-Fi mark
    Usb,           // the USB trident
    Haptics,       // a two-screen handheld shaking
    Sounds,        // Menu sounds & music: a note sending out sound
    Nearby,        // radar rings, two friends on the outer one
    Screenshot,    // both screens between viewfinder corners
    Gear,          // Settings
    Power,         // the power symbol: the Power menu and Shut down
    Sleep,         // two Zs
    Restart,       // a clockwise arrow round
    Sun,           // Brightness
    Wifi,          //
    Bluetooth,     // the music player's rune
    Beam,          // the music player's beam
    Storage,       // an SD card
    Speaker,       // the music player's speaker: Volume
    Note,          // the music player's note: Music
    Count
};

namespace cc_shape {
using music_shape::box;
using music_shape::circle;
using music_shape::line;
using music_shape::P;
using music_shape::quad;
using music_shape::segment;
using music_shape::triangle;

constexpr float pi = 3.14159265f;

inline P rotate(P p, P centre, float degrees) {
    const float a = degrees * pi / 180, c = std::cos(a), s = std::sin(a);
    const float x = p.x - centre.x, y = p.y - centre.y;
    return {centre.x + x * c + y * s, centre.y - x * s + y * c};
}

inline P on_circle(P centre, float radius, float degrees) {
    const float a = degrees * pi / 180;
    return {centre.x + std::cos(a) * radius, centre.y + std::sin(a) * radius};
}

// A stroke along a circle from `from` to `to` degrees (clockwise on screen, y down), round at both ends.
inline float arc(P p, P centre, float radius, float from, float to, float width) {
    float a = std::atan2(p.y - centre.y, p.x - centre.x) * 180 / pi - from;
    a -= std::floor(a / 360) * 360;
    if (a <= to - from) {
        return std::fabs(circle(p, centre, radius)) - width / 2;
    }
    return std::min(circle(p, on_circle(centre, radius, from), width / 2),
                    circle(p, on_circle(centre, radius, to), width / 2));
}

// Cut `hole` out of `shape`, with `gap` units of air around it.
inline float punch(float shape, float hole, float gap = 0) {
    return std::max(shape, -(hole - gap));
}

inline float bell(P p) {
    float d = std::min(circle(p, {12, 10.4f}, 6.2f), quad(p, {5.8f, 10.4f}, {18.2f, 10.4f}, {19.6f, 17}, {4.4f, 17}));
    d = std::max(d, p.y - 17.4f);
    d = std::min(d, box(p, {12, 17.2f}, {9, 1.25f}, 1.25f));                 // the rim
    d = std::min(d, circle(p, {12, 3.6f}, 1.6f));                            // the loop on top
    return std::min(d, punch(circle(p, {12, 20.2f}, 2.3f), p.y - 19.2f, 0)); // the clapper below the rim
}

inline float gauge(P p, float needle) {
    const P hub{12, 14};
    // The track: a thin ring with its gap at the bottom; the lit part up to the needle is full weight.
    float d = arc(p, hub, 9, 135, 405, 1.3f);
    d = std::min(d, arc(p, hub, 9, 135, needle, 2.6f));
    const P tip = on_circle(hub, 6.6f, needle);
    d = std::min(d, segment(p, hub, tip, 2.3f));
    return std::min(d, circle(p, hub, 2.5f));
}

inline float airplane(P p) {
    p = rotate(p, {12, 12}, 45);                       // drawn nose up, then turned to fly to the upper right
    const float x = std::fabs(p.x - 12), y = p.y - 12; // symmetric about the fuselage
    const P q{x, y};
    float d = segment(q, {0, -9.6f}, {0, 8.6f}, 3.2f);                           // the fuselage
    d = std::min(d, quad(q, {0, -3.4f}, {10.2f, 2}, {10.2f, 4.2f}, {0, 1.6f}));  // a wing
    return std::min(d, quad(q, {0, 5.6f}, {4.4f, 8.4f}, {4.4f, 10}, {0, 8.8f})); // the tail
}

inline float wifi_mark(P p, P base, float scale, float width) {
    float d = circle(p, base, 1.25f * scale);
    for (const float radius : {4.4f, 8.2f}) {
        d = std::min(d, arc(p, base, radius * scale, 225, 315, width));
    }
    return d;
}

inline float sun(P p) {
    float d = circle(p, {12, 12}, 4.4f);
    for (int i = 0; i < 8; i++) {
        d = std::min(d, segment(p, on_circle({12, 12}, 7.4f, i * 45.f), on_circle({12, 12}, 9.6f, i * 45.f), 2.3f));
    }
    return d;
}

inline float distance(CcGlyph glyph, float x, float y) {
    const P p{x, y};
    switch (glyph) {
    case CcGlyph::Bell:
        return bell(p);
    case CcGlyph::BellOff: {
        const P a{4, 3.4f}, b{20, 20.6f};
        return std::min(punch(bell(p), segment(p, a, b, 2.2f), 1.7f), segment(p, a, b, 2.2f));
    }
    case CcGlyph::Moon: {
        float d = punch(circle(p, {11, 13}, 8.6f), circle(p, {16.4f, 7.8f}, 7));
        // A four-pointed star in the bite, and a speck beside it.
        const float sx = std::fabs(p.x - 18.4f), sy = std::fabs(p.y - 5);
        d = std::min(d, (sx + sy * 3.2f - 3.6f) * .3f);
        d = std::min(d, (sx * 3.2f + sy - 3.6f) * .3f);
        return std::min(d, circle(p, {20.6f, 11.2f}, 1.1f));
    }
    case CcGlyph::GaugeSaver:
        return gauge(p, 215);
    case CcGlyph::GaugeBalanced:
        return gauge(p, 270);
    case CcGlyph::GaugePerform:
        return gauge(p, 325);
    case CcGlyph::Airplane:
        return airplane(p);
    case CcGlyph::Sharing: {
        float d = std::min(box(p, {12, 13.6f}, {9.6f, 7}, 2), box(p, {7.4f, 6.8f}, {5, 2.4f}, 1.4f));
        return punch(d, wifi_mark(p, {12, 18.2f}, .95f, 1.9f), .1f);
    }
    case CcGlyph::Usb: {
        float d = segment(p, {12, 5}, {12, 19}, 2.1f);
        d = std::min(d, triangle(p, {12, 1.2f}, {8.8f, 6}, {15.2f, 6}));
        d = std::min(d, circle(p, {12, 19.6f}, 2.8f));
        d = std::min(d, line(p, {{12, 16.2f}, {6.4f, 12.4f}, {6.4f, 9.4f}}, 2.1f));
        d = std::min(d, circle(p, {6.4f, 8.4f}, 2.1f));
        d = std::min(d, line(p, {{12, 13.6f}, {17.6f, 10.6f}, {17.6f, 8.8f}}, 2.1f));
        return std::min(d, box(p, {17.6f, 7.6f}, {1.9f, 1.9f}, .3f));
    }
    case CcGlyph::Haptics: {
        float d = box(p, {12, 12}, {5.4f, 9.6f}, 2.2f);
        d = punch(d, box(p, {12, 7.4f}, {3.3f, 2.9f}, .7f));
        d = punch(d, box(p, {12, 16.6f}, {3.3f, 2.9f}, .7f));
        d = punch(d, box(p, {12, 12}, {6, .35f}, 0)); // the hinge
        for (const float side : {-1.f, 1.f}) {
            const float o = 12 + side * 9;
            d = std::min(
                d, line(p, {{o, 6.6f}, {o + side * 1.8f, 9.3f}, {o, 12}, {o + side * 1.8f, 14.7f}, {o, 17.4f}}, 1.8f));
        }
        return d;
    }
    case CcGlyph::Sounds: {
        float d = circle(p, {5.8f, 17.4f}, 3.2f);
        d = std::min(d, segment(p, {8.1f, 4.2f}, {8.1f, 17}, 2.1f));
        d = std::min(d, line(p, {{8.1f, 4.2f}, {11.6f, 6.6f}, {12, 10}}, 2.1f));
        for (const float radius : {4.6f, 8.8f}) {
            d = std::min(d, arc(p, {12.6f, 13.6f}, radius, -42, 42, 2.1f));
        }
        return d;
    }
    case CcGlyph::Nearby: {
        const P c{12, 12};
        float d = circle(p, c, 2.4f);
        d = std::min(d, std::fabs(circle(p, c, 6)) - .95f);
        float outer = std::fabs(circle(p, c, 10)) - .95f;
        const P a = on_circle(c, 10, -38), b = on_circle(c, 10, 148);
        outer = punch(outer, std::min(circle(p, a, 2.6f), circle(p, b, 2.6f)), 1.4f);
        return std::min({d, outer, circle(p, a, 2.6f), circle(p, b, 2.6f)});
    }
    case CcGlyph::Screenshot: {
        float d = 1e9f;
        for (int corner = 0; corner < 4; corner++) {
            const float sx = corner % 2 ? 1.f : -1.f, sy = corner / 2 ? 1.f : -1.f;
            d = std::min(
                d,
                line(p,
                     {{12 + sx * 9.6f, 12 + sy * 5}, {12 + sx * 9.6f, 12 + sy * 9.6f}, {12 + sx * 5, 12 + sy * 9.6f}},
                     2.1f));
        }
        d = std::min(d, box(p, {12, 9.2f}, {4.4f, 2.5f}, .9f));
        return std::min(d, box(p, {12, 14.8f}, {4.4f, 2.5f}, .9f));
    }
    case CcGlyph::Gear: {
        const P c{12, 12};
        float d = circle(p, c, 7.4f);
        for (int i = 0; i < 8; i++) {
            const P q = rotate(p, c, i * 45.f + 22.5f);
            d = std::min(d, box(q, {12, 3.4f}, {2.1f, 2.4f}, .7f));
        }
        return punch(d, circle(p, c, 3.1f));
    }
    case CcGlyph::Power:
        return std::min(arc(p, {12, 13}, 8, -55, 235, 2.5f), segment(p, {12, 2.4f}, {12, 11.6f}, 2.5f));
    case CcGlyph::Sleep:
        return std::min(line(p, {{10.4f, 10.2f}, {20.4f, 10.2f}, {10.4f, 20.4f}, {20.4f, 20.4f}}, 2.4f),
                        line(p, {{3.6f, 3.4f}, {9.2f, 3.4f}, {3.6f, 9}, {9.2f, 9}}, 2));
    case CcGlyph::Restart: {
        const P c{12, 12.8f};
        const float r = 7.8f, end = 245;
        const P tip = on_circle(c, r, end), t{-std::sin(end * pi / 180), std::cos(end * pi / 180)},
                n{std::cos(end * pi / 180), std::sin(end * pi / 180)};
        const float head = std::min(triangle(p, {tip.x + t.x * 3.6f, tip.y + t.y * 3.6f},
                                             {tip.x - t.x * 1.4f + n.x * 4, tip.y - t.y * 1.4f + n.y * 4},
                                             {tip.x - t.x * 1.4f - n.x * 4, tip.y - t.y * 1.4f - n.y * 4}),
                                    1e9f);
        return std::min(arc(p, c, r, -35, end - 8, 2.4f), head);
    }
    case CcGlyph::Sun:
        return sun(p);
    case CcGlyph::Wifi:
        return wifi_mark(p, {12, 19.4f}, 1.62f, 2.5f);
    case CcGlyph::Bluetooth:
        return music_glyph_distance(MusicGlyph::Bluetooth, x, y);
    case CcGlyph::Beam:
        return music_glyph_distance(MusicGlyph::Beam, x, y);
    case CcGlyph::Speaker:
        return music_glyph_distance(MusicGlyph::Speaker, x, y);
    case CcGlyph::Note:
        return music_glyph_distance(MusicGlyph::Note, x, y);
    case CcGlyph::Storage: {
        float d = box(p, {12, 12}, {7.6f, 9.8f}, 1.8f);
        d = punch(d, triangle(p, {3, 1}, {11.2f, 1}, {3, 7.8f}));
        for (int i = 0; i < 4; i++) {
            d = punch(d, box(p, {9.6f + i * 2.9f, 5.6f}, {.75f, 2}, .3f));
        }
        return d;
    }
    default:
        return 1e9f;
    }
}
} // namespace cc_shape

// Coverage (0-255) of the symbol drawn `size` pixels square, a little supersampled so small sizes keep their gaps.
inline std::vector<uint8_t> cc_glyph_coverage(CcGlyph glyph, int size) {
    std::vector<uint8_t> out(size_t(size) * size_t(size));
    const float unit = 24.f / float(size);
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            float sum = 0;
            for (const float oy : {.25f, .75f}) {
                for (const float ox : {.25f, .75f}) {
                    const float d = cc_shape::distance(glyph, (float(x) + ox) * unit, (float(y) + oy) * unit) / unit;
                    sum += std::clamp(.5f - d * 2, 0.f, 1.f);
                }
            }
            out[size_t(y) * size_t(size) + size_t(x)] = uint8_t(std::lround(sum / 4 * 255));
        }
    }
    return out;
}

// The pixel style's 12 x 12 grids, '#' ink and '+' half-tone, drawn by hand: at 12 cells a sampled shape loses the
// punched details that make these readable.
inline std::string_view cc_glyph_pixels(CcGlyph glyph) {
    switch (glyph) {
    case CcGlyph::Bell:
        return ".....##....."
               "....####...."
               "...######..."
               "..########.."
               "..########.."
               "..########.."
               "..########.."
               ".##########."
               "############"
               "............"
               "....####...."
               ".....##.....";
    case CcGlyph::BellOff:
        return "#....##....."
               ".#..####...."
               "..#.#####..."
               "...#.#####.."
               "..#.#.####.."
               "..##.#.###.."
               "..###.#.##.."
               ".#####.#.##."
               "#######.#.##"
               ".........#.."
               "....####..#."
               ".....##....#";
    case CcGlyph::Moon:
        return "...###...#.."
               ".####...###."
               ".###.....#.."
               "###........."
               "###.......#."
               "###........."
               "###........#"
               "####......##"
               ".####...###."
               ".#########.."
               "...#####...."
               "............";
    case CcGlyph::GaugeSaver:
        return "....++++...."
               "..++....++.."
               ".+........+."
               ".+.#......+."
               "#...#......+"
               "#....##....+"
               "#....##....+"
               ".#........+."
               ".#........+."
               "..#......+.."
               "............"
               "............";
    case CcGlyph::GaugeBalanced:
        return "....##++...."
               "..##....++.."
               ".#........+."
               ".#...##...+."
               "#....##....+"
               "#....##....+"
               "#....##....+"
               ".#........+."
               ".#........+."
               "..#......+.."
               "............"
               "............";
    case CcGlyph::GaugePerform:
        return "....####...."
               "..##....##.."
               ".#........#."
               ".#......#.#."
               "#......#...#"
               "#....##....+"
               "#....##....+"
               ".#........+."
               ".#........+."
               "..#......+.."
               "............"
               "............";
    case CcGlyph::Airplane:
        return "............"
               "..........#."
               "........###."
               ".#########.."
               "...######..."
               "....#####..."
               "....#####..."
               ".########..."
               "..###..##..."
               "..###...#..."
               "....#...#..."
               "............";
    case CcGlyph::Sharing:
        return "............"
               "####........"
               "############"
               "############"
               "###......###"
               "##.######.##"
               "####....####"
               "###.####.###"
               "############"
               "#####..#####"
               "############"
               "............";
    case CcGlyph::Usb:
        return ".....##....."
               "....####...."
               "...######..."
               ".##..##..##."
               ".##..##..##."
               "..#..##..#.."
               "..#..##.#..."
               "...#.###...."
               "....###....."
               ".....##....."
               "....####...."
               ".....##.....";
    case CcGlyph::Haptics:
        return "...######..."
               "...#++++#..."
               ".#.#++++#.#."
               "#..#++++#..#"
               ".#.######.#."
               "............"
               ".#.######.#."
               "#..#++++#..#"
               ".#.#++++#.#."
               "...#++++#..."
               "...######..."
               "............";
    case CcGlyph::Sounds:
        return "..##........"
               "..#.#......."
               "..#..#...#.."
               "..#..#....#."
               "..#....#..#."
               "..#.....#..#"
               "..#.....#..#"
               "..#.....#..#"
               ".##....#..#."
               "###.......#."
               "##.......#.."
               "............";
    case CcGlyph::Nearby:
        return "....####...."
               "..##.....##."
               ".#.......##."
               ".#..####...."
               "#..#....#..#"
               "#..#.##.#..#"
               "#..#.##.#..#"
               "...#....#..#"
               ".##.####..#."
               ".##.......#."
               "...#....##.."
               "....####....";
    case CcGlyph::Screenshot:
        return "###......###"
               "#..........#"
               "#..######..#"
               "...######..."
               "...######..."
               "............"
               "...######..."
               "...######..."
               "#..######..#"
               "#..........#"
               "###......###"
               "............";
    case CcGlyph::Gear:
        return ".....##....."
               ".##.####.##."
               ".##########."
               "..###..###.."
               "####....####"
               "###......###"
               "###......###"
               "####....####"
               "..###..###.."
               ".##########."
               ".##.####.##."
               ".....##.....";
    case CcGlyph::Power:
        return ".....##....."
               ".##..##..##."
               ".#...##...#."
               "#....##....#"
               "#....##....#"
               "#..........#"
               "#..........#"
               "#..........#"
               ".#........#."
               ".##......##."
               "...######..."
               "............";
    case CcGlyph::Sleep:
        return "####........"
               "...#........"
               "..#........."
               ".#.........."
               "####........"
               "....#######."
               "........##.."
               ".......##..."
               "......##...."
               ".....##....."
               "....#######."
               "............";
    case CcGlyph::Restart:
        return ".....##....."
               "...#####...."
               ".##..##....."
               ".#.........."
               "#..........."
               "#.........#."
               "#..........#"
               "#..........#"
               "#..........#"
               ".#........#."
               ".##......##."
               "...######...";
    case CcGlyph::Sun:
        return ".....##....."
               ".#...##...#."
               "..#......#.."
               "....####...."
               "...######..."
               "##.######.##"
               "##.######.##"
               "...######..."
               "....####...."
               "..#......#.."
               ".#...##...#."
               ".....##.....";
    case CcGlyph::Wifi:
        return "............"
               "...######..."
               ".##......##."
               "#...####...#"
               "..##....##.."
               ".#..####..#."
               "...#....#..."
               ".....##....."
               "....####...."
               ".....##....."
               "............"
               "............";
    case CcGlyph::Storage:
        return "....#######."
               "...#.#.#.##."
               "..##.#.#.##."
               ".##########."
               ".##########."
               ".##########."
               ".##########."
               ".##########."
               ".##########."
               ".##########."
               ".##########."
               "............";
    default:
        return {};
    }
}

// What the pixel style draws: the hand-drawn grid, or for the music player's symbols the grid they already have.
inline std::string cc_glyph_grid(CcGlyph glyph) {
    switch (glyph) {
    case CcGlyph::Bluetooth:
        return music_glyph_pixels(MusicGlyph::Bluetooth);
    case CcGlyph::Beam:
        return music_glyph_pixels(MusicGlyph::Beam);
    case CcGlyph::Speaker:
        return music_glyph_pixels(MusicGlyph::Speaker);
    case CcGlyph::Note:
        return music_glyph_pixels(MusicGlyph::Note);
    default:
        return std::string(cc_glyph_pixels(glyph));
    }
}
} // namespace rgds
