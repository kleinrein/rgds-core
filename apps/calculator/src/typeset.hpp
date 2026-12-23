// SPDX-License-Identifier: GPL-3.0-or-later
// Typesetting an entry the way it is written on paper: a division as a fraction over a bar, powers raised and
// smaller, a square root under its radical, digits in groups of three, a parenthesis still open shown faintly
// where = will close it, and a hole where an operand is still to come. Text only at the fonts' baked sizes.
#pragma once
#include "calc.hpp"
#include "rgds/appkit.hpp"

#include <algorithm>
#include <cmath>
#include <string>

namespace calc {

// How the owner's language writes the decimal mark; the engine and the saved state always keep '.'.
inline char decimal_mark = '.';

// A number as format() gives it, with that mark.
inline std::string shown_text(std::string s) {
    std::replace(s.begin(), s.end(), '.', decimal_mark);
    return s;
}

using rgds::appkit::Canvas;
using rgds::appkit::Font;
using rgds::appkit::Rgb;

struct Metrics {
    int w = 0, asc = 0, desc = 0;

    int h() const { return asc + desc; }
};

class Typeset {
public:
    Typeset(const Font& font, Rgb ink, Rgb faint) : font_(font), ink_(ink), faint_(faint) {}

    Metrics measure(const Tree& t, int size) const {
        Canvas* none = nullptr;
        return lay(t, t.root, size, none, 0, 0, 255);
    }

    Metrics draw(Canvas& c, const Tree& t, int x, int baseline, int size, int alpha = 255) const {
        Canvas* out = &c;
        return lay(t, t.root, size, out, x, baseline, alpha);
    }

    // A plain number set the same way (digit groups, a times-ten power for 1.5e20).
    Metrics number(Canvas* c, const std::string& text, int size, int x, int baseline, Rgb ink, int alpha = 255) const {
        return num(c, text, size, x, baseline, ink, alpha);
    }

    static int smaller(int size) { return size >= 36 ? 28 : size >= 28 ? 24 : size >= 24 ? 20 : 16; }

    static int script(int size) { return smaller(smaller(size)); }

private:
    const Font& font_;
    Rgb ink_, faint_;

    int asc(int size) const { return font_.ascent(size); }

    int gap(int size) const { return std::max(3, size / 5); }

    Metrics word(Canvas* c, const std::string& s, int size, int x, int baseline, Rgb ink, int alpha) const {
        if (c) {
            font_.draw(*c, x, baseline, s, size, ink, alpha);
        }
        return {font_.measure(s, size), asc(size), std::max(2, size / 6)};
    }

    // Digits with a thin gap between groups of three; "-" as a real minus; e20 as x10 raised to 20.
    Metrics num(Canvas* c, std::string s, int size, int x, int baseline, Rgb ink, int alpha) const {
        std::string exponent;
        if (auto e = s.find('e'); e != std::string::npos) {
            exponent = s.substr(e + 1), s = s.substr(0, e);
        }
        bool negative = !s.empty() && s[0] == '-';
        if (negative) {
            s.erase(0, 1);
        }
        const auto dot = s.find('.');
        const std::string whole = s.substr(0, dot), part = dot == std::string::npos ? "" : s.substr(dot);
        int at = x;
        Metrics m{0, asc(size), std::max(2, size / 6)};
        if (negative) {
            at += word(c, "–", size, at, baseline, ink, alpha).w + 1;
        }
        const int thin = std::max(2, size / 7);
        for (size_t i = 0; i < whole.size(); i++) {
            if (i > 0 && (whole.size() - i) % 3 == 0) {
                at += thin;
            }
            at += word(c, whole.substr(i, 1), size, at, baseline, ink, alpha).w;
        }
        if (!part.empty()) {
            at += word(c, shown_text(part), size, at, baseline, ink, alpha).w;
        }
        if (!exponent.empty()) {
            at += word(c, "×10", size, at + 2, baseline, ink, alpha).w + 2;
            const int small = script(size), raise = asc(size) * 11 / 20;
            const Metrics e = num(c, exponent, small, at + 1, baseline - raise, ink, alpha);
            at += e.w + 1;
            m.asc = std::max(m.asc, raise + e.asc);
        }
        m.w = at - x;
        return m;
    }

    // π, stroked: the font has no Greek.
    Metrics pi(Canvas* c, int size, int x, int baseline, Rgb ink, int alpha) const {
        const int a = asc(size), w = int(size * .62);
        if (c) {
            const double t = std::max(1.6, size / 12.0), top = baseline - a * .78;
            rgds::appkit::line(*c, x + 1, top, x + w - 1, top, t, ink, alpha);
            rgds::appkit::line(*c, x + w * .32, top, x + w * .26, baseline, t, ink, alpha);
            rgds::appkit::line(*c, x + w * .70, top, x + w * .72, baseline - t * .3, t, ink, alpha);
            rgds::appkit::line(*c, x + w * .72, baseline - t * .3, x + w * .9, baseline - t * .6, t, ink, alpha);
        }
        return {w + 2, int(a * .8), 2};
    }

    // A parenthesis as tall as what it holds.
    Metrics paren(Canvas* c, bool open, int size, int x, int baseline, int top, int bottom, Rgb ink, int alpha) const {
        const int w = std::max(6, size / 3);
        if (c) {
            const double t = std::max(1.5, size / 14.0), h = bottom - top, bow = w * .55;
            double px = 0, py = 0;
            for (int i = 0; i <= 12; i++) {
                const double k = i / 12.0, y = top + h * k, dx = bow * std::sin(M_PI * k);
                const double xx = open ? x + w * .8 - dx : x + w * .2 + dx;
                if (i) {
                    rgds::appkit::line(*c, px, py, xx, y, t, ink, alpha);
                }
                px = xx, py = y;
            }
        }
        (void)baseline;
        return {w, 0, 0};
    }

    // Children of a fraction or an exponent drop their own closed parentheses: the bar or the raise groups them.
    int unwrap(const Tree& t, int i) const {
        while (i >= 0 && t[i].kind == Kind::Paren && t[i].closed) {
            i = t[i].a;
        }
        return i;
    }

    // A number shown with a sign of its own: -3 as typed, or a carried result kept to 15 digits shown with 12.
    static std::string shown_number(const Node& n) {
        if (n.kind == Kind::Literal) {
            return format(std::strtod(n.text.c_str(), nullptr));
        }
        return n.text;
    }

    static bool negative_number(const Tree& t, int i) {
        if (i < 0) {
            return false;
        }
        const Node& n = t[i];
        return (n.kind == Kind::Num || n.kind == Kind::Literal) && !n.text.empty() && n.text[0] == '-';
    }

    // Does what is set at i begin with a number (a digit, a carried result)? Then a multiplication before it shows
    // its x: 5 x 3, never 53.
    static bool starts_with_number(const Tree& t, int i) {
        while (i >= 0) {
            const Node& n = t[i];
            if (n.kind == Kind::Num || n.kind == Kind::Literal) {
                return true;
            }
            if (n.kind == Kind::Pow || n.kind == Kind::Square || n.kind == Kind::Inverse || n.kind == Kind::Percent ||
                n.kind == Kind::Implicit || n.kind == Kind::Mul) {
                i = n.a;
            } else {
                return false;
            }
        }
        return false;
    }

    // An operand: a negative number in parentheses, as (-3)^2 or 5 - (-3) are written.
    Metrics operand(const Tree& t, int i, int size, Canvas* c, int x, int baseline, int alpha) const {
        if (!negative_number(t, i)) {
            return lay(t, i, size, c, x, baseline, alpha);
        }
        Canvas* none = nullptr;
        const Metrics inner = lay(t, i, size, none, 0, 0, alpha);
        const int top = baseline - std::max(inner.asc, asc(size)) - size / 8;
        const int bottom = baseline + std::max(inner.desc, size / 5);
        int at = x + paren(c, true, size, x, baseline, top, bottom, ink_, alpha).w;
        at += lay(t, i, size, c, at, baseline, alpha).w;
        at += paren(c, false, size, at, baseline, top, bottom, ink_, alpha).w;
        return {at - x, baseline - top, bottom - baseline};
    }

    Metrics lay(const Tree& t, int i, int size, Canvas* c, int x, int baseline, int alpha) const {
        const Rgb ink = ink_;
        if (i < 0) {
            return hole(c, size, x, baseline, alpha);
        }
        const Node& n = t[i];
        switch (n.kind) {
        case Kind::Num:
        case Kind::Literal:
            return num(c, shown_number(n), size, x, baseline, ink, alpha);
        case Kind::Pi:
            return pi(c, size, x, baseline, ink, alpha);
        case Kind::Euler:
            return word(c, "e", size, x, baseline, ink, alpha);
        case Kind::Var:
            return word(c, "x", size, x, baseline, ink, alpha);
        case Kind::Hole:
            return hole(c, size, x, baseline, alpha);
        case Kind::Neg: {
            const Metrics m = word(c, "–", size, x, baseline, ink, alpha);
            Metrics r = operand(t, n.a, size, c, x + m.w + 1, baseline, alpha);
            return {m.w + 1 + r.w, std::max(m.asc, r.asc), std::max(m.desc, r.desc)};
        }
        case Kind::Add:
        case Kind::Sub:
        case Kind::Mul:
        case Kind::Implicit: {
            Metrics l = lay(t, n.a, size, c, x, baseline, alpha);
            int at = x + l.w;
            Metrics op{};
            if (n.kind == Kind::Implicit && !starts_with_number(t, n.b)) {
                at += std::max(1, size / 14);
            } else {
                at += gap(size);
                op = word(c,
                          n.kind == Kind::Add   ? "+"
                          : n.kind == Kind::Sub ? "–"
                                                : "×",
                          size, at, baseline, ink, alpha);
                at += op.w + gap(size);
            }
            Metrics r = operand(t, n.b, size, c, at, baseline, alpha);
            return {at + r.w - x, std::max({l.asc, r.asc, op.asc}), std::max({l.desc, r.desc, op.desc})};
        }
        case Kind::Div: {
            const int small = smaller(size), axis = asc(size) / 2, g = std::max(3, size / 9);
            const double bar = std::max(1.6, size / 16.0);
            Canvas* none = nullptr;
            const int na = unwrap(t, n.a), nb = unwrap(t, n.b);
            const Metrics top = lay(t, na, small, none, 0, 0, alpha), bottom = lay(t, nb, small, none, 0, 0, alpha);
            const int pad = std::max(2, size / 10), w = std::max(top.w, bottom.w) + pad * 2;
            if (c) {
                lay(t, na, small, c, x + (w - top.w) / 2, baseline - axis - g - top.desc, alpha);
                lay(t, nb, small, c, x + (w - bottom.w) / 2, baseline - axis + g + bottom.asc, alpha);
                rgds::appkit::line(*c, x + 1, baseline - axis, x + w - 1, baseline - axis, bar, ink, alpha);
            }
            return {w + 2, axis + g + top.h(), bottom.h() + g - axis};
        }
        case Kind::Pow: {
            Metrics b = operand(t, n.a, size, c, x, baseline, alpha);
            const int small = script(size), raise = asc(size) * 11 / 20;
            Metrics e = lay(t, unwrap(t, n.b), small, c, x + b.w + 1, baseline - raise, alpha);
            return {b.w + 1 + e.w, std::max(b.asc, raise + e.asc), b.desc};
        }
        case Kind::Square:
        case Kind::Inverse:
        case Kind::Percent: {
            Metrics b = operand(t, n.a, size, c, x, baseline, alpha);
            if (n.kind == Kind::Percent) {
                Metrics p = word(c, "%", size, x + b.w + 1, baseline, ink, alpha);
                return {b.w + 1 + p.w, std::max(b.asc, p.asc), b.desc};
            }
            const int small = script(size), raise = asc(size) * 11 / 20;
            Metrics e = word(c, n.kind == Kind::Square ? "2" : "–1", small, x + b.w + 1, baseline - raise, ink, alpha);
            return {b.w + 1 + e.w, std::max(b.asc, raise + e.asc), b.desc};
        }
        case Kind::Paren:
        case Kind::Func: {
            int at = x;
            if (n.kind == Kind::Func && n.text == "R") {
                return root(t, n, size, c, x, baseline, alpha);
            }
            if (n.kind == Kind::Func) {
                const char f = n.text[0];
                const char* name = f == 'S'   ? "sin"
                                   : f == 'C' ? "cos"
                                   : f == 'T' ? "tan"
                                   : f == 's' ? "asin"
                                   : f == 'c' ? "acos"
                                   : f == 't' ? "atan"
                                   : f == 'L' ? "ln"
                                              : "log";
                at += word(c, name, size, at, baseline, ink, alpha).w + 1;
            }
            Canvas* none = nullptr;
            const Metrics inner = lay(t, n.a, size, none, 0, 0, alpha);
            const int top = baseline - std::max(inner.asc, asc(size)) - size / 8;
            const int bottom = baseline + std::max(inner.desc, size / 5);
            at += paren(c, true, size, at, baseline, top, bottom, ink, alpha).w;
            lay(t, n.a, size, c, at, baseline, alpha);
            at += inner.w;
            // Not typed yet: = will close it; shown faintly where it will go.
            at += paren(c, false, size, at, baseline, top, bottom, n.closed ? ink : faint_,
                        n.closed ? alpha : alpha * 2 / 5)
                      .w;
            return {at - x, baseline - top, bottom - baseline};
        }
        }
        return {};
    }

    Metrics root(const Tree& t, const Node& n, int size, Canvas* c, int x, int baseline, int alpha) const {
        Canvas* none = nullptr;
        const Metrics inner = lay(t, n.a, size, none, 0, 0, alpha);
        const int pad = std::max(3, size / 8), top = baseline - std::max(inner.asc, asc(size)) - pad;
        const int bottom = baseline + std::max(inner.desc, 2), sign = int(size * .5);
        if (c) {
            const double th = std::max(1.6, size / 14.0), mid = baseline - asc(size) * .4;
            const Rgb bar = n.closed ? ink_ : faint_;
            rgds::appkit::line(*c, x + 1, mid, x + sign * .28, mid - th * .4, th, ink_, alpha);
            rgds::appkit::line(*c, x + sign * .28, mid - th * .4, x + sign * .55, bottom, th, ink_, alpha);
            rgds::appkit::line(*c, x + sign * .55, bottom, x + sign * .95, top, th, ink_, alpha);
            rgds::appkit::line(*c, x + sign * .95, top, x + sign + inner.w + pad, top, th, bar,
                               n.closed ? alpha : alpha * 2 / 5);
        }
        lay(t, n.a, size, c, x + sign + pad / 2, baseline, alpha);
        return {sign + inner.w + pad + 2, baseline - top + 2, bottom - baseline};
    }

    Metrics hole(Canvas* c, int size, int x, int baseline, int alpha) const {
        const int a = asc(size), w = std::max(8, size * 11 / 20);
        if (c) {
            c->rounded_rect(x + 2, baseline - a, w - 4, a, std::max(2, size / 10), faint_, alpha / 3);
        }
        return {w, a, 2};
    }
};

} // namespace calc
