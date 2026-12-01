// SPDX-License-Identifier: GPL-3.0-or-later
// Clock's drawing beyond the kit: anti-aliased discs and arcs in the panel's own pixels (sharp on the Plus), and
// big numerals drawn as rounded strokes. The kit's text stops at 36, and a clock wants its time far larger: these
// digits are drawn as lines with round ends (kit::line), tabular (every digit the same advance, so a ticking time
// does not shuffle sideways), thin and calm like the launcher's rounded face.
#pragma once
#include "rgds/appkit.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace clockapp {

namespace kit = rgds::appkit;
using kit::Canvas;
using kit::Rgb;

constexpr double pi = 3.14159265358979323846;

// A filled, anti-aliased disc at layout cx, cy with layout radius r.
inline void dot(Canvas& c, double cx, double cy, double r, Rgb col, int alpha = 255) {
    const double k = c.scale();
    const double px = cx * k, py = cy * k, pr = r * k;
    const int x0 = std::max(0, int(std::floor(px - pr - 1))),
              x1 = std::min(c.pixel_w() - 1, int(std::ceil(px + pr + 1)));
    const int y0 = std::max(0, int(std::floor(py - pr - 1))),
              y1 = std::min(c.pixel_h() - 1, int(std::ceil(py + pr + 1)));
    for (int y = y0; y <= y1; y++) {
        for (int x = x0; x <= x1; x++) {
            const double dx = x + .5 - px, dy = y + .5 - py;
            const double d = std::sqrt(dx * dx + dy * dy) - pr;
            if (d >= .5) {
                continue;
            }
            c.put_px(x, y, col, d <= -.5 ? alpha : int(alpha * (.5 - d)));
        }
    }
}

// Part of a ring (outer radius r, `thickness` wide) from `from` to `to`, fractions of a turn clockwise from 12
// o'clock. Round ends when `caps`.
inline void arc(Canvas& c, double cx, double cy, double r, double thickness, double from, double to, Rgb col,
                int alpha = 255, bool caps = false) {
    if (to <= from) {
        return;
    }
    const double k = c.scale();
    const double px = cx * k, py = cy * k, ro = r * k, ri = (r - thickness) * k;
    const bool whole = to - from >= 1;
    const int x0 = std::max(0, int(std::floor(px - ro - 1))),
              x1 = std::min(c.pixel_w() - 1, int(std::ceil(px + ro + 1)));
    const int y0 = std::max(0, int(std::floor(py - ro - 1))),
              y1 = std::min(c.pixel_h() - 1, int(std::ceil(py + ro + 1)));
    const double a0 = from * 2 * pi, a1 = to * 2 * pi;
    for (int y = y0; y <= y1; y++) {
        for (int x = x0; x <= x1; x++) {
            const double dx = x + .5 - px, dy = y + .5 - py, d = std::sqrt(dx * dx + dy * dy);
            const double cover = std::clamp(std::min(ro - d + .5, d - ri + .5), 0.0, 1.0);
            if (cover <= 0) {
                continue;
            }
            if (!whole) {
                double a = std::atan2(dx, -dy);
                if (a < 0) {
                    a += 2 * pi;
                }
                // The arc may run past 12 o'clock (from .9 to 1.1).
                if (!((a >= a0 && a <= a1) || (a + 2 * pi >= a0 && a + 2 * pi <= a1))) {
                    continue;
                }
            }
            c.put_px(x, y, col, int(alpha * cover));
        }
    }
    if (caps && !whole) {
        const double mid = r - thickness / 2;
        for (double f : {from, to}) {
            dot(c, cx + mid * std::sin(f * 2 * pi), cy - mid * std::cos(f * 2 * pi), thickness / 2, col, alpha);
        }
    }
}

// A point at `turn` (fraction clockwise from 12) and radius r around cx, cy.
inline double ax(double cx, double r, double turn) {
    return cx + r * std::sin(turn * 2 * pi);
}

inline double ay(double cy, double r, double turn) {
    return cy - r * std::cos(turn * 2 * pi);
}

// ---------------------------------------------------------------------------------------------------------------
// Stroke numerals. A glyph is built in a box w x h (y down) as polylines; ':' and '.' are dots.

class Numerals {
public:
    // Digit width for a height, and the gaps.
    static double digit_w(double h) { return h * .54; }

    static double advance(double h) { return digit_w(h) + h * .16; }

    static double stroke(double h) { return std::max(2.0, h * .085); }

    static double narrow(char ch, double h) {
        if (ch == ':') {
            return h * .34;
        }
        if (ch == '.') {
            return h * .3;
        }
        if (ch == ' ') {
            return h * .2;
        }
        if (ch == '-') {
            return advance(h);
        }
        return advance(h);
    }

    static double measure(const std::string& s, double h) {
        double w = 0;
        for (char ch : s) {
            w += narrow(ch, h);
        }
        // The last character's trailing gap does not count.
        if (!s.empty() && s.back() >= '0' && s.back() <= '9') {
            w -= h * .16;
        }
        return w;
    }

    // Draws s with its top-left at x, y and height h. Returns the width. align: -1 left, 0 centre, 1 right of x.
    static double draw(Canvas& c, double x, double y, double h, const std::string& s, Rgb ink, int align = -1,
                       int alpha = 255, double weight = 1) {
        const double total = measure(s, h);
        if (align == 0) {
            x -= total / 2;
        }
        if (align > 0) {
            x -= total;
        }
        const double t = stroke(h) * weight;
        for (char ch : s) {
            if (ch >= '0' && ch <= '9') {
                glyph(c, ch - '0', x, y, h, t, ink, alpha);
            } else if (ch == ':') {
                const double cx = x + narrow(':', h) / 2 - h * .08;
                dot(c, cx, y + h * .3, t * .72, ink, alpha);
                dot(c, cx, y + h * .78, t * .72, ink, alpha);
            } else if (ch == '.') {
                dot(c, x + narrow('.', h) / 2 - h * .08, y + h - t / 2, t * .72, ink, alpha);
            } else if (ch == '-') {
                const double w = digit_w(h);
                kit::line(c, x + w * .2, y + h * .55, x + w * .8, y + h * .55, t, ink, alpha);
            }
            x += narrow(ch, h);
        }
        return total;
    }

private:
    using Path = std::vector<std::pair<double, double>>;

    // Points on an ellipse from turn a0 to a1 (turns clockwise from 3 o'clock, y down).
    static void ellipse(Path& p, double cx, double cy, double rx, double ry, double a0, double a1) {
        const int n = std::max(6, int(std::abs(a1 - a0) * 48));
        for (int i = 0; i <= n; i++) {
            const double a = (a0 + (a1 - a0) * i / n) * 2 * pi;
            p.push_back({cx + rx * std::cos(a), cy + ry * std::sin(a)});
        }
    }

    static void cubic(Path& p, double x0, double y0, double x1, double y1, double x2, double y2, double x3, double y3) {
        for (int i = 0; i <= 18; i++) {
            const double t = i / 18.0, u = 1 - t;
            p.push_back({u * u * u * x0 + 3 * u * u * t * x1 + 3 * u * t * t * x2 + t * t * t * x3,
                         u * u * u * y0 + 3 * u * u * t * y1 + 3 * u * t * t * y2 + t * t * t * y3});
        }
    }

    static void stroke_path(Canvas& c, const Path& p, double t, Rgb ink, int alpha) {
        for (size_t i = 1; i < p.size(); i++) {
            kit::line(c, p[i - 1].first, p[i - 1].second, p[i].first, p[i].second, t, ink, alpha);
        }
        if (p.size() == 1) {
            kit::line(c, p[0].first, p[0].second, p[0].first, p[0].second, t, ink, alpha);
        }
    }

    static void glyph(Canvas& c, int d, double x, double y, double h, double t, Rgb ink, int alpha) {
        // The stroke sits inside the box: its centre line keeps half a stroke from the edges.
        const double w0 = digit_w(h), m = t / 2;
        const double X = x + m, Y = y + m, W = w0 - t, H = h - t;
        auto P = [&](double fx, double fy) {
            return std::make_pair(X + fx * W, Y + fy * H);
        };
        std::vector<Path> paths;
        Path p;
        switch (d) {
        case 0: {
            // A stadium: half circles top and bottom joined by straight sides.
            const double r = W / 2;
            ellipse(p, X + r, Y + r, r, r, .5, 1);
            ellipse(p, X + r, Y + H - r, r, r, 0, .5);
            p.push_back(p.front());
            paths.push_back(p);
            break;
        }
        case 1:
            paths.push_back({P(.24, .17), P(.62, 0), P(.62, 1)});
            break;
        case 2: {
            const double r = W / 2;
            ellipse(p, X + r, Y + r * 1.02, r, r * 1.02, .54, 1.07);
            p.push_back(P(0, 1));
            p.push_back(P(1, 1));
            paths.push_back(p);
            break;
        }
        case 3: {
            const double ry1 = H * .235, ry2 = H * .265;
            ellipse(p, X + W * .5, Y + ry1, W * .46, ry1, .56, 1.25);
            paths.push_back(p);
            p.clear();
            ellipse(p, X + W * .5, Y + H - ry2, W * .5, ry2, -.25, .44);
            paths.push_back(p);
            break;
        }
        case 4:
            paths.push_back({P(.72, 1), P(.72, 0), P(0, .68), P(1, .68)});
            break;
        case 5: {
            const double ry = H * .31, cy = Y + H - ry;
            p = {P(.92, 0), P(.1, 0), P(.04, .47)};
            Path bowl;
            ellipse(bowl, X + W * .5, cy, W * .5, ry, .6, 1.44);
            // Join the stem to where the bowl starts.
            p.push_back(bowl.front());
            paths.push_back(p);
            paths.push_back(bowl);
            break;
        }
        case 6:
        case 9: {
            const double ry = H * .31, cy = Y + H - ry;
            ellipse(p, X + W * .5, cy, W * .5, ry, 0, 1);
            paths.push_back(p);
            p.clear();
            cubic(p, X, cy, X, Y + H * .28, X + W * .3, Y, X + W * .84, Y + H * .02);
            paths.push_back(p);
            if (d == 9) { // a 6 turned half round
                for (auto& path : paths) {
                    for (auto& pt : path) {
                        pt = {X + W - (pt.first - X), Y + H - (pt.second - Y)};
                    }
                }
            }
            break;
        }
        case 7:
            paths.push_back({P(0, 0), P(1, 0), P(.34, 1)});
            break;
        case 8: {
            const double ry1 = H * .23, ry2 = H * .27;
            ellipse(p, X + W * .5, Y + ry1, W * .43, ry1, 0, 1);
            paths.push_back(p);
            p.clear();
            ellipse(p, X + W * .5, Y + H - ry2, W * .5, ry2, 0, 1);
            paths.push_back(p);
            break;
        }
        }
        for (const auto& path : paths) {
            stroke_path(c, path, t, ink, alpha);
        }
    }
};

} // namespace clockapp
