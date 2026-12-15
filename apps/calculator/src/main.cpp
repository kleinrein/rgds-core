// SPDX-License-Identifier: GPL-3.0-or-later
// Calculator for RG DS Core: the bottom panel is the instrument (a keypad that sinks under the finger, swipe across
// it to delete, a Basic and a Scientific page), the top panel is the paper (a receipt of past calculations, the
// entry typeset big with real fractions, powers and roots, and a live graph whenever the entry has x in it).
// Each result flies up from the = key across the hinge onto the receipt.
//
//   calculator                      the app (rgds-appkit; --frames/--shot/--press/--tap as the kit documents)
//   calculator --keys CODES         press keys (calc.hpp codes) on start, then run
//   calculator --calc CODES [--rad] [--x V]   no window: press the keys, print the result, exit
//   calculator --dump               no window: print the saved tape and memory from $RGDS_APP_DATA
//   calculator --self-test          no window: the built-in arithmetic cases
#include "calc.hpp"
#include "typeset.hpp"

#include "rgds/appkit.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace kit = rgds::appkit;
using kit::Box;
using kit::Button;
using kit::Canvas;
using kit::Rgb;
using kit::Screen;

namespace {

enum class Style {
    Digit,
    Op,
    Fn,
    Equals
};
enum class Glyph {
    None,
    Back,
    Root,
    Pi,
    Power,
    Minus,
    PlusMinus
};

struct Key {
    char code = 0;
    const char* label = "";
    Style style = Style::Digit;
    Glyph glyph = Glyph::None;
};

// clang-format off
const Key basic[5][4] = {
    {{'A', "AC", Style::Fn}, {'<', "", Style::Fn, Glyph::Back}, {'%', "%", Style::Fn}, {'/', "÷", Style::Op}},
    {{'7', "7"}, {'8', "8"}, {'9', "9"}, {'*', "×", Style::Op}},
    {{'4', "4"}, {'5', "5"}, {'6', "6"}, {'-', "", Style::Op, Glyph::Minus}},
    {{'1', "1"}, {'2', "2"}, {'3', "3"}, {'+', "+", Style::Op}},
    {{'N', "", Style::Fn, Glyph::PlusMinus}, {'0', "0"}, {'.', "."}, {'=', "=", Style::Equals}},
};
const Key science[5][3] = {
    {{'(', "(", Style::Fn}, {')', ")", Style::Fn}, {'P', "", Style::Fn, Glyph::Pi}},
    {{'S', "sin", Style::Fn}, {'C', "cos", Style::Fn}, {'T', "tan", Style::Fn}},
    {{'Q', "x²", Style::Fn}, {'R', "", Style::Fn, Glyph::Root}, {'^', "", Style::Fn, Glyph::Power}},
    {{'I', "1/x", Style::Fn}, {'X', "x", Style::Fn}, {'D', "DEG", Style::Fn}},
    {{'K', "MC", Style::Fn}, {'m', "MR", Style::Fn}, {'M', "M+", Style::Fn}},
};
// clang-format on

constexpr int rows = 5, pad_x = 24, pad_y = 66, pad_w = 592, pad_h = 402;
constexpr int top_hints_cy = 464;

int columns(int page) {
    return page ? 7 : 4;
}

const Key& key_at(int page, int r, int c) {
    return page && c < 3 ? science[r][c] : basic[r][page ? c - 3 : c];
}

Box tab_track() {
    return {160, 12, 320, 42};
}

// A tape line in state.ini: expression, result as shown, x, and the value as kept (lines saved before 2026-12-01
// have no value: the shown result stands in).
std::string tape_item(const calc::Line& l) {
    return l.expr + "\t" + l.result + "\t" + l.at_x + "\t" + calc::exact_text(l.value);
}

calc::Line tape_line(const std::string& s) {
    calc::Line l;
    std::vector<std::string> f;
    for (size_t at = 0;;) {
        const size_t tab = s.find('\t', at);
        f.push_back(s.substr(at, tab == std::string::npos ? tab : tab - at));
        if (tab == std::string::npos) {
            break;
        }
        at = tab + 1;
    }
    l.expr = f[0];
    if (f.size() > 1) {
        l.result = f[1];
    }
    if (f.size() > 2) {
        l.at_x = f[2];
    }
    char* end = nullptr;
    const std::string kept = f.size() > 3 ? f[3] : l.result;
    l.value = std::strtod(kept.c_str(), &end);
    if (kept.empty() || (end && *end)) {
        l.value = std::strtod(l.result.c_str(), nullptr);
    }
    return l;
}

class Calculator : public kit::App {
    Box key_box(int page, int r, int c) const {
        const int cols = columns(page), gx = page ? 8 : 12, gy = 10;
        const double kw = (pad_w - gx * (cols - 1)) / double(cols), kh = (pad_h - gy * (rows - 1)) / double(rows);
        const int x0 = pad_x + int(std::lround(c * (kw + gx))), x1 = pad_x + int(std::lround(c * (kw + gx) + kw));
        const int y0 = pad_y + int(std::lround(r * (kh + gy))), y1 = pad_y + int(std::lround(r * (kh + gy) + kh));
        const int w = x1 - x0, h = y1 - y0;
        const int shift = page ? 0 : (r % 2 ? 6 : -6);
        return world_box({x0, y0, w, h}, {x0 + shift, y0, w, h}, {x0 - 2, y0 - 2, w + 4, h + 4});
    }

public:
    calc::Machine m;
    std::string start_keys; // --keys

    void load(const kit::Store& s) override {
        m.entry = s.get("entry");
        m.shown = s.get("shown");
        m.ans = s.number("ans", 0);
        m.has_ans = s.integer("has_ans", 0) != 0;
        m.memory = s.number("memory", 0);
        m.degrees = s.integer("degrees", 1) != 0;
        m.trace_x = s.number("trace_x", 0);
        m.graph = s.get("graph");
        m.repeat = s.get("repeat");
        page_ = int(std::clamp(s.integer("page", 0), 0L, 1L));
        tab_ = page_;
        span_ = std::clamp(s.number("span", 20), 1e-3, 1e6);
        centre_ = s.number("centre", 0);
        m.tape.clear();
        for (const auto& item : s.list("tape")) {
            m.tape.push_back(tape_line(item));
        }
    }

    void save(kit::Store& s) const override {
        s.set("entry", m.entry);
        s.set("shown", m.shown);
        s.set("ans", m.ans);
        s.set("has_ans", m.has_ans);
        s.set("memory", m.memory);
        s.set("degrees", m.degrees);
        s.set("trace_x", m.trace_x);
        s.set("graph", m.graph);
        s.set("repeat", m.repeat);
        s.set("page", page_);
        s.set("span", span_);
        s.set("centre", centre_);
        std::vector<std::string> items;
        for (const auto& l : m.tape) {
            items.push_back(tape_item(l));
        }
        s.set_list("tape", items);
    }

    void update(const kit::Input& in, double dt) override {
        if (!start_keys.empty()) {
            for (char k : start_keys) {
                press(k, equals_box());
            }
            start_keys.clear();
        }
        if (trace_ && m.graphed().empty()) {
            trace_ = false; // nothing left to trace
        }
        if (trace_) {
            trace(in);
        } else if (selected_ >= 0 && (in.pressed(Button::A) || in.pressed(Button::B))) {
            if (in.pressed(Button::A)) {
                recall();
            }
            selected_ = -1;
            tape_view_ = false;
            redraw(Screen::Top);
        } else {
            buttons(in);
        }
        if (in.pressed(Button::L) || in.pressed(Button::R)) {
            browse(in.pressed(Button::L) ? 1 : -1);
        }
        if (in.pressed(Button::Select)) {
            if (trace_) {
                trace_ = false;
            } else if (!m.graphed().empty()) {
                trace_ = true, selected_ = -1, tape_view_ = false;
            } else {
                toast(tr("Type x on the Scientific page to draw a graph"), 2);
            }
            haptic(Haptic::Select);
            redraw();
        }
        touch(in);
        for (char c : in.typed) {
            typed(c);
        }
        if (trace_ && m.graphed().empty()) {
            trace_ = false, redraw();
        }
        animate_values(dt);
    }

    void draw_top(Canvas& c) override;
    void draw_bottom(Canvas& c) override;

private:
    int page_ = 0, fr_ = 4, fc_ = 3; // focus
    bool show_focus_ = false;
    double press_[rows][7] = {};
    double tab_ = 0;
    // Touch.
    int touch_r_ = -1, touch_c_ = -1, swiped_ = 0, swipe_x0_ = 0, swipe_x_ = 0, swipe_y_ = 0;
    // AC on an empty calculator arms clearing the tape until then.
    bool clear_armed_ = false;
    uint32_t clear_until_ = 0;
    bool swiping_ = false;
    // The receipt.
    int selected_ = -1;      // a tape line chosen with L/R, 0 the newest
    bool tape_view_ = false; // L/R bring the receipt back over the graph
    int hidden_ = 0;         // newest lines still flying up
    double arrive_ = 0;      // the newest line feeding in, 1 to 0
    double scroll_ = 0, scroll_target_ = 0;
    // The graph.
    bool trace_ = false;
    double span_ = 20, centre_ = 0;
    mutable Canvas paper_;

    // ---- keys ------------------------------------------------------------------------------------------------
    Box equals_box() const { return key_box(page_, 4, columns(page_) - 1); }

    Box box_of(char code) const {
        for (int r = 0; r < rows; r++) {
            for (int c = 0; c < columns(page_); c++) {
                if (key_at(page_, r, c).code == code) {
                    return key_box(page_, r, c);
                }
            }
        }
        return equals_box();
    }

    void press(char k, Box from) {
        trace_ = false; // a key on the pad leaves the graph's trace
        selected_ = -1;
        tape_view_ = false;
        // AC with nothing left to clear clears the tape, after a second press.
        if (k == 'A' && m.entry.empty() && m.shown.empty() && m.graph.empty() && !m.tape.empty()) {
            if (clear_armed_ && int32_t(now() - clear_until_) < 0) {
                m.tape.clear();
                hidden_ = 0;
                scroll_ = scroll_target_ = 0;
                arrive_ = 0;
                clear_armed_ = false;
                toast(tr("Tape cleared"), 1);
                haptic(Haptic::Back);
                save_soon();
            } else {
                clear_armed_ = true;
                clear_until_ = now() + 3000;
                toast(tr("Press AC again to clear the tape"), 2);
                haptic(Haptic::Hold);
            }
            redraw();
            return;
        }
        clear_armed_ = false;
        const int lines = m.lines_added;
        const bool ok = m.press(k);
        if (!ok) {
            if (m.last_error != calc::Error::None) {
                toast(tr(calc::error_text(m.last_error)), 3);
                haptic(Haptic::Error);
            } else {
                haptic(Haptic::Edge); // the key had nothing to do
            }
            redraw();
            return;
        }
        if (k == '=' && m.lines_added != lines) {
            send_to_tape(from);
        }
        if (k == 'M') {
            send_to_memory(from);
        }
        if (k == '=' || k == 'M' || k == 'K' || k == 'D') {
            save_soon();
        }
        redraw();
    }

    // The result leaves the = key, crosses the hinge and lands on the receipt as its newest line.
    void send_to_tape(Box from) {
        hidden_++;
        scroll_target_ = 0;
        const std::string text = "= " + m.shown;
        const Box to = newest_line_box();
        kit::Flight f;
        f.from_screen = Screen::Bottom;
        f.from = from;
        f.to = to;
        f.arc = -36;
        f.draw = [this, text](Canvas& c, const Box& at, double t) {
            draw_chip(c, at, text, t);
        };
        f.landed = [this] {
            hidden_ = std::max(0, hidden_ - 1);
            arrive_ = 1;
            haptic(Haptic::Tick);
            redraw(Screen::Top);
        };
        fly(f);
    }

    void send_to_memory(Box from) {
        kit::Flight f;
        f.from = from;
        f.to = memory_chip_box();
        f.arc = 30;
        f.seconds = .38;
        f.draw = [this](Canvas& c, const Box& at, double t) {
            draw_chip(c, at, "M+", t);
        };
        fly(f);
    }

    // The memory chip in the top panel's header (draw_top lays it out the same way).
    std::string memory_text() const { return "M  " + calc::format(m.memory); }

    Box memory_chip_box() const {
        const int w = font().measure(memory_text(), 16) + 24;
        return {616 - w, 10, w, 28};
    }

    void draw_chip(Canvas& c, const Box& at, const std::string& text, double t) const {
        const auto& l = look();
        const int r = std::min(at.h / 2, 18);
        play::soft_round(c, at.x, at.y + 4, at.w, at.h, r, l.shadow(), l.dark ? 90 : 40);
        play::glossy(c, at.x, at.y, at.w, at.h, r, l.accent);
        const int size = at.h >= 52 ? 28 : at.h >= 38 ? 24 : 20;
        const std::string s = font().fit(text, size, std::max(10, at.w - 12));
        kit::text(c, font(), at.x + at.w / 2, font().centred(size, at.y + at.h / 2), s, size, l.on_accent, 0,
                  int(255 * std::min(1.0, .4 + t * 3)));
    }

    void buttons(const kit::Input& in) {
        const int cols = columns(page_);
        auto move = [&](int dr, int dc) {
            fr_ = (fr_ + dr + rows) % rows;
            fc_ = (fc_ + dc + cols) % cols;
            show_focus_ = true;
            haptic(Haptic::Tick);
            redraw(Screen::Bottom);
        };
        if (in.pressed(Button::Up)) {
            move(-1, 0);
        }
        if (in.pressed(Button::Down)) {
            move(1, 0);
        }
        if (in.pressed(Button::Left)) {
            move(0, -1);
        }
        if (in.pressed(Button::Right)) {
            move(0, 1);
        }
        if (in.pressed(Button::A)) {
            if (!show_focus_) {
                show_focus_ = true;
            }
            press_[fr_][fc_] = 1;
            haptic(Haptic::Key);
            press(key_at(page_, fr_, fc_).code, key_box(page_, fr_, fc_));
        }
        if (in.pressed(Button::B)) {
            haptic(Haptic::Back);
            flash('<');
            press('<', box_of('<'));
        }
        if (in.pressed(Button::X)) {
            haptic(Haptic::Back);
            flash('A');
            press('A', box_of('A'));
        }
        if (in.pressed(Button::Start)) {
            haptic(Haptic::Key);
            flash('=');
            press('=', equals_box());
        }
        if (in.pressed(Button::Y)) {
            switch_page(1 - page_);
        }
    }

    // The key a button stands for sinks too.
    void flash(char code) {
        for (int r = 0; r < rows; r++) {
            for (int c = 0; c < columns(page_); c++) {
                if (key_at(page_, r, c).code == code) {
                    press_[r][c] = 1;
                }
            }
        }
    }

    void switch_page(int page) {
        if (page == page_) {
            return;
        }
        // The focus keeps to the same key: the basic keys are the Scientific page's right four columns.
        if (page == 1) {
            fc_ += 3;
        } else {
            fc_ = std::max(0, fc_ - 3);
        }
        page_ = page;
        for (auto& row : press_) {
            for (auto& p : row) {
                p = 0;
            }
        }
        haptic(Haptic::Select);
        save_soon();
        redraw();
    }

    void touch(const kit::Input& in) {
        const auto& t = in.touch;
        if (!(t.began || t.down || t.ended)) {
            return;
        }
        auto hit = [&](int x, int y, int& r, int& c) {
            r = c = -1;
            for (int rr = 0; rr < rows; rr++) {
                for (int cc = 0; cc < columns(page_); cc++) {
                    Box b = key_box(page_, rr, cc);
                    // Gaps count for the nearest key: a finger is wider than a gap.
                    b.x -= 5, b.y -= 5, b.w += 10, b.h += 10;
                    if (b.contains(x, y)) {
                        r = rr, c = cc;
                    }
                }
            }
        };
        if (t.began) {
            show_focus_ = false;
            swiping_ = false;
            swiped_ = 0;
            hit(t.start_x, t.start_y, touch_r_, touch_c_);
            if (touch_r_ >= 0) {
                press_[touch_r_][touch_c_] = 1;
                haptic(Haptic::Tick);
            }
            redraw(Screen::Bottom);
        }
        // A sideways swipe across the keypad deletes, one character for every 64 px.
        const int dx = t.x - t.start_x, dy = t.y - t.start_y;
        swipe_x0_ = t.start_x, swipe_x_ = t.x, swipe_y_ = t.start_y;
        if (!swiping_ && t.moved && std::abs(dx) > 40 && std::abs(dx) > std::abs(dy) * 3 / 2 &&
            t.start_y >= pad_y - 10) {
            swiping_ = true;
            touch_r_ = touch_c_ = -1;
        }
        if (swiping_) {
            const int steps = std::abs(dx) / 64;
            while (swiped_ < steps) {
                swiped_++;
                if (m.press('<')) {
                    haptic(Haptic::Tick);
                } else {
                    haptic(Haptic::Edge);
                }
                selected_ = -1;
                redraw();
            }
            if (t.down) {
                redraw(Screen::Bottom);
            }
        } else if (t.down && t.moved && touch_r_ >= 0) {
            // Sliding onto another key moves the press there, as a thumb on a real keypad.
            int r, c;
            hit(t.x, t.y, r, c);
            if (r != touch_r_ || c != touch_c_) {
                touch_r_ = r, touch_c_ = c;
                if (r >= 0) {
                    press_[r][c] = 1;
                    haptic(Haptic::Tick);
                }
                redraw(Screen::Bottom);
            }
        }
        if (t.ended) {
            if (swiping_) {
                save_soon();
            } else if (tab_track().contains(t.x, t.y) && tab_track().contains(t.start_x, t.start_y)) {
                switch_page(t.x >= tab_track().x + tab_track().w / 2 ? 1 : 0);
            } else {
                int r, c;
                hit(t.x, t.y, r, c);
                if (r >= 0 && r == touch_r_ && c == touch_c_) {
                    haptic(Haptic::Key);
                    press(key_at(page_, r, c).code, key_box(page_, r, c));
                }
            }
            touch_r_ = touch_c_ = -1;
            swiping_ = false;
            redraw(Screen::Bottom);
        }
    }

    void typed(char ch) {
        char k = 0;
        if (std::strchr("0123456789.+-*/^()%", ch)) {
            k = ch;
        } else if (ch == '=') {
            k = '=';
        } else if (ch == '\b') {
            k = '<';
        } else if (ch == '\x7f') {
            k = 'A';
        } else if (ch == 'p') {
            k = 'P';
        } else if (ch == 's') {
            k = 'S';
        } else if (ch == 'c') {
            k = 'C';
        } else if (ch == 't') {
            k = 'T';
        } else if (ch == 'r') {
            k = 'R';
        } else if (ch == 'n') {
            k = 'N';
        }
        if (!k) {
            return;
        }
        flash(k);
        press(k, box_of(k));
    }

    // ---- the receipt -----------------------------------------------------------------------------------------
    int shown_lines() const { return std::max(0, int(m.tape.size()) - hidden_); }

    void browse(int dir) {
        const int n = shown_lines();
        if (!n) {
            haptic(Haptic::Edge);
            return;
        }
        trace_ = false;
        tape_view_ = true;
        const int next = std::clamp(selected_ + dir, -1, n - 1);
        if (next == selected_) {
            haptic(Haptic::Edge);
        } else {
            haptic(Haptic::Tick);
        }
        selected_ = next;
        if (selected_ < 0) {
            tape_view_ = false;
        }
        // Scroll so the chosen line shows.
        const int view = paper_box().h - 16;
        double above = 0, h = 0;
        for (int i = 0; i <= std::max(0, selected_); i++) {
            h = line_height(m.tape[size_t(n - 1 - i)]);
            if (i < selected_) {
                above += h;
            }
        }
        if (selected_ < 0) {
            scroll_target_ = 0;
        } else if (above + h > scroll_target_ + view) {
            scroll_target_ = above + h - view;
        } else if (above < scroll_target_) {
            scroll_target_ = above;
        }
        redraw(Screen::Top);
    }

    // A on a tape line: its result comes back down off the receipt into the entry, as the next operand (or in place
    // of the last one).
    void recall() {
        const int n = shown_lines();
        if (selected_ < 0 || selected_ >= n) {
            return;
        }
        const auto& l = m.tape[size_t(n - 1 - selected_)];
        const Box from = line_result_box(selected_);
        m.put_value(calc::literal(l.value));
        haptic(Haptic::Select);
        const EntryLayout e = entry_layout();
        const int w = std::clamp(font().measure("= " + l.result, 24) + 24, 60, 300);
        kit::Flight f;
        f.from_screen = Screen::Top;
        f.from = from;
        f.to_screen = Screen::Top;
        f.to = {616 - w, e.baseline - 34, w, 40};
        f.arc = 24;
        f.seconds = .34;
        const std::string text = l.result;
        f.draw = [this, text](Canvas& c, const Box& at, double t) {
            draw_chip(c, at, text, t);
        };
        f.landed = [this] {
            redraw(Screen::Top);
        };
        fly(f);
        redraw();
    }

    // Where a tape line's result sits on the top panel (the chosen line drawn by draw_receipt).
    Box line_result_box(int index) const {
        const Box p = paper_box();
        const int n = shown_lines();
        double y = p.h - 8 + scroll_;
        for (int i = 0; i < n && i <= index; i++) {
            const auto& line = m.tape[size_t(n - 1 - i)];
            const int h = line_height(line);
            if (i == index) {
                const int rw = font().measure("= " + line.result, 24) + 24;
                const int top = std::clamp(int(std::lround(y - h)), 0, std::max(0, p.h - h));
                return {p.x + p.w - 12 - rw, p.y + top + 4, rw, std::max(36, h - 8)};
            }
            y -= h;
        }
        return newest_line_box();
    }

    int line_height(const calc::Line& l) const {
        const calc::Typeset ts(font(), look().ink, look().muted);
        return std::max(46, ts.measure(calc::Tree::parse(l.expr), 20).h() + 18);
    }

    Box newest_line_box() const {
        const Box p = paper_box();
        return {p.x + p.w - 220, p.y + p.h - 44, 204, 36};
    }

    // ---- the graph -------------------------------------------------------------------------------------------
    void trace(const kit::Input& in) {
        const double step = span_ / 64;
        bool moved = false;
        if (in.pressed(Button::Left)) {
            m.trace_x -= step, moved = true;
        }
        if (in.pressed(Button::Right)) {
            m.trace_x += step, moved = true;
        }
        if (in.pressed(Button::Up)) {
            span_ = std::max(1e-3, span_ / 1.5), moved = true;
        }
        if (in.pressed(Button::Down)) {
            span_ = std::min(1e6, span_ * 1.5), moved = true;
        }
        if (in.pressed(Button::B) || in.pressed(Button::A)) {
            trace_ = false;
            haptic(Haptic::Back);
            save_soon();
            redraw();
            return;
        }
        if (moved) {
            m.trace_x = calc::rounded(std::round(m.trace_x / step * 4) * step / 4);
            if (m.trace_x < centre_ - span_ * .45) {
                centre_ = m.trace_x + span_ * .45;
            }
            if (m.trace_x > centre_ + span_ * .45) {
                centre_ = m.trace_x - span_ * .45;
            }
            haptic(Haptic::Tick);
            redraw(Screen::Top);
        }
        if (in.pressed(Button::Y)) {
            switch_page(1 - page_);
        }
    }

    // ---- motion ----------------------------------------------------------------------------------------------
    void animate_values(double dt) {
        bool bottom = false, top = false;
        for (int r = 0; r < rows; r++) {
            for (int c = 0; c < 7; c++) {
                const bool held = r == touch_r_ && c == touch_c_;
                if (held || press_[r][c] == 0) {
                    continue;
                }
                if (!animations()) {
                    press_[r][c] = 0;
                } else {
                    kit::approach(press_[r][c], 0, dt, .07, .02);
                }
                bottom = true;
            }
        }
        if (tab_ != page_) {
            if (!animations()) {
                tab_ = page_;
            } else {
                kit::approach(tab_, page_, dt, .06, .01);
            }
            bottom = true;
        }
        if (arrive_ > 0) {
            if (!animations()) {
                arrive_ = 0;
            } else {
                kit::approach(arrive_, 0, dt, .09, .01);
            }
            top = true;
        }
        if (scroll_ != scroll_target_) {
            if (!animations()) {
                scroll_ = scroll_target_;
            } else {
                kit::approach(scroll_, scroll_target_, dt, .08, .5);
            }
            top = true;
        }
        if (bottom) {
            redraw(Screen::Bottom);
        }
        if (top) {
            redraw(Screen::Top);
        }
        if (bottom || top) {
            animate();
        }
    }

    // ---- drawing ---------------------------------------------------------------------------------------------
    struct EntryLayout {
        int size = 36, baseline = 410, top = 360;
    };

    EntryLayout entry_layout() const {
        EntryLayout e;
        if (m.entry.empty()) {
            e.top = e.baseline - font().ascent(36) - 12;
            return e;
        }
        const calc::Typeset ts(font(), look().ink, look().muted);
        const auto tree = calc::Tree::parse(m.entry);
        calc::Metrics mt;
        for (int s : {36, 28, 24}) {
            e.size = s;
            mt = ts.measure(tree, s);
            if (mt.w <= pad_w - 20) {
                break;
            }
        }
        e.baseline = 410 - std::max(0, mt.desc - 8);
        e.top = e.baseline - mt.asc - 10;
        return e;
    }

    Box paper_box() const {
        const int bottom = std::max(150, entry_layout().top - 6);
        return {24, 48, 592, bottom - 48};
    }

    void draw_receipt(Canvas& c, const Box& p) const;
    void draw_graph(Canvas& c, const Box& p) const;
    void draw_entry(Canvas& c) const;
    void draw_key(Canvas& c, int r, int col) const;
    void draw_glyph(Canvas& c, Glyph g, int cx, int cy, int size, Rgb ink) const;
};

void Calculator::draw_top(Canvas& c) {
    const auto& l = look();
    c.fill(l.background);
    // The header: the app's name and what holds (angle unit, memory).
    kit::text(c, font(), 24, font().centred(16, 24), tr("Calculator"), 16, l.muted);
    int right = 616;
    if (m.memory != 0) {
        const std::string mem = memory_text();
        right -= font().measure(mem, 16) + 24;
        play::chip(c, l, font(), right, 24, mem, true);
        right -= 8;
    }
    const std::string unit = m.degrees ? "DEG" : "RAD";
    right -= font().measure(unit, 16) + 24;
    play::chip(c, l, font(), right, 24, unit, false);

    const Box p = paper_box();
    const bool graph = !m.graphed().empty() && !tape_view_;
    if (graph) {
        draw_graph(c, p);
    } else {
        draw_receipt(c, p);
    }
    draw_entry(c);

    std::vector<kit::Hint> hints;
    if (trace_) {
        hints = {{"LEFT RIGHT", tr("Move")}, {"UP DOWN", tr("Zoom")}, {"B", tr("Done")}};
    } else if (selected_ >= 0) {
        hints = {{"A", tr("Use")}, {"B", tr("Back")}, {"L R", tr("Older/newer")}};
    } else {
        hints = {{"B", tr("Delete")}, {"X", tr("Clear")}, {"Y", tr("Page")}, {"L R", tr("Tape")}};
        if (!m.graphed().empty()) {
            hints.push_back({"SELECT", tr("Trace")});
        } else {
            hints.insert(hints.begin(), {"START", "="});
        }
    }
    kit::key_hints(c, l, font(), 320, top_hints_cy, hints, 0, 16);
}

void Calculator::draw_receipt(Canvas& c, const Box& p) const {
    const auto& l = look();
    // Paper: drawn on its own canvas so lines scrolled past its edge are cut off there.
    play::soft_round(c, p.x, p.y + 4, p.w, p.h, 10, l.shadow(), l.dark ? 80 : 26);
    paper_.resize_like(c, p.w, p.h);
    const Rgb paper = l.dark ? play::mix(l.panel, l.background, 60) : play::mix(l.panel, Rgb{255, 253, 246}, 160);
    paper_.fill(paper);
    const calc::Typeset ts(font(), l.ink, l.muted);
    const int n = shown_lines();
    if (!n) {
        kit::text(paper_, font(), p.w / 2, p.h / 2 + 6, tr("Your calculations print here"), 20, l.muted, 0);
    }
    double y = p.h - 8 + scroll_; // the newest line's bottom
    const double feed = arrive_ * (n ? line_height(m.tape[size_t(n - 1)]) : 0);
    y += feed;
    for (int i = 0; i < n && y > 0; i++) {
        const auto& line = m.tape[size_t(n - 1 - i)];
        const int h = line_height(line);
        const int top = int(std::lround(y - h));
        if (top < p.h) {
            if (i == selected_) {
                paper_.rounded_rect(6, top + 3, p.w - 12, h - 6, 10, l.focus);
                paper_.rounded_rect(6, top + 3, 5, h - 6, 2, l.accent);
            }
            const auto tree = calc::Tree::parse(line.expr);
            const int base = top + h / 2 + font().ascent(20) / 2;
            const std::string result = "= " + line.result;
            const int rw = font().measure(result, 24);
            ts.draw(paper_, tree, 18, base, 20, 220);
            int ew = ts.measure(tree, 20).w;
            if (!line.at_x.empty()) {
                ew += 10 + kit::text(paper_, font(), 18 + ew + 10, base, "x = " + line.at_x, 16, l.muted);
            }
            // The result over the expression's tail when the line is too long: a soft wash keeps it legible.
            if (18 + ew + 12 > p.w - 16 - rw) {
                const Rgb ground = i == selected_ ? l.focus : paper;
                for (int k = 0; k < 24; k++) {
                    paper_.fill_rect(p.w - 16 - rw - 24 + k, top + 4, 1, h - 8, ground, k * 10);
                }
                paper_.fill_rect(p.w - 16 - rw, top + 4, rw + 4, h - 8, ground);
            }
            kit::text(paper_, font(), p.w - 16, top + h / 2 + font().ascent(24) / 2, result, 24, l.ink, 1);
            // A perforation between lines.
            for (int x = 14; x < p.w - 14; x += 8) {
                paper_.fill_rect(x, top, 4, 1, l.line, 150);
            }
        }
        y -= h;
    }
    // The top of the roll fades into the paper.
    for (int k = 0; k < 18; k++) {
        paper_.fill_rect(0, k, p.w, 1, paper, 255 - k * 14);
    }
    c.paste(paper_, p.x, p.y);
    // A torn edge along the top.
    for (int x = p.x + 4; x < p.x + p.w; x += 14) {
        play::disc(c, x, p.y - 2, 5, l.background);
    }
}

void Calculator::draw_graph(Canvas& c, const Box& p) const {
    const auto& l = look();
    play::card(c, l, p, trace_);
    const Box g{p.x + 10, p.y + 10, p.w - 20, p.h - 20};
    const std::string expr = m.graphed();
    const calc::Tree tree = calc::Tree::parse(expr + std::string(size_t(std::max(0, calc::open_count(expr))), ')'));
    calc::Eval e{tree, 0, m.degrees};
    const double x0 = centre_ - span_ / 2, x1 = centre_ + span_ / 2;
    std::vector<double> xs, ys, finite;
    for (int px = 0; px <= g.w; px += 2) {
        e.error = calc::Error::None;
        e.x = x0 + (x1 - x0) * px / g.w;
        const double v = e(tree.root);
        xs.push_back(g.x + px);
        ys.push_back(e.error == calc::Error::None && std::isfinite(v) ? v : NAN);
        if (!std::isnan(ys.back())) {
            finite.push_back(v);
        }
    }
    double lo = -1, hi = 1;
    if (!finite.empty()) {
        std::sort(finite.begin(), finite.end());
        lo = finite[finite.size() * 3 / 100];
        hi = finite[std::min(finite.size() - 1, finite.size() * 97 / 100)];
        if (hi - lo < 1e-9) {
            lo -= 1, hi += 1;
        }
        const double margin = (hi - lo) * .12;
        lo -= margin, hi += margin;
    }
    auto sy = [&](double v) {
        return g.y + g.h - (v - lo) / (hi - lo) * g.h;
    };
    auto sx = [&](double v) {
        return g.x + (v - x0) / (x1 - x0) * g.w;
    };
    // Grid at a round step, the axes stronger.
    auto step_for = [](double range) {
        const double raw = range / 8, p10 = std::pow(10, std::floor(std::log10(raw))), f = raw / p10;
        return (f < 1.5 ? 1 : f < 3.5 ? 2 : f < 7.5 ? 5 : 10) * p10;
    };
    // Counted lines, not a running sum: far from 0 a small step can vanish in a double (10^17 + x hung the app).
    auto grid = [&](double from, double to, auto draw) {
        const double step = step_for(to - from);
        if (!std::isfinite(step) || step <= 0 || !std::isfinite(from) || !std::isfinite(to)) {
            return;
        }
        const double first = std::ceil(from / step) * step;
        for (int k = 0; k < 64; k++) {
            const double v = first + k * step;
            if (!(v <= to)) {
                break;
            }
            draw(v);
        }
    };
    grid(x0, x1, [&](double v) { c.fill_rect(int(sx(v)), g.y, 1, g.h, l.line, 110); });
    grid(lo, hi, [&](double v) { c.fill_rect(g.x, int(sy(v)), g.w, 1, l.line, 110); });
    if (x0 < 0 && x1 > 0) {
        c.fill_rect(int(sx(0)), g.y, 2, g.h, l.muted, 200);
    }
    if (lo < 0 && hi > 0) {
        c.fill_rect(g.x, int(sy(0)), g.w, 2, l.muted, 200);
    }
    // The curve: broken where it leaves the view by a lot (an asymptote) or is undefined.
    std::vector<double> py(ys.size());
    for (size_t i = 0; i < ys.size(); i++) {
        py[i] = std::isnan(ys[i]) ? NAN : sy(ys[i]);
        if (!std::isnan(py[i]) && (py[i] < g.y - g.h || py[i] > g.y + 2 * g.h)) {
            py[i] = NAN;
        }
    }
    for (size_t i = 1; i < py.size(); i++) {
        if (!std::isnan(py[i]) && !std::isnan(py[i - 1]) && std::abs(py[i] - py[i - 1]) > g.h * .8) {
            py[i - 1] = NAN;
        }
    }
    for (auto& v : py) {
        if (!std::isnan(v)) {
            v = std::clamp(v, double(g.y) - 4, double(g.y + g.h) + 4);
        }
    }
    kit::polyline(c, xs, py, 2.6, l.accent);
    // The cursor at x.
    e.error = calc::Error::None;
    e.x = m.trace_x;
    const double v = e(tree.root);
    const bool ok = e.error == calc::Error::None && std::isfinite(v);
    if (m.trace_x >= x0 && m.trace_x <= x1) {
        const int cx = int(sx(m.trace_x));
        c.fill_rect(cx, g.y, 1, g.h, trace_ ? l.accent : l.muted, 160);
        if (ok && sy(v) >= g.y && sy(v) <= g.y + g.h) {
            play::disc(c, cx, int(sy(v)), 8, l.panel);
            play::disc(c, cx, int(sy(v)), 6, l.accent);
        }
    }
    const std::string readout =
        "x = " + calc::format(m.trace_x) + "    y = " + (ok ? calc::format(calc::rounded(v)) : "–");
    play::chip(c, l, font(), g.x + 4, g.y + 18, readout, trace_);
    // y = the function, set small at the top right.
    const calc::Typeset ts(font(), l.ink, l.muted);
    const auto mt = ts.measure(tree, 20);
    const int fx = g.x + g.w - mt.w - 8, fy = g.y + 8 + mt.asc;
    c.rounded_rect(fx - 44, g.y + 2, mt.w + 52, mt.h() + 12, 10, l.panel, 230);
    kit::text(c, font(), fx - 6, fy, "y =", 20, l.muted, 1);
    ts.draw(c, tree, fx, fy, 20);
}

void Calculator::draw_entry(Canvas& c) const {
    const auto& l = look();
    const calc::Typeset ts(font(), l.ink, l.muted);
    const EntryLayout e = entry_layout();
    if (m.entry.empty()) {
        // The last result, big; or a quiet 0 before anything.
        const std::string shown = m.shown.empty() ? "0" : m.shown;
        const int w = ts.number(nullptr, shown, 36, 0, 0, l.ink).w;
        ts.number(&c, shown, 36, 616 - w, e.baseline, m.shown.empty() ? l.muted : l.ink);
        if (!m.shown.empty()) {
            kit::text(c, font(), 616 - w - 12, e.baseline, "=", 28, l.muted, 1);
        }
        return;
    }
    const auto tree = calc::Tree::parse(m.entry);
    const auto mt = ts.measure(tree, e.size);
    const int x = 616 - 8 - mt.w;
    ts.draw(c, tree, x, e.baseline, e.size);
    c.fill_rect(616 - 4, e.baseline - font().ascent(e.size) - 2, 3, font().ascent(e.size) + 6, l.accent);
    if (x < 24) { // too long: the start fades under the margin
        for (int k = 0; k < 24; k++) {
            c.fill_rect(k, e.top, 1, 440 - e.top, l.background, 255 - k * 10);
        }
    }
    // What it comes to so far, quietly underneath.
    const calc::Result r = m.current();
    if (r.ok() && m.entry.find_first_not_of("0123456789.") != std::string::npos) {
        std::string preview = "= " + calc::format(r.value);
        if (m.has_x(m.entry)) {
            preview = tr("at x") + " = " + calc::format(m.trace_x) + "   " + preview;
        }
        kit::text(c, font(), 616, 442, preview, 20, l.muted, 1);
    }
}

void Calculator::draw_bottom(Canvas& c) {
    const auto& l = look();
    play::backdrop(c, l);
    // The page tabs, Y switching them.
    const Box t = tab_track();
    play::sunken(c, l, t, t.h / 2);
    const int half = t.w / 2;
    const int pill_x = t.x + 3 + int(std::lround(tab_ * (half - 3)));
    play::raised(c, l, pill_x, t.y + 3, half - 3, t.h - 6, (t.h - 6) / 2, l.accent, 0, false);
    const char* names[2] = {"Basic", "Scientific"};
    for (int i = 0; i < 2; i++) {
        const double lit = 1 - std::min(1.0, std::abs(tab_ - i));
        const Rgb ink = play::mix(l.muted, l.on_accent, int(lit * 256));
        kit::text(c, font(), t.x + half * i + half / 2, font().centred(20, t.y + t.h / 2), tr(names[i]), 20, ink, 0);
    }
    kit::key_badge(c, l, font(), t.x - 36, t.y + t.h / 2, "Y");
    for (int r = 0; r < rows; r++) {
        for (int col = 0; col < columns(page_); col++) {
            draw_key(c, r, col);
        }
    }
    if (swiping_) {
        // The swipe's trail, with the delete glyph riding the finger.
        const int x0 = std::min(swipe_x0_, swipe_x_), x1 = std::max(swipe_x0_, swipe_x_), y = swipe_y_;
        c.rounded_rect(x0 - 28, y - 28, x1 - x0 + 56, 56, 28, l.accent, 70);
        play::disc(c, swipe_x_, y, 28, l.accent);
        draw_glyph(c, Glyph::Back, swipe_x_, y, 30, l.on_accent);
    }
}

void Calculator::draw_key(Canvas& c, int r, int col) const {
    const auto& l = look();
    const Key& k = key_at(page_, r, col);
    const Box b = key_box(page_, r, col);
    const double p = press_[r][col];
    Rgb fill = l.panel;
    if (k.style == Style::Op) {
        fill = play::mix(l.panel, l.accent, l.dark ? 90 : 60);
    } else if (k.style == Style::Fn) {
        fill = play::mix(l.panel, l.line, l.dark ? 120 : 70);
    } else if (k.style == Style::Equals) {
        fill = l.accent;
    }
    if (show_focus_ && r == fr_ && col == fc_) {
        c.rounded_rect(b.x - 4, b.y - 4, b.w + 8, b.h + 8, 18, l.accent);
        c.rounded_rect(b.x - 2, b.y - 2, b.w + 4, b.h + 4, 16, l.background);
    }
    play::raised(c, l, b.x, b.y, b.w, b.h, 14, fill, p);
    // Pressed keys glow faintly in the accent as they sink.
    if (p > 0.01) {
        c.rounded_rect(b.x, b.y + int(2 * p), b.w, b.h, 14, l.accent, int(40 * p));
    }
    const Rgb ink = k.style == Style::Equals ? l.on_accent : play::Look::ink_on(fill);
    const int cx = b.x + b.w / 2, cy = b.y + b.h / 2 + int(std::lround(2 * p));
    const bool big = page_ == 0;
    std::string label = k.label;
    if (k.code == 'A') {
        label = m.entry.empty() && m.shown.empty() && !m.graph.empty() ? "AC" : m.entry.empty() ? "AC" : "C";
    }
    if (k.code == 'D') {
        label = m.degrees ? "DEG" : "RAD";
    }
    if (k.glyph != Glyph::None) {
        draw_glyph(c, k.glyph, cx, cy, big ? 36 : 28, ink);
        return;
    }
    int size =
        k.style == Style::Digit || k.style == Style::Op || k.style == Style::Equals ? (big ? 36 : 28) : (big ? 28 : 24);
    if (label.size() >= 3 && k.code != 'Q') {
        size = big ? 24 : 20;
    }
    kit::text(c, font(), cx, font().centred(size, cy), label, size, ink, 0);
}

void Calculator::draw_glyph(Canvas& c, Glyph g, int cx, int cy, int size, Rgb ink) const {
    const double s = size, t = std::max(2.0, s / 13);
    switch (g) {
    case Glyph::Back: { // a key tag pointing left with an x in it
        const double w = s * .9, h = s * .58, x0 = cx - w / 2, y0 = cy - h / 2;
        const double tip = x0, notch = x0 + h * .5;
        kit::line(c, tip, cy, notch, y0, t, ink);
        kit::line(c, notch, y0, x0 + w, y0, t, ink);
        kit::line(c, x0 + w, y0, x0 + w, y0 + h, t, ink);
        kit::line(c, x0 + w, y0 + h, notch, y0 + h, t, ink);
        kit::line(c, notch, y0 + h, tip, cy, t, ink);
        const double mx = (notch + x0 + w) / 2 + 1, d = h * .22;
        kit::line(c, mx - d, cy - d, mx + d, cy + d, t, ink);
        kit::line(c, mx - d, cy + d, mx + d, cy - d, t, ink);
        break;
    }
    case Glyph::Root: {
        const double h = s * .62, x0 = cx - s * .42, top = cy - h / 2, bottom = cy + h / 2;
        kit::line(c, x0, cy, x0 + s * .12, cy - s * .04, t, ink);
        kit::line(c, x0 + s * .12, cy - s * .04, x0 + s * .26, bottom, t, ink);
        kit::line(c, x0 + s * .26, bottom, x0 + s * .44, top, t, ink);
        kit::line(c, x0 + s * .44, top, x0 + s * .86, top, t, ink);
        kit::text(c, font(), int(x0 + s * .48), font().centred(20, cy + 3), "x", 20, ink);
        break;
    }
    case Glyph::Pi: {
        const calc::Typeset ts(font(), ink, ink);
        const auto tree = calc::Tree::parse("P");
        const int w = ts.measure(tree, size).w;
        ts.draw(c, tree, cx - w / 2, font().centred(size, cy), size);
        break;
    }
    case Glyph::Minus:
        kit::line(c, cx - s * .26, cy, cx + s * .26, cy, t * 1.15, ink);
        break;
    case Glyph::PlusMinus: {
        const double w = s * .22, up = cy - s * .1;
        kit::line(c, cx - w, up, cx + w, up, t, ink);
        kit::line(c, cx, up - w, cx, up + w, t, ink);
        kit::line(c, cx - w, cy + s * .26, cx + w, cy + s * .26, t, ink);
        break;
    }
    case Glyph::Power: {
        const int big = size >= 36 ? 28 : 24, small = 16;
        const int w = font().measure("x", big) + font().measure("y", small) + 2;
        const int base = font().centred(big, cy) + 2;
        font().draw(c, cx - w / 2, base, "x", big, ink);
        font().draw(c, cx - w / 2 + font().measure("x", big) + 2, base - font().ascent(big) * 11 / 20, "y", small, ink);
        break;
    }
    default:
        break;
    }
}

} // namespace

// ---------------------------------------------------------------------------------------------------------------

namespace {

int run_calc(const std::string& keys, bool degrees, double x) {
    calc::Machine m;
    m.degrees = degrees;
    m.trace_x = x;
    for (char k : keys) {
        m.press(k);
    }
    if (m.last_error != calc::Error::None) {
        std::printf("error: %s\n", calc::error_text(m.last_error));
    } else if (!m.shown.empty() && m.entry.empty()) {
        std::printf("result: %s\n", m.shown.c_str());
    } else {
        std::printf("entry: %s\n", m.entry.c_str());
    }
    return 0;
}

int self_test() {
    struct Case {
        const char* keys;
        const char* want;
        bool degrees = true;
    };

    const Case cases[] = {
        {"0.1+0.2=", "0.3"},
        {"1/3*3=", "1"},
        {"2+3*4=", "14"},
        {"(2+3)*4=", "20"},
        {"2^10=", "1024"},
        {"9R=", "error"},
        {"R9)=", "3"},
        {"200+10%=", "220"},
        {"50%=", "0.5"},
        {"S30)=", "0.5"},
        {"C60)=", "0.5"},
        {"S180)=", "0"},
        {"T45)=", "1"},
        {"3Q=", "9"},
        {"4I=", "0.25"},
        {"2P=", "6.28318530718"},
        {"5N=", "-5"},
        {"1/0=", "error"},
        {"T90)=", "error"},
        {"R-4)=", "error"},
        {"1e", "entry"},
        {"2(3+4=", "14"},
        {"10-2-3=", "5"},
        {"2^3^2=", "512"},
        {"1/7=", "0.142857142857"},
        {"123456789*1000000=", "1.23456789e14"},
        {"0.000001*0.000001=", "1e-12"},
        {"S", "entry"},
        {"SP/2)=", "1", false},
        {"7=+3=", "10"},
        {"7=Q", "entry"},
        {"5+3N=", "2"},
        {"5+3NN=", "8"},
        {"2*3N=", "-6"},
        {"12M3M=Am=", "15"},
        {"7=N=", "-7"},
        {"3=Q=", "9"},
        {"1.2.3=", "1.23"},
        {"8-=", "8"},
        // 2026-12-01 review fixes.
        {"1/3=*3=", "1"},
        {"1/7=*7=", "1"},
        {"0.1+0.2=-0.3=", "0"},
        {"7+3==", "13"},
        {"10-2===", "4"},
        {"2*3==", "18"},
        {"200+10%==", "240"},
        {"4==", "error-free"},
        {"2NQ=", "4"},
        {"2N^2=", "4"},
        {"-2Q=", "-4"},
        {"2N5=", "-25"},
        {"3=N^2=", "9"},
        {"5+3N=", "2"},
        {"P3=", "9.42477796077"},
        {"(2)3=", "6"},
        {"3Q2=", "18"},
        {"5M5m3=", "3"},
        {"5M2+m=", "7"},
        {"5M2+m3=", "5"},
        {"5M2+3m=", "7"},
    };
    int failed = 0;
    for (const auto& k : cases) {
        calc::Machine m;
        m.degrees = k.degrees;
        for (const char* p = k.keys; *p; p++) {
            m.press(*p);
        }
        std::string got = m.last_error != calc::Error::None     ? "error"
                          : !m.shown.empty() && m.entry.empty() ? m.shown
                                                                : "entry";
        const bool ok = got == k.want || (std::string(k.want) == "error-free" && got != "error");
        if (!ok) {
            failed++;
        }
        std::printf("%s %-22s -> %s%s%s\n", ok ? "ok  " : "FAIL", k.keys, got.c_str(), ok ? "" : "  wanted ",
                    ok ? "" : k.want);
    }
    std::printf("%d failed\n", failed);
    return failed ? 1 : 0;
}

} // namespace

int main(int argc, char** argv) {
    std::string keys;
    bool calc_mode = false, degrees = true, dump = false;
    double x = 0;
    for (int i = 1; i < argc; i++) {
        const std::string a = argv[i];
        if (a == "--self-test") {
            return self_test();
        }
        if (a == "--calc" && i + 1 < argc) {
            calc_mode = true, keys = argv[++i];
        } else if (a == "--keys" && i + 1 < argc) {
            keys = argv[++i];
        } else if (a == "--rad") {
            degrees = false;
        } else if (a == "--x" && i + 1 < argc) {
            x = std::strtod(argv[++i], nullptr);
        } else if (a == "--dump") {
            dump = true;
        }
    }
    if (calc_mode) {
        return run_calc(keys, degrees, x);
    }
    Calculator app;
    if (dump) {
        const char* data = std::getenv("RGDS_APP_DATA");
        kit::Store s;
        if (!data || !s.read((std::filesystem::path(data) / "state.ini").string())) {
            std::printf("no state\n");
            return 1;
        }
        app.load(s);
        for (const auto& l : app.m.tape) {
            std::printf("tape: %s = %s\n", l.expr.c_str(), l.result.c_str());
        }
        std::printf("memory: %s\n", calc::format(app.m.memory).c_str());
        std::printf("degrees: %d\n", app.m.degrees ? 1 : 0);
        std::printf("shown: %s\n", app.m.shown.c_str());
        return 0;
    }
    app.start_keys = keys;
    kit::Options options;
    options.title = "Calculator";
    options.id = "calculator";
    return kit::run(app, options, argc, argv);
}
