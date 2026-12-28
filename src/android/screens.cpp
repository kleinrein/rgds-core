// screens.cpp: see screens.h. Laid out in the menu's 640x480 units.
#include "screens.h"
#include "ui/kit.hpp"
#include "ui/words.hpp"

#include <algorithm>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace {
using namespace play;

constexpr float scale = float(W) / 640;
// The Android system's glyph (tools/system_pixel_art.py)
constexpr std::string_view android = "################"
                                     "#...########...#"
                                     "#...#......#...#"
                                     "#.#.#......#.#.#"
                                     "####.......#...#"
                                     "#.#.#......##..#"
                                     "#...#......#...#"
                                     "#...#......#...#"
                                     "#...########...#"
                                     "################"
                                     ".##..........##.";
// A pointer, for the button that turns the surface into Flash's pad
constexpr std::string_view pointer = "##.........."
                                     "###........."
                                     "####........"
                                     "#####......."
                                     "######......"
                                     "#######....."
                                     "########...."
                                     "#########..."
                                     "######......"
                                     "##.###......"
                                     "#...###....."
                                     "....###.....";
constexpr Box yes_box{326, 398, 290, 58}, no_box{24, 398, 290, 58}, only_box{175, 398, 290, 58};
constexpr Box status{24, 72, 592, 236};

Look look;
Font font;
Words table;

// A glyph's rows, `dot` a pixel
void glyph(Canvas& out, std::string_view rows, int wide, int left, int top, int dot, Rgb ink) {
    for (int i = 0; i < int(rows.size()); ++i) {
        if (rows[size_t(i)] == '#') {
            out.fill_rect(left + i % wide * dot, top + i / wide * dot, dot, dot, ink);
        }
    }
}

void copy_out(const Canvas& from, uint32_t* to) { // R, G, B, X to 0xRRGGBB
    for (int i = 0; i < W * H; ++i) {
        const Rgb c = Rgb::from_px(from.data()[i]);
        to[i] = uint32_t(c.r) << 16 | uint32_t(c.g) << 8 | c.b;
    }
}

std::vector<std::string> wrapped(const std::string& text, int size, int width) {
    std::vector<std::string> lines;
    for (size_t at = 0; at < text.size();) {
        const size_t end = std::min(text.find(' ', at), text.size());
        const std::string word = text.substr(at, end - at);
        if (!lines.empty() && font.measure(lines.back() + " " + word, size) <= width) {
            lines.back() += " " + word;
        } else {
            lines.push_back(word);
        }
        at = end + 1;
    }
    return lines;
}

void centred(Canvas& out, const std::string& text, int cx, int cy, int size, Rgb ink) {
    font.draw(out, cx - font.measure(text, size) / 2, font.centred(size, cy), text, size, ink);
}

// The menu's footer button: a glossy pill, its key in a round badge.
void button(Canvas& out, const Box& b, const std::string& label, const char* key, bool primary, bool pressed) {
    const Rgb fill = primary ? look.accent : look.panel, ink = primary ? look.on_accent : look.ink;
    raised(out, look, b.x, b.y, b.w, b.h, kit::radius, fill, pressed);
    const std::string text = font.fit(label, kit::body, b.w - 90);
    const int badge = 26, wide = badge + 10 + font.measure(text, kit::body), cy = b.y + b.h / 2 + (pressed ? 2 : 0);
    const int x = b.x + (b.w - wide) / 2;
    disc(out, x + badge / 2, cy, badge / 2, primary ? look.on_accent : look.accent);
    centred(out, key, x + badge / 2, cy, kit::small, primary ? look.accent : look.on_accent);
    font.draw(out, x + badge + 10, font.centred(kit::body, cy), text, kit::body, ink);
}

// A colour of the surface's own: dark in either mode, so the game above is the bright one
Look night() {
    Look l = make_look(true, -1, false);
    l.background = Rgb::hex(0x101319), l.panel = Rgb::hex(0x1c2129), l.slot = Rgb::hex(0x14181f);
    l.line = Rgb::hex(0x343c49), l.ink = Rgb::hex(0xdfe5ee);
    l.accent = look.dark ? look.accent : l.accent;
    l.on_accent = look.dark ? look.on_accent : l.on_accent;
    return l;
}

// The DS touch screen's square tiles, pressed into the surface: a dark rule and a pale edge after it, and a grain so
// fine that it is felt more than seen. Only inside the rounded box.
void texture(Canvas& out, const Box& b, int radius, int tile) {
    const Rgb white{255, 255, 255}, black{0, 0, 0};
    for (int y = b.y; y < b.y + b.h; ++y) {
        const int in = std::min(y - b.y, b.y + b.h - 1 - y);
        const double dy = in < radius ? radius - in - .5 : 0;
        const int inset = radius - int(std::sqrt(radius * radius - dy * dy));
        for (int x = b.x + inset; x < b.x + b.w - inset; ++x) {
            const int tx = (x - b.x) % tile, ty = (y - b.y) % tile;
            if (tx >= tile - 2 || ty >= tile - 2) {
                out.put_px(x, y, black, 105);
            } else if (tx == 0 || ty == 0) {
                out.put_px(x, y, white, 26);
            } else {
                const unsigned n = (unsigned(x) * 73856093u ^ unsigned(y) * 19349663u) * 2654435761u >> 28;
                out.put_px(x, y, n & 1 ? white : black, int(n));
            }
        }
    }
}

// In the owner's language; the numbers in a sentence are {0}, {1} in the table.
std::string said(const char* words) {
    const std::string source = words, whole = look.tr(source);
    if (whole != source) {
        return whole;
    }
    std::string key;
    std::vector<std::string> numbers;
    const auto digit = [&](size_t i) {
        return i < source.size() && source[i] >= '0' && source[i] <= '9';
    };
    for (size_t i = 0; i < source.size();) {
        size_t end = i;
        while (digit(end) || (end > i && source[end] == '.' && digit(end + 1))) {
            ++end;
        }
        if (end == i) {
            key += source[i++];
            continue;
        }
        key += "{" + std::to_string(numbers.size()) + "}";
        numbers.push_back(source.substr(i, end - i));
        i = end;
    }
    std::string found = look.tr(key);
    if (found == key) {
        return source;
    }
    for (size_t n = 0; n < numbers.size(); ++n) {
        const std::string mark = "{" + std::to_string(n) + "}";
        if (const auto at = found.find(mark); at != std::string::npos) {
            found.replace(at, mark.size(), numbers[n]);
        }
    }
    return found;
}
} // namespace

int screens_open(const char* app, const char* data) {
    const std::string assets = std::string(app) + "/assets";
    look = load_look(std::string(data) + "/preferences.ini");
    if (table.load(assets + "/locales", look.language)) {
        look.words = &table;
    }
    font.set_pixel(look.pixel_text);
    font.set_scale(scale);
    return font.load(assets + "/fonts", look.language) ? 0 : -1;
}

void screens_game(uint32_t* to, const char* name) {
    Canvas out(640, 480, scale);
    backdrop(out, look);
    // Where the library has it, so the game stays in its place while the menu makes way.
    raised(out, look, 236, 116, 168, 168, 20, look.panel);
    constexpr int dot = 7;
    glyph(out, android, 16, 320 - 8 * dot, 200 - 5 * dot - dot / 2, dot, look.accent);
    centred(out, font.fit(name, kit::large, 592), 320, 332, kit::large, look.ink);
    copy_out(out, to);
}

void screens_words(uint32_t* to, const words* say, int pressed) {
    Canvas out(640, 480, scale);
    backdrop(out, look);
    card(out, look, status);
    const auto lines = wrapped(said(say->text), kit::body, status.w - 72);
    const bool bar = say->percent >= 0;
    const int high = 34 + int(lines.size()) * 28 + (bar ? 48 : 0);
    int y = status.y + (status.h - high) / 2 + 14;
    centred(out, font.fit(look.tr(say->title), kit::large, status.w - 48), 320, y, kit::large, look.ink);
    y += 40;
    for (const auto& line : lines) {
        centred(out, line, 320, y, kit::body, look.muted);
        y += 28;
    }
    if (bar) {
        const Box track{status.x + 36, y + 10, status.w - 72 - 64, 18};
        meter(out, look, track, say->percent / 100., look.accent);
        const std::string number = std::to_string(say->percent) + "%";
        font.draw(out, status.x + status.w - 36 - font.measure(number, kit::body), font.centred(kit::body, y + 19),
                  number, kit::body, look.ink);
    }
    if (*say->yes) {
        button(out, yes_box, look.tr(say->yes), "A", true, pressed == 1);
    }
    if (*say->no) {
        button(out, *say->yes ? no_box : only_box, look.tr(say->no), "B", false, pressed == 2);
    }
    copy_out(out, to);
}

int screens_button_at(const words* say, int x, int y) {
    x = int(float(x) / scale), y = int(float(y) / scale);
    return *say->yes && yes_box.contains(x, y) ? 1 : *say->no && (*say->yes ? no_box : only_box).contains(x, y) ? 2 : 0;
}

// The surface and the row under it, in the panel's own pixels
constexpr int key_wide = (W - 2 * EDGE - (KEYS - 1) * PX(12)) / KEYS, key_top = H - EDGE - ROW + EDGE / 2 + PX(4),
              key_high = ROW - PX(12);

static void surface(Canvas& out, const Look& l, bool direct) {
    out.fill(l.background);
    const Box b = direct ? Box{VIEW_X, VIEW_Y, VIEW_W, VIEW_H} : Box{EDGE, EDGE, W - 2 * EDGE, VIEW_H};
    out.rounded_rect(b.x - 2, b.y - 2, b.w + 4, b.h + 4, PX(24), l.line);
    out.rounded_rect(b.x, b.y, b.w, b.h, PX(22), l.panel);
    texture(out, b, PX(22), PX(36));
}

static void row_key(Canvas& out, const Look& l, int k, Icon what, bool lit, bool faint = false) {
    const int x = EDGE + k * (key_wide + PX(12)), cx = x + key_wide / 2, cy = key_top + key_high / 2;
    raised(out, l, x, key_top, key_wide, key_high, kit::radius + PX(8), lit ? l.accent : Rgb::hex(0x2a313d));
    const Rgb ink = lit ? l.on_accent : faint ? l.line : l.ink;
    if (what == Icon::None) {
        constexpr int dot = W > 640 ? 3 : 2;
        glyph(out, pointer, 12, cx - 13 * dot / 3, cy - 6 * dot, dot, ink);
    } else {
        icon(out, l, what, cx, cy, W > 640 ? 36 : 24, ink);
    }
}

void screens_surface(uint32_t* to, int direct) {
    Canvas out(W, H);
    const Look l = night();
    surface(out, l, direct != 0);
    row_key(out, l, KEY_GO_BACK, Icon::Back, false);
    row_key(out, l, KEY_DIRECT, Icon::None, !direct);
    row_key(out, l, KEY_BUTTONS, Icon::Controller, false);
    row_key(out, l, KEY_LEAVE, Icon::Close, false);
    copy_out(out, to);
}

void screens_buttons(uint32_t* to, const spot* spots, int chosen) {
    static const char* const names[SPOTS] = {"A",  "B",     "X",      "Y", "L", "R", "L2",
                                             "R2", "Start", "Select", "+", "L", "R"};
    Canvas out(W, H);
    const Look l = night();
    font.set_scale(1);
    constexpr int size = W > 640 ? kit::large : kit::body;
    surface(out, l, true);
    const auto badge = [&](int i, int x, int y) {
        const bool lit = i == chosen, stick = i > 10;
        const int half = PX(i >= 10 ? 34 : 28);
        const int wide = std::max(half, font.measure(names[i], size) / 2 + PX(16));
        const Rgb fill = lit ? l.accent : Rgb::hex(0xf2f5fa), ink = lit ? l.on_accent : Rgb::hex(0x1c2129);
        out.rounded_rect(x - wide - 3, y - half - 3, 2 * wide + 6, 2 * half + 6, half + 3, l.background);
        out.rounded_rect(x - wide, y - half, 2 * wide, 2 * half, half, fill);
        if (stick) { // a cap on its ring
            disc(out, x, y, half - PX(5), ink);
            disc(out, x, y, half - PX(9), fill);
        }
        if (i == 10) { // the D-pad's cross
            out.fill_rect(x - PX(19), y - PX(6), PX(38), PX(12), ink);
            out.fill_rect(x - PX(6), y - PX(19), PX(12), PX(38), ink);
        } else {
            centred(out, names[i], x, y, size, ink);
        }
    };
    for (int i = 0; i < SPOTS; ++i) {
        if (spots[i].on && i != chosen) {
            badge(i, VIEW_X + spots[i].x * VIEW_W / W, VIEW_Y + spots[i].y * VIEW_H / H);
        }
    }
    if (chosen >= 0 && spots[chosen].on) {
        badge(chosen, VIEW_X + spots[chosen].x * VIEW_W / W, VIEW_Y + spots[chosen].y * VIEW_H / H);
    }
    const int room = 2 * key_wide - PX(chosen >= 0 ? 100 : 20), left = EDGE + PX(chosen >= 0 ? 100 : 10);
    if (chosen >= 0) {
        badge(chosen, EDGE + PX(48), key_top + key_high / 2);
    }
    const auto lines =
        wrapped(look.tr(chosen >= 0 ? "Touch where this button should press." : "Press a button to give it a place."),
                size, room);
    int y = key_top + key_high / 2 - (int(lines.size()) - 1) * PX(16);
    for (const auto& line : lines) {
        font.draw(out, left, font.centred(size, y), line, size, l.ink);
        y += PX(32);
    }
    row_key(out, l, KEY_REMOVE, Icon::Close, false, chosen < 0 || !spots[chosen].on);
    row_key(out, l, KEY_DONE, Icon::Check, true);
    font.set_scale(scale);
    copy_out(out, to);
}
