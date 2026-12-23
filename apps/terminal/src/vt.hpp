// SPDX-License-Identifier: GPL-3.0-or-later
// The terminal's screen: an xterm-compatible VT parser over a grid of cells, with scrollback and the alternate screen.
// No drawing and no I/O here: feed() takes what the program wrote, take_reply() gives what the terminal answers
// (cursor reports, device attributes), and key() turns a key into the bytes a program expects. TERM=xterm-256color.
#pragma once
#include <algorithm>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

namespace term {

// A colour: Default (the theme's ink or paper), one of the 256 palette entries, or 24-bit.
struct Colour {
    enum Kind : uint8_t {
        Default,
        Palette,
        Direct
    } kind = Default;

    uint8_t r = 0, g = 0, b = 0; // Palette: r is the index

    static Colour index(int i) { return {Palette, uint8_t(i), 0, 0}; }

    static Colour rgb(int r, int g, int b) { return {Direct, uint8_t(r), uint8_t(g), uint8_t(b)}; }

    bool operator==(const Colour& o) const { return kind == o.kind && r == o.r && g == o.g && b == o.b; }

    bool operator!=(const Colour& o) const { return !(*this == o); }
};

enum Attr : uint16_t {
    Bold = 1,
    Dim = 2,
    Italic = 4,
    Underline = 8,
    Blink = 16,
    Inverse = 32,
    Hidden = 64,
    Strike = 128
};

struct Style {
    Colour fg, bg;
    uint16_t attr = 0;

    bool operator==(const Style& o) const { return fg == o.fg && bg == o.bg && attr == o.attr; }
};

struct Cell {
    uint32_t cp = ' ';
    Style style;
    uint8_t width = 1; // 2: a wide character's first cell; 0: the cell after it
};

// A row of cells; `wrapped` when its text runs on in the next row (a long line, not a new one).
struct Line : std::vector<Cell> {
    using std::vector<Cell>::vector;
    bool wrapped = false;
};

// Columns a code point takes: 0 combining, 2 East Asian wide and emoji, else 1.
inline int char_width(uint32_t cp) {
    if (cp < 0x300) {
        return 1;
    }
    if ((cp >= 0x300 && cp <= 0x36F) || (cp >= 0x483 && cp <= 0x489) || (cp >= 0x591 && cp <= 0x5BD) ||
        (cp >= 0x200B && cp <= 0x200F) || (cp >= 0x20D0 && cp <= 0x20FF) || (cp >= 0xFE00 && cp <= 0xFE0F) ||
        (cp >= 0xFE20 && cp <= 0xFE2F) || (cp >= 0x1AB0 && cp <= 0x1AFF) || (cp >= 0x1DC0 && cp <= 0x1DFF) ||
        (cp >= 0xE0100 && cp <= 0xE01EF) || cp == 0x200D) {
        return 0;
    }
    if ((cp >= 0x1100 && cp <= 0x115F) || (cp >= 0x231A && cp <= 0x231B) || (cp >= 0x2329 && cp <= 0x232A) ||
        (cp >= 0x23E9 && cp <= 0x23EC) || cp == 0x23F0 || cp == 0x23F3 || (cp >= 0x25FD && cp <= 0x25FE) ||
        (cp >= 0x2614 && cp <= 0x2615) || (cp >= 0x2648 && cp <= 0x2653) || cp == 0x267F || cp == 0x2693 ||
        cp == 0x26A1 || (cp >= 0x26AA && cp <= 0x26AB) || (cp >= 0x26BD && cp <= 0x26BE) ||
        (cp >= 0x26C4 && cp <= 0x26C5) || cp == 0x26CE || cp == 0x26D4 || cp == 0x26EA ||
        (cp >= 0x26F2 && cp <= 0x26F3) || cp == 0x26F5 || cp == 0x26FA || cp == 0x26FD || cp == 0x2705 ||
        (cp >= 0x270A && cp <= 0x270B) || cp == 0x2728 || cp == 0x274C || cp == 0x274E ||
        (cp >= 0x2753 && cp <= 0x2755) || cp == 0x2757 || (cp >= 0x2795 && cp <= 0x2797) || cp == 0x27B0 ||
        cp == 0x27BF || (cp >= 0x2B1B && cp <= 0x2B1C) || cp == 0x2B50 || cp == 0x2B55 ||
        (cp >= 0x2E80 && cp <= 0x303E) || (cp >= 0x3041 && cp <= 0x33FF) || (cp >= 0x3400 && cp <= 0x4DBF) ||
        (cp >= 0x4E00 && cp <= 0x9FFF) || (cp >= 0xA000 && cp <= 0xA4CF) || (cp >= 0xA960 && cp <= 0xA97F) ||
        (cp >= 0xAC00 && cp <= 0xD7A3) || (cp >= 0xF900 && cp <= 0xFAFF) || (cp >= 0xFE10 && cp <= 0xFE19) ||
        (cp >= 0xFE30 && cp <= 0xFE6F) || (cp >= 0xFF00 && cp <= 0xFF60) || (cp >= 0xFFE0 && cp <= 0xFFE6) ||
        (cp >= 0x1F004 && cp <= 0x1F004) || cp == 0x1F0CF || cp == 0x1F18E || (cp >= 0x1F191 && cp <= 0x1F19A) ||
        (cp >= 0x1F200 && cp <= 0x1F251) || (cp >= 0x1F300 && cp <= 0x1F64F) || (cp >= 0x1F680 && cp <= 0x1F6FF) ||
        (cp >= 0x1F7E0 && cp <= 0x1F7EB) || (cp >= 0x1F900 && cp <= 0x1F9FF) || (cp >= 0x1FA70 && cp <= 0x1FAFF) ||
        (cp >= 0x20000 && cp <= 0x3FFFD)) {
        return 2;
    }
    return 1;
}

inline void append_utf8(std::string& out, uint32_t cp) {
    if (cp < 0x80) {
        out += char(cp);
    } else if (cp < 0x800) {
        out += char(0xC0 | (cp >> 6));
        out += char(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += char(0xE0 | (cp >> 12));
        out += char(0x80 | ((cp >> 6) & 0x3F));
        out += char(0x80 | (cp & 0x3F));
    } else {
        out += char(0xF0 | (cp >> 18));
        out += char(0x80 | ((cp >> 12) & 0x3F));
        out += char(0x80 | ((cp >> 6) & 0x3F));
        out += char(0x80 | (cp & 0x3F));
    }
}

// Keys a program can be sent besides text.
enum class Key {
    Up,
    Down,
    Right,
    Left,
    Home,
    End,
    PageUp,
    PageDown,
    Insert,
    Delete,
    Enter,
    Backspace,
    Tab,
    Escape,
    F1,
    F2,
    F3,
    F4,
    F5,
    F6,
    F7,
    F8,
    F9,
    F10,
    F11,
    F12
};

enum Mod : int {
    ModShift = 1,
    ModAlt = 2,
    ModCtrl = 4
};

class Screen {
public:
    static constexpr size_t scrollback_max = 3000;

    Screen(int cols = 80, int rows = 24) { reset(cols, rows); }

    int cols() const { return cols_; }

    int rows() const { return rows_; }

    // ---- the picture ---------------------------------------------------------------------------------------------
    const Line& line(int y) const { return grid()[size_t(y)]; }

    // Lines that scrolled off the top of the main screen, oldest first.
    const std::deque<Line>& history() const { return history_; }

    int cursor_x() const { return std::min(cx_, cols_ - 1); }

    int cursor_y() const { return cy_; }

    bool cursor_visible() const { return cursor_visible_; }

    bool alternate() const { return alt_; }

    const std::string& title() const { return title_; }

    // Something changed since the last call.
    bool take_dirty() {
        bool d = dirty_;
        dirty_ = false;
        return d;
    }

    // A bell rang since the last call.
    bool take_bell() {
        bool b = bell_;
        bell_ = false;
        return b;
    }

    // What the terminal answers the program (DSR, DA), to write to it.
    std::string take_reply() {
        std::string r;
        r.swap(reply_);
        return r;
    }

    // Lines added to the history since the last call (a scrolled-back view keeps its place with it).
    int take_scrolled() {
        int n = scrolled_;
        scrolled_ = 0;
        return n;
    }

    bool bracketed_paste() const { return bracketed_paste_; }

    // ---- feeding -------------------------------------------------------------------------------------------------
    void feed(const char* data, size_t n) {
        for (size_t i = 0; i < n; i++) {
            byte(uint8_t(data[i]));
        }
        dirty_ = true;
    }

    void feed(const std::string& s) { feed(s.data(), s.size()); }

    // The bytes for a key with modifiers (Mod bits), as xterm sends them in the current modes.
    std::string key(Key k, int mods = 0) const {
        const int m =
            mods ? 1 + ((mods & ModShift) ? 1 : 0) + ((mods & ModAlt) ? 2 : 0) + ((mods & ModCtrl) ? 4 : 0) : 0;
        auto csi_letter = [&](char c) {
            if (m) {
                return std::string("\x1b[1;") + std::to_string(m) + c;
            }
            return std::string(app_cursor_ ? "\x1bO" : "\x1b[") + c;
        };
        auto tilde = [&](int n) {
            return std::string("\x1b[") + std::to_string(n) + (m ? ";" + std::to_string(m) : "") + "~";
        };
        auto ss3 = [&](char c) {
            if (m) {
                return std::string("\x1b[1;") + std::to_string(m) + c;
            }
            return std::string("\x1bO") + c;
        };
        const std::string alt = (mods & ModAlt) ? "\x1b" : "";
        switch (k) {
        case Key::Up:
            return csi_letter('A');
        case Key::Down:
            return csi_letter('B');
        case Key::Right:
            return csi_letter('C');
        case Key::Left:
            return csi_letter('D');
        case Key::Home:
            return csi_letter('H');
        case Key::End:
            return csi_letter('F');
        case Key::PageUp:
            return tilde(5);
        case Key::PageDown:
            return tilde(6);
        case Key::Insert:
            return tilde(2);
        case Key::Delete:
            return tilde(3);
        case Key::Enter:
            return alt + (newline_mode_ ? "\r\n" : "\r");
        case Key::Backspace:
            return alt + ((mods & ModCtrl) ? "\x08" : "\x7f");
        case Key::Tab:
            return (mods & ModShift) ? std::string("\x1b[Z") : alt + "\t";
        case Key::Escape:
            return alt + "\x1b";
        case Key::F1:
            return ss3('P');
        case Key::F2:
            return ss3('Q');
        case Key::F3:
            return ss3('R');
        case Key::F4:
            return ss3('S');
        case Key::F5:
            return tilde(15);
        case Key::F6:
            return tilde(17);
        case Key::F7:
            return tilde(18);
        case Key::F8:
            return tilde(19);
        case Key::F9:
            return tilde(20);
        case Key::F10:
            return tilde(21);
        case Key::F11:
            return tilde(23);
        case Key::F12:
            return tilde(24);
        }
        return {};
    }

    // Text typed with modifiers: Ctrl makes control characters (Ctrl+C is 0x03), Alt prefixes Escape.
    static std::string text(uint32_t cp, int mods = 0) {
        std::string out;
        if (mods & ModAlt) {
            out += '\x1b';
        }
        if (mods & ModCtrl) {
            uint32_t c = cp;
            if (c >= 'a' && c <= 'z') {
                c -= 32;
            }
            if (c >= '@' && c <= '_') {
                out += char(c - '@');
                return out;
            }
            if (c == ' ' || c == '2') {
                out += '\0';
                return out;
            }
            if (c == '?' || c == '8') {
                out += '\x7f';
                return out;
            }
            if (c >= '3' && c <= '7') {
                out += char(0x1b + (c - '3')); // Ctrl+3 Esc ... Ctrl+7 0x1f, as xterm
                return out;
            }
            if (c == '/') {
                out += '\x1f';
                return out;
            }
        }
        append_utf8(out, cp);
        return out;
    }

    // Wraps pasted text in the bracketed-paste markers when the program asked for them.
    std::string paste(const std::string& s) const {
        std::string body;
        for (char c : s) {
            body += c == '\n' ? '\r' : c;
        }
        return bracketed_paste_ ? "\x1b[200~" + body + "\x1b[201~" : body;
    }

    // ---- size ----------------------------------------------------------------------------------------------------
    void resize(int cols, int rows) {
        cols = std::max(2, cols);
        rows = std::max(2, rows);
        if (cols == cols_ && rows == rows_) {
            return;
        }
        // The main screen's lines, the history's with them, wrap anew at the new width; the alternate one is cut or
        // padded (its program redraws on SIGWINCH).
        if (alt_) {
            Saved& at = main_saved_;
            reflow(cols, rows, at.x, at.y, at.wrap_pending);
            for (auto& l : alt_grid_) {
                l.resize(size_t(cols), blank());
                l.wrapped = false;
                if (l.back().width == 2) { // its second half was cut off
                    l.back() = blank();
                }
            }
            alt_grid_.resize(size_t(rows), Line(size_t(cols), blank()));
            cx_ = std::clamp(cx_, 0, cols - 1);
            cy_ = std::clamp(cy_, 0, rows - 1);
            wrap_pending_ = false;
        } else {
            reflow(cols, rows, cx_, cy_, wrap_pending_);
            alt_grid_.assign(size_t(rows), Line(size_t(cols), blank()));
        }
        cols_ = cols;
        rows_ = rows;
        top_ = 0;
        bottom_ = rows_ - 1;
        tabs_.assign(size_t(cols_), false);
        for (int x = 8; x < cols_; x += 8) {
            tabs_[size_t(x)] = true;
        }
        dirty_ = true;
    }

    void reset(int cols, int rows) {
        cols_ = std::max(2, cols);
        rows_ = std::max(2, rows);
        style_ = Style{};
        main_grid_.assign(size_t(rows_), Line(size_t(cols_), Cell{}));
        alt_grid_ = main_grid_;
        history_.clear();
        alt_ = false;
        soft_reset();
        cx_ = cy_ = 0;
        title_.clear();
        dirty_ = true;
    }

private:
    struct Saved {
        int x = 0, y = 0;
        Style style;
        bool origin = false, wrap_pending = false;
        int g0 = 0, g1 = 0, shift = 0;
    };

    enum State {
        Ground,
        Esc,
        EscInter,
        Csi,
        Osc,
        OscEsc,
        StringSkip,
        StringSkipEsc
    };

    std::vector<Line>& grid() { return alt_ ? alt_grid_ : main_grid_; }

    const std::vector<Line>& grid() const { return alt_ ? alt_grid_ : main_grid_; }

    Cell blank() const {
        Cell c;
        c.style.bg = style_.bg; // erased cells take the current background (xterm's bce)
        return c;
    }

    void soft_reset() {
        style_ = Style{};
        top_ = 0;
        bottom_ = rows_ - 1;
        origin_ = false;
        autowrap_ = true;
        insert_ = false;
        app_cursor_ = false;
        app_keypad_ = false;
        newline_mode_ = false;
        cursor_visible_ = true;
        bracketed_paste_ = false;
        wrap_pending_ = false;
        g_[0] = g_[1] = 0;
        shift_ = 0;
        tabs_.assign(size_t(cols_), false);
        for (int x = 8; x < cols_; x += 8) {
            tabs_[size_t(x)] = true;
        }
        saved_ = Saved{};
        main_saved_ = Saved{};
        state_ = Ground;
        utf_left_ = 0;
    }

    static bool empty_cell(const Cell& c) {
        return c.cp == ' ' && c.width == 1 && c.style.attr == 0 && c.style.bg.kind == Colour::Default;
    }

    // The history and the main grid as rows of `cols`, the last `rows` of them on the screen and the rest in the
    // history. The cursor (x, y in the grid, `pending` when it waits past the last column) keeps its character.
    void reflow(int cols, int rows, int& x, int& y, bool& pending) {
        x = std::clamp(x, 0, cols_ - 1);
        y = std::clamp(y, 0, int(main_grid_.size()) - 1);
        // Empty rows under the cursor are the screen's, not text.
        int used = int(main_grid_.size());
        while (used > y + 1 &&
               std::all_of(main_grid_[size_t(used - 1)].begin(), main_grid_[size_t(used - 1)].end(), empty_cell)) {
            used--;
        }
        const size_t before = history_.size(), total = before + size_t(used), cursor_row = before + size_t(y);
        std::deque<Line> out;
        size_t new_row = 0;
        int new_x = 0;
        bool new_pending = false;
        for (size_t i = 0; i < total;) {
            // One whole line: rows that run on, joined.
            Line text;
            bool has_cursor = false;
            size_t cursor = 0;
            for (bool more = true; more && i < total; i++) {
                const Line& l = i < before ? history_[i] : main_grid_[i - before];
                more = l.wrapped && i + 1 < total;
                size_t n = l.size();
                if (more) {
                    const Line& next = i + 1 < before ? history_[i + 1] : main_grid_[i + 1 - before];
                    if (n && !next.empty() && next[0].width == 2 && empty_cell(l[n - 1])) {
                        n--; // left empty as a wide character did not fit there
                    }
                } else {
                    while (n && empty_cell(l[n - 1])) {
                        n--;
                    }
                }
                if (i == cursor_row) {
                    has_cursor = true;
                    cursor = text.size() + size_t(x) + (pending ? 1 : 0);
                }
                text.insert(text.end(), l.begin(), l.begin() + long(n));
            }
            if (has_cursor && text.size() < cursor) {
                text.resize(cursor);
            }
            // Cut at the new width, a wide character whole.
            size_t at = 0;
            do {
                size_t end = std::min(text.size(), at + size_t(cols));
                if (end < text.size() && text[end].width == 0) {
                    end--;
                }
                Line row(text.begin() + long(at), text.begin() + long(end));
                row.resize(size_t(cols), Cell{});
                row.wrapped = end < text.size();
                if (has_cursor && cursor >= at && (cursor < end || end == text.size())) {
                    new_row = out.size();
                    new_x = int(cursor - at);
                    new_pending = new_x >= cols;
                    new_x = std::min(new_x, cols - 1);
                }
                out.push_back(std::move(row));
                at = end;
            } while (at < text.size());
        }
        // The cursor stays on the screen, with as much above it as there is.
        size_t first = out.size() > size_t(rows) ? out.size() - size_t(rows) : 0;
        first = std::min(first, new_row);
        main_grid_.assign(size_t(rows), Line(size_t(cols), Cell{}));
        for (size_t r = 0; r < size_t(rows) && first + r < out.size(); r++) {
            main_grid_[r] = std::move(out[first + r]);
        }
        out.resize(first);
        while (out.size() > scrollback_max) {
            out.pop_front();
        }
        history_ = std::move(out);
        x = new_x, y = int(new_row - first), pending = new_pending;
    }

    void push_history(const Line& l) {
        history_.push_back(l);
        if (history_.size() > scrollback_max) {
            history_.pop_front();
        }
        scrolled_++;
    }

    // ---- bytes ---------------------------------------------------------------------------------------------------
    void byte(uint8_t b) {
        // Strings (OSC, DCS...) take bytes as they are, UTF-8 included.
        if (state_ == Osc || state_ == OscEsc || state_ == StringSkip || state_ == StringSkipEsc) {
            string_byte(b);
            return;
        }
        if (utf_left_ > 0) {
            if ((b & 0xC0) == 0x80) {
                utf_cp_ = (utf_cp_ << 6) | (b & 0x3F);
                if (--utf_left_ == 0) {
                    if (utf_cp_ < utf_min_ || utf_cp_ > 0x10FFFF || (utf_cp_ >= 0xD800 && utf_cp_ <= 0xDFFF)) {
                        utf_cp_ = 0xFFFD;
                    }
                    codepoint(utf_cp_);
                }
                return;
            }
            utf_left_ = 0;
            codepoint(0xFFFD); // a broken sequence; this byte starts afresh
        }
        if (b >= 0xC2 && b <= 0xF4 && state_ == Ground) {
            if (b < 0xE0) {
                utf_left_ = 1, utf_cp_ = b & 0x1F, utf_min_ = 0x80;
            } else if (b < 0xF0) {
                utf_left_ = 2, utf_cp_ = b & 0x0F, utf_min_ = 0x800;
            } else {
                utf_left_ = 3, utf_cp_ = b & 0x07, utf_min_ = 0x10000;
            }
            return;
        }
        if (b >= 0x80 && state_ == Ground) {
            codepoint(0xFFFD);
            return;
        }
        codepoint(b);
    }

    void codepoint(uint32_t c) {
        if (c < 0x20 || c == 0x7F) {
            control(c);
            return;
        }
        switch (state_) {
        case Ground:
            print(c);
            return;
        case Esc:
            escape(c);
            return;
        case EscInter:
            if (c >= 0x20 && c <= 0x2F) {
                inter_ += char(c);
                return;
            }
            escape_inter(c);
            return;
        case Csi:
            csi_byte(c);
            return;
        default:
            return;
        }
    }

    void control(uint32_t c) {
        if (c == 0x1B) {
            state_ = Esc;
            inter_.clear();
            return;
        }
        if (c == 0x18 || c == 0x1A) { // CAN, SUB end a sequence
            state_ = Ground;
            return;
        }
        switch (c) {
        case 0x07:
            bell_ = true;
            break;
        case 0x08:
            cx_ = std::max(0, std::min(cx_, cols_ - 1) - 1);
            wrap_pending_ = false;
            break;
        case 0x09:
            tab(1);
            break;
        case 0x0A:
        case 0x0B:
        case 0x0C:
            linefeed();
            if (newline_mode_) {
                cx_ = 0;
            }
            break;
        case 0x0D:
            cx_ = 0;
            wrap_pending_ = false;
            break;
        case 0x0E:
            shift_ = 1;
            break;
        case 0x0F:
            shift_ = 0;
            break;
        default:
            break;
        }
    }

    // ---- printing ------------------------------------------------------------------------------------------------
    uint32_t translate(uint32_t c) const {
        if (g_[shift_] == 1 && c >= 0x5F && c <= 0x7E) { // DEC special graphics
            static const uint16_t dec[] = {0x00A0, 0x25C6, 0x2592, 0x2409, 0x240C, 0x240D, 0x240A, 0x00B0,
                                           0x00B1, 0x2424, 0x240B, 0x2518, 0x2510, 0x250C, 0x2514, 0x253C,
                                           0x23BA, 0x23BB, 0x2500, 0x23BC, 0x23BD, 0x251C, 0x2524, 0x2534,
                                           0x252C, 0x2502, 0x2264, 0x2265, 0x03C0, 0x2260, 0x00A3, 0x00B7};
            return dec[c - 0x5F];
        }
        return c;
    }

    void print(uint32_t c) {
        c = translate(c);
        const int w = char_width(c);
        auto& g = grid();
        if (w == 0) {
            return; // combining marks are not drawn (the base character stands alone)
        }
        if (wrap_pending_ && autowrap_) {
            g[size_t(cy_)].wrapped = true;
            cx_ = 0;
            linefeed();
        }
        wrap_pending_ = false;
        if (w == 2 && cx_ == cols_ - 1) {
            if (autowrap_) {
                g[size_t(cy_)][size_t(cx_)] = blank();
                g[size_t(cy_)].wrapped = true;
                cx_ = 0;
                linefeed();
            } else {
                return;
            }
        }
        Line& l = g[size_t(cy_)];
        if (insert_) {
            for (int i = 0; i < w; i++) {
                l.insert(l.begin() + cx_, blank());
                l.pop_back();
            }
        }
        clear_wide_at(l, cx_);
        if (w == 2) {
            clear_wide_at(l, cx_ + 1);
        }
        Cell cell;
        cell.cp = c;
        cell.style = style_;
        cell.width = uint8_t(w);
        l[size_t(cx_)] = cell;
        if (w == 2) {
            Cell tail = cell;
            tail.cp = ' ';
            tail.width = 0;
            l[size_t(cx_) + 1] = tail;
        }
        cx_ += w;
        if (cx_ >= cols_) {
            cx_ = cols_ - 1;
            wrap_pending_ = true;
        }
    }

    // Writing over half of a wide character blanks its other half.
    void clear_wide_at(Line& l, int x) {
        if (x < 0 || x >= cols_) {
            return;
        }
        if (l[size_t(x)].width == 0 && x > 0) {
            l[size_t(x - 1)] = blank();
        }
        if (l[size_t(x)].width == 2 && x + 1 < cols_) {
            l[size_t(x) + 1] = blank();
        }
    }

    void tab(int n) {
        while (n-- > 0) {
            int x = std::min(cx_, cols_ - 1) + 1;
            while (x < cols_ - 1 && !tabs_[size_t(x)]) {
                x++;
            }
            cx_ = std::min(x, cols_ - 1);
        }
        wrap_pending_ = false;
    }

    void back_tab(int n) {
        while (n-- > 0 && cx_ > 0) {
            int x = cx_ - 1;
            while (x > 0 && !tabs_[size_t(x)]) {
                x--;
            }
            cx_ = x;
        }
        wrap_pending_ = false;
    }

    void linefeed() {
        if (cy_ == bottom_) {
            scroll_up(1);
        } else if (cy_ < rows_ - 1) {
            cy_++;
        }
        wrap_pending_ = false;
    }

    void reverse_index() {
        if (cy_ == top_) {
            scroll_down(1);
        } else if (cy_ > 0) {
            cy_--;
        }
        wrap_pending_ = false;
    }

    void scroll_up(int n) {
        auto& g = grid();
        n = std::min(n, bottom_ - top_ + 1);
        for (int i = 0; i < n; i++) {
            if (!alt_ && top_ == 0) {
                push_history(g[size_t(top_)]);
            }
            g.erase(g.begin() + top_);
            g.insert(g.begin() + bottom_, Line(size_t(cols_), blank()));
        }
    }

    void scroll_down(int n) {
        auto& g = grid();
        n = std::min(n, bottom_ - top_ + 1);
        for (int i = 0; i < n; i++) {
            g.erase(g.begin() + bottom_);
            g.insert(g.begin() + top_, Line(size_t(cols_), blank()));
        }
    }

    void erase_cells(int y, int x0, int x1) { // [x0, x1)
        auto& l = grid()[size_t(y)];
        x0 = std::clamp(x0, 0, cols_);
        x1 = std::clamp(x1, 0, cols_);
        if (x0 < x1) {
            clear_wide_at(l, x0);
            clear_wide_at(l, x1 - 1);
        }
        for (int x = x0; x < x1; x++) {
            l[size_t(x)] = blank();
        }
        if (x1 == cols_) {
            l.wrapped = false;
        }
    }

    // ---- escape sequences ----------------------------------------------------------------------------------------
    void escape(uint32_t c) {
        state_ = Ground;
        switch (c) {
        case '[':
            state_ = Csi;
            params_.clear();
            param_ = -1;
            private_ = 0;
            csi_inter_.clear();
            sub_ = false;
            return;
        case ']':
            state_ = Osc;
            osc_.clear();
            return;
        case 'P':
        case 'X':
        case '^':
        case '_':
            state_ = StringSkip;
            return;
        case '7':
            save_cursor();
            return;
        case '8':
            restore_cursor();
            return;
        case 'D':
            linefeed();
            return;
        case 'E':
            cx_ = 0;
            linefeed();
            return;
        case 'M':
            reverse_index();
            return;
        case 'H':
            tabs_[size_t(std::min(cx_, cols_ - 1))] = true;
            return;
        case 'c':
            reset(cols_, rows_);
            return;
        case '=':
            app_keypad_ = true;
            return;
        case '>':
            app_keypad_ = false;
            return;
        case '\\':
            return; // a stray ST
        default:
            if (c >= 0x20 && c <= 0x2F) {
                inter_ = char(c);
                state_ = EscInter;
            }
            return;
        }
    }

    void escape_inter(uint32_t c) {
        state_ = Ground;
        if (inter_ == "(" || inter_ == ")") {
            g_[inter_ == "(" ? 0 : 1] = c == '0' ? 1 : 0;
        } else if (inter_ == "#" && c == '8') { // DECALN: fill with E
            for (auto& l : grid()) {
                for (auto& cell : l) {
                    cell = Cell{};
                    cell.cp = 'E';
                }
            }
        }
    }

    void csi_byte(uint32_t c) {
        if (c >= '0' && c <= '9') {
            param_ = (param_ < 0 ? 0 : param_) * 10 + int(c - '0');
            param_ = std::min(param_, 99999);
            return;
        }
        if (c == ';' || c == ':') {
            params_.push_back(param_);
            param_ = -1;
            if (c == ':') {
                sub_ = true;
            }
            return;
        }
        if (c >= 0x3C && c <= 0x3F) {
            private_ = char(c);
            return;
        }
        if (c >= 0x20 && c <= 0x2F) {
            csi_inter_ += char(c);
            return;
        }
        params_.push_back(param_);
        state_ = Ground;
        if (c >= 0x40 && c <= 0x7E) {
            csi(char(c));
        }
    }

    // Parameter i, or `fallback` when it is missing or 0 (as counts and positions are read).
    int p(size_t i, int fallback = 1) const { return i < params_.size() && params_[i] > 0 ? params_[i] : fallback; }

    int p0(size_t i) const { return i < params_.size() && params_[i] > 0 ? params_[i] : 0; }

    void move_to(int x, int y) {
        int lo = origin_ ? top_ : 0, hi = origin_ ? bottom_ : rows_ - 1;
        cy_ = std::clamp(y + (origin_ ? top_ : 0), lo, hi);
        cx_ = std::clamp(x, 0, cols_ - 1);
        wrap_pending_ = false;
    }

    void csi(char f) {
        if (!csi_inter_.empty()) {
            if (csi_inter_ == "!" && f == 'p') { // DECSTR
                soft_reset();
            }
            return; // cursor style (SP q) and the rest are taken and ignored
        }
        if (private_ == '?') {
            if (f == 'h' || f == 'l') {
                for (int m : params_) {
                    dec_mode(m, f == 'h');
                }
            }
            return;
        }
        if (private_ == '>') {
            if (f == 'c') {
                reply_ += "\x1b[>0;276;0c";
            }
            return;
        }
        if (private_) {
            return;
        }
        auto& g = grid();
        const int x = std::min(cx_, cols_ - 1);
        switch (f) {
        case '@': {
            int n = std::min(p(0), cols_ - x);
            auto& l = g[size_t(cy_)];
            clear_wide_at(l, x);
            for (int i = 0; i < n; i++) {
                l.insert(l.begin() + x, blank());
                l.pop_back();
            }
            wrap_pending_ = false;
            break;
        }
        case 'A':
            cy_ = std::max(cy_ < top_ ? 0 : top_, cy_ - p(0));
            wrap_pending_ = false;
            break;
        case 'B':
        case 'e':
            cy_ = std::min(cy_ > bottom_ ? rows_ - 1 : bottom_, cy_ + p(0));
            wrap_pending_ = false;
            break;
        case 'C':
        case 'a':
            cx_ = std::min(cols_ - 1, x + p(0));
            wrap_pending_ = false;
            break;
        case 'D':
            cx_ = std::max(0, x - p(0));
            wrap_pending_ = false;
            break;
        case 'E':
            cy_ = std::min(bottom_, cy_ + p(0));
            cx_ = 0;
            wrap_pending_ = false;
            break;
        case 'F':
            cy_ = std::max(top_, cy_ - p(0));
            cx_ = 0;
            wrap_pending_ = false;
            break;
        case 'G':
        case '`':
            cx_ = std::clamp(p(0) - 1, 0, cols_ - 1);
            wrap_pending_ = false;
            break;
        case 'H':
        case 'f':
            move_to(p(1) - 1, p(0) - 1);
            break;
        case 'I':
            tab(p(0));
            break;
        case 'J': {
            int m = p0(0);
            if (m == 0) {
                erase_cells(cy_, x, cols_);
                for (int y = cy_ + 1; y < rows_; y++) {
                    erase_cells(y, 0, cols_);
                }
            } else if (m == 1) {
                erase_cells(cy_, 0, x + 1);
                for (int y = 0; y < cy_; y++) {
                    erase_cells(y, 0, cols_);
                }
            } else if (m == 2) {
                for (int y = 0; y < rows_; y++) {
                    erase_cells(y, 0, cols_);
                }
            } else if (m == 3 && !alt_) {
                history_.clear();
            }
            wrap_pending_ = false;
            break;
        }
        case 'K': {
            int m = p0(0);
            if (m == 0) {
                erase_cells(cy_, x, cols_);
            } else if (m == 1) {
                erase_cells(cy_, 0, x + 1);
            } else if (m == 2) {
                erase_cells(cy_, 0, cols_);
            }
            wrap_pending_ = false;
            break;
        }
        case 'L':
            if (cy_ >= top_ && cy_ <= bottom_) {
                int n = std::min(p(0), bottom_ - cy_ + 1);
                for (int i = 0; i < n; i++) {
                    g.erase(g.begin() + bottom_);
                    g.insert(g.begin() + cy_, Line(size_t(cols_), blank()));
                }
                cx_ = 0;
                wrap_pending_ = false;
            }
            break;
        case 'M':
            if (cy_ >= top_ && cy_ <= bottom_) {
                int n = std::min(p(0), bottom_ - cy_ + 1);
                for (int i = 0; i < n; i++) {
                    g.erase(g.begin() + cy_);
                    g.insert(g.begin() + bottom_, Line(size_t(cols_), blank()));
                }
                cx_ = 0;
                wrap_pending_ = false;
            }
            break;
        case 'P': {
            int n = std::min(p(0), cols_ - x);
            auto& l = g[size_t(cy_)];
            clear_wide_at(l, x);
            clear_wide_at(l, x + n - 1);
            l.erase(l.begin() + x, l.begin() + x + n);
            l.insert(l.end(), size_t(n), blank());
            wrap_pending_ = false;
            break;
        }
        case 'S':
            scroll_up(p(0));
            break;
        case 'T':
            scroll_down(p(0));
            break;
        case 'X':
            erase_cells(cy_, x, x + p(0));
            wrap_pending_ = false;
            break;
        case 'Z':
            back_tab(p(0));
            break;
        case 'b':
            if (last_printed_ok()) {
                uint32_t c = g[size_t(cy_)][size_t(std::max(0, x - 1))].cp;
                for (int i = 0, n = std::min(p(0), 65535); i < n; i++) {
                    print(c);
                }
            }
            break;
        case 'c':
            reply_ += "\x1b[?62;22c";
            break;
        case 'd':
            move_to(x, p(0) - 1);
            break;
        case 'g':
            if (p0(0) == 0) {
                tabs_[size_t(x)] = false;
            } else if (p0(0) == 3) {
                std::fill(tabs_.begin(), tabs_.end(), false);
            }
            break;
        case 'h':
        case 'l':
            for (int m : params_) {
                if (m == 4) {
                    insert_ = f == 'h';
                } else if (m == 20) {
                    newline_mode_ = f == 'h';
                }
            }
            break;
        case 'm':
            sgr();
            break;
        case 'n':
            if (p0(0) == 5) {
                reply_ += "\x1b[0n";
            } else if (p0(0) == 6) {
                reply_ += "\x1b[" + std::to_string(cy_ - (origin_ ? top_ : 0) + 1) + ";" + std::to_string(x + 1) + "R";
            }
            break;
        case 'r': {
            int t = p(0) - 1, b = p(1, rows_) - 1;
            if (t < b && b < rows_) {
                top_ = t;
                bottom_ = b;
                move_to(0, 0);
            }
            break;
        }
        case 's':
            save_cursor();
            break;
        case 'u':
            restore_cursor();
            break;
        case 't':
            if (p0(0) == 18) {
                reply_ += "\x1b[8;" + std::to_string(rows_) + ";" + std::to_string(cols_) + "t";
            }
            break;
        default:
            break;
        }
    }

    bool last_printed_ok() const { return cx_ > 0 || wrap_pending_; }

    void dec_mode(int m, bool on) {
        switch (m) {
        case 1:
            app_cursor_ = on;
            break;
        case 6:
            origin_ = on;
            move_to(0, 0);
            break;
        case 7:
            autowrap_ = on;
            if (!on) {
                wrap_pending_ = false;
            }
            break;
        case 25:
            cursor_visible_ = on;
            break;
        case 47:
        case 1047:
            switch_screen(on, false);
            break;
        case 1048:
            on ? save_cursor() : restore_cursor();
            break;
        case 1049:
            switch_screen(on, true);
            break;
        case 2004:
            bracketed_paste_ = on;
            break;
        default:
            break;
        }
    }

    void switch_screen(bool on, bool with_cursor) {
        if (on == alt_) {
            return;
        }
        if (on) {
            if (with_cursor) {
                save_cursor();
            }
            main_saved_ = saved_;
            alt_ = true;
            alt_grid_.assign(size_t(rows_), Line(size_t(cols_), blank()));
        } else {
            alt_ = false;
            saved_ = main_saved_;
            if (with_cursor) {
                restore_cursor();
            }
        }
        top_ = 0;
        bottom_ = rows_ - 1;
        wrap_pending_ = false;
    }

    void save_cursor() { saved_ = {cx_, cy_, style_, origin_, wrap_pending_, g_[0], g_[1], shift_}; }

    void restore_cursor() {
        cx_ = std::clamp(saved_.x, 0, cols_ - 1);
        cy_ = std::clamp(saved_.y, 0, rows_ - 1);
        style_ = saved_.style;
        origin_ = saved_.origin;
        wrap_pending_ = saved_.wrap_pending;
        g_[0] = saved_.g0;
        g_[1] = saved_.g1;
        shift_ = saved_.shift;
    }

    void sgr() {
        if (params_.empty()) {
            params_.push_back(0);
        }
        for (size_t i = 0; i < params_.size(); i++) {
            int v = std::max(0, params_[i]);
            switch (v) {
            case 0:
                style_ = Style{};
                break;
            case 1:
                style_.attr |= Bold;
                break;
            case 2:
                style_.attr |= Dim;
                break;
            case 3:
                style_.attr |= Italic;
                break;
            case 4:
                style_.attr |= Underline;
                if (sub_ && i + 1 < params_.size() && params_[i + 1] == 0) { // 4:0 is no underline
                    style_.attr &= uint16_t(~Underline);
                }
                if (sub_ && i + 1 < params_.size()) {
                    i++;
                }
                break;
            case 5:
            case 6:
                style_.attr |= Blink;
                break;
            case 7:
                style_.attr |= Inverse;
                break;
            case 8:
                style_.attr |= Hidden;
                break;
            case 9:
                style_.attr |= Strike;
                break;
            case 21:
                style_.attr |= Underline;
                break;
            case 22:
                style_.attr &= uint16_t(~(Bold | Dim));
                break;
            case 23:
                style_.attr &= uint16_t(~Italic);
                break;
            case 24:
                style_.attr &= uint16_t(~Underline);
                break;
            case 25:
                style_.attr &= uint16_t(~Blink);
                break;
            case 27:
                style_.attr &= uint16_t(~Inverse);
                break;
            case 28:
                style_.attr &= uint16_t(~Hidden);
                break;
            case 29:
                style_.attr &= uint16_t(~Strike);
                break;
            case 38:
            case 48:
            case 58: {
                Colour c;
                if (i + 1 < params_.size() && params_[i + 1] == 5 && i + 2 < params_.size()) {
                    c = Colour::index(std::clamp(params_[i + 2], 0, 255));
                    i += 2;
                } else if (i + 1 < params_.size() && params_[i + 1] == 2) {
                    // 38;2;r;g;b, or 38:2::r:g:b with a colour space id
                    size_t at = i + 2;
                    if (sub_ && params_.size() >= i + 6) {
                        at = i + 3;
                    }
                    if (at + 2 < params_.size() + 0) {
                        c = Colour::rgb(std::clamp(params_[at], 0, 255), std::clamp(params_[at + 1], 0, 255),
                                        std::clamp(params_[at + 2], 0, 255));
                    }
                    i = std::min(params_.size() - 1, at + 2);
                } else {
                    break;
                }
                if (v == 38) {
                    style_.fg = c;
                } else if (v == 48) {
                    style_.bg = c;
                }
                break;
            }
            case 39:
                style_.fg = Colour{};
                break;
            case 49:
                style_.bg = Colour{};
                break;
            default:
                if (v >= 30 && v <= 37) {
                    style_.fg = Colour::index(v - 30);
                } else if (v >= 40 && v <= 47) {
                    style_.bg = Colour::index(v - 40);
                } else if (v >= 90 && v <= 97) {
                    style_.fg = Colour::index(v - 90 + 8);
                } else if (v >= 100 && v <= 107) {
                    style_.bg = Colour::index(v - 100 + 8);
                }
                break;
            }
        }
    }

    // ---- strings -------------------------------------------------------------------------------------------------
    void string_byte(uint8_t b) {
        switch (state_) {
        case Osc:
            if (b == 0x07) {
                osc_end();
            } else if (b == 0x1B) {
                state_ = OscEsc;
            } else if (b == 0x18 || b == 0x1A) {
                state_ = Ground;
            } else if (osc_.size() < 4096) {
                osc_ += char(b);
            }
            return;
        case OscEsc:
            if (b == '\\') {
                osc_end();
            } else {
                state_ = Ground;
                codepoint(0x1B);
                codepoint(b);
            }
            return;
        case StringSkip:
            if (b == 0x1B) {
                state_ = StringSkipEsc;
            } else if (b == 0x07 || b == 0x18 || b == 0x1A) {
                state_ = Ground;
            }
            return;
        case StringSkipEsc:
            state_ = b == '\\' ? Ground : StringSkip;
            return;
        default:
            return;
        }
    }

    void osc_end() {
        state_ = Ground;
        size_t semi = osc_.find(';');
        if (semi == std::string::npos) {
            return;
        }
        std::string code = osc_.substr(0, semi);
        if (code == "0" || code == "2") {
            title_ = osc_.substr(semi + 1, 200);
        }
    }

    int cols_ = 80, rows_ = 24;
    std::vector<Line> main_grid_, alt_grid_;
    std::deque<Line> history_;
    std::vector<bool> tabs_;
    Style style_;
    int cx_ = 0, cy_ = 0, top_ = 0, bottom_ = 23;
    bool wrap_pending_ = false, origin_ = false, autowrap_ = true, insert_ = false, app_cursor_ = false,
         app_keypad_ = false, newline_mode_ = false, cursor_visible_ = true, bracketed_paste_ = false, alt_ = false;
    int g_[2] = {0, 0}, shift_ = 0;
    Saved saved_, main_saved_;
    State state_ = Ground;
    std::string inter_, csi_inter_, osc_, title_, reply_;
    std::vector<int> params_;
    int param_ = -1;
    char private_ = 0;
    bool sub_ = false;
    uint32_t utf_cp_ = 0, utf_min_ = 0;
    int utf_left_ = 0;
    bool dirty_ = true, bell_ = false;
    int scrolled_ = 0;
};

} // namespace term
