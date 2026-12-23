// SPDX-License-Identifier: GPL-3.0-or-later
// rgds-appkit's on-screen keyboard and list motion (2026-11-30).
//
// The keyboard uses the launcher's own key layout (src/launcher/keyboard.hpp: the laptop-style block after the
// original PictoChat, the accents layer, Shift and Caps) and draws it the way src/launcher/keyboard_screen.hpp does,
// on the kit's Canvas. The list motion is src/launcher/kinetics.hpp's ScrollMotion, wired to the kit's Input.
#include "rgds/appkit.hpp"

#include "launcher/keyboard.hpp"

#include <algorithm>
#include <cmath>

namespace rgds::appkit {

namespace {

using Rows = std::vector<std::vector<rgds::KeyboardKey>>;

Rows rows_for(int layer, bool caps, bool accents, bool search, int top) {
    return rgds::keyboard_layout(layer, search ? rgds::KeyboardMode::Search : rgds::KeyboardMode::Edit, caps, accents,
                                 false, top);
}

bool inside(const SDL_Rect& b, int x, int y) {
    return x >= b.x && y >= b.y && x < b.x + b.w && y < b.y + b.h;
}

bool find_key(const Rows& rows, int x, int y, int& row, int& col) {
    for (size_t r = 0; r < rows.size(); r++) {
        for (size_t c = 0; c < rows[r].size(); c++) {
            if (inside(rows[r][c].bounds, x, y)) {
                row = int(r), col = int(c);
                return true;
            }
        }
    }
    return false;
}

// UTF-8: the start of the character before / after byte `at`.
int previous_char(const std::string& s, int at) {
    if (at <= 0) {
        return 0;
    }
    at--;
    while (at > 0 && (static_cast<unsigned char>(s[size_t(at)]) & 0xc0) == 0x80) {
        at--;
    }
    return at;
}

int next_char(const std::string& s, int at) {
    if (at >= int(s.size())) {
        return int(s.size());
    }
    at++;
    while (at < int(s.size()) && (static_cast<unsigned char>(s[size_t(at)]) & 0xc0) == 0x80) {
        at++;
    }
    return at;
}

} // namespace

// ---------------------------------------------------------------------------------------------------------------
// Keyboard.

void Keyboard::set_text(const std::string& value) {
    text = value;
    cursor = int(text.size());
}

void Keyboard::insert(const std::string& s) {
    cursor = std::clamp(cursor, 0, int(text.size()));
    if (max_bytes > 0 && int(text.size() + s.size()) > max_bytes) {
        return;
    }
    text.insert(size_t(cursor), s);
    cursor += int(s.size());
}

void Keyboard::backspace() {
    cursor = std::clamp(cursor, 0, int(text.size()));
    const int from = previous_char(text, cursor);
    text.erase(size_t(from), size_t(cursor - from));
    cursor = from;
}

void Keyboard::erase_forward() {
    cursor = std::clamp(cursor, 0, int(text.size()));
    const int to = next_char(text, cursor);
    text.erase(size_t(cursor), size_t(to - cursor));
}

void Keyboard::move_cursor(int characters) {
    cursor = std::clamp(cursor, 0, int(text.size()));
    for (; characters < 0; characters++) {
        cursor = previous_char(text, cursor);
    }
    for (; characters > 0; characters--) {
        cursor = next_char(text, cursor);
    }
}

Box Keyboard::bounds() const {
    const Rows rows = rows_for(layer_, caps_, accents_, search, top);
    int x0 = layout_w, y0 = layout_h, x1 = 0, y1 = 0;
    for (const auto& row : rows) {
        for (const auto& k : row) {
            x0 = std::min(x0, k.bounds.x), y0 = std::min(y0, k.bounds.y);
            x1 = std::max(x1, k.bounds.x + k.bounds.w), y1 = std::max(y1, k.bounds.y + k.bounds.h);
        }
    }
    return {x0 - 6, y0 - 6, x1 - x0 + 12, y1 - y0 + 12};
}

bool Keyboard::hit(int x, int y) const {
    int r = 0, c = 0;
    return find_key(rows_for(layer_, caps_, accents_, search, top), x, y, r, c);
}

int Keyboard::apply(int row, int col) {
    const Rows rows = rows_for(layer_, caps_, accents_, search, top);
    if (row < 0 || row >= int(rows.size()) || col < 0 || col >= int(rows[size_t(row)].size())) {
        return None;
    }
    const auto& key = rows[size_t(row)][size_t(col)];
    using A = rgds::KeyAction;
    switch (key.action) {
    case A::Character:
        insert(key.label);
        layer_ = 0; // Shift is for one character
        return Typed;
    case A::Shift:
        layer_ = layer_ == 0 ? 1 : 0;
        return Moved;
    case A::Caps:
        caps_ = !caps_;
        return Moved;
    case A::Accents: {
        accents_ = !accents_;
        const Rows next = rows_for(layer_, caps_, accents_, search, top);
        row_ = std::clamp(row_, 0, int(next.size()) - 1);
        col_ = std::clamp(col_, 0, int(next[size_t(row_)].size()) - 1);
        return Moved;
    }
    case A::Backspace:
        backspace();
        return Typed;
    case A::Delete:
        erase_forward();
        return Typed;
    case A::Cancel:
        return Cancelled;
    case A::Left:
        move_cursor(-1);
        return Moved;
    case A::Right:
        move_cursor(1);
        return Moved;
    case A::Space:
        insert(" ");
        return Typed;
    case A::Newline:
        insert("\n");
        return Typed;
    case A::Submit:
        if (multiline && key.label == "Enter") {
            insert("\n");
            return Typed;
        }
        return Done;
    default:
        return None;
    }
}

bool Keyboard::repeats(int row, int col) const {
    const Rows rows = rows_for(layer_, caps_, accents_, search, top);
    if (row < 0 || row >= int(rows.size()) || col < 0 || col >= int(rows[size_t(row)].size())) {
        return false;
    }
    using A = rgds::KeyAction;
    const A a = rows[size_t(row)][size_t(col)].action;
    return a == A::Backspace || a == A::Delete || a == A::Left || a == A::Right;
}

// One finger sample on the keys: 0 down, 1 moved, 2 lifted.
int Keyboard::touch_key(int phase, int64_t finger, int x, int y, uint32_t ms) {
    int result = None;
    auto type = [&] {
        const int r = down_row_, c = down_col_;
        const Rows rows = rows_for(layer_, caps_, accents_, search, top);
        down_row_ = down_col_ = -1;
        touch_down_ = false;
        result = std::max(result, int(Moved));
        if (r < int(rows.size()) && c < int(rows[size_t(r)].size()) &&
            inside(rows[size_t(r)][size_t(c)].bounds, touch_x_, touch_y_)) {
            row_ = r, col_ = c;
            if (!repeated_) {
                result = std::max(result, apply(r, c));
            }
        }
    };
    if (phase == 0) {
        int r = 0, c = 0;
        if (!find_key(rows_for(layer_, caps_, accents_, search, top), x, y, r, c)) {
            return None; // not on a key: the app's, and the key held stays held
        }
        if (down_row_ >= 0) {
            type(); // can change the layer (a one-shot Shift), so the new key is looked up again
            if (!find_key(rows_for(layer_, caps_, accents_, search, top), x, y, r, c)) {
                return result;
            }
        }
        down_row_ = r, down_col_ = c, down_finger_ = finger;
        touch_x_ = x, touch_y_ = y;
        touch_down_ = true, repeated_ = false, show_focus_ = false;
        repeat_at_ = ms + 420;
        return std::max(result, int(Moved));
    }
    if (down_row_ < 0 || finger != down_finger_) {
        return None;
    }
    touch_x_ = x, touch_y_ = y;
    if (phase == 2) {
        type();
        return result;
    }
    return Moved; // the sink follows the finger
}

int Keyboard::update(const Input& in) {
    int result = None;
    auto note = [&](int r) {
        result = std::max(result, r);
    };

    // A desktop keyboard types straight in.
    for (size_t i = 0; i < in.typed.size(); i++) {
        const char c = in.typed[i];
        if (c == '\b') {
            backspace(), note(Typed);
        } else if (c == '\x7f') {
            erase_forward(), note(Typed);
        } else if (c == '\n' || c == '\r') {
            if (multiline) {
                insert("\n"), note(Typed);
            } else {
                note(Done);
            }
        } else if (static_cast<unsigned char>(c) >= 0x20) {
            size_t n = 1;
            while (i + n < in.typed.size() && (static_cast<unsigned char>(in.typed[i + n]) & 0xc0) == 0x80) {
                n++;
            }
            insert(in.typed.substr(i, n));
            i += n - 1;
            note(Typed);
        }
    }

    // Touch: a key sinks while the finger is on it and types when it lifts there, or when the next finger lands (two
    // thumbs overlap; only the first finger used to count, and the second one's letter was lost). A Mac's mouse has
    // no samples: `touch` stands in.
    if (!in.touches.empty()) {
        for (const auto& p : in.touches) {
            note(touch_key(p.phase, p.finger, int(p.x), int(p.y), in.ms));
        }
    } else {
        const auto& t = in.touch;
        if (t.began) {
            note(touch_key(0, -1, t.start_x, t.start_y, in.ms));
        }
        if (t.down && down_finger_ == -1) {
            note(touch_key(1, -1, t.x, t.y, in.ms));
        }
        if (t.ended) {
            note(touch_key(2, -1, t.x, t.y, in.ms));
        }
    }
    // Backspace, Delete and the arrows repeat under a finger that stays.
    if (down_row_ >= 0 && repeats(down_row_, down_col_) && int32_t(in.ms - repeat_at_) >= 0) {
        const Rows held = rows_for(layer_, caps_, accents_, search, top);
        repeat_at_ = in.ms + 70;
        if (inside(held[size_t(down_row_)][size_t(down_col_)].bounds, touch_x_, touch_y_)) {
            repeated_ = true;
            note(apply(down_row_, down_col_));
        }
    }
    const Rows rows = rows_for(layer_, caps_, accents_, search, top);

    // The pad.
    if (in.pressed(Button::Up) || in.pressed(Button::Down)) {
        row_ = std::clamp(row_, 0, int(rows.size()) - 1);
        col_ = std::clamp(col_, 0, int(rows[size_t(row_)].size()) - 1);
        const auto& b = rows[size_t(row_)][size_t(col_)].bounds;
        row_ = std::clamp(row_ + (in.pressed(Button::Up) ? -1 : 1), 0, int(rows.size()) - 1);
        col_ = rgds::keyboard_nearest(rows[size_t(row_)], b.x + b.w / 2);
        show_focus_ = true;
        note(Moved);
    }
    if (in.pressed(Button::Left) || in.pressed(Button::Right)) {
        row_ = std::clamp(row_, 0, int(rows.size()) - 1);
        col_ = std::clamp(col_ + (in.pressed(Button::Left) ? -1 : 1), 0, int(rows[size_t(row_)].size()) - 1);
        show_focus_ = true;
        note(Moved);
    }
    if (in.pressed(Button::A)) {
        show_focus_ = true;
        note(Moved);
        note(apply(row_, col_));
    }
    if (in.pressed(Button::X)) {
        backspace(), note(Typed);
        erase_at_ = in.ms + 420;
    } else if (in.held(Button::X) && int32_t(in.ms - erase_at_) >= 0) {
        backspace(), note(Typed);
        erase_at_ = in.ms + 70;
    }
    if (in.pressed(Button::Y)) {
        layer_ = layer_ == 0 ? 1 : 0, note(Moved);
    }
    if (in.pressed(Button::L)) {
        move_cursor(-1), note(Moved);
    }
    if (in.pressed(Button::R)) {
        move_cursor(1), note(Moved);
    }
    if (in.pressed(Button::Start)) {
        note(Done);
    }
    if (in.pressed(Button::B)) {
        note(Cancelled);
    }
    return result;
}

void Keyboard::draw(Canvas& out, const Look& look, const Font& font) const {
    const Rows rows = rows_for(layer_, caps_, accents_, search, top);
    const Box b = bounds();
    out.rounded_rect(b.x, b.y, b.w, b.h, 10, look.slot);
    for (size_t r = 0; r < rows.size(); r++) {
        for (size_t c = 0; c < rows[r].size(); c++) {
            const auto& key = rows[r][c];
            const SDL_Rect& k = key.bounds;
            using A = rgds::KeyAction;
            const bool chosen = show_focus_ && row_ == int(r) && col_ == int(c), submit = key.action == A::Submit;
            const bool lit = (key.action == A::Shift && layer_ == 1) || (key.action == A::Caps && caps_) ||
                             (key.action == A::Accents && accents_);
            const bool down =
                touch_down_ && down_row_ == int(r) && down_col_ == int(c) && inside(k, touch_x_, touch_y_);
            const bool filled = chosen || submit || lit;
            const int sink = down ? 2 : 0, x = k.x, y = k.y + sink;
            out.rounded_rect(k.x, k.y + 2, k.w, k.h, 7, look.line);
            out.rounded_rect(x, y, k.w, k.h, 7,
                             filled                               ? look.accent
                             : down || key.action != A::Character ? look.focus
                                                                  : look.panel);
            const Rgb ink = filled ? look.on_accent : look.ink;
            const double cx = x + k.w / 2.0, cy = y + k.h / 2.0;
            if (key.action == A::Shift) {
                const double pts[][2] = {{0, -10}, {-11, 1}, {-5, 1}, {-5, 11}, {5, 11}, {5, 1}, {11, 1}, {0, -10}};
                for (int i = 0; i + 1 < 8; i++) {
                    line(out, cx + pts[i][0], cy + pts[i][1], cx + pts[i + 1][0], cy + pts[i + 1][1], 1.5, ink);
                }
            } else if (key.action == A::Backspace) {
                const double pts[][2] = {{-18, 0}, {-8, -11}, {17, -11}, {17, 11}, {-8, 11}, {-18, 0}};
                for (int i = 0; i + 1 < 6; i++) {
                    line(out, cx + pts[i][0], cy + pts[i][1], cx + pts[i + 1][0], cy + pts[i + 1][1], 1.5, ink);
                }
                line(out, cx - 3, cy - 5, cx + 7, cy + 5, 1.5, ink);
                line(out, cx - 3, cy + 5, cx + 7, cy - 5, 1.5, ink);
            } else if (key.action == A::Left || key.action == A::Right) {
                const int s = key.action == A::Left ? -1 : 1;
                line(out, cx - 8 * s, cy, cx + 8 * s, cy, 1.5, ink);
                line(out, cx + 8 * s, cy, cx + 2 * s, cy - 6, 1.5, ink);
                line(out, cx + 8 * s, cy, cx + 2 * s, cy + 6, 1.5, ink);
            } else {
                const bool character = key.action == A::Character;
                const int size = character ? 20 : 16;
                // Key names are translated as the launcher's are; characters and these short legends are not.
                const bool legend = character || key.action == A::Caps || key.action == A::Cancel ||
                                    key.action == A::Delete || key.action == A::Accents || key.label == "Enter";
                const std::string label = legend ? key.label : tr(key.label);
                const int w = font.measure(label, size);
                const int base = font.centred(size, int(cy)) + (key.alternate.empty() ? 0 : 5);
                font.draw(out, int(cx) - w / 2, base, font.fit(label, size, k.w - 4), size, ink);
                if (!key.alternate.empty()) {
                    font.draw(out, x + 4, y + 15, key.alternate, 16, filled ? look.on_accent : look.muted, 170);
                }
            }
        }
    }
}

void Keyboard::draw_field(Canvas& out, const Look& look, const Font& font, const Box& box,
                          const std::string& placeholder) const {
    out.rounded_rect(box.x, box.y, box.w, box.h, 12, look.accent);
    out.rounded_rect(box.x + 2, box.y + 2, box.w - 4, box.h - 4, 10, look.panel);
    const int size = 24, pad = 18, room = box.w - pad * 2, cy = box.y + box.h / 2;
    // The line the cursor is on.
    const int at = std::clamp(cursor, 0, int(text.size()));
    const size_t start = at > 0 ? text.rfind('\n', size_t(at - 1)) : std::string::npos;
    const size_t from = start == std::string::npos ? 0 : start + 1;
    size_t end = text.find('\n', from);
    if (end == std::string::npos) {
        end = text.size();
    }
    std::string value = text.substr(from, end - from);
    int caret = at - int(from);
    if (text.empty()) {
        if (!placeholder.empty()) {
            font.draw(out, box.x + pad, font.centred(size, cy), font.fit(placeholder, size, room), size, look.muted);
        }
        out.fill_rect(box.x + pad, cy - 14, 2, 28, look.accent);
        return;
    }
    // Scrolled so the cursor shows: whole characters off the front until it fits.
    while (caret > 0 && font.measure(value.substr(0, size_t(caret)), size) > room - 4) {
        const int n = next_char(value, 0);
        value.erase(0, size_t(n));
        caret -= n;
    }
    std::string shown = value;
    while (!shown.empty() && font.measure(shown, size) > room) {
        shown.erase(size_t(previous_char(shown, int(shown.size()))));
    }
    font.draw(out, box.x + pad, font.centred(size, cy), shown, size, look.ink);
    out.fill_rect(box.x + pad + font.measure(value.substr(0, size_t(caret)), size) + 1, cy - 14, 2, 28, look.accent);
}

// ---------------------------------------------------------------------------------------------------------------
// Scroller.

bool Scroller::touch(const Input& in, uint32_t now) {
    const auto& t = in.touch;
    if (t.began) {
        motion_.begin(now, scroll);
        start_scroll_ = scroll;
        tracking_ = true;
        dragging_ = false;
    }
    if (!tracking_) {
        return false;
    }
    if (t.moved && (t.down || t.ended)) {
        dragging_ = true;
        scroll = motion_.drag(now, start_scroll_ - double(t.y - t.start_y), min, max);
    }
    if (t.ended || !t.down) {
        const bool was = dragging_;
        if (was) {
            motion_.release(now, min, max);
        } else {
            motion_.stop();
        }
        tracking_ = dragging_ = false;
        return was;
    }
    return dragging_;
}

void Scroller::to(int target, uint32_t now, bool animations) {
    target = std::clamp(target, min, std::max(min, max));
    motion_.glide(now, scroll, target, animations);
    scroll = target;
}

bool Scroller::step(uint32_t now) {
    if (max < min) {
        max = min;
    }
    if (!dragging_) {
        scroll = std::clamp(scroll, min, max);
    }
    if (!motion_.active()) {
        return false;
    }
    motion_.step(now, scroll, min, max);
    return true;
}

double Scroller::offset() const {
    return scroll + motion_.stretch(scroll);
}

bool Scroller::moving() const {
    return dragging_ || motion_.active();
}

void Scroller::stop() {
    motion_.stop();
    dragging_ = tracking_ = false;
}

} // namespace rgds::appkit
