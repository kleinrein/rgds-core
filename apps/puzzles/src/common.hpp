// SPDX-License-Identifier: GPL-3.0-or-later
// Puzzle pack: what the four games share. The Host (the app, main.cpp) gives each game the kit's services plus the
// pack's own (sounds, statistics, the way back to the games' hub); View is one game's two panels; Menu is the
// in-game menu sheet (START); Stats are one game's (or one variant's) wins, best time and streak; and a few drawing
// helpers in the launcher's look that the kit does not have: anti-aliased polygons (card suits), tool glyphs, a
// tool button, and the result card shown when a game ends.
#pragma once
#include "rgds/appkit.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace puzzles {

namespace kit = rgds::appkit;
using kit::Box;
using kit::Button;
using kit::Canvas;
using kit::Rgb;
using kit::Screen;

// ---- small things --------------------------------------------------------------------------------------------

// A small fast generator (splitmix64): the same seed deals the same game on every machine.
struct Rng {
    uint64_t s = 1;

    explicit Rng(uint64_t seed = 1) : s(seed ? seed : 0x9E3779B97F4A7C15ull) {}

    uint64_t next() {
        uint64_t z = (s += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31);
    }

    int below(int n) { return n <= 1 ? 0 : int(next() % uint64_t(n)); }

    template <class T> void shuffle(std::vector<T>& v) {
        for (size_t i = v.size(); i > 1; i--) {
            std::swap(v[i - 1], v[size_t(below(int(i)))]);
        }
    }
};

// A translated template with {0}, {1}... filled in.
inline std::string fill(std::string s, const std::vector<std::string>& with) {
    for (size_t i = 0; i < with.size(); i++) {
        const std::string key = "{" + std::to_string(i) + "}";
        for (size_t at = s.find(key); at != std::string::npos; at = s.find(key, at + with[i].size())) {
            s.replace(at, key.size(), with[i]);
        }
    }
    return s;
}

// 75 -> "1:15", 3725 -> "1:02:05".
inline std::string clock_text(double seconds) {
    const long s = std::max(0L, long(seconds));
    char buf[32];
    if (s >= 3600) {
        std::snprintf(buf, sizeof buf, "%ld:%02ld:%02ld", s / 3600, s / 60 % 60, s % 60);
    } else {
        std::snprintf(buf, sizeof buf, "%ld:%02ld", s / 60, s % 60);
    }
    return buf;
}

// The time played, from the clock itself: the kit's dt stops at a tenth of a second, and a game waiting for its next
// second sleeps far longer. A gap of more than two seconds (asleep, the lid shut) is not play.
struct PlayClock {
    uint32_t last = 0;
    bool running = false;

    // Seconds since the last call, 0 on the first after restart().
    double step(uint32_t now) {
        const uint32_t gap = running ? now - last : 0;
        last = now;
        running = true;
        return gap > 2000 ? 0 : gap / 1000.0;
    }

    void restart() { running = false; }
};

// One of these went down this step (a release alone also counts as buttons_used).
inline bool any_pressed(const kit::Input& in, std::initializer_list<Button> list) {
    return std::any_of(list.begin(), list.end(), [&in](Button b) { return in.pressed(b); });
}

inline std::vector<std::string> split(const std::string& s, char by) {
    std::vector<std::string> out;
    size_t at = 0;
    for (;;) {
        const size_t next = s.find(by, at);
        out.push_back(s.substr(at, next == std::string::npos ? next : next - at));
        if (next == std::string::npos) {
            break;
        }
        at = next + 1;
    }
    return out;
}

inline Rgb hex(uint32_t v) {
    return Rgb::hex(v);
}

// ---- statistics ----------------------------------------------------------------------------------------------

// One game's record (one variant: Draw 1, Sudoku Hard, Mines Expert...). A game ends won or not: given up (a new
// game started with moves made) and lost both end the streak.
struct Stats {
    int played = 0, won = 0, streak = 0, best_streak = 0;
    double best = 0; // the fastest win in seconds, 0 before any

    void record(bool win, double seconds) {
        played++;
        if (win) {
            won++;
            streak++;
            best_streak = std::max(best_streak, streak);
            if (seconds > 0 && (best <= 0 || seconds < best)) {
                best = seconds;
            }
        } else {
            streak = 0;
        }
    }

    void load(const kit::Store& s, const std::string& key) {
        const auto f = split(s.get(key), ',');
        if (f.size() < 5) {
            return;
        }
        played = std::atoi(f[0].c_str());
        won = std::atoi(f[1].c_str());
        streak = std::atoi(f[2].c_str());
        best_streak = std::atoi(f[3].c_str());
        best = std::atof(f[4].c_str());
    }

    std::string text() const {
        char buf[96];
        std::snprintf(buf, sizeof buf, "%d,%d,%d,%d,%.1f", played, won, streak, best_streak, best);
        return buf;
    }
};

// ---- the host -------------------------------------------------------------------------------------------------

enum class Sfx {
    Tap,
    Place,
    Flip,
    Deal,
    Pencil,
    Line,
    Win,
    Flag,
    Open,
    Boom,
    Error,
    Count
};
enum class GameId {
    Solitaire,
    Sudoku,
    Nonogram,
    Mines,
    Count
};
constexpr int game_count = int(GameId::Count);

class Host : public kit::App {
public:
    virtual void sfx(Sfx which, double volume = 1, double pan = 0) = 0;
    virtual void go_hub() = 0;
    virtual Stats& stats(const std::string& key) = 0;
    virtual bool sounds_on() const = 0;
    virtual void set_sounds(bool on) = 0;

    // A translated template filled in.
    std::string trf(const std::string& english, const std::vector<std::string>& with) const {
        return fill(tr(english), with);
    }

    // A seed for a new game: --seed N for tests, else the clock.
    virtual uint64_t new_seed() = 0;
};

// One game: both panels while it is open.
class View {
public:
    explicit View(Host& host) : h(host) {}

    virtual ~View() = default;

    virtual void enter() {}

    // Going back to the hub, and before the hub opens a game: menus and result cards close, held rumble stops.
    virtual void leave() {}

    void restart_clock() { play_clock_.restart(); }

    virtual void update(const kit::Input& in, double dt) = 0;
    virtual void draw_top(Canvas& c) = 0;
    virtual void draw_bottom(Canvas& c) = 0;

    virtual void draw_stage(Canvas&, Screen, int) {}

    virtual void load(const kit::Store&) {}

    virtual void save(kit::Store&) const {}

    // A game in progress the hub offers to resume, and its time.
    virtual bool in_progress() const { return false; }

    virtual double seconds() const { return 0; }

    // Test scripts (--script "sol new 1 42; sol move..."): the words after the game's name. Returns false when the
    // command is not understood.
    virtual bool command(const std::vector<std::string>&) { return false; }

    // A line or more for --dump.
    virtual std::string dump() const { return ""; }

protected:
    Host& h;
    PlayClock play_clock_; // stepped once every update
};

// ---- drawing --------------------------------------------------------------------------------------------------

using Pt = std::pair<double, double>;

// A filled polygon in layout units, anti-aliased in the panel's own pixels (four sub-rows a pixel, exact coverage
// along each sub-row), so a suit is as sharp on the Plus as on the RG DS.
inline void fill_poly(Canvas& c, const std::vector<Pt>& pts, Rgb ink, int alpha = 255) {
    if (pts.size() < 3) {
        return;
    }
    const double k = c.scale();
    double y0 = 1e9, y1 = -1e9, x0 = 1e9, x1 = -1e9;
    for (const auto& p : pts) {
        y0 = std::min(y0, p.second * k), y1 = std::max(y1, p.second * k);
        x0 = std::min(x0, p.first * k), x1 = std::max(x1, p.first * k);
    }
    const int py0 = std::max(0, int(std::floor(y0))), py1 = std::min(c.pixel_h() - 1, int(std::ceil(y1)));
    const int px0 = std::max(0, int(std::floor(x0))), px1 = std::min(c.pixel_w() - 1, int(std::ceil(x1)));
    if (px1 < px0 || py1 < py0) {
        return;
    }
    std::vector<float> cover(size_t(px1 - px0 + 2));
    std::vector<double> xs;
    for (int py = py0; py <= py1; py++) {
        std::fill(cover.begin(), cover.end(), 0.f);
        for (int sub = 0; sub < 4; sub++) {
            const double sy = py + (sub + .5) / 4;
            xs.clear();
            for (size_t i = 0; i < pts.size(); i++) {
                const Pt a = pts[i], b = pts[(i + 1) % pts.size()];
                const double ay = a.second * k, by = b.second * k;
                if ((ay <= sy && by > sy) || (by <= sy && ay > sy)) {
                    xs.push_back(a.first * k + (sy - ay) / (by - ay) * (b.first * k - a.first * k));
                }
            }
            std::sort(xs.begin(), xs.end());
            for (size_t i = 0; i + 1 < xs.size(); i += 2) {
                const double l = std::max(xs[i], double(px0)), r = std::min(xs[i + 1], double(px1 + 1));
                if (r <= l) {
                    continue;
                }
                const int li = int(std::floor(l)), ri = int(std::floor(r));
                if (li == ri) {
                    cover[size_t(li - px0)] += float((r - l) / 4);
                } else {
                    cover[size_t(li - px0)] += float((li + 1 - l) / 4);
                    for (int x = li + 1; x < ri; x++) {
                        cover[size_t(x - px0)] += .25f;
                    }
                    if (ri <= px1) {
                        cover[size_t(ri - px0)] += float((r - ri) / 4);
                    }
                }
            }
        }
        for (int x = px0; x <= px1; x++) {
            const float v = std::min(1.f, cover[size_t(x - px0)]);
            if (v > .004f) {
                c.put_px(x, py, ink, int(alpha * v + .5f));
            }
        }
    }
}

inline std::vector<Pt> circle_pts(double cx, double cy, double r, int n = 0) {
    if (n <= 0) {
        n = std::clamp(int(r * 2.2), 12, 48);
    }
    std::vector<Pt> p;
    for (int i = 0; i < n; i++) {
        const double a = 2 * M_PI * i / n;
        p.push_back({cx + std::cos(a) * r, cy + std::sin(a) * r});
    }
    return p;
}

inline void fill_circle(Canvas& c, double cx, double cy, double r, Rgb ink, int alpha = 255) {
    fill_poly(c, circle_pts(cx, cy, r), ink, alpha);
}

// The four suits: 0 spades, 1 hearts, 2 diamonds, 3 clubs, `s` the height in layout units, centred on cx, cy.
inline void draw_suit(Canvas& c, int suit, double cx, double cy, double s, Rgb ink) {
    switch (suit) {
    case 1: { // heart: two lobes over a point
        const double r = s * .27;
        fill_circle(c, cx - s * .23, cy - s * .16, r, ink);
        fill_circle(c, cx + s * .23, cy - s * .16, r, ink);
        fill_poly(c, {{cx - s * .49, cy - s * .08}, {cx + s * .49, cy - s * .08}, {cx, cy + s * .46}}, ink);
        fill_poly(c, {{cx - s * .2, cy - s * .2}, {cx + s * .2, cy - s * .2}, {cx, cy + s * .1}}, ink);
        break;
    }
    case 2: // diamond
        fill_poly(c, {{cx, cy - s * .5}, {cx + s * .36, cy}, {cx, cy + s * .5}, {cx - s * .36, cy}}, ink);
        break;
    case 0: { // spade: a heart upside down and a stem
        const double r = s * .25;
        fill_circle(c, cx - s * .22, cy + s * .1, r, ink);
        fill_circle(c, cx + s * .22, cy + s * .1, r, ink);
        fill_poly(c, {{cx, cy - s * .5}, {cx + s * .46, cy + s * .06}, {cx - s * .46, cy + s * .06}}, ink);
        fill_poly(c, {{cx, cy + s * .1}, {cx + s * .16, cy + s * .5}, {cx - s * .16, cy + s * .5}}, ink);
        break;
    }
    default: { // club: three leaves and a stem
        const double r = s * .21;
        fill_circle(c, cx, cy - s * .24, r, ink);
        fill_circle(c, cx - s * .24, cy + s * .08, r, ink);
        fill_circle(c, cx + s * .24, cy + s * .08, r, ink);
        fill_poly(c, {{cx - s * .1, cy}, {cx + s * .1, cy}, {cx + s * .1, cy + s * .1}, {cx - s * .1, cy + s * .1}},
                  ink);
        fill_poly(c, {{cx, cy - s * .02}, {cx + s * .15, cy + s * .5}, {cx - s * .15, cy + s * .5}}, ink);
        break;
    }
    }
}

// Tool glyphs for the buttons, drawn with lines in the panel's own pixels.
enum class Glyph {
    Undo,
    Pencil,
    Erase,
    Hint,
    Menu,
    Flag,
    Cross,
    Fill,
    Draw,
    Auto,
    Restart,
    Grid
};

inline void draw_flag(Canvas& c, double cx, double cy, double s, Rgb pole, Rgb cloth) {
    const double t = std::max(1.6, s / 11);
    kit::line(c, cx - s * .18, cy - s * .42, cx - s * .18, cy + s * .38, t, pole);
    fill_poly(c, {{cx - s * .16, cy - s * .44}, {cx + s * .36, cy - s * .22}, {cx - s * .16, cy}}, cloth);
    kit::line(c, cx - s * .38, cy + s * .4, cx + s * .1, cy + s * .4, t, pole);
}

inline void draw_glyph(Canvas& c, Glyph g, double cx, double cy, double s, Rgb ink) {
    const double t = std::max(2.0, s / 10);
    switch (g) {
    case Glyph::Undo: { // an arc turning back with its arrow head
        std::vector<double> xs, ys;
        for (int i = 0; i <= 20; i++) {
            const double a = M_PI * (-.15 + 1.25 * i / 20.0);
            xs.push_back(cx + std::cos(a) * s * .3 + s * .04);
            ys.push_back(cy + std::sin(a) * s * .28 + s * .02);
        }
        kit::polyline(c, xs, ys, t, ink);
        const double ex = xs.back(), ey = ys.back();
        fill_poly(c, {{ex - s * .2, ey - s * .02}, {ex + s * .12, ey - s * .2}, {ex + s * .1, ey + s * .16}}, ink);
        break;
    }
    case Glyph::Pencil: {
        const double a = s * .32;
        fill_poly(c,
                  {{cx + a, cy - a - s * .08},
                   {cx + a + s * .08, cy - a},
                   {cx - a + s * .1, cy + a + s * .02},
                   {cx - a - s * .02, cy + a - s * .1}},
                  ink);
        fill_poly(c,
                  {{cx - a + s * .1, cy + a + s * .02},
                   {cx - a - s * .02, cy + a - s * .1},
                   {cx - a - s * .1, cy + a + s * .1}},
                  ink);
        break;
    }
    case Glyph::Erase: { // a block eraser at a slant over a line
        fill_poly(c,
                  {{cx - s * .05, cy - s * .38},
                   {cx + s * .38, cy + s * .02},
                   {cx + s * .06, cy + s * .32},
                   {cx - s * .36, cy - s * .08}},
                  ink);
        kit::line(c, cx - s * .4, cy + s * .4, cx + s * .4, cy + s * .4, t * .8, ink);
        break;
    }
    case Glyph::Hint: { // a light bulb
        fill_circle(c, cx, cy - s * .1, s * .26, ink);
        fill_poly(c,
                  {{cx - s * .14, cy + s * .08},
                   {cx + s * .14, cy + s * .08},
                   {cx + s * .1, cy + s * .26},
                   {cx - s * .1, cy + s * .26}},
                  ink);
        kit::line(c, cx - s * .1, cy + s * .34, cx + s * .1, cy + s * .34, t, ink);
        break;
    }
    case Glyph::Menu:
        for (int i = -1; i <= 1; i++) {
            kit::line(c, cx - s * .3, cy + i * s * .22, cx + s * .3, cy + i * s * .22, t, ink);
        }
        break;
    case Glyph::Flag:
        draw_flag(c, cx, cy, s, ink, ink);
        break;
    case Glyph::Cross:
        kit::line(c, cx - s * .26, cy - s * .26, cx + s * .26, cy + s * .26, t * 1.2, ink);
        kit::line(c, cx - s * .26, cy + s * .26, cx + s * .26, cy - s * .26, t * 1.2, ink);
        break;
    case Glyph::Fill:
        c.rounded_rect(int(cx - s * .3), int(cy - s * .3), int(s * .6), int(s * .6), 3, ink);
        break;
    case Glyph::Draw: // a stack of cards
        c.rounded_rect(int(cx - s * .3), int(cy - s * .36), int(s * .5), int(s * .64), 4, ink, 120);
        c.rounded_rect(int(cx - s * .2), int(cy - s * .26), int(s * .5), int(s * .64), 4, ink);
        break;
    case Glyph::Auto: // two chevrons up
        for (int i = 0; i < 2; i++) {
            const double y = cy + s * (.12 - i * .26);
            kit::line(c, cx - s * .28, y + s * .14, cx, y - s * .12, t, ink);
            kit::line(c, cx, y - s * .12, cx + s * .28, y + s * .14, t, ink);
        }
        break;
    case Glyph::Restart: {
        std::vector<double> xs, ys;
        for (int i = 0; i <= 24; i++) {
            const double a = M_PI * (.3 + 1.6 * i / 24.0);
            xs.push_back(cx + std::cos(a) * s * .3);
            ys.push_back(cy + std::sin(a) * s * .3);
        }
        kit::polyline(c, xs, ys, t, ink);
        const double ex = xs.back(), ey = ys.back();
        fill_poly(c, {{ex - s * .14, ey - s * .12}, {ex + s * .16, ey - s * .1}, {ex, ey + s * .14}}, ink);
        break;
    }
    case Glyph::Grid:
        for (int i = 0; i < 3; i++) {
            for (int j = 0; j < 3; j++) {
                c.rounded_rect(int(cx - s * .36 + i * s * .26), int(cy - s * .36 + j * s * .26), int(s * .2),
                               int(s * .2), 2, ink);
            }
        }
        break;
    }
}

// `s` at 16 on one line, or on two when it is wider than `w`: broken at a space, else between letters.
inline std::pair<std::string, std::string> two_lines(const Host& h, const std::string& s, int w) {
    const auto& f = h.font();
    if (f.measure(s, 16) <= w) {
        return {s, ""};
    }
    size_t cut = 0, space = 0;
    for (size_t i = 1; i <= s.size(); i++) {
        if (i < s.size() && (uint8_t(s[i]) & 0xC0) == 0x80) {
            continue; // inside a letter
        }
        if (f.measure(s.substr(0, i), 16) > w) {
            break;
        }
        cut = i;
        if (i < s.size() && s[i] == ' ') {
            space = i;
        }
    }
    const size_t at = space ? space : cut;
    return {s.substr(0, at), f.fit(s.substr(at + (space ? 1 : 0)), 16, w)};
}

// A tool button in the launcher's look: a raised pill (accent when lit), a glyph and a short word under it.
inline void tool_button(Canvas& c, const Host& h, const Box& b, Glyph g, const std::string& label, bool lit,
                        bool focused = false, double press = 0, bool enabled = true) {
    const auto& l = h.look();
    if (focused) {
        c.rounded_rect(b.x - 4, b.y - 4, b.w + 8, b.h + 8, 18, l.accent);
        c.rounded_rect(b.x - 2, b.y - 2, b.w + 4, b.h + 4, 16, l.background);
    }
    const Rgb fill = lit ? l.accent : l.panel;
    play::raised(c, l, b.x, b.y, b.w, b.h, 14, fill, press);
    const Rgb ink = enabled ? (lit ? l.on_accent : play::Look::ink_on(fill)) : l.muted;
    const int dy = int(std::lround(2 * press));
    if (label.empty() || b.h < 56) {
        draw_glyph(c, g, b.x + b.w / 2.0, b.y + b.h / 2.0 + dy, std::min(b.w, b.h) * .5, ink);
        return;
    }
    // Two words that are too long go on two lines, with the glyph a little higher.
    std::string word = h.font().fit(label, 16, b.w - 2), more;
    if (word != label && label.find(' ') != std::string::npos && b.h >= 90) {
        std::tie(word, more) = two_lines(h, label, b.w - 2);
    }
    draw_glyph(c, g, b.x + b.w / 2.0, b.y + b.h * (more.empty() ? .38 : .3) + dy, std::min(30.0, b.h * .42), ink);
    kit::text(c, h.font(), b.x + b.w / 2, b.y + b.h - (more.empty() ? 10 : 30) + dy, word, 16, ink, 0);
    if (!more.empty()) {
        kit::text(c, h.font(), b.x + b.w / 2, b.y + b.h - 10 + dy, more, 16, ink, 0);
    }
}

// A pill with a word (segments, menu rows): accent when lit.
inline void word_button(Canvas& c, const Host& h, const Box& b, const std::string& label, bool lit, bool focused,
                        int size = 20) {
    const auto& l = h.look();
    if (focused) {
        c.rounded_rect(b.x - 4, b.y - 4, b.w + 8, b.h + 8, 18, l.accent);
        c.rounded_rect(b.x - 2, b.y - 2, b.w + 4, b.h + 4, 16, l.background);
    }
    const Rgb fill = lit ? l.accent : l.panel;
    play::raised(c, l, b.x, b.y, b.w, b.h, std::min(14, b.h / 2), fill);
    const Rgb ink = lit ? l.on_accent : play::Look::ink_on(fill);
    kit::text(c, h.font(), b.x + b.w / 2, h.font().centred(size, b.y + b.h / 2), h.font().fit(label, size, b.w - 12),
              size, ink, 0);
}

// A label at 20, or 16 when it is too long for that: `x` its left edge, `w` its room.
inline void label_text(Canvas& c, const Host& h, int x, int cy, int w, const std::string& s, Rgb ink) {
    const int size = h.font().measure(s, 20) <= w ? 20 : 16;
    kit::text(c, h.font(), x, h.font().centred(size, cy), h.font().fit(s, size, w), size, ink);
}

// A quiet note at 16 on one line, or on two when it is longer than `w`; align as kit::text.
inline void note_text(Canvas& c, const Host& h, int x, int cy, int w, const std::string& s, int align) {
    const auto& f = h.font();
    const auto [first, rest] = two_lines(h, s, w);
    if (rest.empty()) {
        kit::text(c, f, x, f.centred(16, cy), first, 16, h.look().muted, align);
        return;
    }
    kit::text(c, f, x, f.centred(16, cy - 11), first, 16, h.look().muted, align);
    kit::text(c, f, x, f.centred(16, cy + 11), rest, 16, h.look().muted, align);
}

// A header line on the top panel: the game's name small at the left, as the other apps do.
inline void header(Canvas& c, const Host& h, const std::string& title, const std::string& right = "") {
    const auto& l = h.look();
    kit::text(c, h.font(), 24, h.font().centred(16, 22), title, 16, l.muted);
    if (!right.empty()) {
        kit::text(c, h.font(), 616, h.font().centred(16, 22), right, 16, l.muted, 1);
    }
}

// ---- the menu sheet (START in every game) ----------------------------------------------------------------------

struct MenuItem {
    std::string id, label;
    std::vector<std::string> choices; // a choice row when not empty (Left/Right or a tap change it)
    int choice = 0;

    MenuItem(std::string i, std::string l) : id(std::move(i)), label(std::move(l)) {}

    MenuItem(std::string i, std::string l, std::vector<std::string> c, int at)
        : id(std::move(i)), label(std::move(l)), choices(std::move(c)), choice(at) {}
};

class Menu {
public:
    bool open = false;
    int focus = 0;
    std::vector<MenuItem> items;
    std::string title;

    void show(std::vector<MenuItem> list, const std::string& heading) {
        items = std::move(list);
        title = heading;
        focus = 0;
        open = true;
    }

    // Asked before a new game drops the one in progress: "drop" when it may.
    void ask_new(const Host& h) {
        show({{"continue", h.tr("Keep playing")}, {"drop", h.tr("New game")}}, h.tr("End this game?"));
    }

    MenuItem* item(const std::string& id) {
        for (auto& i : items) {
            if (i.id == id) {
                return &i;
            }
        }
        return nullptr;
    }

    // One step. Returns the id of a row that was chosen (A or a tap), "choice" when a choice row changed, "close"
    // when B/START closed it, or "".
    std::string update(Host& h, const kit::Input& in) {
        if (!open) {
            return "";
        }
        const int n = int(items.size());
        if (in.pressed(Button::Up) || in.pressed(Button::Down)) {
            focus = (focus + (in.pressed(Button::Up) ? n - 1 : 1)) % n;
            h.haptic(kit::App::Haptic::Tick);
            h.redraw();
        }
        if (in.pressed(Button::Left) || in.pressed(Button::Right)) {
            auto& it = items[size_t(focus)];
            if (!it.choices.empty()) {
                const int m = int(it.choices.size());
                it.choice = (it.choice + (in.pressed(Button::Left) ? m - 1 : 1)) % m;
                h.haptic(kit::App::Haptic::Detent);
                h.redraw();
                return "choice";
            }
        }
        if (in.pressed(Button::B) || in.pressed(Button::Start)) {
            open = false;
            h.haptic(kit::App::Haptic::Back);
            h.redraw();
            return "close";
        }
        if (in.pressed(Button::A)) {
            return activate(h, focus);
        }
        if (in.touch.tap()) {
            for (int i = 0; i < n; i++) {
                if (row(i).contains(in.touch.x, in.touch.y)) {
                    focus = i;
                    return activate(h, i);
                }
            }
            if (!sheet().contains(in.touch.x, in.touch.y)) {
                open = false;
                h.haptic(kit::App::Haptic::Back);
                h.redraw();
                return "close";
            }
        }
        return "";
    }

    Box sheet() const {
        const int n = int(items.size()), hgt = 64 + n * 62;
        return {112, std::max(8, (480 - hgt) / 2), 416, hgt};
    }

    Box row(int i) const {
        const Box s = sheet();
        return {s.x + 16, s.y + 56 + i * 62, s.w - 32, 54};
    }

    void draw(Canvas& c, const Host& h) const {
        if (!open) {
            return;
        }
        const auto& l = h.look();
        c.fill_rect(0, 0, 640, 480, l.background, 200);
        const Box s = sheet();
        play::soft_round(c, s.x, s.y + 6, s.w, s.h, 18, l.shadow(), l.dark ? 120 : 50);
        play::card(c, l, s, false, 18);
        kit::text(c, h.font(), s.x + s.w / 2, h.font().centred(20, s.y + 30), title, 20, l.muted, 0);
        for (int i = 0; i < int(items.size()); i++) {
            const auto& it = items[size_t(i)];
            const Box b = row(i);
            const bool f = i == focus;
            if (f) {
                c.rounded_rect(b.x - 3, b.y - 3, b.w + 6, b.h + 6, 17, l.accent);
                c.rounded_rect(b.x - 1, b.y - 1, b.w + 2, b.h + 2, 15, l.background);
            }
            const Rgb fill = i == 0 ? l.accent : l.panel;
            play::raised(c, l, b.x, b.y, b.w, b.h, 14, fill);
            const Rgb ink = i == 0 ? l.on_accent : play::Look::ink_on(fill);
            if (it.choices.empty()) {
                kit::text(c, h.font(), b.x + b.w / 2, h.font().centred(24, b.y + b.h / 2), it.label, 24, ink, 0);
            } else {
                kit::text(c, h.font(), b.x + 18, h.font().centred(20, b.y + b.h / 2), it.label, 20, ink);
                const std::string v = it.choices[size_t(it.choice)];
                const int right = b.x + b.w - 18;
                kit::text(c, h.font(), right - 22, h.font().centred(20, b.y + b.h / 2), v, 20, l.accent, 1);
                const int cy = b.y + b.h / 2;
                kit::line(c, right - 8, cy - 7, right - 2, cy, 2.4, l.muted);
                kit::line(c, right - 2, cy, right - 8, cy + 7, 2.4, l.muted);
            }
        }
    }

private:
    std::string activate(Host& h, int i) {
        auto& it = items[size_t(i)];
        if (!it.choices.empty()) {
            it.choice = (it.choice + 1) % int(it.choices.size());
            h.haptic(kit::App::Haptic::Detent);
            h.redraw();
            return "choice";
        }
        h.haptic(kit::App::Haptic::Select);
        open = false;
        h.redraw();
        return it.id;
    }
};

// ---- the result card (a game won or lost) ---------------------------------------------------------------------

struct Result {
    bool shown = false, won = false;
    std::string title;
    std::vector<std::pair<std::string, std::string>> lines; // label, value
    int focus = 0;                                          // 0 New game, 1 Games
    const char* labels[2] = {"New game", "Games"};          // translated when drawn

    Box card() const { return {96, 60, 448, 360}; }

    Box button(int i) const { return {card().x + 20 + i * 210, card().y + card().h - 76, 198, 56}; }

    // 1 New game, 2 Games, 0 nothing.
    int update(Host& h, const kit::Input& in) {
        if (!shown) {
            return 0;
        }
        if (in.pressed(Button::Left) || in.pressed(Button::Right)) {
            focus = 1 - focus;
            h.haptic(kit::App::Haptic::Tick);
            h.redraw(Screen::Bottom);
        }
        if (in.pressed(Button::A) || in.pressed(Button::Start)) {
            return focus + 1;
        }
        if (in.pressed(Button::B)) {
            return 2;
        }
        if (in.touch.tap()) {
            for (int i = 0; i < 2; i++) {
                if (button(i).contains(in.touch.x, in.touch.y)) {
                    return i + 1;
                }
            }
        }
        return 0;
    }

    void draw(Canvas& c, const Host& h, double appear = 1) const {
        if (!shown) {
            return;
        }
        const auto& l = h.look();
        c.fill_rect(0, 0, 640, 480, l.background, int(170 * appear));
        Box b = card();
        b.y += int((1 - appear) * 60);
        play::soft_round(c, b.x, b.y + 8, b.w, b.h, 20, l.shadow(), l.dark ? 130 : 60);
        play::card(c, l, b, false, 20);
        kit::text(c, h.font(), b.x + b.w / 2, b.y + 58, title, 36, won ? l.accent : l.ink, 0);
        int y = b.y + 112;
        for (const auto& [label, value] : lines) {
            kit::text(c, h.font(), b.x + 36, y, label, 20, l.muted);
            kit::text(c, h.font(), b.x + b.w - 36, y, value, 24, l.ink, 1);
            c.fill_rect(b.x + 30, y + 14, b.w - 60, 1, l.line, 160);
            y += 44;
        }
        for (int i = 0; i < 2; i++) {
            Box bb = button(i);
            bb.y += int((1 - appear) * 60);
            word_button(c, h, bb, h.tr(labels[i]), i == 0, i == focus, 24);
        }
    }
};

} // namespace puzzles
