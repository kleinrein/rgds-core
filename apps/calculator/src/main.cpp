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
#include <utility>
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
    PlusMinus,
    Second
};

constexpr char second_code = '\x01'; // the 2nd key: the other face of the function keys, for one key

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
    {{second_code, "2nd", Style::Fn, Glyph::Second}, {'m', "MR", Style::Fn}, {'M', "M+", Style::Fn}},
};
// clang-format on

constexpr int rows = 5, pad_x = 24, pad_y = 66, pad_w = 592, pad_h = 402;
constexpr int top_hints_cy = 464;

// A function key after 2nd: sin turns into asin, a root into ln, MR into MC...
Key second_face(const Key& k) {
    switch (k.code) {
    case 'P':
        return {'E', "e", Style::Fn};
    case 'S':
        return {'s', "asin", Style::Fn};
    case 'C':
        return {'c', "acos", Style::Fn};
    case 'T':
        return {'t', "atan", Style::Fn};
    case 'R':
        return {'L', "ln", Style::Fn};
    case '^':
        return {'G', "log", Style::Fn};
    case 'm':
        return {'K', "MC", Style::Fn};
    default:
        return k;
    }
}

int columns(int page) {
    return page ? 7 : 4;
}

Key key_at(int page, int r, int c, bool second) {
    if (page && c < 3) {
        return second ? second_face(science[r][c]) : science[r][c];
    }
    return basic[r][page ? c - 3 : c];
}

// Over the keys: the tape on the left, the graph on the right, the page tabs between them. While the graph is traced
// its own keys stand in for the tabs: left, right, further out, closer in.
Box tab_track() {
    return {150, 12, 374, 42};
}

const Box tape_button{24, 8, 80, 50}, graph_button{536, 8, 80, 50};

Box trace_button(int i) {
    return {116 + i * 103, 8, 95, 50};
}

// The language writes 1,5 for one and a half.
bool decimal_comma(const std::string& language) {
    const std::string l = language.substr(0, 2);
    return !l.empty() && l != "en" && l != "ja" && l != "ko" && l != "zh";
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

    // --dump reads the state with no kit running, so this is not in load().
    void use_language() { calc::decimal_mark = decimal_comma(language()) ? ',' : '.'; }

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
        use_language();
        if (!start_keys.empty()) {
            for (char k : start_keys) {
                press(k, equals_box());
            }
            start_keys.clear();
        }
        if (roll_open_) {
            roll_input(in);
            animate_values(dt);
            return;
        }
        if (trace_ && m.graphed().empty()) {
            trace_ = false; // nothing left to trace
        }
        if (trace_) {
            trace(in);
        } else if (selected_ >= 0 && (in.pressed(Button::A) || in.pressed(Button::B))) {
            if (in.pressed(Button::A)) {
                recall(selected_, Screen::Top, line_result_box(selected_));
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
            toggle_trace();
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
    bool second_ = false; // the 2nd key was pressed: the function keys show their other face

    // Touch: every finger on the lower panel, so two thumbs can overlap.
    enum Control {
        None,
        Tabs,
        Tape,
        Graph,
        Trace // + the button's number
    };

    struct Finger {
        int64_t id = 0;
        int r = -1, c = -1; // the key it holds down
        int control = None; // or what it is on over the keys
        int x0 = 0, y0 = 0, x = 0, y = 0;
        int swiped = 0;         // characters its swipe has deleted
        bool swiping = false;   // across the keypad: deletes, or moves x while the graph is traced
        bool tracing = false;   // it came down while the graph was traced
        double from_x = 0;      // the graph's x then
        uint32_t repeat_at = 0; // a trace button held
    };

    std::vector<Finger> fingers_;
    // The tape on the lower panel, to choose from by touch.
    bool roll_open_ = false;
    int roll_sel_ = 0, roll_press_ = -1;
    kit::Scroller roll_;
    mutable Canvas roll_paper_;
    // AC on an empty calculator arms clearing the tape until then.
    bool clear_armed_ = false;
    uint32_t clear_until_ = 0;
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

    Key key(int r, int c) const { return key_at(page_, r, c, second_); }

    // ---- keys ------------------------------------------------------------------------------------------------
    Box equals_box() const { return key_box(page_, 4, columns(page_) - 1); }

    Box box_of(char code) const {
        for (int r = 0; r < rows; r++) {
            for (int c = 0; c < columns(page_); c++) {
                if (key(r, c).code == code) {
                    return key_box(page_, r, c);
                }
            }
        }
        return equals_box();
    }

    void press(char k, Box from) {
        if (k == second_code) {
            second_ = !second_;
            redraw(Screen::Bottom);
            return;
        }
        if (std::strchr("EsctLGK", k)) {
            second_ = false; // for one key, as Shift is on a keyboard
        }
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
        const bool had_x = m.has_x(m.entry), ok = m.press(k);
        if (!had_x && m.has_x(m.entry)) {
            // A new function: from the usual view, not wherever the last one was left.
            span_ = 20, centre_ = 0;
            if (std::abs(m.trace_x) > span_ * .45) {
                m.trace_x = 0;
            }
        }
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
        const std::string text = "= " + calc::shown_text(m.shown);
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
    std::string memory_text() const { return "M  " + calc::shown_text(calc::format(m.memory)); }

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
            press(key(fr_, fc_).code, key_box(page_, fr_, fc_));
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
                if (key(r, c).code == code) {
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
        second_ = false;
        for (auto& finger : fingers_) {
            finger.r = finger.c = -1; // the key under it is another one now
        }
        for (auto& row : press_) {
            for (auto& p : row) {
                p = 0;
            }
        }
        haptic(Haptic::Select);
        save_soon();
        redraw();
    }

    void hit(int x, int y, int& r, int& c) const {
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
    }

    int control_at(int x, int y) const {
        if (tape_button.contains(x, y)) {
            return Tape;
        }
        if (graph_button.contains(x, y)) {
            return Graph;
        }
        if (trace_) {
            for (int i = 0; i < 4; i++) {
                if (trace_button(i).contains(x, y)) {
                    return Trace + i;
                }
            }
            return None;
        }
        return tab_track().contains(x, y) ? Tabs : None;
    }

    void touch(const kit::Input& in) {
        if (!in.touches.empty()) {
            for (const auto& p : in.touches) {
                finger(p.phase, p.finger, int(p.x), int(p.y), in.ms);
            }
        } else { // a Mac's mouse has no samples
            const auto& t = in.touch;
            if (t.began) {
                finger(0, -1, t.start_x, t.start_y, in.ms);
            }
            if (t.down) {
                finger(1, -1, t.x, t.y, in.ms);
            }
            if (t.ended) {
                finger(2, -1, t.x, t.y, in.ms);
            }
        }
        for (auto& f : fingers_) { // left, right and the zoom repeat while held
            if (trace_ && f.control >= Trace && int32_t(in.ms - f.repeat_at) >= 0 &&
                trace_button(f.control - Trace).contains(f.x, f.y)) {
                f.repeat_at = in.ms + 80;
                trace_step(f.control - Trace);
            }
        }
    }

    // The key a finger holds goes down for good.
    void press_held(Finger& f) {
        const int r = f.r, c = f.c;
        f.r = f.c = -1;
        if (r >= 0) {
            haptic(Haptic::Key);
            press(key(r, c).code, key_box(page_, r, c));
        }
    }

    // One finger's sample: 0 down, 1 moved, 2 lifted.
    void finger(int phase, int64_t id, int x, int y, uint32_t ms) {
        if (phase == 0) {
            // The next thumb is down before the first has lifted: the first key was meant.
            for (size_t i = 0; i < fingers_.size(); i++) {
                press_held(fingers_[i]);
            }
            Finger f;
            f.id = id;
            f.x0 = f.x = x, f.y0 = f.y = y;
            f.tracing = trace_, f.from_x = m.trace_x;
            f.control = control_at(x, y);
            show_focus_ = false;
            if (f.control == None) {
                hit(x, y, f.r, f.c);
            }
            if (f.r >= 0) {
                press_[f.r][f.c] = 1;
            }
            if (f.r >= 0 || f.control != None) {
                haptic(Haptic::Tick);
            }
            if (f.control >= Trace) {
                f.repeat_at = ms + 400;
                trace_step(f.control - Trace);
            }
            fingers_.push_back(f);
            redraw(Screen::Bottom);
            return;
        }
        const auto at = std::find_if(fingers_.begin(), fingers_.end(), [&](const Finger& f) { return f.id == id; });
        if (at == fingers_.end()) {
            return;
        }
        Finger& f = *at;
        f.x = x, f.y = y;
        const int dx = x - f.x0, dy = y - f.y0;
        const bool moved = std::abs(dx) > kit::Input::slop || std::abs(dy) > kit::Input::slop;
        // A sideways swipe across the keypad deletes, one character for every 64 px; on a traced graph it moves x.
        if (!f.swiping && std::abs(dx) > 40 && std::abs(dx) > std::abs(dy) * 3 / 2 && f.y0 >= pad_y - 10) {
            f.swiping = true;
            f.r = f.c = -1;
        }
        if (f.swiping && f.tracing) {
            if (trace_) {
                trace_to(f.from_x + dx * span_ / pad_w);
            }
        } else if (f.swiping) {
            while (f.swiped < std::abs(dx) / 64) {
                f.swiped++;
                haptic(m.press('<') ? Haptic::Tick : Haptic::Edge);
                selected_ = -1;
                redraw();
            }
            redraw(Screen::Bottom);
        } else if (phase == 1 && moved && f.r >= 0) {
            // Sliding onto another key moves the press there, as a thumb on a real keypad.
            int r, c;
            hit(x, y, r, c);
            if (r != f.r || c != f.c) {
                f.r = r, f.c = c;
                if (r >= 0) {
                    press_[r][c] = 1;
                    haptic(Haptic::Tick);
                }
                redraw(Screen::Bottom);
            }
        }
        if (phase != 2) {
            return;
        }
        Finger lifted = f;
        fingers_.erase(at);
        if (lifted.swiping) {
            save_soon();
        } else if (lifted.control != None) {
            if (lifted.control < Trace && control_at(x, y) == lifted.control) {
                if (lifted.control == Tabs) {
                    switch_page(x >= tab_track().x + tab_track().w / 2 ? 1 : 0);
                } else if (lifted.control == Tape) {
                    open_roll();
                } else {
                    toggle_trace();
                }
            }
        } else {
            int r, c;
            hit(x, y, r, c);
            if (r == lifted.r && c == lifted.c) {
                press_held(lifted);
            }
        }
        redraw(Screen::Bottom);
    }

    void typed(char ch) {
        char k = 0;
        if (std::strchr("0123456789.+-*/^()%", ch)) {
            k = ch;
        } else if (ch == ',') {
            k = '.';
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

    // A tape line chosen (0 the newest): its result comes off the receipt into the entry, as the next operand (or in
    // place of the last one).
    void recall(int index, Screen screen, const Box& from) {
        const int n = shown_lines();
        if (index < 0 || index >= n) {
            return;
        }
        const auto& l = m.tape[size_t(n - 1 - index)];
        m.put_value(calc::literal(l.value));
        haptic(Haptic::Select);
        const EntryLayout e = entry_layout();
        const int w = std::clamp(font().measure("= " + calc::shown_text(l.result), 24) + 24, 60, 300);
        kit::Flight f;
        f.from_screen = screen;
        f.from = from;
        f.to_screen = Screen::Top;
        f.to = {616 - w, e.baseline - 34, w, 40};
        f.arc = 24;
        f.seconds = .34;
        const std::string text = calc::shown_text(l.result);
        f.draw = [this, text](Canvas& c, const Box& at, double t) {
            draw_chip(c, at, text, t);
        };
        f.landed = [this] {
            redraw(Screen::Top);
        };
        fly(f);
        redraw();
    }

    // The tape on the lower panel: every line in reach of a finger, the newest first.
    void open_roll() {
        if (!shown_lines()) {
            toast(tr("Your calculations print here"), 0);
            haptic(Haptic::Edge);
            return;
        }
        trace_ = false;
        roll_open_ = true;
        roll_sel_ = std::clamp(selected_, 0, shown_lines() - 1);
        roll_press_ = -1;
        selected_ = -1;
        fingers_.clear();
        roll_.stop();
        roll_.scroll = 0;
        roll_follow(false);
        haptic(Haptic::Open);
        redraw();
    }

    void close_roll() {
        roll_open_ = false;
        haptic(Haptic::Back);
        redraw();
    }

    Box roll_box() const { return {pad_x, pad_y, pad_w, pad_h}; }

    int roll_height(int index) const { return std::max(56, line_height(m.tape[size_t(shown_lines() - 1 - index)])); }

    // The top of a line in the roll, from its start; the roll's whole height for the one past the last.
    int roll_top(int index) const {
        int y = 0;
        for (int i = 0; i < index; i++) {
            y += roll_height(i);
        }
        return y;
    }

    void roll_follow(bool glide) {
        const Box b = roll_box();
        roll_.max = std::max(0, roll_top(shown_lines()) - b.h);
        const int top = roll_top(roll_sel_), bottom = top + roll_height(roll_sel_);
        const int to = std::clamp(roll_.scroll, std::max(0, bottom - b.h), std::max(top, bottom - b.h));
        if (glide) {
            roll_.to(to, now(), animations());
        } else {
            roll_.scroll = std::clamp(to, 0, roll_.max);
        }
    }

    int roll_at(int x, int y) const {
        const Box b = roll_box();
        if (!b.contains(x, y)) {
            return -1;
        }
        double at = b.y - roll_.offset();
        for (int i = 0; i < shown_lines(); i++) {
            at += roll_height(i);
            if (y < at) {
                return i;
            }
        }
        return -1;
    }

    void roll_use(int index) {
        const Box b = roll_box();
        const int h = roll_height(index),
                  w = font().measure("= " + m.tape[size_t(shown_lines() - 1 - index)].result, 24);
        const int y = b.y + roll_top(index) - int(std::lround(roll_.offset()));
        roll_open_ = false;
        recall(index, Screen::Bottom, {b.x + b.w - w - 28, y + (h - 40) / 2, w + 24, 40});
    }

    void roll_input(const kit::Input& in) {
        const int n = shown_lines();
        if (!n) {
            return close_roll();
        }
        roll_sel_ = std::min(roll_sel_, n - 1);
        if (in.pressed(Button::Up) || in.pressed(Button::Down)) {
            const int to = std::clamp(roll_sel_ + (in.pressed(Button::Down) ? 1 : -1), 0, n - 1);
            haptic(to == roll_sel_ ? Haptic::Edge : Haptic::Tick);
            roll_sel_ = to;
            show_focus_ = true;
            roll_follow(true);
            redraw(Screen::Bottom);
        }
        if (in.pressed(Button::A)) {
            return roll_use(roll_sel_);
        }
        if (in.pressed(Button::B)) {
            return close_roll();
        }
        const auto& t = in.touch;
        if (t.began) {
            show_focus_ = false;
            roll_press_ = roll_at(t.start_x, t.start_y);
            redraw(Screen::Bottom);
        }
        if (t.start_y >= pad_y && roll_.touch(in, now())) {
            roll_press_ = -1;
            redraw(Screen::Bottom);
        }
        if (t.tap()) {
            if (tape_button.contains(t.x, t.y)) {
                return close_roll();
            }
            if (roll_press_ >= 0 && roll_press_ == roll_at(t.x, t.y)) {
                return roll_use(roll_press_);
            }
        }
        if (t.ended && roll_press_ >= 0) {
            roll_press_ = -1;
            redraw(Screen::Bottom);
        }
        if (roll_.step(now())) {
            animate();
            redraw(Screen::Bottom);
        }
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
                const int rw = font().measure("= " + calc::shown_text(line.result), 24) + 24;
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
    void toggle_trace() {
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

    // How far x moves at a time: a round number (0.2 at the usual width), so that 1, 2 and 0.5 are on the way.
    double trace_unit() const {
        const double raw = span_ / 80, p10 = std::pow(10, std::floor(std::log10(raw))), f = raw / p10;
        return (f < 1.5 ? 1 : f < 3.5 ? 2 : f < 7.5 ? 5 : 10) * p10;
    }

    void trace_to(double x) {
        const double unit = trace_unit();
        m.trace_x = calc::rounded(std::round(x / unit) * unit);
        if (m.trace_x < centre_ - span_ * .45) {
            centre_ = m.trace_x + span_ * .45;
        }
        if (m.trace_x > centre_ + span_ * .45) {
            centre_ = m.trace_x - span_ * .45;
        }
        redraw(Screen::Top);
    }

    // 0 left, 1 right, 2 further out, 3 closer in.
    void trace_step(int which) {
        if (which < 2) {
            // From between two round numbers (after a zoom) to the next one.
            const double unit = trace_unit(), at = m.trace_x / unit;
            trace_to((which ? std::floor(at + 1e-6) + 1 : std::ceil(at - 1e-6) - 1) * unit);
        } else {
            span_ = which == 2 ? std::min(1e6, span_ * 1.5) : std::max(1e-3, span_ / 1.5);
            // Zooming keeps x where it is, in view.
            centre_ = std::clamp(centre_, m.trace_x - span_ * .45, m.trace_x + span_ * .45);
            redraw(Screen::Top);
        }
        haptic(Haptic::Tick);
    }

    void trace(const kit::Input& in) {
        const std::pair<Button, int> keys[] = {
            {Button::Left, 0}, {Button::Right, 1}, {Button::Down, 2}, {Button::Up, 3}};
        for (const auto& [button, which] : keys) {
            if (in.pressed(button)) {
                trace_step(which);
            }
        }
        if (in.pressed(Button::B) || in.pressed(Button::A)) {
            trace_ = false;
            haptic(Haptic::Back);
            save_soon();
            redraw();
            return;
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
                const bool held = std::any_of(fingers_.begin(), fingers_.end(),
                                              [&](const Finger& f) { return f.r == r && f.c == c; });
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
    void draw_line(Canvas& c, const calc::Line& line, int top, int h, bool chosen, Rgb paper) const;
    void draw_roll(Canvas& c) const;
    void draw_controls(Canvas& c) const;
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
    if (roll_open_) {
        hints = {{"A", tr("Use")}, {"B", tr("Back")}, {"UP DOWN", tr("Older/newer")}};
    } else if (trace_) {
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

// One line of the tape, `h` high from `top` on a paper as wide as the canvas.
void Calculator::draw_line(Canvas& c, const calc::Line& line, int top, int h, bool chosen, Rgb paper) const {
    const auto& l = look();
    const calc::Typeset ts(font(), l.ink, l.muted);
    const int w = pad_w;
    if (chosen) {
        c.rounded_rect(6, top + 3, w - 12, h - 6, 10, l.focus);
        c.rounded_rect(6, top + 3, 5, h - 6, 2, l.accent);
    }
    const auto tree = calc::Tree::parse(line.expr);
    const int base = top + h / 2 + font().ascent(20) / 2;
    const std::string result = "= " + calc::shown_text(line.result);
    const int rw = font().measure(result, 24);
    ts.draw(c, tree, 18, base, 20, 220);
    int ew = ts.measure(tree, 20).w;
    if (!line.at_x.empty()) {
        ew += 10 + kit::text(c, font(), 18 + ew + 10, base, "x = " + calc::shown_text(line.at_x), 16, l.muted);
    }
    // The result over the expression's tail when the line is too long: a soft wash keeps it legible.
    if (18 + ew + 12 > w - 16 - rw) {
        const Rgb ground = chosen ? l.focus : paper;
        for (int k = 0; k < 24; k++) {
            c.fill_rect(w - 16 - rw - 24 + k, top + 4, 1, h - 8, ground, k * 10);
        }
        c.fill_rect(w - 16 - rw, top + 4, rw + 4, h - 8, ground);
    }
    kit::text(c, font(), w - 16, top + h / 2 + font().ascent(24) / 2, result, 24, l.ink, 1);
    // A perforation between lines.
    for (int x = 14; x < w - 14; x += 8) {
        c.fill_rect(x, top, 4, 1, l.line, 150);
    }
}

void Calculator::draw_receipt(Canvas& c, const Box& p) const {
    const auto& l = look();
    // Paper: drawn on its own canvas so lines scrolled past its edge are cut off there.
    play::soft_round(c, p.x, p.y + 4, p.w, p.h, 10, l.shadow(), l.dark ? 80 : 26);
    paper_.resize_like(c, p.w, p.h);
    const Rgb paper = l.dark ? play::mix(l.panel, l.background, 60) : play::mix(l.panel, Rgb{255, 253, 246}, 160);
    paper_.fill(paper);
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
            draw_line(paper_, line, top, h, i == selected_, paper);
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
        calc::shown_text("x = " + calc::format(m.trace_x) + "    y = " + (ok ? calc::format(calc::rounded(v)) : "–"));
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
        kit::text(c, font(), 616, 442, calc::shown_text(preview), 20, l.muted, 1);
    }
}

void Calculator::draw_bottom(Canvas& c) {
    const auto& l = look();
    play::backdrop(c, l);
    if (roll_open_) {
        draw_controls(c);
        draw_roll(c);
        return;
    }
    draw_controls(c);
    for (int r = 0; r < rows; r++) {
        for (int col = 0; col < columns(page_); col++) {
            draw_key(c, r, col);
        }
    }
    for (const auto& f : fingers_) {
        if (f.swiping && !f.tracing) {
            // The swipe's trail, with the delete glyph riding the finger.
            const int x0 = std::min(f.x0, f.x), x1 = std::max(f.x0, f.x), y = f.y0;
            c.rounded_rect(x0 - 28, y - 28, x1 - x0 + 56, 56, 28, l.accent, 70);
            play::disc(c, f.x, y, 28, l.accent);
            draw_glyph(c, Glyph::Back, f.x, y, 30, l.on_accent);
        }
    }
}

// The row over the keys: Tape, the page tabs (or the trace's keys), Graph.
void Calculator::draw_controls(Canvas& c) const {
    const auto& l = look();
    auto held = [&](int control) {
        return std::any_of(fingers_.begin(), fingers_.end(), [&](const Finger& f) { return f.control == control; });
    };
    auto button = [&](const Box& b, bool lit, bool down) {
        const Rgb fill = lit ? l.accent : l.panel;
        play::raised(c, l, b.x, b.y, b.w, b.h, 14, fill, down ? 1 : 0);
        return lit ? l.on_accent : play::Look::ink_on(fill);
    };
    { // the tape: a slip of paper with its lines
        const Box& b = tape_button;
        const Rgb ink = button(b, roll_open_, held(Tape));
        const double x = b.x + b.w / 2.0, y = b.y + b.h / 2.0;
        const double edge[][2] = {{-11, -14}, {11, -14}, {11, 13}, {5.5, 9}, {0, 13}, {-5.5, 9}, {-11, 13}, {-11, -14}};
        for (int i = 0; i + 1 < 8; i++) {
            kit::line(c, x + edge[i][0], y + edge[i][1], x + edge[i + 1][0], y + edge[i + 1][1], 2.2, ink);
        }
        kit::line(c, x - 5, y - 7, x + 5, y - 7, 2.2, ink);
        kit::line(c, x - 5, y, x + 5, y, 2.2, ink);
    }
    if (roll_open_) {
        kit::text(c, font(), 320, font().centred(24, 33), tr("Tape"), 24, l.ink, 0);
        return;
    }
    { // the graph: a curve over its axes, faded while there is nothing to draw
        const Box& b = graph_button;
        Rgb ink = button(b, trace_, held(Graph));
        if (m.graphed().empty()) {
            ink = play::mix(ink, l.panel, 150);
        }
        const double x = b.x + b.w / 2.0, y = b.y + b.h / 2.0;
        kit::line(c, x - 14, y - 13, x - 14, y + 13, 2.2, ink);
        kit::line(c, x - 14, y + 13, x + 15, y + 13, 2.2, ink);
        double px = 0, py = 0;
        for (int i = 0; i <= 12; i++) {
            const double k = i / 12.0, xx = x - 10 + 24 * k, yy = y - 8 * std::sin(k * 2 * M_PI);
            if (i) {
                kit::line(c, px, py, xx, yy, 2.4, ink);
            }
            px = xx, py = yy;
        }
    }
    if (trace_) {
        for (int i = 0; i < 4; i++) {
            const Box b = trace_button(i);
            const Rgb ink = button(b, false, held(Trace + i));
            const double x = b.x + b.w / 2.0, y = b.y + b.h / 2.0;
            if (i < 2) {
                const double d = i ? 5 : -5;
                kit::line(c, x - d, y - 9, x + d, y, 3, ink);
                kit::line(c, x + d, y, x - d, y + 9, 3, ink);
            } else { // a glass with - or + in it
                play::ring(c, int(x) - 3, int(y) - 3, 12, 2, 1, ink);
                kit::line(c, x + 5, y + 5, x + 13, y + 13, 3, ink);
                kit::line(c, x - 8, y - 3, x + 2, y - 3, 2.2, ink);
                if (i == 3) {
                    kit::line(c, x - 3, y - 8, x - 3, y + 2, 2.2, ink);
                }
            }
        }
        return;
    }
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
        kit::text(c, font(), t.x + half * i + half / 2, font().centred(20, t.y + t.h / 2),
                  font().fit(tr(names[i]), 20, half - 20), 20, ink, 0);
    }
    kit::key_badge(c, l, font(), t.x - 35, t.y + t.h / 2, "Y");
}

void Calculator::draw_roll(Canvas& c) const {
    const auto& l = look();
    const Box b = roll_box();
    const Rgb paper = l.dark ? play::mix(l.panel, l.background, 60) : play::mix(l.panel, Rgb{255, 253, 246}, 160);
    play::soft_round(c, b.x, b.y + 4, b.w, b.h, 10, l.shadow(), l.dark ? 80 : 26);
    roll_paper_.resize_like(c, b.w, b.h);
    roll_paper_.fill(paper);
    const int n = shown_lines();
    int y = -int(std::lround(roll_.offset()));
    for (int i = 0; i < n && y < b.h; i++) {
        const int h = roll_height(i);
        if (y + h > 0) {
            draw_line(roll_paper_, m.tape[size_t(n - 1 - i)], y, h, i == roll_press_ || (show_focus_ && i == roll_sel_),
                      paper);
        }
        y += h;
    }
    c.paste(roll_paper_, b.x, b.y);
    if (roll_.max > 0) {
        const double total = b.h + roll_.max, h = std::max(28.0, b.h * b.h / total);
        const double at = b.y + (b.h - h) * std::clamp(roll_.offset() / roll_.max, 0.0, 1.0);
        c.rounded_rect(b.x + b.w + 6, int(at), 4, int(h), 2, l.muted, 110);
    }
}

void Calculator::draw_key(Canvas& c, int r, int col) const {
    const auto& l = look();
    const Key k = key(r, col);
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
    if (k.code == second_code && second_) {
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
    const Rgb ink =
        k.style == Style::Equals || (k.code == second_code && second_) ? l.on_accent : play::Look::ink_on(fill);
    const int cx = b.x + b.w / 2, cy = b.y + b.h / 2 + int(std::lround(2 * p));
    const bool big = page_ == 0;
    std::string label = k.label;
    if (k.code == 'A') {
        label = m.entry.empty() && m.shown.empty() && !m.graph.empty() ? "AC" : m.entry.empty() ? "AC" : "C";
    }
    if (k.code == 'D') {
        label = m.degrees ? "DEG" : "RAD";
    }
    if (k.code == '.') {
        label = calc::shown_text(label);
    }
    if (k.glyph != Glyph::None && k.glyph != Glyph::Second) {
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
        // 2026-12-22 review fixes: numbers that cancel leave no noise, a cleared result is gone, +/- after an implied
        // times and on a square, M+ and = again, the new functions.
        {"0.1+0.2-0.3=", "0"},
        {"10-9.9-0.1=", "0"},
        {"R2)^2-2=", "0"},
        {"1.1*1.1-1.21=", "0"},
        {"9007199254740-9007199254739=", "1"},
        {"1000000000000005-1000000000000000=", "5"},
        {"0.000001-0.0000009=", "1e-7"},
        {"7+3=A*2=", "0"},
        {"7+3=A+5=", "5"},
        {"7+3=<+5=", "5"},
        {"7+3=*2=", "20"},
        {"2PN=", "-6.28318530718"},
        {"2PNN=", "6.28318530718"},
        {"2(3)N=", "-6"},
        {"3QN=", "-9"},
        {"3=QN=", "-9"},
        {"3=QNN=", "9"},
        {"3NQN=", "-9"},
        {"5-3QN=", "14"},
        {"3=N=", "-3"},
        {"7+3=5*2M=", "10"},
        {"0^-1=", "error"},
        {"LE)=", "1"},
        {"G1000)=", "3"},
        {"L0)=", "error"},
        {"s0.5)=", "30"},
        {"c0)=", "90"},
        {"t1)=", "45"},
        {"s2)=", "error"},
        {"4*t1)=", "3.14159265359", false},
        {"2E=", "5.43656365692"},
        {"E3=", "8.15484548538"},
        {"2EN=", "-5.43656365692"},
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
