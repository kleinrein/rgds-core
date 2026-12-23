// SPDX-License-Identifier: GPL-3.0-or-later
// Mines. The top panel shows the whole field, the mines left and the time, with the part the lower panel shows
// outlined (a tap there on the RG DS brings that part down). The bottom panel is a zoomed window you open and flag
// in: A opens (or chords on a number), X flags, Y swaps what A and a tap do; by touch a tap opens, a long press or the
// Flag tool flags, a drag moves the window. The first cell opened is never a mine and always opens an area. An opened
// area spreads outward on both panels at once; a mine shakes both panels, the bottom first and the top after it, across
// the hinge.
//
// mine::Field is the rules alone, for the self-test.
#pragma once
#include "common.hpp"

#include <deque>
#include <string>
#include <vector>

namespace puzzles {

namespace mine {

struct Level {
    int w, h, mines;
};

inline const Level& level(int i) {
    static const Level l[3] = {{9, 9, 10}, {16, 16, 40}, {30, 16, 99}};
    return l[std::clamp(i, 0, 2)];
}

enum : uint8_t {
    Hidden = 0,
    Open = 1,
    Flag = 2
};

struct Field {
    int w = 9, h = 9, mines = 10;
    std::vector<uint8_t> mine, state;
    bool placed = false, lost = false;
    int hit = -1;
    uint64_t seed = 1;

    void reset(int width, int height, int count, uint64_t s) {
        w = width, h = height, mines = std::min(count, width * height - 9);
        mine.assign(size_t(w * h), 0);
        state.assign(size_t(w * h), Hidden);
        placed = lost = false;
        hit = -1;
        seed = s;
    }

    bool inside(int x, int y) const { return x >= 0 && y >= 0 && x < w && y < h; }

    template <class F> void around(int i, F f) const {
        const int x = i % w, y = i / w;
        for (int dy = -1; dy <= 1; dy++) {
            for (int dx = -1; dx <= 1; dx++) {
                if ((dx || dy) && inside(x + dx, y + dy)) {
                    f((y + dy) * w + x + dx);
                }
            }
        }
    }

    int count(int i) const {
        int n = 0;
        around(i, [&](int j) { n += mine[size_t(j)]; });
        return n;
    }

    int flags_around(int i) const {
        int n = 0;
        around(i, [&](int j) { n += state[size_t(j)] == Flag; });
        return n;
    }

    // Mines go anywhere but the first cell opened and the eight around it.
    void place(int safe) {
        std::vector<int> spots;
        const int sx = safe % w, sy = safe / w;
        for (int i = 0; i < w * h; i++) {
            if (std::abs(i % w - sx) > 1 || std::abs(i / w - sy) > 1) {
                spots.push_back(i);
            }
        }
        Rng rng(seed);
        rng.shuffle(spots);
        for (int k = 0; k < mines && k < int(spots.size()); k++) {
            mine[size_t(spots[size_t(k)])] = 1;
        }
        placed = true;
    }

    // Opens a cell; an empty one opens its neighbours in turn. Returns each cell opened with its distance from
    // where it began (the spread's timing). A mine sets `lost`.
    std::vector<std::pair<int, int>> open(int i) {
        std::vector<std::pair<int, int>> out;
        if (i < 0 || i >= w * h || state[size_t(i)] != Hidden || lost) {
            return out;
        }
        if (!placed) {
            place(i);
        }
        if (mine[size_t(i)]) {
            state[size_t(i)] = Open;
            lost = true;
            hit = i;
            out.push_back({i, 0});
            return out;
        }
        std::deque<std::pair<int, int>> queue{{i, 0}};
        state[size_t(i)] = Open;
        while (!queue.empty()) {
            const int c = queue.front().first, d = queue.front().second;
            queue.pop_front();
            out.push_back({c, d});
            if (count(c)) {
                continue;
            }
            around(c, [&](int j) {
                if (state[size_t(j)] == Hidden && !mine[size_t(j)]) {
                    state[size_t(j)] = Open;
                    queue.push_back({j, d + 1});
                }
            });
        }
        return out;
    }

    // On an open number with as many flags around it: opens the rest around it.
    std::vector<std::pair<int, int>> chord(int i) {
        std::vector<std::pair<int, int>> out;
        if (state[size_t(i)] != Open || !count(i) || flags_around(i) != count(i)) {
            return out;
        }
        around(i, [&](int j) {
            if (state[size_t(j)] != Hidden) {
                return;
            }
            for (const auto& cd : open(j)) {
                out.push_back({cd.first, cd.second + 1});
            }
        });
        return out;
    }

    bool toggle_flag(int i) {
        if (state[size_t(i)] == Open) {
            return false;
        }
        state[size_t(i)] = state[size_t(i)] == Flag ? Hidden : Flag;
        return true;
    }

    int flags() const { return int(std::count(state.begin(), state.end(), Flag)); }

    bool won() const {
        if (!placed || lost) {
            return false;
        }
        for (int i = 0; i < w * h; i++) {
            if (!mine[size_t(i)] && state[size_t(i)] != Open) {
                return false;
            }
        }
        return true;
    }

    std::string text() const {
        if (state.size() != size_t(w * h) || mine.size() != state.size()) {
            return "";
        }
        std::string s = std::to_string(w) + "," + std::to_string(h) + "," + std::to_string(mines) + "," +
                        std::to_string(seed) + "," + (placed ? "1" : "0") + "," + (lost ? "1" : "0") + "," +
                        std::to_string(hit) + ";";
        for (int i = 0; i < w * h; i++) {
            s += char('a' + mine[size_t(i)] * 4 + state[size_t(i)]);
        }
        return s;
    }

    bool from(const std::string& s) {
        const auto parts = split(s, ';');
        if (parts.size() != 2) {
            return false;
        }
        const auto f = split(parts[0], ',');
        if (f.size() != 7) {
            return false;
        }
        Field n;
        n.reset(std::atoi(f[0].c_str()), std::atoi(f[1].c_str()), std::atoi(f[2].c_str()),
                std::strtoull(f[3].c_str(), nullptr, 10));
        if (n.w < 5 || n.h < 5 || n.w > 40 || n.h > 40 || int(parts[1].size()) != n.w * n.h) {
            return false;
        }
        n.placed = f[4] == "1";
        n.lost = f[5] == "1";
        n.hit = std::atoi(f[6].c_str());
        for (int i = 0; i < n.w * n.h; i++) {
            const int v = parts[1][size_t(i)] - 'a';
            if (v < 0 || v > 6) {
                return false;
            }
            n.mine[size_t(i)] = uint8_t(v / 4);
            n.state[size_t(i)] = uint8_t(v % 4);
        }
        *this = n;
        return true;
    }
};

} // namespace mine

// ---------------------------------------------------------------------------------------------------------------

class MinesView : public View {
public:
    explicit MinesView(Host& host) : View(host) {}

    mine::Field f;
    int level = 0, next_level = 0;
    double elapsed = 0;

    static const char* level_name(int l) {
        static const char* n[] = {"Beginner", "Intermediate", "Expert"};
        return n[std::clamp(l, 0, 2)];
    }

    bool in_progress() const override { return f.placed && !f.lost && !f.won(); }

    double seconds() const override { return elapsed; }

    void enter() override {
        if (f.state.empty() || ((f.lost || f.won()) && !restore_result_)) {
            new_game(false);
        }
        h.redraw();
    }

    void leave() override {
        menu_.open = false;
        result_ = Result{};
        result_at_ = shake_ = 0;
        restore_result_ = false;
        h.rumble(0);
    }

    void load(const kit::Store& s) override {
        level = int(std::clamp(s.integer("mines.level", 0), 0L, 2L));
        next_level = int(std::clamp(s.integer("mines.next", level), 0L, 2L));
        if (!f.from(s.get("mines.field"))) {
            f = mine::Field{};
        }
        elapsed = s.number("mines.time", 0);
        flag_mode_ = s.integer("mines.flagmode", 0) != 0;
        cur_ = int(s.integer("mines.cursor", 0));
        vx_ = s.number("mines.vx", 0);
        vy_ = s.number("mines.vy", 0);
        if (!f.state.empty()) {
            cur_ = std::clamp(cur_, 0, f.w * f.h - 1);
            reveal_.assign(f.state.size(), 0);
            clamp_view();
            restore_result_ = f.lost || f.won(); // shown on the first step (no kit calls here)
        }
    }

    void save(kit::Store& s) const override {
        s.set("mines.level", level);
        s.set("mines.next", next_level);
        s.set("mines.field", f.text());
        s.set("mines.time", elapsed);
        s.set("mines.flagmode", flag_mode_);
        s.set("mines.cursor", cur_);
        s.set("mines.vx", vx_);
        s.set("mines.vy", vy_);
    }

    void update(const kit::Input& in, double dt) override {
        const double played = play_clock_.step(h.now());
        if (restore_result_) {
            restore_result_ = false;
            show_result(false);
        }
        clock_ += dt;
        motion(dt);
        if (result_.shown) {
            if (appear_ < 1) {
                appear_ = h.animations() ? std::min(1.0, appear_ + dt * 4) : 1;
                h.animate();
                h.redraw(Screen::Bottom);
            }
            const int r = result_.update(h, in);
            if (r == 1) {
                new_game(false);
            }
            if (r == 2) {
                h.go_hub();
            }
            return;
        }
        if (result_at_ > 0 && clock_ >= result_at_) {
            result_at_ = 0;
            show_result(true);
            return;
        }
        if (menu_.open) {
            const std::string id = menu_.update(h, in);
            if (id == "choice") {
                next_level = menu_.item("size")->choice;
                h.set_sounds(menu_.item("sounds")->choice == 0);
                h.save_soon();
            } else if (id == "new") {
                if (in_progress()) {
                    menu_.ask_new(h);
                } else {
                    new_game(true);
                }
            } else if (id == "drop") {
                new_game(true);
            } else if (id == "games") {
                h.go_hub();
            }
            return;
        }
        if (f.lost || f.won()) {
            return; // the result card is on its way
        }
        tick(played);
        if (in.pressed(Button::Start)) {
            return open_menu();
        }
        buttons(in);
        touch(in);
        top_touch(in);
    }

    void open_menu() {
        menu_.show({{"continue", h.tr("Continue")},
                    {"new", h.tr("New game")},
                    {"size", h.tr("Size"), {h.tr("Beginner"), h.tr("Intermediate"), h.tr("Expert")}, next_level},
                    {"sounds", h.tr("Sounds"), {h.tr("On"), h.tr("Off")}, h.sounds_on() ? 0 : 1},
                    {"games", h.tr("All games")}},
                   h.tr("Mines"));
        h.haptic(kit::App::Haptic::Open);
        h.redraw();
    }

    void new_game(bool record_old) {
        if (record_old && in_progress()) {
            h.stats(stats_key()).record(false, 0);
        }
        level = next_level;
        const auto& L = mine::level(level);
        f.reset(L.w, L.h, L.mines, h.new_seed());
        reveal_.assign(f.state.size(), 0);
        elapsed = 0;
        result_ = Result{};
        result_at_ = 0;
        restore_result_ = false;
        cur_ = f.h / 2 * f.w + f.w / 2;
        const Geo g = geo();
        vx_ = (f.w - g.cols) / 2;
        vy_ = (f.h - g.rows) / 2;
        clamp_view();
        h.sfx(Sfx::Deal, .5);
        h.haptic(kit::App::Haptic::Launch);
        h.save_soon();
        h.redraw();
    }

    std::string stats_key() const { return "mines" + std::to_string(level); }

    void draw_top(Canvas& c) override;
    void draw_bottom(Canvas& c) override;

    bool command(const std::vector<std::string>& w) override {
        if (w.empty()) {
            return false;
        }
        if (w[0] == "new") {
            if (w.size() > 1) {
                next_level = std::clamp(std::atoi(w[1].c_str()), 0, 2);
            }
            new_game(false);
            return true;
        }
        if (w[0] == "open" && w.size() > 2) {
            return act(std::atoi(w[2].c_str()) * f.w + std::atoi(w[1].c_str()), false), true;
        }
        if (w[0] == "flag" && w.size() > 2) {
            return act(std::atoi(w[2].c_str()) * f.w + std::atoi(w[1].c_str()), true), true;
        }
        if (w[0] == "menu") {
            return open_menu(), true;
        }
        if (w[0] == "boom") { // open a mine (screenshots)
            for (int i = 0; i < f.w * f.h; i++) {
                if (f.mine[size_t(i)] && f.state[size_t(i)] == mine::Hidden) {
                    return act(i, false), true;
                }
            }
            return true;
        }
        return false;
    }

    std::string dump() const override {
        const Geo g = geo();
        return "mines level=" + std::to_string(level) + " field=" + f.text() + " time=" + std::to_string(int(elapsed)) +
               " view=" + std::to_string(int(vx_)) + "," + std::to_string(int(vy_)) +
               " cursor=" + std::to_string(cur_) + " geo=" + std::to_string(g.gx) + "," + std::to_string(g.gy) + "," +
               std::to_string(g.cell) + "," + std::to_string(g.cols) + "," + std::to_string(g.rows) +
               " flagmode=" + (flag_mode_ ? "1" : "0");
    }

private:
    Menu menu_;
    Result result_;
    double appear_ = 1, clock_ = 0, result_at_ = 0, shake_ = 0;
    bool flag_mode_ = false, show_focus_ = false, restore_result_ = false;
    int cur_ = 0;
    double vx_ = 0, vy_ = 0;     // the window's first column and row (fractions while dragging)
    std::vector<double> reveal_; // when each opened cell shows (clock_ seconds)
    // Touch.
    bool panning_ = false, long_fired_ = false, touch_field_ = false;
    double pan_vx_ = 0, pan_vy_ = 0;
    uint32_t down_ms_ = 0;
    int press_tool_ = -1;
    Canvas window_;

    struct Geo {
        int cell, cols, rows, gx, gy;
    };

    Geo geo() const {
        Geo g;
        const int aw = 624, ah = 396;
        g.cell = std::min(aw / std::max(1, f.w), ah / std::max(1, f.h));
        if (g.cell < 40) {
            g.cell = 48;
        }
        g.cell = std::min(g.cell, 60);
        g.cols = std::min(f.w, aw / g.cell);
        g.rows = std::min(f.h, ah / g.cell);
        g.gx = 8 + (aw - g.cols * g.cell) / 2;
        g.gy = 8 + (ah - g.rows * g.cell) / 2;
        return g;
    }

    struct TopGeo {
        int cell, x, y;
    };

    TopGeo top_geo() const {
        const int cell = std::min(600 / std::max(1, f.w), 364 / std::max(1, f.h));
        return {cell, (640 - cell * f.w) / 2, 80 + (364 - cell * f.h) / 2};
    }

    static Box tool_box(int t) {
        switch (t) {
        case 0:
            return {12, 414, 132, 56};
        case 1:
            return {150, 414, 132, 56};
        default:
            return {562, 414, 62, 56};
        }
    }

    void clamp_view() {
        const Geo g = geo();
        vx_ = std::clamp(vx_, 0.0, double(std::max(0, f.w - g.cols)));
        vy_ = std::clamp(vy_, 0.0, double(std::max(0, f.h - g.rows)));
    }

    void follow_cursor() {
        const Geo g = geo();
        const int x = cur_ % f.w, y = cur_ / f.w;
        if (x < vx_) {
            vx_ = x;
        }
        if (x > vx_ + g.cols - 1) {
            vx_ = x - g.cols + 1;
        }
        if (y < vy_) {
            vy_ = y;
        }
        if (y > vy_ + g.rows - 1) {
            vy_ = y - g.rows + 1;
        }
        vx_ = std::round(vx_), vy_ = std::round(vy_);
        clamp_view();
    }

    void tick(double played) {
        if (!f.placed) {
            return;
        }
        const int before = int(elapsed);
        elapsed += played;
        if (int(elapsed) != before) {
            h.redraw(Screen::Top);
        }
        h.wake_in(1000 - int(std::fmod(elapsed, 1.0) * 1000) + 5);
    }

    void motion(double dt) {
        bool moving = false;
        for (double t : reveal_) {
            if (t > clock_) {
                moving = true;
                break;
            }
        }
        if (shake_ > 0) {
            shake_ = std::max(0.0, shake_ - dt), moving = true;
        }
        if (moving) {
            h.animate();
            h.redraw();
        }
    }

    // Open (or chord, or flag) one cell.
    void act(int i, bool flag) {
        if (i < 0 || i >= f.w * f.h || f.lost || f.won()) {
            return;
        }
        cur_ = i;
        if (flag) {
            if (f.toggle_flag(i)) {
                h.sfx(Sfx::Flag, .5);
                h.haptic(f.state[size_t(i)] == mine::Flag ? kit::App::Haptic::On : kit::App::Haptic::Off);
            } else {
                h.haptic(kit::App::Haptic::Edge);
            }
            h.save_soon();
            h.redraw();
            return;
        }
        std::vector<std::pair<int, int>> opened;
        if (f.state[size_t(i)] == mine::Open) {
            opened = f.chord(i);
        } else if (f.state[size_t(i)] == mine::Hidden) {
            opened = f.open(i);
        }
        if (opened.empty()) {
            h.haptic(kit::App::Haptic::Edge);
            return;
        }
        const double step = h.animations() ? .028 : 0;
        for (auto [c, d] : opened) {
            reveal_[size_t(c)] = clock_ + d * step;
        }
        if (f.lost) {
            boom();
        } else {
            h.sfx(opened.size() > 4 ? Sfx::Open : Sfx::Tap, std::min(1.0, .4 + opened.size() * .02));
            h.haptic(opened.size() > 4 ? kit::App::Haptic::Select : kit::App::Haptic::Key);
            if (f.won()) {
                for (int k = 0; k < f.w * f.h; k++) {
                    if (f.mine[size_t(k)]) {
                        f.state[size_t(k)] = mine::Flag;
                    }
                }
                h.stats(stats_key()).record(true, elapsed);
                h.sfx(Sfx::Win);
                h.haptic(kit::App::Haptic::Notify);
                double last = clock_;
                for (double t : reveal_) {
                    last = std::max(last, t);
                }
                result_at_ = last + .5;
            }
        }
        h.save_soon();
        h.redraw();
    }

    void boom() {
        h.stats(stats_key()).record(false, 0);
        h.sfx(Sfx::Boom);
        h.haptic(kit::App::Haptic::Error);
        h.rumble(.8);
        shake_ = h.animations() ? .7 : 0;
        // The other mines show outward from the one hit.
        const int hx = f.hit % f.w, hy = f.hit / f.w;
        for (int i = 0; i < f.w * f.h; i++) {
            if (f.mine[size_t(i)] && i != f.hit) {
                const double d = std::hypot(i % f.w - hx, i / f.w - hy);
                reveal_[size_t(i)] = clock_ + (h.animations() ? .25 + d * .05 : 0);
            }
        }
        double last = clock_;
        for (double t : reveal_) {
            last = std::max(last, t);
        }
        result_at_ = last + .6;
    }

    void show_result(bool fresh) {
        h.rumble(0);
        const bool won = f.won();
        const Stats& st = h.stats(stats_key());
        result_.shown = true;
        result_.won = won;
        result_.focus = 0;
        result_.title = won ? h.tr("Field cleared!") : h.tr("Boom!");
        result_.lines = {{h.tr("Time"), clock_text(elapsed)},
                         {h.tr("Best time"), st.best > 0 ? clock_text(st.best) : "–"},
                         {h.tr("Won"), std::to_string(st.won) + " / " + std::to_string(st.played)},
                         {h.tr("Streak"), std::to_string(st.streak)}};
        appear_ = fresh && h.animations() ? 0 : 1;
        h.redraw();
    }

    // ---- input -----------------------------------------------------------------------------------------------
    void buttons(const kit::Input& in) {
        if (!in.buttons_used) {
            return;
        }
        show_focus_ = true;
        int x = cur_ % f.w, y = cur_ / f.w;
        const Geo g = geo();
        const bool away = x < vx_ || x > vx_ + g.cols - 1 || y < vy_ || y > vy_ + g.rows - 1;
        if (away && any_pressed(in, {Button::Up, Button::Down, Button::Left, Button::Right, Button::L, Button::R,
                                     Button::A, Button::X})) {
            // Moved out of sight by a finger: the first press only brings the cursor back.
            follow_cursor();
            h.haptic(kit::App::Haptic::Tick);
            h.redraw();
            return;
        }
        const int ox = x, oy = y;
        if (in.pressed(Button::Left)) {
            x--;
        }
        if (in.pressed(Button::Right)) {
            x++;
        }
        if (in.pressed(Button::Up)) {
            y--;
        }
        if (in.pressed(Button::Down)) {
            y++;
        }
        if (in.pressed(Button::L)) {
            x -= 5;
        }
        if (in.pressed(Button::R)) {
            x += 5;
        }
        x = std::clamp(x, 0, f.w - 1);
        y = std::clamp(y, 0, f.h - 1);
        if (x != ox || y != oy) {
            cur_ = y * f.w + x;
            follow_cursor();
            h.haptic(kit::App::Haptic::Tick);
            h.redraw();
        }
        if (in.pressed(Button::A)) {
            act(cur_, flag_mode_ && f.state[size_t(cur_)] != mine::Open); // the tool lit below, as a tap
        }
        if (in.pressed(Button::X)) {
            act(cur_, true);
        }
        if (in.pressed(Button::Y)) {
            flag_mode_ = !flag_mode_;
            h.haptic(kit::App::Haptic::Select);
            h.redraw();
        }
    }

    int cell_at(int px, int py) const {
        const Geo g = geo();
        if (px < g.gx || py < g.gy || px >= g.gx + g.cols * g.cell || py >= g.gy + g.rows * g.cell) {
            return -1;
        }
        const int x = int(std::floor(vx_ + double(px - g.gx) / g.cell)),
                  y = int(std::floor(vy_ + double(py - g.gy) / g.cell));
        return f.inside(x, y) ? y * f.w + x : -1;
    }

    void touch(const kit::Input& in) {
        const auto& t = in.touch;
        const Geo g = geo();
        if (t.began) {
            show_focus_ = false;
            long_fired_ = false;
            panning_ = false;
            touch_field_ = cell_at(t.start_x, t.start_y) >= 0;
            pan_vx_ = vx_, pan_vy_ = vy_;
            down_ms_ = h.now();
            press_tool_ = -1;
            for (int k = 0; k < 3; k++) {
                if (tool_box(k).contains(t.start_x, t.start_y)) {
                    press_tool_ = k;
                }
            }
            if (touch_field_) {
                h.wake_in(450);
            }
        }
        if (t.down && touch_field_) {
            if (t.moved) {
                panning_ = true;
                vx_ = pan_vx_ - double(t.x - t.start_x) / g.cell;
                vy_ = pan_vy_ - double(t.y - t.start_y) / g.cell;
                clamp_view();
                h.redraw();
            } else if (!long_fired_ && h.now() - down_ms_ >= 420) {
                // A long press flags.
                long_fired_ = true;
                act(cell_at(t.start_x, t.start_y), true);
                h.haptic(kit::App::Haptic::Hold);
            } else if (!long_fired_) {
                h.wake_in(40);
            }
        }
        if (!t.ended) {
            return;
        }
        if (panning_) {
            panning_ = false;
            vx_ = std::round(vx_), vy_ = std::round(vy_);
            clamp_view();
            h.save_soon();
            h.redraw();
            return;
        }
        if (!t.tap()) {
            return;
        }
        if (touch_field_ && !long_fired_) {
            const int i = cell_at(t.x, t.y);
            if (i >= 0) {
                act(i, flag_mode_ && f.state[size_t(i)] != mine::Open);
            }
            return;
        }
        if (tool_box(0).contains(t.x, t.y) || tool_box(1).contains(t.x, t.y)) {
            flag_mode_ = tool_box(1).contains(t.x, t.y);
            h.haptic(kit::App::Haptic::Select);
            h.redraw();
        }
        if (tool_box(2).contains(t.x, t.y)) {
            open_menu();
        }
    }

    void top_touch(const kit::Input& in) {
        const auto& t = in.top_touch;
        if (!(t.began || (t.down && t.moved))) {
            return;
        }
        const TopGeo tg = top_geo();
        const Geo g = geo();
        const int x = (t.x - tg.x) / std::max(1, tg.cell), y = (t.y - tg.y) / std::max(1, tg.cell);
        if (!f.inside(x, y)) {
            return;
        }
        vx_ = x - g.cols / 2;
        vy_ = y - g.rows / 2;
        clamp_view();
        cur_ = y * f.w + x;
        h.redraw();
    }

    // ---- drawing ---------------------------------------------------------------------------------------------
    Rgb number_ink(int n) const {
        const bool dark = h.look().dark;
        static const uint32_t light[9] = {0,        0x2F6FD8, 0x2E9A4E, 0xD63B42, 0x5B3FB6,
                                          0xA0412B, 0x1E8C8C, 0x23262E, 0x7A808A};
        static const uint32_t dim[9] = {0,        0x6EA8FF, 0x6BD58A, 0xFF7A7F, 0xB79BFF,
                                        0xF0A070, 0x6EE0E0, 0xE9F4FF, 0xA9B4C0};
        return hex((dark ? dim : light)[std::clamp(n, 0, 8)]);
    }

    double shake_dx(double delay) const {
        const double t = .7 - shake_ - delay;
        if (shake_ <= 0 || t < 0) {
            return 0;
        }
        return std::sin(t * 70) * 10 * std::max(0.0, 1 - t / .6);
    }

    void draw_cell(Canvas& c, int i, int x, int y, int s, bool big) const;
};

inline void MinesView::draw_cell(Canvas& c, int i, int x, int y, int s, bool big) const {
    const auto& l = h.look();
    const bool shown_open = f.state[size_t(i)] == mine::Open && reveal_[size_t(i)] <= clock_;
    const bool mine_shown = f.lost && f.mine[size_t(i)] && reveal_[size_t(i)] <= clock_;
    const Rgb paper = l.dark ? play::mix(l.background, l.panel, 120) : hex(0xEDEFF2);
    const int g = big ? 2 : (s >= 14 ? 1 : 0);
    if (shown_open || mine_shown) {
        Rgb ground = i == f.hit ? hex(0xD63B42) : paper;
        // A cell just opened pops in.
        const double age = clock_ - reveal_[size_t(i)];
        if (age < .12 && h.animations()) {
            ground = play::mix(ground, l.accent, int(140 * (1 - age / .12)));
        }
        c.fill_rect(x + g / 2, y + g / 2, s - g, s - g, ground);
        if (f.mine[size_t(i)]) {
            const double r = s * .26;
            fill_circle(c, x + s / 2.0, y + s / 2.0, r, i == f.hit ? Rgb{255, 255, 255} : hex(0x23262E));
            if (big) {
                for (int k = 0; k < 4; k++) {
                    const double a = k * M_PI / 4;
                    kit::line(c, x + s / 2.0 - std::cos(a) * r * 1.5, y + s / 2.0 - std::sin(a) * r * 1.5,
                              x + s / 2.0 + std::cos(a) * r * 1.5, y + s / 2.0 + std::sin(a) * r * 1.5, 2.5,
                              i == f.hit ? Rgb{255, 255, 255} : hex(0x23262E));
                }
            }
        } else {
            const int n = f.count(i);
            if (n) {
                const int size = big ? (s >= 44 ? 28 : 24) : 16;
                if (big || s >= 14) {
                    kit::text(c, h.font(), x + s / 2, h.font().centred(size, y + s / 2), std::to_string(n), size,
                              number_ink(n), 0);
                } else {
                    c.fill_rect(x + s / 2 - 2, y + s / 2 - 2, 4, 4, number_ink(n));
                }
            }
        }
        return;
    }
    // Hidden: a raised tile.
    const Rgb tile = l.dark ? play::mix(l.panel, l.accent, 40) : play::mix(hex(0xD9DEE6), l.accent, 34);
    if (big) {
        c.rounded_rect(x + 2, y + 3, s - 4, s - 4, 8, play::mix(tile, Rgb{0, 0, 0}, 50));
        c.rounded_rect(x + 2, y + 1, s - 4, s - 4, 8, tile);
        c.rounded_rect(x + 5, y + 4, s - 10, 4, 2, play::mix(tile, Rgb{255, 255, 255}, 90));
    } else {
        c.fill_rect(x + g / 2, y + g / 2, s - g, s - g, tile);
    }
    if (f.state[size_t(i)] == mine::Flag) {
        const bool wrong = f.lost && !f.mine[size_t(i)];
        draw_flag(c, x + s / 2.0 + 2, y + s / 2.0, s * .62, l.dark ? l.ink : hex(0x23262E), hex(0xD63B42));
        if (wrong) {
            kit::line(c, x + s * .2, y + s * .2, x + s * .8, y + s * .8, 2, l.ink);
            kit::line(c, x + s * .2, y + s * .8, x + s * .8, y + s * .2, 2, l.ink);
        }
    }
}

inline void MinesView::draw_top(Canvas& c) {
    const auto& l = h.look();
    c.fill(l.background);
    if (f.state.empty()) {
        return;
    }
    header(c, h, h.tr("Mines"), h.tr(level_name(level)));
    const int left = f.mines - f.flags();
    draw_flag(c, 36, 56, 26, l.ink, hex(0xD63B42));
    kit::text(c, h.font(), 56, h.font().centred(28, 56), std::to_string(left), 28, l.ink);
    kit::text(c, h.font(), 616, h.font().centred(28, 56), clock_text(elapsed), 28, l.ink, 1);
    const TopGeo tg = top_geo();
    const int dx = int(shake_dx(.08));
    play::soft_round(c, tg.x - 6 + dx, tg.y - 2, f.w * tg.cell + 12, f.h * tg.cell + 12, 10, l.shadow(),
                     l.dark ? 90 : 30);
    c.rounded_rect(tg.x - 6 + dx, tg.y - 6, f.w * tg.cell + 12, f.h * tg.cell + 12, 10, l.panel);
    for (int i = 0; i < f.w * f.h; i++) {
        draw_cell(c, i, tg.x + i % f.w * tg.cell + dx, tg.y + i / f.w * tg.cell, tg.cell, false);
    }
    // Where the window below is.
    const Geo g = geo();
    if (g.cols < f.w || g.rows < f.h) {
        const int x = tg.x + int(vx_ * tg.cell) + dx, y = tg.y + int(vy_ * tg.cell);
        const int w = g.cols * tg.cell, hh = g.rows * tg.cell;
        for (int k = 0; k < 3; k++) {
            c.fill_rect(x - 2 + k, y - 2 + k, w + 4 - 2 * k, 1, l.accent);
            c.fill_rect(x - 2 + k, y + hh + 1 - k, w + 4 - 2 * k, 1, l.accent);
            c.fill_rect(x - 2 + k, y - 2 + k, 1, hh + 4 - 2 * k, l.accent);
            c.fill_rect(x + w + 1 - k, y - 2 + k, 1, hh + 4 - 2 * k, l.accent);
        }
    }
    if (show_focus_) {
        const int x = tg.x + cur_ % f.w * tg.cell + dx, y = tg.y + cur_ / f.w * tg.cell;
        c.rounded_rect(x + tg.cell / 2 - 3, y + tg.cell / 2 - 3, 6, 6, 3, l.accent);
    }
    std::vector<kit::Hint> hints;
    if (menu_.open || result_.shown) {
        hints = {{"A", h.tr("Choose")}, {"B", h.tr("Back")}};
    } else {
        hints = {{"A", flag_mode_ ? h.tr("Flag") : h.tr("Open")},
                 {"X", h.tr("Flag")},
                 {"Y", h.tr("Tool")},
                 {"L R", h.tr("Jump")},
                 {"START", h.tr("Menu")}};
    }
    kit::key_hints(c, l, h.font(), 320, 464, hints, 0, 16);
}

inline void MinesView::draw_bottom(Canvas& c) {
    const auto& l = h.look();
    play::backdrop(c, l);
    if (f.state.empty()) {
        return;
    }
    const Geo g = geo();
    const int dx = int(shake_dx(0));
    // The window, drawn on its own canvas so cells half scrolled in are cut at its edge.
    const int ww = g.cols * g.cell, wh = g.rows * g.cell;
    window_.resize_like(c, ww, wh);
    window_.fill(l.panel);
    const int fx = int(std::floor(vx_)), fy = int(std::floor(vy_));
    const int ox = int(std::lround((vx_ - fx) * g.cell)), oy = int(std::lround((vy_ - fy) * g.cell));
    for (int y = fy; y <= fy + g.rows && y < f.h; y++) {
        for (int x = fx; x <= fx + g.cols && x < f.w; x++) {
            draw_cell(window_, y * f.w + x, (x - fx) * g.cell - ox, (y - fy) * g.cell - oy, g.cell, true);
        }
    }
    if (show_focus_) {
        const int x = (cur_ % f.w - fx) * g.cell - ox, y = (cur_ / f.w - fy) * g.cell - oy;
        for (int k = 0; k < 3; k++) {
            window_.fill_rect(x + k, y + k, g.cell - 2 * k, 1, l.accent);
            window_.fill_rect(x + k, y + g.cell - 1 - k, g.cell - 2 * k, 1, l.accent);
            window_.fill_rect(x + k, y + k, 1, g.cell - 2 * k, l.accent);
            window_.fill_rect(x + g.cell - 1 - k, y + k, 1, g.cell - 2 * k, l.accent);
        }
    }
    play::soft_round(c, g.gx - 4 + dx, g.gy, ww + 8, wh + 8, 12, l.shadow(), l.dark ? 90 : 30);
    c.rounded_rect(g.gx - 4 + dx, g.gy - 4, ww + 8, wh + 8, 12, l.line);
    c.paste(window_, g.gx + dx, g.gy);
    // Edges that say there is more beyond.
    if (vx_ > .01) {
        c.fill_rect(g.gx + dx, g.gy, 3, wh, l.accent);
    }
    if (vx_ < f.w - g.cols - .01) {
        c.fill_rect(g.gx + ww - 3 + dx, g.gy, 3, wh, l.accent);
    }
    if (vy_ > .01) {
        c.fill_rect(g.gx + dx, g.gy, ww, 3, l.accent);
    }
    if (vy_ < f.h - g.rows - .01) {
        c.fill_rect(g.gx + dx, g.gy + wh - 3, ww, 3, l.accent);
    }
    // The tools: Open / Flag, the count, the menu.
    for (int k = 0; k < 2; k++) {
        const Box b = tool_box(k);
        const bool lit = (k == 1) == flag_mode_;
        word_button(c, h, b, "", lit, false);
        const Rgb ink = lit ? l.on_accent : l.ink;
        if (k == 0) {
            fill_poly(c, {{b.x + 18.0, b.y + 16.0}, {b.x + 38.0, b.y + 28.0}, {b.x + 18.0, b.y + 40.0}}, ink);
        } else {
            draw_flag(c, b.x + 28, b.y + 28, 30, ink, lit ? l.on_accent : hex(0xD63B42));
        }
        const std::string word = h.tr(k ? "Flag" : "Open");
        const int size = h.font().measure(word, 20) <= b.w - 52 ? 20 : 16;
        kit::text(c, h.font(), b.x + 46, h.font().centred(size, b.y + 28), h.font().fit(word, size, b.w - 50), size,
                  ink);
    }
    note_text(c, h, 420, 442, 260, h.tr("Hold a cell to flag it"), 0);
    tool_button(c, h, tool_box(2), Glyph::Menu, "", false);
    menu_.draw(c, h);
    result_.draw(c, h, kit::ease_out(appear_));
}

} // namespace puzzles
