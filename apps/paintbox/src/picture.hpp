// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Paintbox's picture and every way paint lands on it. The picture is 640x480 (the top panel's own size, so the top
// panel shows it pixel for pixel), bytes R, G, B, A as play::Canvas keeps them, always opaque.
//
// The Album's photo desk (src/launcher/photo_mode.hpp) lends its inks, rainbow, pixel stamps, hearts and stars and
// its lenses; this file adds what a paint program needs on top: an anti-aliased brush that never builds up at its
// own overlaps (a stroke keeps a coverage mask over the picture as it was), the spray can, a bucket that also
// recolours the soft edge of a line (so no white halo is left), shapes, mirror drawing and colouring pages.
#include "launcher/photo_mode.hpp"
#include "ui/canvas.hpp"
#include "ui/kit.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <random>
#include <vector>

namespace pb {

using photo::alpha;
using photo::blue;
using photo::green;
using photo::H;
using photo::red;
using photo::rgba;
using photo::W;
constexpr int N = W * H;
using Pixels = std::vector<uint32_t>;

// A pixel rectangle [x0, x1) x [y0, y1) of the picture.
struct Rect {
    int x0 = W, y0 = H, x1 = 0, y1 = 0;

    bool empty() const { return x1 <= x0 || y1 <= y0; }

    int w() const { return std::max(0, x1 - x0); }

    int h() const { return std::max(0, y1 - y0); }

    void add(int ax0, int ay0, int ax1, int ay1) {
        ax0 = std::max(0, ax0), ay0 = std::max(0, ay0), ax1 = std::min(W, ax1), ay1 = std::min(H, ay1);
        if (ax1 <= ax0 || ay1 <= ay0) {
            return;
        }
        x0 = std::min(x0, ax0), y0 = std::min(y0, ay0), x1 = std::max(x1, ax1), y1 = std::max(y1, ay1);
    }

    void add(const Rect& r) {
        if (!r.empty()) {
            add(r.x0, r.y0, r.x1, r.y1);
        }
    }

    static Rect all() { return {0, 0, W, H}; }
};

// a to b by t of 255.
inline uint32_t mix(uint32_t a, uint32_t b, int t) {
    if (t >= 255) {
        return b | 0xFF000000u;
    }
    if (t <= 0) {
        return a | 0xFF000000u;
    }
    const int k = 255 - t;
    return rgba((red(a) * k + red(b) * t + 127) / 255, (green(a) * k + green(b) * t + 127) / 255,
                (blue(a) * k + blue(b) * t + 127) / 255);
}

// How far apart two colours are: the sum of the channels' differences (0..765).
inline int distance(uint32_t a, uint32_t b) {
    return std::abs(red(a) - red(b)) + std::abs(green(a) - green(b)) + std::abs(blue(a) - blue(b));
}

inline play::Rgb to_rgb(uint32_t v) {
    return play::Rgb::from_px(v);
}

// ---- the palette ---------------------------------------------------------------------------------------------------
// Twelve paints (the photo desk's eight and four more: peach for faces, brown, sky and purple), the rainbow and the
// colour picked with the dropper.
inline constexpr int paint_count = 12, rainbow_slot = 12, picked_slot = 13, slot_count = 14;

// Built at compile time (photo::rgba is not constexpr): R in the low byte, opaque.
constexpr uint32_t opaque(uint32_t r, uint32_t g, uint32_t b) {
    return r | g << 8 | b << 16 | 0xFF000000u;
}

inline constexpr std::array<uint32_t, paint_count> paints = {
    opaque(34, 28, 28),    opaque(255, 255, 255), opaque(250, 200, 160), opaque(140, 90, 56),
    opaque(232, 56, 64),   opaque(250, 140, 40),  opaque(255, 212, 50),  opaque(60, 184, 92),
    opaque(110, 200, 245), opaque(56, 104, 224),  opaque(150, 90, 220),  opaque(248, 140, 182)};
inline constexpr std::array<const char*, slot_count> slot_names = {"Black",  "White",  "Peach",   "Brown",      "Red",
                                                                   "Orange", "Yellow", "Green",   "Sky",        "Blue",
                                                                   "Purple", "Pink",   "Rainbow", "Your colour"};

using photo::rainbow;

// ---- mirror drawing ------------------------------------------------------------------------------------------------
enum class Sym {
    Off,
    Mirror,
    Four,
    Kaleido,
    Count
};
inline constexpr std::array<const char*, size_t(Sym::Count)> sym_names = {"Mirror off", "Mirror", "Four ways",
                                                                          "Kaleidoscope"};

// Where one touch lands with mirror drawing on: up to eight points (around the picture's middle).
inline int sym_points(Sym s, double x, double y, double* xs, double* ys) {
    const double cx = W / 2.0, cy = H / 2.0, dx = x - cx, dy = y - cy;
    int n = 0;
    auto put = [&](double px, double py) {
        xs[n] = px, ys[n] = py, n++;
    };
    put(x, y);
    if (s == Sym::Mirror || s == Sym::Four || s == Sym::Kaleido) {
        put(cx - dx, y);
    }
    if (s == Sym::Four || s == Sym::Kaleido) {
        put(x, cy - dy), put(cx - dx, cy - dy);
    }
    if (s == Sym::Kaleido) {
        put(cx + dy, cy + dx), put(cx - dy, cy + dx), put(cx + dy, cy - dx), put(cx - dy, cy - dx);
    }
    return n;
}

// ---- the brush -----------------------------------------------------------------------------------------------------
// One stroke: the picture as it was before it (`before`) and how much of the stroke covers each pixel. A pixel only
// ever takes the strongest touch of the stroke, so a soft edge stays soft where the brush passes twice and a
// see-through stroke does not darken where it crosses itself.
class Painter {
public:
    Pixels* pic = nullptr;
    const Pixels* before = nullptr;
    const Pixels* under = nullptr; // the eraser: the page's own pixels come back instead of a colour
    Rect touched;

    void begin(Pixels& p, const Pixels& b) {
        pic = &p, before = &b;
        if (cov_.size() != size_t(N)) {
            cov_.assign(size_t(N), 0);
        } else {
            clear_cov(touched);
        }
        touched = {};
    }

    // Puts the touched part back as it was (a shape being dragged is drawn afresh each step).
    void undo_touched() {
        for (int y = touched.y0; y < touched.y1; y++) {
            const size_t row = size_t(y) * W;
            std::copy(before->begin() + long(row + size_t(touched.x0)),
                      before->begin() + long(row + size_t(touched.x1)), pic->begin() + long(row + size_t(touched.x0)));
        }
        clear_cov(touched);
        touched = {};
    }

    // Paint `colour` at `c` of 255 on one pixel.
    void put(int x, int y, int c, uint32_t colour) {
        if (x < 0 || y < 0 || x >= W || y >= H || c <= 0) {
            return;
        }
        const size_t i = size_t(y) * W + size_t(x);
        if (c > cov_[i]) {
            cov_[i] = uint8_t(std::min(255, c));
            (*pic)[i] = mix((*before)[i], under ? (*under)[i] : colour, c);
        }
    }

    // A round dab, anti-aliased over one pixel; `strength` scales it (the spray's faint dots).
    void dab(double cx, double cy, double r, uint32_t colour, int strength = 255) {
        r = std::max(.5, r);
        const int x0 = int(std::floor(cx - r - 1)), x1 = int(std::ceil(cx + r + 1)), y0 = int(std::floor(cy - r - 1)),
                  y1 = int(std::ceil(cy + r + 1));
        touched.add(x0, y0, x1 + 1, y1 + 1);
        for (int y = std::max(0, y0); y <= std::min(H - 1, y1); y++) {
            for (int x = std::max(0, x0); x <= std::min(W - 1, x1); x++) {
                const double d = std::hypot(x + .5 - cx, y + .5 - cy) - r;
                const int c = d <= -.5 ? 255 : d >= .5 ? 0 : int((.5 - d) * 255);
                put(x, y, c * strength / 255, colour);
            }
        }
    }

    // Dabs close enough together to make a smooth line from a to b.
    void line(double ax, double ay, double bx, double by, double r, uint32_t colour) {
        const double len = std::hypot(bx - ax, by - ay), step = std::max(.4, r * .3);
        const int n = std::max(1, int(std::ceil(len / step)));
        for (int i = 0; i <= n; i++) {
            const double t = double(i) / n;
            dab(ax + (bx - ax) * t, ay + (by - ay) * t, r, colour);
        }
    }

    // Coverage from a signed distance (negative inside) over the box: shapes.
    template <typename Fn> void cover(int x0, int y0, int x1, int y1, uint32_t colour, Fn distance) {
        touched.add(x0, y0, x1, y1);
        for (int y = std::max(0, y0); y < std::min(H, y1); y++) {
            for (int x = std::max(0, x0); x < std::min(W, x1); x++) {
                const double d = distance(x + .5, y + .5);
                const int c = d <= -.5 ? 255 : d >= .5 ? 0 : int((.5 - d) * 255);
                put(x, y, c, colour);
            }
        }
    }

    // Coverage from an inside test sampled 4x4 a pixel (hearts and stars have no distance).
    template <typename Fn> void cover_samples(int x0, int y0, int x1, int y1, uint32_t colour, Fn inside) {
        touched.add(x0, y0, x1, y1);
        for (int y = std::max(0, y0); y < std::min(H, y1); y++) {
            for (int x = std::max(0, x0); x < std::min(W, x1); x++) {
                int n = 0;
                for (int sy = 0; sy < 4; sy++) {
                    for (int sx = 0; sx < 4; sx++) {
                        n += inside(x + (sx + .5) / 4, y + (sy + .5) / 4) ? 1 : 0;
                    }
                }
                put(x, y, n * 255 / 16, colour);
            }
        }
    }

private:
    void clear_cov(const Rect& r) {
        for (int y = r.y0; y < r.y1; y++) {
            std::fill_n(cov_.begin() + long(size_t(y) * W + size_t(r.x0)), r.w(), 0);
        }
    }

    std::vector<uint8_t> cov_;
};

// ---- the bucket ----------------------------------------------------------------------------------------------------
enum class Pattern {
    Solid,
    Rainbow,
    Stripes,
    Dots,
    Checks,
    Count
};
inline constexpr std::array<const char*, size_t(Pattern::Count)> pattern_names = {"Solid", "Rainbow", "Stripes", "Dots",
                                                                                  "Checks"};

// The bucket's paint at a pixel: the ink, a rainbow ringing out from where it was poured, or a pattern of the ink
// over the colour that was there.
inline uint32_t pattern_colour(Pattern p, uint32_t ink, uint32_t seed, int x, int y, int sx, int sy) {
    switch (p) {
    case Pattern::Rainbow:
        return rainbow(std::hypot(x - sx, y - sy) / 260.0);
    case Pattern::Stripes:
        return ((x + y) / 10) % 2 ? ink : seed;
    case Pattern::Dots: {
        const int cx = (x / 18) * 18 + 9 + ((y / 18) % 2 ? 9 : 0), cy = (y / 18) * 18 + 9;
        double d = std::hypot(x + .5 - cx, y + .5 - cy);
        if (cx - 18 >= 0) {
            d = std::min(d, std::hypot(x + .5 - (cx - 18), y + .5 - cy));
        }
        const double c = std::clamp(5.5 - d, 0.0, 1.0);
        return mix(seed, ink, int(c * 255));
    }
    case Pattern::Checks:
        return ((x / 16) + (y / 16)) % 2 ? ink : seed;
    default:
        return ink;
    }
}

// A fill worked out but not yet poured: every pixel it changes, nearest to the pour first (the splash spreads out
// from the finger), and the rectangle they span.
struct Fill {
    Rect box;
    std::vector<uint32_t> index, value; // in order of distance
    std::vector<uint16_t> dist;
    int sx = 0, sy = 0;

    bool empty() const { return index.empty(); }

    int reach() const { return dist.empty() ? 0 : dist.back(); }
};

// The area around (sx, sy) whose colour is within `tolerance` of the one there, filled, and the soft edge around it
// (two pixels out) recoloured as far as it was the old colour: anti-aliased lines keep their smooth edge, now over
// the new paint. Colour within the tolerance keeps its shading.
inline Fill flood(const Pixels& pic, int sx, int sy, uint32_t ink, Pattern pattern, int tolerance = 40) {
    Fill out;
    out.sx = sx, out.sy = sy;
    if (sx < 0 || sy < 0 || sx >= W || sy >= H) {
        return out;
    }
    const uint32_t seed = pic[size_t(sy) * W + size_t(sx)];
    if (pattern == Pattern::Solid && distance(seed, ink) == 0) {
        return out;
    }
    static std::vector<uint8_t> mark;
    mark.assign(size_t(N), 0);
    const int limit = tolerance * 3;
    auto match = [&](int x, int y) {
        const size_t i = size_t(y) * W + size_t(x);
        return !mark[i] && distance(pic[i], seed) <= limit;
    };
    // Scanlines.
    std::vector<std::pair<int, int>> stack;
    stack.emplace_back(sx, sy);
    Rect box;
    while (!stack.empty()) {
        auto [x, y] = stack.back();
        stack.pop_back();
        if (!match(x, y)) {
            continue;
        }
        int l = x, r = x;
        while (l > 0 && match(l - 1, y)) {
            l--;
        }
        while (r < W - 1 && match(r + 1, y)) {
            r++;
        }
        for (int i = l; i <= r; i++) {
            mark[size_t(y) * W + size_t(i)] = 1;
        }
        box.add(l, y, r + 1, y + 1);
        for (int ny : {y - 1, y + 1}) {
            if (ny < 0 || ny >= H) {
                continue;
            }
            bool run = false;
            for (int i = l; i <= r; i++) {
                const bool m = match(i, ny);
                if (m && !run) {
                    stack.emplace_back(i, ny);
                }
                run = m;
            }
        }
    }
    // The soft edge: two rings outside the area.
    Rect wide = box;
    wide.add(box.x0 - 2, box.y0 - 2, box.x1 + 2, box.y1 + 2);
    for (int ring = 2; ring <= 3; ring++) {
        for (int y = wide.y0; y < wide.y1; y++) {
            for (int x = wide.x0; x < wide.x1; x++) {
                const size_t i = size_t(y) * W + size_t(x);
                if (mark[i]) {
                    continue;
                }
                const bool next =
                    (x > 0 && mark[i - 1] && mark[i - 1] < ring) || (x < W - 1 && mark[i + 1] && mark[i + 1] < ring) ||
                    (y > 0 && mark[i - W] && mark[i - W] < ring) || (y < H - 1 && mark[i + W] && mark[i + W] < ring);
                if (next) {
                    mark[i] = uint8_t(ring);
                }
            }
        }
    }
    // Every change, with its distance from the pour.
    std::vector<uint32_t> index, value;
    std::vector<uint16_t> dist;
    int far = 0;
    for (int y = wide.y0; y < wide.y1; y++) {
        for (int x = wide.x0; x < wide.x1; x++) {
            const size_t i = size_t(y) * W + size_t(x);
            if (!mark[i]) {
                continue;
            }
            const uint32_t p = pic[i], f = pattern_colour(pattern, ink, seed, x, y, sx, sy);
            double s = 1;
            if (mark[i] > 1) {
                // How much of this edge pixel is the old colour: measured against the strongest edge colour beside it.
                int ref = 0;
                for (int dy = -1; dy <= 1; dy++) {
                    for (int dx = -1; dx <= 1; dx++) {
                        const int nx = x + dx, ny = y + dy;
                        if (nx >= 0 && ny >= 0 && nx < W && ny < H) {
                            ref = std::max(ref, distance(pic[size_t(ny) * W + size_t(nx)], seed));
                        }
                    }
                }
                if (ref < 40) {
                    continue;
                }
                s = 1 - double(distance(p, seed)) / ref;
                if (s < .04) {
                    continue;
                }
            }
            const uint32_t v = rgba(int(std::lround(red(p) + (red(f) - red(seed)) * s)),
                                    int(std::lround(green(p) + (green(f) - green(seed)) * s)),
                                    int(std::lround(blue(p) + (blue(f) - blue(seed)) * s)));
            if (v == (p | 0xFF000000u)) {
                continue;
            }
            const int d = int(std::hypot(x - sx, y - sy));
            far = std::max(far, d);
            index.push_back(uint32_t(i)), value.push_back(v), dist.push_back(uint16_t(d));
            out.box.add(x, y, x + 1, y + 1);
        }
    }
    // Nearest first (a counting sort: distances are whole pixels).
    std::vector<uint32_t> count(size_t(far) + 2, 0);
    for (uint16_t d : dist) {
        count[size_t(d) + 1]++;
    }
    for (size_t k = 1; k < count.size(); k++) {
        count[k] += count[k - 1];
    }
    out.index.resize(index.size()), out.value.resize(index.size()), out.dist.resize(index.size());
    for (size_t k = 0; k < index.size(); k++) {
        const size_t at = count[dist[k]]++;
        out.index[at] = index[k], out.value[at] = value[k], out.dist[at] = dist[k];
    }
    return out;
}

// ---- shapes --------------------------------------------------------------------------------------------------------
// A five-pointed star standing on two points, its tips on the unit circle (x, y in -1..1, y down). The photo desk's
// in_star is a rounded star for small border patterns; a drawn shape wants sharp points.
inline bool in_star(double x, double y) {
    const double rad = std::hypot(x, y);
    if (rad > 1) {
        return false;
    }
    if (rad < .38) {
        return true;
    }
    constexpr double sector = 2 * M_PI / 5, inner = .42;
    double a = std::fmod(std::atan2(x, -y) + 10 * M_PI, sector); // 0 at a tip
    a = std::min(a, sector - a);                                 // 0..sector/2 from the nearest tip
    // The edge from the tip (1, 0) to the notch (inner at sector/2), met by the ray at angle a.
    const double qx = inner * std::cos(sector / 2) - 1, qy = inner * std::sin(sector / 2);
    const double t = (1 * qy - 0 * qx) / (std::cos(a) * qy - std::sin(a) * qx);
    return rad <= t;
}

enum class Shape {
    Line,
    Box,
    Ellipse,
    Heart,
    Star,
    Count
};
inline constexpr std::array<const char*, size_t(Shape::Count)> shape_names = {"Line", "Box", "Circle", "Heart", "Star"};

// A shape dragged from a to b (corner to corner; a line end to end), `r` half the line's width. Hearts and stars
// are always filled.
inline void draw_shape(Painter& p, Shape s, double ax, double ay, double bx, double by, double r, bool filled,
                       uint32_t colour) {
    const double x0 = std::min(ax, bx), x1 = std::max(ax, bx), y0 = std::min(ay, by), y1 = std::max(ay, by);
    const double cx = (x0 + x1) / 2, cy = (y0 + y1) / 2, hx = (x1 - x0) / 2, hy = (y1 - y0) / 2;
    const int pad = int(std::ceil(r)) + 2;
    const int bx0 = int(std::floor(x0)) - pad, by0 = int(std::floor(y0)) - pad, bx1 = int(std::ceil(x1)) + pad,
              by1 = int(std::ceil(y1)) + pad;
    switch (s) {
    case Shape::Line:
        p.line(ax, ay, bx, by, r, colour);
        return;
    case Shape::Box:
        p.cover(bx0, by0, bx1, by1, colour, [&](double x, double y) {
            const double qx = std::abs(x - cx) - hx, qy = std::abs(y - cy) - hy;
            const double d = std::hypot(std::max(qx, 0.0), std::max(qy, 0.0)) + std::min(std::max(qx, qy), 0.0);
            return filled ? d - r : std::abs(d) - r;
        });
        return;
    case Shape::Ellipse: {
        const double rx = std::max(1.0, hx), ry = std::max(1.0, hy);
        p.cover(bx0, by0, bx1, by1, colour, [&](double x, double y) {
            const double ux = (x - cx) / rx, uy = (y - cy) / ry, k = std::hypot(ux, uy);
            const double g = std::hypot(ux / rx, uy / ry);
            const double d = g > 1e-9 ? (k * k - 1) / (2 * g) : -std::min(rx, ry);
            return filled ? d - r : std::abs(d) - r;
        });
        return;
    }
    case Shape::Heart:
    case Shape::Star: {
        const bool heart = s == Shape::Heart;
        const double sx = std::max(2.0, hx), sy = std::max(2.0, hy);
        p.cover_samples(bx0, by0, bx1, by1, colour, [&](double x, double y) {
            const double u = (x - cx) / sx, v = (y - cy) / sy;
            return heart ? photo::in_heart(u, v * 1.1 + .05) : in_star(u, v);
        });
        return;
    }
    default:
        return;
    }
}

// ---- stamps --------------------------------------------------------------------------------------------------------
// The photo desk's twelve pixel stamps, each cell a block of `scale` pixels, centred on (cx, cy).
inline constexpr std::array<int, 3> stamp_scales = {3, 5, 8};

inline Rect place_stamp(Pixels& pic, int index, int scale, double cx, double cy) {
    const auto& st = photo::stamps[size_t(std::clamp(index, 0, int(photo::stamps.size()) - 1))];
    const int x0 = int(std::lround(cx - 6.0 * scale)), y0 = int(std::lround(cy - 6.0 * scale));
    Rect r;
    for (int j = 0; j < 12; j++) {
        for (int i = 0; i < 12; i++) {
            const uint32_t c = photo::stamp_colour(st.rows[size_t(j)][i]);
            if (!c) {
                continue;
            }
            for (int y = y0 + j * scale; y < y0 + (j + 1) * scale; y++) {
                for (int x = x0 + i * scale; x < x0 + (i + 1) * scale; x++) {
                    if (x >= 0 && y >= 0 && x < W && y < H) {
                        pic[size_t(y) * W + size_t(x)] = c;
                    }
                }
            }
        }
    }
    r.add(x0, y0, x0 + 12 * scale, y0 + 12 * scale);
    return r;
}

// A stamp drawn on a panel (the ghost under the finger, the pop as it lands): `cell` layout units a cell.
inline void draw_stamp(play::Canvas& c, int index, double cx, double cy, double cell, int alpha = 255) {
    const auto& st = photo::stamps[size_t(std::clamp(index, 0, int(photo::stamps.size()) - 1))];
    const double x0 = cx - 6 * cell, y0 = cy - 6 * cell;
    for (int j = 0; j < 12; j++) {
        for (int i = 0; i < 12; i++) {
            const uint32_t v = photo::stamp_colour(st.rows[size_t(j)][i]);
            if (!v) {
                continue;
            }
            const int px0 = c.to_px(x0 + i * cell), py0 = c.to_px(y0 + j * cell), px1 = c.to_px(x0 + (i + 1) * cell),
                      py1 = c.to_px(y0 + (j + 1) * cell);
            for (int y = py0; y < std::max(py0 + 1, py1); y++) {
                for (int x = px0; x < std::max(px0 + 1, px1); x++) {
                    c.put_px(x, y, to_rgb(v), alpha);
                }
            }
        }
    }
}

// ---- effects -------------------------------------------------------------------------------------------------------
// The photo desk's lenses, then two of our own.
inline constexpr int effect_count = 9;
inline constexpr std::array<const char*, effect_count> effect_names = {
    "Sepia", "Black & white", "Pop", "Mosaic", "Mirror", "Kaleidoscope", "Fisheye", "Old photo", "Negative"};

inline void apply_effect(int effect, const Pixels& in, Pixels& out) {
    static const photo::Lens lenses[] = {photo::Lens::Sepia,   photo::Lens::Mono,   photo::Lens::Pop,
                                         photo::Lens::Mosaic,  photo::Lens::Mirror, photo::Lens::Kaleido,
                                         photo::Lens::Fisheye, photo::Lens::Vintage};
    if (effect >= 0 && effect < 8) {
        photo::apply_lens(lenses[effect], in, out);
        for (auto& v : out) {
            v |= 0xFF000000u;
        }
        return;
    }
    out.resize(in.size());
    for (size_t i = 0; i < in.size(); i++) {
        out[i] = rgba(255 - red(in[i]), 255 - green(in[i]), 255 - blue(in[i]));
    }
}

// ---- paper and colouring pages -------------------------------------------------------------------------------------
enum class Paper {
    White,
    Cream,
    Night,
    Graph,
    Mandala,
    Shapes,
    Count
};
inline constexpr std::array<const char*, size_t(Paper::Count)> paper_names = {
    "White paper", "Cream paper", "Night paper", "Squared paper", "Mandala", "Shape party"};

// The colour the eraser puts back.
inline uint32_t paper_colour(Paper p) {
    switch (p) {
    case Paper::Cream:
        return rgba(251, 245, 230);
    case Paper::Night:
        return rgba(26, 28, 42);
    default:
        return rgba(255, 255, 255);
    }
}

inline constexpr uint32_t outline_ink = 0xFF2A2226u; // the colouring pages' lines

// A mandala to colour in: rings of petals, beads and scallops, eight-fold or more, a new one for every seed.
inline void draw_mandala(Pixels& pic, uint32_t seed) {
    std::mt19937 rng(seed);
    auto pick = [&](int lo, int hi) {
        return std::uniform_int_distribution<int>(lo, hi)(rng);
    };

    struct Band {
        int kind;      // 0 petals, 1 beads, 2 scallops, 3 pointed leaves
        int count;     // repeats around the circle
        double r0, r1; // radii
    };

    std::vector<Band> bands;
    double r = 26;
    while (r < 226) {
        const double width = std::min(226 - r, double(pick(26, 46)));
        bands.push_back({pick(0, 3), 4 * pick(2, 6), r, r + width});
        r += width;
    }
    const double cx = W / 2.0, cy = H / 2.0, half = 1.3; // line half width
    std::vector<double> rings = {14, 26};
    for (const auto& b : bands) {
        rings.push_back(b.r1);
    }
    auto outline = [&](double x, double y) {
        const double dx = x - cx, dy = y - cy, rad = std::hypot(dx, dy);
        double d = 1e9;
        for (double ring : rings) {
            d = std::min(d, std::abs(rad - ring));
        }
        const double angle = std::atan2(dy, dx);
        for (const auto& b : bands) {
            if (rad < b.r0 - 4 || rad > b.r1 + 4) {
                continue;
            }
            const double sector = 2 * M_PI / b.count;
            const double a = std::remainder(angle, sector); // -sector/2..sector/2 around the nearest motif
            const double mid = (b.r0 + b.r1) / 2, depth = (b.r1 - b.r0) / 2;
            // The motif's own coordinates: u along the radius from its middle, v across it.
            const double u = rad * std::cos(a) - mid, v = rad * std::sin(a);
            const double across = std::max(4.0, mid * std::sin(sector / 2) * .9);
            switch (b.kind) {
            case 0: { // petals: ellipses along the radius
                const double rx = depth * .92, ry = across * .8, ux = u / rx, vy = v / ry, k = std::hypot(ux, vy);
                const double g = std::hypot(ux / rx, vy / ry);
                if (g > 1e-9) {
                    d = std::min(d, std::abs((k * k - 1) / (2 * g)));
                }
                break;
            }
            case 1: // beads: small circles, with a dot inside
                d = std::min({d, std::abs(std::hypot(u, v) - std::min(depth, across) * .62),
                              std::abs(std::hypot(u, v) - std::min(depth, across) * .2)});
                break;
            case 2: { // scallops: arcs standing on the inner ring
                const double cr = across;
                d = std::min(d, std::abs(std::hypot(u + depth, v) - cr) + (u + depth < 0 ? 1e9 : 0));
                break;
            }
            default: { // pointed leaves: two arcs meeting at the tips
                const double t = std::clamp(u / depth, -1.0, 1.0), w = across * .7 * (1 - t * t);
                if (std::abs(u) <= depth) {
                    d = std::min(d, std::abs(std::abs(v) - w));
                }
                d = std::min(d, std::abs(v) < 1 && std::abs(u) <= depth * .7 ? std::abs(v) : 1e9);
                break;
            }
            }
        }
        return d - half;
    };
    Pixels before = pic;
    Painter p;
    p.begin(pic, before);
    p.cover(0, 0, W, H, outline_ink, [&](double x, double y) {
        const double rad = std::hypot(x - cx, y - cy);
        return rad > 232 ? 9.0 : outline(x, y);
    });
}

// Shapes tumbled over each other, outlined, each in front of the ones before: lots of little areas for the bucket.
inline void draw_shape_party(Pixels& pic, uint32_t seed) {
    std::mt19937 rng(seed);
    auto pick = [&](int lo, int hi) {
        return std::uniform_int_distribution<int>(lo, hi)(rng);
    };
    Pixels before;
    Painter p;
    for (int k = 0; k < 16; k++) {
        const int kind = pick(0, 3), size = pick(38, 92), x = pick(40, W - 40), y = pick(40, H - 40);
        before = pic;
        p.begin(pic, before);
        const double s = size;
        auto inside = [&](double px, double py, double grow) {
            const double u = (px - x) / (s + grow), v = (py - y) / (s + grow);
            switch (kind) {
            case 0:
                return std::hypot(u, v) <= 1;
            case 1:
                return in_star(u, v);
            case 2:
                return photo::in_heart(u, v * 1.1 + .05);
            default:
                return std::abs(u) <= .8 && std::abs(v) <= .8;
            }
        };
        const int x0 = x - size - 8, y0 = y - size - 8, x1 = x + size + 8, y1 = y + size + 8;
        p.cover_samples(x0, y0, x1, y1, outline_ink, [&](double px, double py) { return inside(px, py, 0); });
        before = pic;
        p.begin(pic, before);
        p.cover_samples(x0, y0, x1, y1, rgba(255, 255, 255), [&](double px, double py) { return inside(px, py, -5); });
    }
}

inline void make_paper(Pixels& pic, Paper paper, uint32_t seed) {
    pic.assign(size_t(N), paper_colour(paper));
    if (paper == Paper::Graph) {
        for (int y = 0; y < H; y++) {
            for (int x = 0; x < W; x++) {
                const bool major = x % 80 == 0 || y % 80 == 0, minor = x % 20 == 0 || y % 20 == 0;
                if (minor) {
                    pic[size_t(y) * W + size_t(x)] = major ? rgba(168, 206, 240) : rgba(214, 232, 248);
                }
            }
        }
    } else if (paper == Paper::Mandala) {
        draw_mandala(pic, seed);
    } else if (paper == Paper::Shapes) {
        draw_shape_party(pic, seed);
    }
}

// ---- the picture on a panel ----------------------------------------------------------------------------------------
// Panel pixels [x0, x1) x [y0, y1) a redraw may touch.
struct Clip {
    int x0 = 0, y0 = 0, x1 = 1 << 30, y1 = 1 << 30;
};

// The picture into `b` (layout units): picture point (ox, oy) at the box's corner, `zoom` layout units a picture
// pixel. Smaller than the panel's pixels: each panel pixel averages the picture pixels under it. Larger: whole
// blocks (crisp pixels to paint into) when the step is near whole or large, else bilinear. Outside the picture:
// `outside`.
inline void blit_view(play::Canvas& c, const play::Box& b, const Pixels& pic, double ox, double oy, double zoom,
                      Clip clip = {}, uint32_t outside = 0xFF303030u) {
    const double k = c.scale(), ratio = zoom * k; // panel pixels a picture pixel
    const int X0 = std::max({0, c.to_px(b.x), clip.x0}), Y0 = std::max({0, c.to_px(b.y), clip.y0});
    const int X1 = std::min({c.pixel_w(), c.to_px(b.x + b.w), clip.x1}),
              Y1 = std::min({c.pixel_h(), c.to_px(b.y + b.h), clip.y1});
    if (X1 <= X0 || Y1 <= Y0) {
        return;
    }
    const double bx = b.x * k, by = b.y * k;
    uint32_t* data = c.data();
    const int stride = c.pixel_w();
    auto src_x = [&](double X) {
        return ox + (X - bx) / ratio;
    };
    auto src_y = [&](double Y) {
        return oy + (Y - by) / ratio;
    };
    if (ratio < .999) {
        std::vector<int> a0(size_t(X1 - X0)), a1(size_t(X1 - X0));
        for (int X = X0; X < X1; X++) {
            a0[size_t(X - X0)] = int(std::floor(src_x(X) + 1e-6));
            a1[size_t(X - X0)] = std::max(a0[size_t(X - X0)] + 1, int(std::ceil(src_x(X + 1) - 1e-6)));
        }
        for (int Y = Y0; Y < Y1; Y++) {
            const int s0 = int(std::floor(src_y(Y) + 1e-6)), s1 = std::max(s0 + 1, int(std::ceil(src_y(Y + 1) - 1e-6)));
            uint32_t* row = data + size_t(Y) * size_t(stride);
            for (int X = X0; X < X1; X++) {
                const int u0 = a0[size_t(X - X0)], u1 = a1[size_t(X - X0)];
                if (u0 < 0 || s0 < 0 || u1 > W || s1 > H) {
                    row[X] = outside;
                    continue;
                }
                uint32_t r = 0, g = 0, bl = 0, n = 0;
                for (int sy = s0; sy < s1; sy++) {
                    const uint32_t* src = pic.data() + size_t(sy) * W;
                    for (int sx = u0; sx < u1; sx++) {
                        const uint32_t v = src[sx];
                        r += v & 0xFF, g += v >> 8 & 0xFF, bl += v >> 16 & 0xFF, n++;
                    }
                }
                row[X] = (r / n) | (g / n) << 8 | (bl / n) << 16 | 0xFF000000u;
            }
        }
        return;
    }
    const bool blocks = std::abs(ratio - std::round(ratio)) < .02 || ratio >= 2.9;
    if (blocks) {
        std::vector<int> col(size_t(X1 - X0));
        for (int X = X0; X < X1; X++) {
            col[size_t(X - X0)] = int(std::floor(src_x(X + .5)));
        }
        for (int Y = Y0; Y < Y1; Y++) {
            const int sy = int(std::floor(src_y(Y + .5)));
            uint32_t* row = data + size_t(Y) * size_t(stride);
            if (sy < 0 || sy >= H) {
                std::fill(row + X0, row + X1, outside);
                continue;
            }
            const uint32_t* src = pic.data() + size_t(sy) * W;
            for (int X = X0; X < X1; X++) {
                const int sx = col[size_t(X - X0)];
                row[X] = sx >= 0 && sx < W ? src[sx] : outside;
            }
        }
        return;
    }
    for (int Y = Y0; Y < Y1; Y++) {
        const double fy = src_y(Y + .5) - .5;
        uint32_t* row = data + size_t(Y) * size_t(stride);
        if (fy < -1 || fy > H) {
            std::fill(row + X0, row + X1, outside);
            continue;
        }
        const int iy = std::clamp(int(std::floor(fy)), 0, H - 1), jy = std::min(H - 1, iy + 1);
        const int ty = std::clamp(int((fy - std::floor(fy)) * 256), 0, 256);
        for (int X = X0; X < X1; X++) {
            const double fx = src_x(X + .5) - .5;
            if (fx < -1 || fx > W) {
                row[X] = outside;
                continue;
            }
            const int ix = std::clamp(int(std::floor(fx)), 0, W - 1), jx = std::min(W - 1, ix + 1);
            const int tx = std::clamp(int((fx - std::floor(fx)) * 256), 0, 256);
            const uint32_t p00 = pic[size_t(iy) * W + size_t(ix)], p01 = pic[size_t(iy) * W + size_t(jx)],
                           p10 = pic[size_t(jy) * W + size_t(ix)], p11 = pic[size_t(jy) * W + size_t(jx)];
            uint32_t v = 0xFF000000u;
            for (int sh = 0; sh < 24; sh += 8) {
                const int top = int(p00 >> sh & 0xFF) * (256 - tx) + int(p01 >> sh & 0xFF) * tx,
                          bottom = int(p10 >> sh & 0xFF) * (256 - tx) + int(p11 >> sh & 0xFF) * tx;
                v |= uint32_t(((top * (256 - ty) + bottom * ty) >> 16) & 0xFF) << sh;
            }
            row[X] = v;
        }
    }
}

// A small copy (thumbnails, the gallery), each pixel the average of the block under it.
inline Pixels shrink(const Pixels& pic, int w, int h) {
    Pixels out(size_t(w) * size_t(h));
    for (int y = 0; y < h; y++) {
        const int y0 = y * H / h, y1 = std::max(y0 + 1, (y + 1) * H / h);
        for (int x = 0; x < w; x++) {
            const int x0 = x * W / w, x1 = std::max(x0 + 1, (x + 1) * W / w);
            uint32_t r = 0, g = 0, b = 0, n = 0;
            for (int yy = y0; yy < y1; yy++) {
                for (int xx = x0; xx < x1; xx++) {
                    const uint32_t v = pic[size_t(yy) * W + size_t(xx)];
                    r += v & 0xFF, g += v >> 8 & 0xFF, b += v >> 16 & 0xFF, n++;
                }
            }
            out[size_t(y) * size_t(w) + size_t(x)] = (r / n) | (g / n) << 8 | (b / n) << 16 | 0xFF000000u;
        }
    }
    return out;
}

inline uint32_t checksum(const Pixels& px) {
    uint32_t h = 2166136261u;
    for (uint32_t v : px) {
        h = (h ^ (v & 0xFFFFFFu)) * 16777619u;
    }
    return h;
}

} // namespace pb
