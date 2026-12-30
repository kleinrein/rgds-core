#pragma once

// DS Lite panels. Coordinates below are on the native 256 by 192 grid.
// Scale edges independently so adjacent cells meet exactly on a 640 by 480 panel.
struct App::LiteDraw {
    App& app;
    SDL_Renderer* r;
    int y;
    Color accent;
    static constexpr Color ink{38, 38, 53}, grey{123, 123, 139}, light{211, 212, 220}, paper{250, 250, 252},
        white{255, 255, 255}, help{45, 48, 77};

    // Clip translated widgets to their own LCD, including in a stacked preview.
    int offset = 0;

    static int px(int v) { return (v * 5 + 1) / 2; }

    void box(int x, int t, int w, int h, Color c) {
        t += offset;
        h = std::min(t + h, 192) - std::max(t, 0);
        t = std::max(t, 0);
        if (w > 0 && h > 0) {
            app.tint_rect(r, px(x), y + px(t), px(x + w) - px(x), px(t + h) - px(t), c);
        }
    }

    void line(int x, int t, int a, int b, Color c, int n = 1) {
        int count = std::max({1, std::abs(x - a), std::abs(t - b)});
        for (int i = 0; i <= count; i++) {
            box(x + (a - x) * i / count, t + (b - t) * i / count, n, n, c);
        }
    }

    void frame(int x, int t, int w, int h, Color edge, Color fill) {
        box(x, t, w, h, edge);
        box(x + 1, t + 1, w - 2, h - 2, fill);
    }

    void bevel(int x, int t, int w, int h, bool down = false) {
        frame(x, t, w, h, grey, down ? light : paper);
        box(x + 1, t + 1, w - 2, 1, down ? grey : white);
        box(x + 1, t + 1, 1, h - 2, down ? grey : white);
        box(x + 1, t + h - 2, w - 2, 1, down ? white : light);
        box(x + w - 2, t + 1, 1, h - 2, down ? white : light);
    }

    // Proportional columns. Bits 0..6 are the cap height, 7..8 are descenders.
    // Keep the launcher's Unicode fallback for names and translations.
    bool pixel_text(const std::string& str, int cx, int cy, int width, Color c, bool left) {
        struct Glyph {
            unsigned short col[5];
        };

        static constexpr Glyph caps[] = {
            {{126, 9, 9, 9, 126}},  {{127, 73, 73, 73, 54}}, {{62, 65, 65, 65, 34}},   {{127, 65, 65, 34, 28}},
            {{127, 73, 73, 65}},    {{127, 9, 9, 1}},        {{62, 65, 73, 73, 122}},  {{127, 8, 8, 8, 127}},
            {{65, 127, 65}},        {{32, 64, 65, 63}},      {{127, 8, 20, 34, 65}},   {{127, 64, 64, 64}},
            {{127, 2, 12, 2, 127}}, {{127, 4, 8, 16, 127}},  {{62, 65, 65, 65, 62}},   {{127, 9, 9, 9, 6}},
            {{62, 65, 81, 33, 94}}, {{127, 9, 25, 41, 70}},  {{38, 73, 73, 73, 50}},   {{1, 1, 127, 1, 1}},
            {{63, 64, 64, 64, 63}}, {{31, 32, 64, 32, 31}},  {{127, 32, 24, 32, 127}}, {{99, 20, 8, 20, 99}},
            {{3, 4, 120, 4, 3}},    {{97, 81, 73, 69, 67}}};
        static constexpr Glyph lower[] = {{{32, 84, 84, 120}},     {{127, 68, 68, 56}},    {{56, 68, 68, 68}},
                                          {{56, 68, 68, 127}},     {{56, 84, 84, 88}},     {{4, 126, 5, 1}},
                                          {{56, 324, 324, 252}},   {{127, 4, 4, 120}},     {{125}},
                                          {{256, 256, 253}},       {{127, 16, 40, 68}},    {{63, 64}},
                                          {{124, 4, 120, 4, 120}}, {{124, 4, 4, 120}},     {{56, 68, 68, 56}},
                                          {{508, 68, 68, 56}},     {{56, 68, 68, 508}},    {{124, 8, 4}},
                                          {{72, 84, 84, 36}},      {{4, 63, 68, 64}},      {{60, 64, 64, 124}},
                                          {{28, 32, 64, 32, 28}},  {{60, 64, 56, 64, 60}}, {{68, 40, 16, 40, 68}},
                                          {{60, 320, 320, 252}},   {{100, 84, 76, 68}}};
        static constexpr Glyph nums[] = {
            {{62, 65, 65, 62}}, {{2, 127}},         {{98, 81, 73, 70}}, {{34, 65, 73, 54}}, {{24, 20, 18, 127}},
            {{39, 69, 69, 57}}, {{62, 73, 73, 50}}, {{1, 97, 17, 15}},  {{54, 73, 73, 54}}, {{38, 73, 73, 62}}};
        auto glyph = [](char ch) -> Glyph {
            if (ch >= 'A' && ch <= 'Z') {
                return caps[ch - 'A'];
            }
            if (ch >= 'a' && ch <= 'z') {
                return lower[ch - 'a'];
            }
            if (ch >= '0' && ch <= '9') {
                return nums[ch - '0'];
            }
            switch (ch) {
            case '.':
                return {{64}};
            case ',':
                return {{128, 96}};
            case ':':
                return {{36}};
            case '!':
                return {{95}};
            case '?':
                return {{2, 1, 89, 6}};
            case '/':
                return {{96, 24, 6, 1}};
            case '-':
                return {{8, 8, 8}};
            case 39:
                return {{3}};
            case '+':
                return {{8, 28, 8}};
            default:
                return {};
            }
        };
        int span = 0;
        for (char ch : str) {
            if (ch == ' ') {
                span += 3;
                continue;
            }
            const auto g = glyph(ch);
            if (!g.col[0]) {
                return false;
            }
            for (auto bits : g.col) {
                if (bits) {
                    span++;
                }
            }
            span++;
            if (span > width + 1) {
                return false;
            }
        }
        const bool caption = left && width >= 190 && cy >= 145 && app.lite_settings();
        const int tracking = caption ? std::min(width - span, int(str.size()) * 3 / 4) : 0;
        int advance = 0;
        int x = left ? cx : cx - span / 2;
        for (char ch : str) {
            if (tracking > 0) {
                advance += tracking;
                if (advance >= int(str.size())) {
                    ++x;
                    advance -= int(str.size());
                }
            }
            if (ch == ' ') {
                x += 3;
                continue;
            }
            const auto g = glyph(ch);
            for (auto bits : g.col) {
                if (bits) {
                    for (int i = 0; i < 9; i++) {
                        if (!(bits & (1 << i))) {
                            continue;
                        }
                        const int start = i;
                        while (bits & (2 << i)) {
                            ++i;
                        }
                        if (caption) {
                            // Expand the x-height while keeping the baseline stroke one pixel thick.
                            const int top = start + (start >= 4);
                            box(x, cy - 4 + top, 1, i + 1 + (i >= 3) - top, c);
                        } else {
                            box(x, cy - 4 + start, 1, i - start + 1, c);
                        }
                    }
                    ++x;
                }
            }
            ++x;
        }
        return true;
    }

    void button(int x, char key, const std::string& caption) {
        bevel(x, 171, 80, 18);
        const int center = x + 40 - int(caption.size()) * 2 - 4;
        for (int row = -5; row <= 5; row++) {
            int radius = int(std::sqrt(32 - row * row));
            box(center - radius, 180 + row, radius * 2 + 1, 1, help);
        }
        text(std::string(1, key), center + 1, 181, 9, 10, white);
        text(caption, center + 9, 181, 10, 55, ink, true);
    }

    void text(const std::string& str, int cx, int cy, int size, int width, Color c = ink, bool left = false) {
        if (size <= 12 && pixel_text(str, cx, cy, width, c, left)) {
            return;
        }
        int font = px(size);
        const int limit = px(width);
        while (font > 18 && app.label_width(str, font, false) > limit) {
            --font;
        }
        int x = px(cx) - (left ? 0 : std::min(limit, app.label_width(str, font, false)) / 2);
        app.raw_label_colour(r, str, x, app.centred_label_y(str, font, y + px(cy)), font, c, limit);
    }

    // Broad, square numerals for the dial and the two alarm readouts.
    void display_digits(const std::string& text, int cx, int cy, int unit, Color ink) {
        static constexpr unsigned rows[10][7] = {
            {15, 9, 9, 9, 9, 9, 15},  {2, 2, 2, 2, 2, 2, 2},    {15, 1, 1, 15, 8, 8, 15}, {15, 1, 1, 7, 1, 1, 15},
            {9, 9, 9, 15, 1, 1, 1},   {15, 8, 8, 15, 1, 1, 15}, {15, 8, 8, 15, 9, 9, 15}, {15, 1, 1, 1, 1, 1, 1},
            {15, 9, 9, 15, 9, 9, 15}, {15, 9, 9, 15, 1, 1, 15}};
        int width = -unit;
        for (char ch : text) {
            width += unit * (ch == ':' ? 2 : 5);
        }
        int x = cx - width / 2;
        for (char ch : text) {
            if (ch == ':') {
                for (int i : {2, 4}) {
                    box(x, cy - 7 * unit / 2 + i * unit, unit, unit, ink);
                }
                x += 2 * unit;
                continue;
            }
            for (int row = 0; row < 7; row++) {
                for (int col = 0; col < 4; col++) {
                    if (rows[ch - '0'][row] & (8 >> col)) {
                        box(x + col * unit, cy - 7 * unit / 2 + row * unit, unit, unit, ink);
                    }
                }
            }
            x += 5 * unit;
        }
    }

    // Square numerals stay aligned on the calendar, the hands and the alarm.
    void number(std::string digits, int cx, int cy, Color c, int w = 5, int h = 7, int gap = 2) {
        static constexpr unsigned rows[10][7] = {{14, 17, 17, 17, 17, 17, 14}, {4, 12, 4, 4, 4, 4, 14},
                                                 {14, 17, 1, 2, 4, 8, 31},     {30, 1, 1, 14, 1, 1, 30},
                                                 {2, 6, 10, 18, 31, 2, 2},     {31, 16, 16, 30, 1, 1, 30},
                                                 {14, 16, 16, 30, 17, 17, 14}, {31, 1, 2, 4, 8, 8, 8},
                                                 {14, 17, 17, 14, 17, 17, 14}, {14, 17, 17, 15, 1, 1, 14}};
        int x = cx - (int(digits.size()) * (w + gap) - gap) / 2;
        for (char ch : digits) {
            if (ch == ':') {
                for (int j : {2, 5}) {
                    box(x + w / 2 - w / 10, cy - h / 2 + j * h / 7, std::max(1, w / 5), std::max(1, h / 7), c);
                }
            } else if (ch == '/') {
                line(x, cy + h / 2, x + w - 1, cy - h / 2, c);
            } else if (ch >= '0' && ch <= '9') {
                for (int row = 0; row < 7; row++) {
                    for (int col = 0; col < 5; col++) {
                        if (rows[ch - '0'][row] & (16 >> col)) {
                            box(x + col * w / 5, cy - h / 2 + row * h / 7, (col + 1) * w / 5 - col * w / 5,
                                (row + 1) * h / 7 - row * h / 7, c);
                        }
                    }
                }
            }
            x += w + gap;
        }
    }

    void brackets(int x, int t, int w, int h) {
        const int p = app.preferences.animations && app.s.GetTicks() - app.lite.changed < 100 ? 2 : 1;
        for (int i : {0, 1}) {
            for (int j : {0, 1}) {
                const int a = x + (i ? w - 2 + p : -p), b = t + (j ? h - 2 + p : -p);
                box(a - (i ? 6 : 0) - 1, b - 1, 10, 4, white);
                box(a - 1, b - (j ? 6 : 0) - 1, 4, 10, white);
                box(a - (i ? 6 : 0), b, 8, 2, accent);
                box(a, b - (j ? 6 : 0), 2, 8, accent);
            }
        }
    }

    void header(int t, int height) {
        for (int i = 0; i < height; i++) {
            box(0, t + i, 256, 1, app.blend(accent, white, (height - i) * (height == 24 ? 47 : 24) / height));
        }
        box(0, t + height - 1, 256, 1, app.blend(accent, ink, 25));
    }

    void grid(bool lower) {
        const int stride = lower ? 48 : 16;
        box(0, 0, 256, 192, {247, 247, 250});
        for (int i = 1; i < 192; i += 2) {
            box(0, i, 256, 1, {240, 241, 245});
        }
        for (int i = lower ? 32 : 0; i < 256; i += stride) {
            box(i, 0, 1, 192, lower ? Color{183, 184, 199} : Color{225, 226, 234});
        }
        for (int j = lower ? 24 : 0; j < 192; j += stride) {
            box(0, j, 256, 1, lower ? Color{183, 184, 199} : Color{225, 226, 234});
        }
    }

    void spinner(const char* left, const char* right, int first, int second, int selected) {
        for (int i = 0; i < 2; i++) {
            int x = 95 + 66 * i;
            text(i ? right : left, x, 154, 10, 56);
            frame(x - 24, 64, 48, 48, grey, help);
            display_digits(two(i ? second : first), x, 88, 5, white);
            for (int dir : {-1, 1}) {
                bevel(x - 24, 74 + dir * 39, 48, 28);
                for (int j = 0; j < 10; j++) {
                    int t = 88 + dir * (45 - j);
                    auto c = i == selected ? accent : grey;
                    box(x - j, t, 3, 2, c);
                    box(x + j - 2, t, 3, 2, c);
                }
            }
            if (i == selected) {
                brackets(x - 24, 64, 48, 48);
            }
        }
    }

    static std::string two(int n) { return (n < 10 ? "0" : "") + std::to_string(n); }
};

namespace liteui {
constexpr SDL_Rect home[] = {{32, 24, 192, 45}, {32, 72, 94, 45},   {130, 72, 94, 45}, {32, 120, 192, 45},
                             {0, 168, 24, 24},  {118, 170, 20, 21}, {232, 168, 24, 24}};
constexpr Color tones[] = {{187, 29, 146}, {29, 66, 201}, {25, 177, 44}, {212, 179, 16}};
constexpr const char* groups[] = {"Options", "Clock", "User", "Touch Screen"};
constexpr const char* descriptions[] = {"Change other settings.", "Change date, time, and alarm settings.",
                                        "Enter user information.", "Check the Touch Screen."};
constexpr SDL_Point targets[] = {{32, 32}, {224, 160}, {128, 96}};
constexpr const char* keys = "1234567890qwertyuiopasdfghjkl-zxcvbnm.,?";

inline SDL_Rect key_rect(int i) {
    if (i < 40) {
        return {9 + 24 * (i % 10), 60 + 21 * (i / 10), 22, 19};
    }
    return {9 + 80 * (i - 40), 144, 78, 19};
}

inline SDL_Rect node(int group, int sub) {
    const int x = 32 + 48 * group;
    if (sub == 3) {
        return {x - 48, 72, 44, 44};
    }
    return {x + (sub == 2 ? 48 : 0), sub < 0 ? 120 : sub == 1 ? 24 : 72, 44, 44};
}
}

bool App::lite_home() const {
    return world_visible() && world().lite && !o.game_menu && settings.page == Page::Library && home_menu &&
           !lite.more && !he.preview && !he.open && !chat_open && !music_open && !vt.open;
}

bool App::lite_settings() const {
    return world_visible() && world().lite && !o.game_menu && settings.page == Page::Settings && !lite.all_settings;
}

void App::lite_panel(SDL_Renderer* r, int y, bool lower) {
    const Color accent = preferences.lite_accent >= 0 && preferences.lite_accent < int(rgds::ds_colours.size())
                             ? rgds::ds_colours[size_t(preferences.lite_accent)].rgb
                             : Color{8, 206, 123};
    LiteDraw d{*this, r, y, accent};
    d.grid(lower);
    if (lite.mode != LiteState::Normal && !world_gallery()) {
        return lite_alarm_panel(d, lower);
    }
    if (!lower) {
        lite_clock(d);
    }
    if (lite_settings()) {
        lite_settings_panel(d, lower);
    } else if (lower) {
        lite_cards(d);
    }
}

void App::lite_clock(LiteDraw& d) {
    const auto tm = clock_now();
    const auto& who = active_profile();
    const Color faded{169, 171, 182}, sun{205, 49, 68}, sat{41, 101, 185};
    d.header(0, 16);
    for (int x : {144, 176, 208, 224, 240}) {
        d.box(x, 0, 1, 16, blend(d.accent, d.ink, 20));
    }
    const Color type = blend(d.ink, d.white, 95);
    d.text(who.ds_name.empty() ? who.name : who.ds_name, 3, 8, 10, 138, type, true);
    d.number(d.two(tm.tm_hour) + ":" + d.two(tm.tm_min), 160, 8, type, 5, 7, 1);
    d.number(d.two(tm.tm_mon + 1) + "/" + d.two(tm.tm_mday), 192, 8, type, 5, 7, 1);
    d.frame(210, 2, 12, 12, d.ink, d.white);
    d.frame(212, 4, 8, 5, d.grey, d.light);
    d.frame(212, 8, 8, 5, d.grey, {245, 189, 95});
    d.frame(226, 2, 11, 12, d.ink, d.white);
    d.text("M", 232, 9, 10, 10, d.ink);
    d.frame(242, 5, 12, 7, d.ink, d.paper);
    d.box(254, 7, 1, 3, d.ink);
    int percent = hardware.battery < 0 ? 100 : std::clamp(hardware.battery, 0, 100);
    d.box(243, 6, (percent + 9) * 10 / 109, 5, percent < 16 ? sun : d.accent);
    // The common clock and calendar clear one row for the Settings strip.
    d.offset = 2;
    if (lite_settings()) {
        const int tick = preferences.animations && lite.entered
                             ? int(std::min<Uint32>(s.GetTicks() - lite.entered, 3000) * 60 + 500) / 1000
                             : 180;
        d.offset -= std::clamp(tick - 116, 0, 4) * 4;
    }
    // The square dial and the calendar share a 16 px ruling.
    d.frame(16, 46, 96, 96, d.ink, d.paper);
    for (int i = 1; i < 6; i++) {
        d.box(16 + 16 * i, 47, 1, 94, d.light);
        d.box(17, 46 + 16 * i, 94, 1, d.light);
    }
    d.display_digits("12", 62, 59, 3, faded);
    d.display_digits("3", 102, 94, 3, faded);
    d.display_digits("6", 64, 128, 3, faded);
    d.display_digits("9", 26, 94, 3, faded);
    constexpr double tau = 6.283185307179586;
    for (int i = 0; i < 12; i++) {
        if (i % 3) {
            double a = i * tau / 12;
            d.box(62 + int(std::lround(40 * std::sin(a))), 92 - int(std::lround(40 * std::cos(a))), 4, 4, d.grey);
        }
    }
    auto hand = [&](double turn, int radius, int width, Color c) {
        d.line(64, 94, 64 + int(std::lround(radius * std::sin(turn * tau))),
               94 - int(std::lround(radius * std::cos(turn * tau))), c, width);
    };
    hand((tm.tm_hour + tm.tm_min / 60.) / 12, 25, 2, d.ink);
    hand(tm.tm_min / 60., 40, 1, d.ink);
    hand(tm.tm_sec / 60., -12, 1, sun);
    hand(tm.tm_sec / 60., 41, 1, d.accent);
    d.box(62, 92, 5, 5, d.ink);
    d.number(d.two(tm.tm_mon + 1) + "/" + std::to_string(tm.tm_year + 1900), 184, 37, d.ink, 5, 8, 2);
    const int first = (tm.tm_wday + 36 - tm.tm_mday) % 7;
    auto end = tm;
    end.tm_mon++;
    end.tm_mday = 0;
    end.tm_hour = 12;
    end.tm_isdst = -1;
    std::mktime(&end);
    const int rowHeight = first + end.tm_mday > 35 ? 13 : 16;
    constexpr const char* days[] = {"Su", "Mo", "Tu", "We", "Th", "Fr", "Sa"};
    for (int col = 0; col < 7; col++) {
        const int x = 128 + col * 16;
        const Color bg = col == 0 ? sun : col == 6 ? sat : Color{92, 97, 126};
        d.box(x, 46, 16, 16, bg);
        d.box(x, 46, 1, 16, d.grey);
        d.text(days[col], x + 8, 54, 8, 16, d.white);
        for (int row = 0; row < (rowHeight == 13 ? 6 : 5); row++) {
            const int day = 1 + row * 7 + col - first, t = 62 + row * rowHeight;
            d.frame(x, t, 17, rowHeight + 1, d.grey,
                    day == tm.tm_mday      ? blend(d.accent, d.white, 56)
                    : col == 0 || col == 6 ? blend(bg, d.white, 78)
                                           : d.paper);
            if (day == tm.tm_mday) {
                for (int j = 2; j < 15; j += 2) {
                    d.box(x + j, t + 2, 1, 1, d.accent);
                    d.box(x + j, t + rowHeight - 2, 1, 1, d.accent);
                }
                for (int j = 2; j < rowHeight - 1; j += 2) {
                    d.box(x + 2, t + j, 1, 1, d.accent);
                    d.box(x + 14, t + j, 1, 1, d.accent);
                }
            }
            if (day > 0 && day <= end.tm_mday) {
                d.number(std::to_string(day), x + 8, t + rowHeight / 2, d.ink, 5, 7, 1);
            }
        }
    }
    d.offset = 0;
}

void App::lite_cards(LiteDraw& d) {
    using namespace liteui;
    for (int i = 0; i < 4; i++) {
        auto b = home[i];
        d.bevel(b.x, b.y, b.w, b.h);
        for (int v = 2; v < 43; v++) {
            d.box(b.x + 2, b.y + v, i == 0 || i == 3 ? 43 : b.w - 4, 1, blend(d.paper, d.grey, v * 60 / 43));
        }
        if (i == 0 || i == 3) {
            const bool ds = i == 0;
            const auto& last = summary.groups[0].last_game;
            d.box(77, b.y + 1, 1, 43, d.grey);
            if (summary_ready && last && last->system == (ds ? "nds" : "gba")) {
                game_icon(d.r, *last, d.px(39), d.y + d.px(b.y + 6), 80);
                d.text(last->title, 150, b.y + 17, 11, 137);
                d.text(ds ? "Nintendo DS" : "Game Boy Advance", 150, b.y + 30, 9, 137, d.grey);
            } else {
                const int t = b.y + 13;
                d.frame(ds ? 43 : 39, t, ds ? 24 : 32, 20, d.grey, d.light);
                d.box(ds ? 45 : 41, t + 3, ds ? 20 : 28, 14, d.paper);
                d.box(ds ? 43 : 39, t, ds ? 24 : 32, 4, d.grey);
                d.text(ds ? "DS" : "GBA", 55, t + 10, 9, 26, d.grey);
                d.text(ds ? "There is no DS Card" : "There is no Game Pak", 150, b.y + 17, 11, 140, d.grey);
                d.text("inserted.", 150, b.y + 30, 11, 140, d.grey);
            }
        }
    }
    // A narrow pixel wordmark with a tiny face in the O.
    static constexpr unsigned letters[][7] = {
        {30, 17, 17, 30, 16, 16, 16}, {14, 4, 4, 4, 4, 4, 14},      {15, 16, 16, 16, 16, 16, 15},
        {31, 4, 4, 4, 4, 4, 4},       {31, 17, 27, 17, 21, 17, 31}, {15, 16, 16, 16, 16, 16, 15},
        {17, 17, 17, 31, 17, 17, 17}, {14, 17, 17, 31, 17, 17, 17}, {31, 4, 4, 4, 4, 4, 4}};
    for (int i = 0; i < 9; i++) {
        for (int row = 0; row < 7; row++) {
            for (int j = 0; j < 5; j++) {
                if (letters[i][row] & (16 >> j)) {
                    d.box(39 + 9 * i + j * 8 / 5, 87 + row * 11 / 7, (j + 1) * 8 / 5 - j * 8 / 5,
                          (row + 1) * 11 / 7 - row * 11 / 7, d.ink);
                }
            }
        }
    }
    d.frame(132, 74, 90, 15, d.grey, d.white);
    d.text("DS Download Play", 177, 81, 10, 89);
    auto handheld = [&](int x, int t, bool solid) {
        d.frame(x, t, 17, 17, d.ink, d.white);
        d.frame(x + 3, t + 1, 11, 7, d.ink, solid ? d.ink : d.light);
        d.box(x, t + 8, 17, 1, d.ink);
        d.frame(x + 4, t + 9, 9, 7, d.ink, solid ? d.ink : d.light);
        d.box(x + 1, t + 12, 3, 1, d.ink);
        d.box(x + 2, t + 11, 1, 3, d.ink);
        d.box(x + 14, t + 11, 2, 2, d.ink);
    };
    handheld(148, 92, true);
    handheld(182, 92, false);
    for (int j = 0; j < 4; j++) {
        d.box(167 + 4 * j, 99 - 2 * j, 1, 3 + 4 * j, d.ink);
    }
    for (int x : {109, 207}) {
        d.frame(x, 102, 15, 15, d.ink, d.white);
        d.box(x + 1, 103, 13, 6, d.ink);
        for (int j = 0; j < 3; j++) {
            d.box(x + 3 + j * 4, 111, 2, 4, d.ink);
            d.line(x + 3 + j * 4, 104, x + 7, 108, d.white);
        }
    }
    d.box(0, 168, 256, 1, d.grey);
    if (!lite_settings()) {
        handheld(120, 172, true);
    }
    for (int i = 0; i < 8; i++) {
        const double a = i * 0.785398;
        d.line(12 + int(6 * cos(a)), 180 + int(6 * sin(a)), 12 + int(9 * cos(a)), 180 + int(9 * sin(a)), d.grey);
    }
    d.frame(9, 177, 7, 7, d.grey, d.white);
    for (int i = -7; i <= 7; i++) {
        int radius = int(std::sqrt(49 - i * i));
        d.box(244 - radius, 180 + i, 2 * radius + 1, 1, d.grey);
        if (std::abs(i) <= 5) {
            int inner = int(std::sqrt(25 - i * i));
            d.box(244 - inner, 180 + i, 2 * inner + 1, 1, d.paper);
        }
    }
    d.box(244, 176, 1, 5, d.ink);
    d.box(240, 187, 2, 2, d.grey);
    d.box(247, 187, 2, 2, d.grey);
    d.box(244, 180, 4, 1, d.ink);
    d.line(237, 175, 240, 172, d.grey, 2);
    d.line(247, 172, 250, 175, d.grey, 2);
    auto b = home[lite.home];
    if (lite.home == 5) {
        b = {119, 171, 19, 19};
    } else if (lite.home >= 4) {
        b.x += 3;
        b.y += 3;
        b.w -= 6;
        b.h -= 6;
    }
    d.brackets(b.x, b.y, b.w, b.h);
}

void App::lite_settings_panel(LiteDraw& d, bool lower) {
    using namespace liteui;
    const auto now = s.GetTicks();
    const int elapsed = preferences.animations && lite.entered ? int(std::min<Uint32>(now - lite.entered, 3000)) : 3000;
    const int age = preferences.animations && lite.branch_at ? int(std::min<Uint32>(now - lite.branch_at, 500)) : 500;
    const bool returning = lite.closing >= 0 && age < 150;
    int g = lite.group, n = returning ? lite.closing : lite.sub;
    // Use the first off-centre Home icon as tick zero. Time is independent
    // of the host refresh rate. The LCD moves in whole 60 Hz steps.
    const int tick = (elapsed * 60 + 500) / 1000;
    const int step = (age * 60 + 500) / 1000;
    const int spread = returning ? std::max(0, 4 - step) : n >= 0 ? std::min(4, step) : 0;

    auto tile = [&](int x, int t, int i, int k, bool faint) {
        Color c = faint ? blend(tones[i], d.white, i == g ? 62 : 92) : tones[i];
        if (faint) {
            d.frame(x, t, 46, 46, d.light, d.paper);
        } else {
            d.bevel(x, t, 46, 46);
        }
        ++x;
        ++t;
        d.frame(x + 2, t + 2, 40, 40, blend(c, d.ink, 16), c);
        auto white = d.white;
        auto circle = [&](int cx, int cy, int radius, int weight = 2) {
            for (int j = -radius; j <= radius; j++) {
                for (int a = -radius; a <= radius; a++) {
                    int q = a * a + j * j;
                    if (q <= radius * radius && q >= (radius - weight) * (radius - weight)) {
                        d.box(x + cx + a, t + cy + j, 1, 1, white);
                    }
                }
            }
        };
        if (i == 0 && k == 0) {
            circle(22, 22, 15);
            for (int j = -13; j <= 13; j++) {
                int a = int(std::round(7 * std::sqrt(1 - j * j / 196.0)));
                for (int dir : {-1, 1}) {
                    d.box(x + 21 + dir * a, t + 22 + j, 2, 1, white);
                }
            }
            for (int j : {-7, 0, 7}) {
                d.box(x + (j ? 10 : 8), t + 21 + j, j ? 25 : 29, 2, white);
            }
        } else if (i == 0 && k == 1) {
            // Start-up arrow.
            d.frame(x + 25, t + 7, 11, 30, white, c);
            d.frame(x + 26, t + 8, 9, 28, white, c);
            d.box(x + 7, t + 20, 18, 5, white);
            for (int j = 0; j < 9; j++) {
                d.box(x + 20 + j, t + 14 + j, 1, 17 - 2 * j, white);
            }
        } else if (i == 0 && k == 2) {
            for (int row = -11; row <= 11; ++row) {
                int half = 10 + std::min(7, (11 - std::abs(row)) * 2);
                d.box(x + 22 - half, t + 22 + row, 2 * half + 1, 1, white);
                if (std::abs(row) <= 9) {
                    d.box(x + 24 - half, t + 22 + row, 2 * half - 3, 1, c);
                }
            }
            d.box(x + 16, t + 17, 13, 11, white);
            d.box(x + 7, t + 21, 7, 2, white);
            d.box(x + 10, t + 19, 2, 6, white);
            d.box(x + 31, t + 22, 2, 2, white);
            d.box(x + 34, t + 20, 2, 2, white);
        } else if (i == 1 && k == 1) {
            d.frame(x + 8, t + 8, 29, 27, white, c);
            d.box(x + 9, t + 11, 27, 2, white);
            for (int a = 11; a < 35; a += 4) {
                for (int b = 15; b < 33; b += 4) {
                    d.box(x + a, t + b, 2, 2, white);
                }
            }
            for (int j = 0; j < 9; j++) {
                d.box(x + 36 - j, t + 26 + j, j + 2, 1, c);
            }
            d.line(x + 28, t + 34, x + 36, t + 26, white, 2);
        } else if (i == 1 && (k == 0 || k == 2)) {
            int radius = k == 0 ? 11 : 15;
            circle(22, 23, radius, radius + 1);
            d.box(x + 21, t + 26 - radius, 2, radius - 2, c);
            d.box(x + 21, t + 22, 8, 2, c);
            if (k == 0) {
                d.line(x + 6, t + 14, x + 13, t + 7, white, 4);
                d.line(x + 27, t + 7, x + 34, t + 14, white, 4);
                d.line(x + 10, t + 35, x + 14, t + 31, white, 3);
                d.line(x + 27, t + 31, x + 31, t + 35, white, 3);
                d.box(x + 20, t + 7, 5, 3, white);
            }
        } else if (i == 2 && k == 1) {
            for (int a = 11; a <= 29; a += 6) {
                for (int b = 11; b <= 29; b += 6) {
                    d.box(x + a, t + b, 4, 4, white);
                }
            }
        } else if (i == 2 && k == 0) {
            // A name tag and speech balloon beside a profile.
            d.box(x + 4, t + 9, 7, 2, white);
            d.box(x + 10, t + 10, 2, 9, white);
            d.line(x + 10, t + 18, x + 15, t + 22, white, 2);
            d.line(x + 15, t + 22, x + 10, t + 24, white, 2);
            d.box(x + 10, t + 25, 2, 11, white);
            d.box(x + 4, t + 35, 8, 2, white);
            d.box(x + 18, t + 14, 22, 7, white);
            for (int a = 20; a < 39; a += 4) {
                d.box(x + a, t + 16, 2, 2, c);
            }
            d.line(x + 15, t + 24, x + 20, t + 20, white, 2);
        } else if (i == 2 && k == 2) {
            for (int j = -7; j <= 7; j++) {
                int a = 15 - std::max(0, std::abs(j) - 3);
                d.box(x + 22 - a, t + 13 + j, 2 * a + 1, 1, white);
                if (std::abs(j) < 6) {
                    d.box(x + 24 - a, t + 13 + j, 2 * a - 3, 1, c);
                }
            }
            for (int a = 12; a <= 32; a += 4) {
                for (int b : {10, 14}) {
                    d.box(x + a, t + b, 2, 2, white);
                }
            }
            d.line(x + 29, t + 19, x + 25, t + 24, white, 2);
            circle(21, 28, 5);
            for (int dir : {-1, 1}) {
                d.line(x + 21 + dir * 3, t + 32, x + 21 + dir * 9, t + 37, white, 2);
            }
        } else if (i == 2 && k == 3) {
            d.box(x + 7, t + 35, 31, 2, white);
            d.frame(x + 11, t + 25, 23, 11, white, c);
            d.box(x + 12, t + 26, 21, 4, white);
            d.box(x + 19, t + 15, 6, 11, white);
            d.box(x + 21, t + 16, 2, 9, c);
            circle(22, 10, 4);
            d.box(x + 22, t + 5, 2, 3, white);
            for (int dir : {-1, 1}) {
                for (int a : {9, 15}) {
                    d.line(x + 22 + dir * 8, t + a, x + 22 + dir * 10, t + a + (a == 9 ? -2 : 2), white, 2);
                }
            }
        } else if (i == 0) {
            circle(14, 14, 8, 7);
            d.line(x + 14, t + 14, x + 33, t + 33, white, 5);
            d.line(x + 5, t + 5, x + 13, t + 13, c, 4);
            d.box(x + 33, t + 33, 2, 2, c);
        } else if (i == 1) {
            d.frame(x + 15, t + 9, 22, 20, white, c);
            d.box(x + 15, t + 12, 22, 2, white);
            for (int a = 18; a <= 33; a += 4) {
                for (int b = 16; b < 27; b += 4) {
                    d.box(x + a, t + b, 2, 2, white);
                }
            }
            for (int a = -10; a <= 10; a++) {
                for (int b = -10; b <= 10; b++) {
                    if (a * a + b * b <= 100) {
                        d.box(x + 15 + a, t + 26 + b, 1, 1, a * a + b * b <= 81 ? white : c);
                    }
                }
            }
            d.box(x + 14, t + 19, 2, 8, c);
            d.box(x + 14, t + 26, 6, 2, c);
        } else if (i == 2) {
            circle(22, 14, 7);
            d.box(x + 19, t + 19, 7, 4, c);
            for (int sign : {-1, 1}) {
                d.line(x + 21 + sign * 4, t + 19, x + 21 + sign * 12, t + 24, white, 2);
                d.box(x + 21 + sign * 12, t + 24, 2, 13, white);
                d.box(x + 21 + sign * 7, t + 28, 2, 9, white);
            }
            d.box(x + 10, t + 36, 25, 1, white);
        } else {
            circle(22, 22, 8);
            d.box(x + 4, t + 21, 36, 2, white);
            d.box(x + 21, t + 4, 2, 36, white);
            d.box(x + 20, t + 20, 5, 5, white);
        }
    };
    const bool testing = lite.editor == LiteState::Touch;
    const int phase = preferences.animations ? int(std::min<Uint32>(now - lite.editor_at, 500) * 60 + 500) / 1000 : 30;
    const int progress = lite.leaving ? std::max(0, 23 - phase) : phase;
    if (tick < 104) {
        if (lower && tick < 29) {
            lite_cards(d);
            if (tick > 4) {
                alpha_round(d.r, 0, d.y, 640, 480, 0, d.paper, std::min(255, (tick - 4) * 11));
            }
            const int top = 172 - 7 * tick;
            d.frame(120, top, 17, 17, d.grey, d.paper);
            d.frame(123, top + 1, 11, 7, d.grey, d.light);
            d.frame(124, top + 9, 9, 7, d.grey, d.light);
            d.box(120, top + 8, 17, 1, d.grey);
            d.box(121, top + 12, 3, 1, d.grey);
            d.box(122, top + 11, 1, 3, d.grey);
            d.box(134, top + 11, 2, 2, d.grey);
        }
        return;
    }
    if (!lower) {
        // The overview stays underneath the group card. Both slide from
        // below the hinge, with the group card sitting one title line lower.
        if (tick < 110) {
            return;
        }
        d.offset = std::max(0, 64 - (tick - 109) * 5) - 16;
        d.frame(0, 144, 256, 64, d.grey, d.paper);
        d.offset += 8;
        d.bevel(2, 146, 44, 44);
        d.frame(8, 151, 32, 33, d.grey, d.white);
        d.frame(13, 154, 22, 12, d.grey, d.light);
        d.frame(13, 169, 22, 12, d.grey, d.light);
        d.box(9, 175, 3, 1, d.grey);
        d.box(10, 174, 1, 3, d.grey);
        d.box(36, 175, 1, 1, d.grey);
        d.box(38, 173, 1, 1, d.grey);
        d.box(9, 167, 30, 1, d.grey);
        d.offset -= 8;
        d.box(48, 160, 206, 44, d.help);
        d.text("Settings", 50, 152, 10, 200, d.ink, true);
        d.text("Change system settings here. Select", 51, 174, 10, 200, d.white, true);
        d.text("the setting you'd like to change.", 51, 188, 10, 200, d.white, true);
        if (n >= 0 || testing) {
            d.offset = std::clamp(returning ? step * 10 : 50 - step * 10, 0, 48);
            if (testing) {
                d.offset = std::clamp(48 - (progress - 6) * 6, 0, 48);
            }
            d.frame(0, 144, 256, 48, d.grey, d.paper);
            tile(2, 146, g, -1, false);
            d.box(48, 160, 206, 30, d.help);
            if (testing) {
                d.text("Touch Screen", 50, 152, 10, 200, d.ink, true);
                d.text("To check the Touch Screen, tap the", 51, 168, 10, 200, d.white, true);
                d.text("center of each mark with the stylus.", 51, 182, 10, 200, d.white, true);
            } else if (lite.editor != LiteState::None || lite.mode == LiteState::EditAlarm) {
                static constexpr const char* names[] = {"Alarm",       "Language",    "Start-up Mode", "GBA Screen",
                                                        "Date Format", "Time Format", "Nickname",      "Colour",
                                                        "Message",     "Birthday"};
                static constexpr const char* hints[] = {"Set the alarm time.",
                                                        "Select the language for DS games.",
                                                        "Choose how DS games start.",
                                                        "Choose the GBA game screen.",
                                                        "Choose a menu date format.",
                                                        "Choose a menu time format.",
                                                        "Enter a name of up to 10 characters.",
                                                        "Select your favourite colour.",
                                                        "Enter a local message. 18 characters.",
                                                        "Set your birthday."};
                tile(2, 146, g, n, false);
                d.text(names[lite.editor], 50, 152, 10, 200, d.ink, true);
                d.text(hints[lite.editor], 51, 175, 10, 200, d.white, true);
            } else {
                d.text(groups[g], 50, 152, 10, 200, d.ink, true);
                d.text(descriptions[g], 51, 175, 10, 200, d.white, true);
            }
        }
        d.offset = 0;
        return;
    }
    const int travel = std::clamp((tick - 104) * 2, 0, 24);
    if (travel) {
        d.header(0, travel);
        d.header(192 - travel, travel);
    }
    if (lite.editor != LiteState::None && (!testing || progress >= 5)) {
        return lite_edit_panel(d, progress);
    }
    // The wrench rises by itself, followed by a train of three tiles.
    // Each moves at eight native pixels per tick until it reaches its slot.
    const int lift = std::max(0, 24 - 8 * (tick - 104));
    for (int i = 3; i >= 0; i--) {
        const int dx = std::clamp(8 * (tick - 108), 0, 48 * i);
        if (i && dx <= 48 * (i - 1)) {
            continue;
        }
        int rise = testing ? progress * (i == 3 ? 22 : 12) : 0;
        tile(32 + dx, 120 + lift - rise, i, -1, spread > 0);
    }
    if (testing) {
        alpha_round(d.r, 0, d.y + d.px(24), 640, d.px(144), 0, d.paper, progress * 54);
        d.button(32, 'B', "Quit");
        d.button(144, 'A', "Select");
        return;
    }
    auto b = node(g, -1);
    b.y += lift;
    if (spread > 0) {
        // The centre rises before its neighbours grow out from behind it.
        const int up = std::min(48, spread * 24);
        const int side = std::max(0, spread - 2) * 24;
        for (int j = g == 2 ? 3 : 2; j >= 0; j--) {
            if (j > 0 && !side) {
                continue;
            }
            const auto a = node(g, j);
            tile(b.x + (a.x - b.x) * side / 48, 120 - up - (j == 1 ? side : 0), g, j, false);
        }
        b.y -= returning ? std::max(0, 48 - step * 24) : up;
        if (spread == 4) {
            b = node(g, n);
        }
    }
    d.brackets(b.x + 1, b.y + 1, b.w, b.h);
    // Footer labels enter after the tiles. Only the left label changes
    // when moving between the row and a submenu.
    d.offset = std::clamp((131 - tick) * 3, 0, 22);
    d.button(144, 'A', "Select");
    const bool swapping = age < 150 && (returning || lite.sub >= 0);
    if (swapping) {
        d.offset = std::max(d.offset, std::clamp(32 - std::abs(step - 4) * 8, 0, 22));
    }
    const bool back = swapping && step < 4 ? returning : lite.sub >= 0;
    d.button(32, 'B', back ? "Go back" : "Quit");
    d.offset = 0;
}

void App::lite_edit(LiteState::Editor editor) {
    using L = LiteState;
    lite.editor = editor;
    lite.editor_at = s.GetTicks();
    lite.leaving = lite.shift = false;
    lite.cursor = lite.error = 0;
    lite.choices.clear();
    lite.text.clear();
    const auto& who = active_profile();
    switch (editor) {
    case L::Language:
        lite.choices = ds_language_names();
        lite.choices.push_back("Same as menu");
        lite.cursor = ds_language_chosen(who.ds_language) ? ds_language() : 6;
        break;
    case L::Startup:
        lite.choices = {"Default", "Continue", "Ask each time", "Start over"};
        lite.cursor = system_view("nds").start + 1;
        break;
    case L::Gba:
        lite.choices = {"Upper Screen", "Lower Screen"};
        lite.cursor = system_view("gba").second == 2;
        break;
    case L::Date:
        lite.choices.assign(date_format_names.begin(), date_format_names.end());
        lite.cursor = system_preferences.date_format;
        break;
    case L::Time:
        lite.choices.assign(time_format_names.begin(), time_format_names.end());
        lite.cursor = system_preferences.time_format;
        break;
    case L::Name:
        lite.text = who.ds_name;
        break;
    case L::Message:
        lite.text = fields(o.player / "ds.ini")["message"];
        break;
    case L::Birthday:
        lite.birthday = ds_birthday();
        if (!lite.birthday.set()) {
            lite.birthday = {1, 1};
        }
        break;
    case L::Colour:
        lite.cursor = preferences.lite_accent < 0 ? 16 : std::min(preferences.lite_accent, 16);
        break;
    default:
        break;
    }
    sound_intent(MenuCue::Open);
    dirty = true;
}

namespace liteui {
inline SDL_Rect choice(int i, int count, bool gba) {
    if (gba) {
        return {143, 48 + i * 64, 98, 34};
    }
    if (count == 17) {
        return i == 16 ? SDL_Rect{163, 123, 78, 24} : SDL_Rect{24 + 32 * (i % 4), 36 + 32 * (i / 4), 24, 24};
    }
    if (count == 2) {
        return {16 + 116 * i, 62, 108, 68};
    }
    int y = 96 - ((count + 1) / 2) * 16 + i / 2 * 32;
    if (i == count - 1 && count % 2) {
        return {76, y, 104, 26};
    }
    return {20 + 112 * (i % 2), y, 104, 26};
}

inline std::string key_name(int i, bool shift) {
    if (i >= 40) {
        return i == 40 ? "Shift" : i == 41 ? "Space" : "Delete";
    }
    char ch = keys[i];
    return std::string(1, shift ? char(std::toupper(ch)) : ch);
}
}

void App::lite_edit_panel(LiteDraw& d, int step) {
    using L = LiteState;
    const auto e = lite.editor;
    const int n = lite.cursor;
    if (e == L::Touch) {
        int fine = std::clamp(step - 5, 0, 8);
        d.box(0, 24, 256, 144, d.paper);
        auto grid = blend(d.paper, d.light, fine * 12);
        for (int x = 0; x < 256; x += 16) {
            d.box(x, 24, 1, 144, grid);
        }
        for (int y = 32; y < 168; y += 16) {
            d.box(0, y, 256, 1, grid);
        }
        auto coarse = blend(d.light, d.paper, fine * 12);
        if (fine < 8) {
            for (int x = 32; x < 256; x += 48) {
                d.box(x, 24, 1, 144, coarse);
            }
            for (int y = 72; y < 168; y += 48) {
                d.box(0, y, 256, 1, coarse);
            }
        }
        if (lite.leaving ? step < 5 : step < 15) {
            d.offset = std::max(0, step - 11) * 5;
            d.button(32, 'B', "Quit");
            d.button(144, 'A', "Select");
            d.offset = 0;
        }
        if (step >= (lite.leaving ? 19 : 14)) {
            int cy = n == 1 ? 64 : 128;
            d.frame(32, cy - 16, 192, 33, grid, d.paper);
            if (n == 3) {
                d.text("Largest error  " + std::to_string(lite.error) + " px", 128, cy - 6, 10, 186);
                d.text("A Retry    B Finish", 128, cy + 7, 10, 186);
            } else {
                d.text("Press", 94, cy, 10, 35);
                for (int j = -5; j <= 5; j++) {
                    int radius = int(std::sqrt(32 - j * j));
                    d.box(116 - radius, cy + j, 2 * radius + 1, 1, d.help);
                }
                d.text("B", 116, cy + 1, 10, 10, d.white);
                d.text("to cancel.", 149, cy, 10, 60);
            }
        }
        if (n < 3 && step >= (lite.leaving ? 16 : 20)) {
            auto p = liteui::targets[n];
            if (lite.leaving) {
                p.y += std::max(0, 24 - step) * 21;
            } else {
                p.x -= std::max(0, 21 - step) * 16;
            }
            const Color red{193, 46, 59};
            d.box(p.x, 24, 1, 144, d.grey);
            if (p.y < 164) {
                d.box(0, p.y, 256, 1, d.grey);
                d.frame(p.x - 4, p.y - 4, 9, 9, red, d.white);
                d.box(p.x - 1, p.y - 1, 3, 3, red);
            }
        }
        return;
    }
    d.offset = std::max(0, 5 - step) * 24;
    if (e == L::Name || e == L::Message) {
        d.frame(10, 30, 236, 24, d.grey, d.white);
        if (lite.text.empty()) {
            d.box(17, 35, 1, 14, d.ink);
        } else {
            d.text(lite.text, 17, 42, 10, 221, d.ink, true);
        }
        for (int i = 0; i < 43; i++) {
            auto b = liteui::key_rect(i);
            d.bevel(b.x, b.y, b.w, b.h, i == 40 && lite.shift);
            d.text(liteui::key_name(i, lite.shift), b.x + b.w / 2, b.y + 10, 10, b.w - 2);
            if (i == n) {
                d.brackets(b.x, b.y, b.w, b.h);
            }
        }
    } else if (e == L::Birthday) {
        d.spinner("Month", "Day", lite.birthday.month, lite.birthday.day, n);
    } else {
        int count = e == L::Colour ? 17 : int(lite.choices.size());
        if (e == L::Gba) {
            d.bevel(24, 33, 98, 126);
            d.box(25, 94, 96, 3, d.grey);
            d.box(32, 125, 14, 4, d.grey);
            d.box(37, 120, 4, 14, d.grey);
            d.box(105, 125, 4, 4, d.grey);
            d.box(112, 120, 4, 4, d.grey);
            for (int i = 0; i < 2; i++) {
                int top = 42 + 64 * i;
                d.frame(48, top, 50, 42, d.grey, i == n ? d.help : d.light);
                if (i == n) {
                    d.text("GBA", 73, top + 22, 11, 44, d.white);
                }
                d.line(99, top + 21, 142, top + 21, i == n ? d.ink : d.grey);
                d.box(129, top + 19, 5, 5, i == n ? d.accent : d.grey);
            }
        }
        if (e == L::Colour) {
            d.bevel(12, 30, 144, 132);
        }
        for (int i = 0; i < count; i++) {
            auto b = liteui::choice(i, count, e == L::Gba);
            d.bevel(b.x, b.y, b.w, b.h);
            if (e == L::Colour && i < 16) {
                d.box(b.x + 2, b.y + 2, 20, 20, ds_colours[i].rgb);
            } else {
                int x = b.x + b.w / 2;
                d.text(e == L::Colour ? "Default" : lite.choices[i], x, b.y + b.h / 2 + 1, 10, b.w - 4);
            }
            if (i == n) {
                d.brackets(b.x, b.y, b.w, b.h);
            }
        }
        if (e == L::Colour) {
            d.text("Sample", 202, 55, 10, 78);
            d.bevel(180, 68, 44, 44);
            d.box(182, 70, 40, 40, n == 16 ? Color{8, 206, 123} : ds_colours[n].rgb);
        }
    }
    d.offset = 0;
    d.header(168, 24);
    d.button(32, 'B', "Cancel");
    const bool typing = e == L::Name || e == L::Message;
    d.button(144, typing ? 'Y' : 'A', typing ? "Done" : "Confirm");
}

void App::lite_edit_key(int code) {
    using L = LiteState;
    dirty = true;
    auto e = lite.editor;
    int& n = lite.cursor;
    const bool typing = e == L::Name || e == L::Message;
    if (lite.leaving) {
        lite.editor = L::None;
        lite.leaving = false;
        return;
    }
    if (code == 3 || code == 7) {
        if (e == L::Touch && preferences.animations) {
            lite.leaving = true;
            lite.editor_at = s.GetTicks();
        } else {
            lite.editor = L::None;
        }
        sound_intent(e == L::Touch ? MenuCue::Adjust : MenuCue::Back);
        return;
    }
    if (e == L::Touch) {
        if (n == 3 && (code == 2 || code == 4)) {
            lite_edit(e);
        }
        return;
    }
    if (code == 0 || code == 1 || code == 8 || code == 9) {
        int delta = code == 0 || code == 8 ? -1 : 1;
        if (e == L::Birthday) {
            auto& b = lite.birthday;
            if (code < 2) {
                n = code;
            } else if (n == 0) {
                b.month = 1 + (b.month + 11 - delta) % 12;
                b.day = std::min(b.day, DsBirthday::days_in(b.month));
            } else {
                int days = DsBirthday::days_in(b.month);
                b.day = 1 + (b.day + days - 1 - delta) % days;
            }
        } else {
            int count = typing ? 43 : e == L::Colour ? 17 : int(lite.choices.size());
            int cols = typing ? 10 : e == L::Colour ? 4 : 2;
            if (typing && code == 8 && n >= 40) {
                n = 31 + (n - 40) * 3;
            } else if (typing && code == 9 && n >= 30 && n < 40) {
                n = 40 + (n % 10) * 3 / 10;
            } else if (code < 2 || count == 2) {
                n = (n + delta + count) % count;
            } else {
                n = std::clamp(n + delta * cols, 0, count - 1);
            }
        }
        sound_intent(MenuCue::Adjust);
        return;
    }
    if (typing && code == 2) {
        if (n == 40) {
            lite.shift = !lite.shift;
        } else if (n == 42) {
            if (!lite.text.empty()) {
                auto pos = lite.text.size() - 1;
                while (pos && (lite.text[pos] & 0xc0) == 0x80) {
                    --pos;
                }
                lite.text.erase(pos);
            }
        } else if (std::count_if(lite.text.begin(), lite.text.end(),
                                 [](unsigned char ch) { return (ch & 0xc0) != 0x80; }) < (e == L::Name ? 10 : 18)) {
            lite.text += n == 41 ? " " : liteui::key_name(n, lite.shift);
        } else {
            sound_intent(MenuCue::Error);
            return;
        }
        sound_intent(MenuCue::Type);
        return;
    }
    if (code != 2 && code != 4 && !(typing && code == 12)) {
        return;
    }
    bool ok = true;
    switch (e) {
    case L::Language:
        ok = ds_ini_set(o.player / "ds.ini", "language", n == 6 ? "" : std::to_string(n));
        profiles.load(o.data);
        break;
    case L::Startup: {
        auto view = system_view("nds");
        view.start = n - 1;
        save_system_view("nds", view);
        ok = system_view("nds").start == n - 1;
        break;
    }
    case L::Gba: {
        auto view = system_view("gba");
        if ((view.second == 2) != (n == 1)) {
            view.second = n ? 2 : 0;
            save_system_view("gba", view);
        }
        ok = (system_view("gba").second == 2) == (n == 1);
        break;
    }
    case L::Date:
        save_date_format(n);
        ok = system_preferences.date_format == n;
        break;
    case L::Time:
        save_time_format(n);
        ok = system_preferences.time_format == n;
        break;
    case L::Colour:
        preferences.lite_accent = n == 16 ? -1 : n;
        remember_appearance();
        ok = preferences.lite_accent == (n == 16 ? -1 : n);
        break;
    case L::Birthday:
        save_ds_birthday(active_profile(), lite.birthday);
        ok = ds_birthday().text() == lite.birthday.text();
        break;
    case L::Name:
        while (!lite.text.empty() && lite.text.back() == ' ') {
            lite.text.pop_back();
        }
        if (lite.text.empty()) {
            sound_intent(MenuCue::Error);
            return;
        }
        profile_set_ds_name(active_profile(), lite.text);
        ok = active_profile().ds_name == lite.text;
        break;
    case L::Message:
        ok = ds_ini_set(o.player / "ds.ini", "message", lite.text);
        break;
    default:
        return;
    }
    if (ok) {
        lite.editor = L::None;
    } else {
        notify("Could not save settings.");
    }
    sound_intent(ok ? MenuCue::Confirm : MenuCue::Error);
}

void App::lite_edit_touch(int x, int y) {
    using L = LiteState;
    auto e = lite.editor;
    if (lite.leaving) {
        return;
    }
    if (e == L::Touch) {
        if (lite.cursor == 3) {
            action(x < 128 ? 2 : 3);
            return;
        }
        auto p = liteui::targets[lite.cursor];
        if (y >= 112 && y < 144 && lite.cursor != 1 && x >= 32 && x < 224) {
            action(3);
            return;
        }
        if (y >= 48 && y < 80 && lite.cursor == 1 && x >= 32 && x < 224) {
            action(3);
            return;
        }
        int dist = int(std::round(std::hypot(x - p.x, y - p.y)));
        if (dist > 16) {
            sound_intent(MenuCue::Error);
            return;
        }
        lite.error = std::max(lite.error, dist);
        ++lite.cursor;
        dirty = true;
        sound_intent(lite.cursor == 3 ? MenuCue::Confirm : MenuCue::Type);
        return;
    }
    if (y >= 168) {
        action(x < 128 ? 3 : 4);
        return;
    }
    if (e == L::Birthday) {
        if (x >= 67 && x < 189 && y >= 35 && y < 141) {
            lite.cursor = x >= 128;
            if (y < 64 || y >= 112) {
                action(y < 64 ? 8 : 9);
            }
            dirty = true;
        }
        return;
    }
    if (e == L::Gba && x >= 24 && x < 122 && y >= 33 && y < 159) {
        lite.cursor = y >= 96;
        dirty = true;
        sound_intent(MenuCue::Adjust);
        return;
    }
    bool typing = e == L::Name || e == L::Message;
    int count = typing ? 43 : e == L::Colour ? 17 : int(lite.choices.size());
    for (int i = 0; i < count; i++) {
        auto b = typing ? liteui::key_rect(i) : liteui::choice(i, count, e == L::Gba);
        if (x >= b.x && x < b.x + b.w && y >= b.y && y < b.y + b.h) {
            lite.cursor = i;
            dirty = true;
            if (typing) {
                action(2);
            } else {
                sound_intent(MenuCue::Adjust);
            }
            return;
        }
    }
}

void App::lite_open_alarm() {
    lite.edit = lite.alarm;
    lite.field = 0;
    lite.mode = LiteState::EditAlarm;
}

void App::lite_alarm_panel(LiteDraw& d, bool lower) {
    auto stamp = [&](int mins) {
        return d.two(mins / 60) + ":" + d.two(mins % 60);
    };
    if (lite.mode == LiteState::EditAlarm) {
        if (!lower) {
            lite_clock(d);
            if (lite_settings()) {
                lite_settings_panel(d, false);
            }
            return;
        }
        d.header(0, 24);
        d.header(168, 24);
        d.spinner("Hour", "Minute", lite.edit / 60, lite.edit % 60, lite.field);
        d.box(126, 80, 4, 4, d.grey);
        d.box(126, 92, 4, 4, d.grey);
        d.text("Keep open for alarm", 193, 13, 10, 119, d.ink);
        d.button(32, 'B', "Cancel");
        d.button(144, 'A', "Set");
        return;
    }
    const bool ask = lite.mode == LiteState::AskAlarm;
    if (ask && !lower) {
        return lite_clock(d);
    }
    if (!ask) {
        d.box(0, 0, 256, 192, {8, 8, 24});
    }
    if (!lower) {
        const auto tm = clock_now();
        int left = int(std::max<std::time_t>(0, lite.deadline - std::time(nullptr)));
        d.text("Current Time", 128, 21, 12, 170, d.white);
        d.display_digits(stamp(tm.tm_hour * 60 + tm.tm_min), 128, 54, 6, d.white);
        d.text("Alarm Setting", 128, 100, 12, 170, d.white);
        d.display_digits(stamp(lite.alarm), 128, 132, 6, d.white);
        d.text("Time Remaining", 88, 175, 11, 97, d.white);
        d.number(stamp(left / 60) + ":" + d.two(left % 60), 173, 175, d.white, 6, 10);
        return;
    }
    d.header(0, 24);
    d.header(168, 24);
    for (int layer = 0; layer < 4; layer++) {
        for (int row = layer; row < 66 - layer; row++) {
            const int inset = std::max(layer, 6 + layer - std::min(row, 65 - row));
            d.box(27 + inset, 62 + row, 202 - 2 * inset, 1,
                  layer == 0   ? d.ink
                  : layer == 3 ? d.help
                               : Color{246, 157, 79});
        }
    }
    if (ask) {
        d.text("The alarm has been set for " + stamp(lite.alarm) + ".", 40, 89, 11, 178, d.white, true);
        d.text("Would you like to turn the alarm on?", 40, 102, 11, 178, d.white, true);
    } else {
        d.text(lite.mode == LiteState::Ring ? "Time's up!" : "Would you like to turn the", 63, 89, 11, 158, d.white,
               true);
        d.text("alarm off?", 63, 102, 11, 152, d.white, true);
    }
    d.button(32, 'B', ask ? "No" : "Edit");
    d.button(144, 'A', "Yes");
}

void App::lite_slot(const std::string& system) {
    const auto& last = summary.groups[0].last_game;
    if (summary_ready && last && last->system == system) {
        home_selected = last_played_tile;
        return open_category();
    }
    auto at = std::find(listed_systems.begin(), listed_systems.end(), system);
    if (!library_ready || at == listed_systems.end()) {
        notify(!library_ready ? "Preparing games…" : "No Game Boy Advance games found");
        return sound_intent(MenuCue::Error);
    }
    home_origin = home_selected = 1;
    home_menu = false;
    if (games_all_view()) {
        browse_system = system;
        home_browsing = true;
    }
    choose_system(size_t(at - listed_systems.begin()));
}

bool App::lite_key(int code) {
    if (o.game_menu || he.open || he.preview || picker_open) {
        return false;
    }
    if (lite_settings() && lite.editor != LiteState::None) {
        lite_edit_key(code);
        return true;
    }
    const bool root = settings.page == Page::Library && home_menu;
    if (lite.mode == LiteState::Normal) {
        if (root && (code == 12 || (lite.more && code == 3))) {
            lite.more = !lite.more;
            dirty = true;
            sound_intent(lite.more ? MenuCue::Open : MenuCue::Back);
            return true;
        }
        if (settings.page == Page::Settings && (code == 12 || (lite.all_settings && code == 3))) {
            lite.entered = 0;
            lite.click_pending = false;
            lite.all_settings = !lite.all_settings;
            dirty = true;
            sound_intent(lite.all_settings ? MenuCue::Open : MenuCue::Back);
            return true;
        }
    }
    if (!lite_home() && !lite_settings()) {
        return false;
    }
    dirty = true;
    bool accept = code == 2 || code == 4;
    bool arrow = code == 0 || code == 1 || code == 8 || code == 9;
    if (lite.mode != LiteState::Normal) {
        if (code == 3 && lite.mode == LiteState::Countdown) {
            lite_open_alarm();
            sound_intent(MenuCue::Back);
        } else if (code == 3 || code == 7 ||
                   (accept && (lite.mode == LiteState::Countdown || lite.mode == LiteState::Ring))) {
            lite.mode = LiteState::Normal;
            sound_intent(MenuCue::Back);
        } else if (lite.mode == LiteState::EditAlarm || lite.mode == LiteState::AskAlarm) {
            if (lite.mode == LiteState::AskAlarm && arrow) {
                lite_open_alarm();
                sound_intent(MenuCue::Open);
            } else if (accept) {
                lite.alarm = lite.edit;
                auto t = clock_now();
                const auto localNow = std::mktime(&t);
                t.tm_hour = lite.alarm / 60;
                t.tm_min = lite.alarm % 60;
                t.tm_sec = 0;
                t.tm_isdst = -1;
                lite.deadline = std::mktime(&t);
                if (lite.deadline <= localNow) {
                    t.tm_mday++;
                    t.tm_isdst = -1;
                    lite.deadline = std::mktime(&t);
                }
                lite.deadline += std::time(nullptr) - localNow;
                lite.mode = LiteState::Countdown;
                sound_intent(MenuCue::Confirm);
            } else if (arrow) {
                if (code < 2) {
                    lite.field = code;
                } else {
                    int delta = code == 8 ? 1 : -1;
                    int h = lite.edit / 60, m = lite.edit % 60;
                    lite.edit = lite.field ? h * 60 + (m + delta + 60) % 60 : ((h + delta + 24) % 24) * 60 + m;
                }
                sound_intent(MenuCue::Adjust);
            }
        }
        return true;
    }
    if (lite_home()) {
        if (arrow) {
            const int previous = lite.home;
            static constexpr int next[][4] = {{0, 0, 0, 1}, {1, 2, 0, 3}, {1, 2, 0, 3}, {3, 3, 1, 5},
                                              {4, 5, 3, 4}, {4, 6, 3, 5}, {5, 6, 3, 6}};
            lite.home = next[lite.home][code < 2 ? code : code - 6];
            if (previous == lite.home) {
                return true;
            }
            lite.changed = s.GetTicks();
            sound_intent(MenuCue::Navigate);
            return true;
        }
        if (code == 7) {
            lite.home = 5;
        } else if (!accept) {
            return false;
        }
        sound_intent(MenuCue::Open);
        switch (lite.home) {
        case 0:
            lite_slot("nds");
            break;
        case 1:
            home_selected = pictochat_tile;
            open_category();
            break;
        case 2:
            if (cc_wireless_locked()) {
                notify("Nearby unavailable");
                sound_intent(MenuCue::Error);
            } else {
                cc_open(false);
                if (cc.shade.visible()) {
                    cc_open_sheet(cc::Sheet::Nearby);
                }
            }
            break;
        case 3:
            lite_slot("gba");
            break;
        case 4:
            if (hardware.brightness) {
                cc_set_brightness((system_preferences.brightness / 25 % 4 + 1) * 25);
                notify("Brightness " + std::to_string(system_preferences.brightness) + "%");
                sound_intent(MenuCue::Adjust);
            } else {
                notify("Brightness unavailable");
            }
            break;
        case 5:
            lite.group = 0;
            lite.editor = LiteState::None;
            lite.leaving = lite.click_pending = false;
            lite.sub = -1;
            lite.all_settings = false;
            lite.entered = s.GetTicks();
            lite.last_tick = -1;
            lite.closing = -1;
            lite.branch_at = 0;
            home_selected = 0;
            open_category();
            break;
        case 6:
            lite.edit = lite.alarm;
            lite.mode = LiteState::AskAlarm;
            break;
        }
        return true;
    }
    lite.entered = 0;
    int& g = lite.group;
    int& n = lite.sub;
    lite.closing = -1;
    lite.click_pending = false;
    if ((code == 3 && n >= 0) || (code == 9 && n == 0)) {
        lite.closing = n;
        lite.branch_at = s.GetTicks();
        n = -1;
        sound_intent(MenuCue::Adjust);
        return true;
    }
    if (arrow) {
        if (n < 0) {
            g = (g + (code == 0 || code == 8 ? 3 : 1)) % 4;
        } else if (code == 8) {
            n = 1;
        } else if (code == 9) {
            n = n == 0 ? -1 : 0;
        } else {
            if (g == 2) {
                // User has a fourth tile to the left of Nickname.
                const int column = (n == 3 ? -1 : n == 2 ? 1 : 0) + (code == 0 ? -1 : 1);
                n = column < 0 ? 3 : column > 0 ? 2 : 0;
            } else {
                n = code == (g == 3 ? 0 : 1) ? 2 : 0;
            }
        }
        sound_intent(MenuCue::Adjust);
        return true;
    }
    if (!accept) {
        return false;
    }
    if (n < 0) {
        if (g == 3) {
            lite_edit(LiteState::Touch);
            return true;
        }
        n = 0;
        lite.branch_at = lite.changed = s.GetTicks();
        lite.click_pending = preferences.animations;
        if (!lite.click_pending) {
            sound_intent(MenuCue::Type);
        }
        return true;
    }
    if (g == 1 && n == 0) {
        lite_open_alarm();
        sound_intent(MenuCue::Open);
        return true;
    }
    using L = LiteState;
    static constexpr L::Editor editors[][4] = {
        {L::Language, L::Startup, L::Gba}, {L::None, L::Date, L::Time}, {L::Name, L::Colour, L::Message, L::Birthday}};
    // Keep protected settings behind the launcher's normal PIN checkpoint.
    if ((g == 2 && n != 1 && !active_profile().owner() && !settings_unlocked) || (g != 2 && kid_locked())) {
        settings.section = g == 2 ? 11 : 5;
        settings.enter();
    } else {
        lite_edit(editors[g][n]);
    }
    return true;
}

bool App::lite_touch(int x, int y) {
    if (lite.more && settings.page == Page::Library && home_menu && !chat_open && !music_open && !vt.open && !he.open &&
        !he.preview && y < 40) {
        action(12);
        return true;
    }
    if (!lite_home() && !lite_settings()) {
        return false;
    }
    x = x * 2 / 5;
    y = y * 2 / 5;
    if (lite_settings() && lite.editor != LiteState::None) {
        lite_edit_touch(x, y);
        return true;
    }
    auto hit = [&](SDL_Rect b) {
        return x >= b.x && x < b.x + b.w && y >= b.y && y < b.y + b.h;
    };
    if (lite.mode != LiteState::Normal) {
        if (lite.mode != LiteState::EditAlarm) {
            if (y >= 168) {
                action(x < 128 ? 3 : 2);
            } else if (lite.mode == LiteState::AskAlarm && y >= 62 && y < 128) {
                action(8);
            }
        } else if (y >= 168) {
            action(x < 128 ? 3 : 2);
        } else if (x >= 67 && x < 189 && y >= 35 && y < 141) {
            lite.field = x < 128 ? 0 : 1;
            dirty = true;
            if (y < 64 || y >= 112) {
                action(y < 64 ? 8 : 9);
            }
        }
    } else if (lite_home()) {
        if (y < 24) {
            action(12);
        } else {
            for (int i = 0; i < 7; i++) {
                if (hit(liteui::home[i])) {
                    lite.home = i;
                    action(2);
                    break;
                }
            }
        }
    } else if (y >= 168) {
        action(x < 112 ? 3 : x >= 144 ? 2 : 12);
    } else if (lite.sub >= 0) {
        if (y >= 120) {
            action(3);
        } else {
            for (int i = 0; i < (lite.group == 2 ? 4 : 3); i++) {
                if (hit(liteui::node(lite.group, i))) {
                    lite.sub = i;
                    action(2);
                    break;
                }
            }
        }
    } else {
        for (int i = 0; i < 4; i++) {
            if (hit(liteui::node(i, -1))) {
                lite.group = i;
                action(2);
                break;
            }
        }
    }
    return true;
}

void App::lite_tick(Uint32 now) {
    if (!lite_home() && !lite_settings()) {
        return;
    }
    if (lite.mode == LiteState::Countdown && std::time(nullptr) >= lite.deadline) {
        lite.mode = LiteState::Ring;
        lite.beep = now - 1000;
        dirty = true;
    }
    if (lite.mode == LiteState::Ring && now - lite.beep >= 1000) {
        emit_sound(MenuCue::Confirm);
        lite.beep = now;
    }
    // Avoid repainting an unchanged grid during the pause between phases.
    const auto elapsed = now - lite.entered;
    const bool entering = lite_settings() && lite.entered && (elapsed < 540 || (elapsed >= 1700 && elapsed < 2260));
    const bool branch = lite_settings() && lite.branch_at && now - lite.branch_at < 195;
    if (lite_settings() && lite.leaving && (!preferences.animations || now - lite.editor_at >= 384)) {
        lite.editor = LiteState::None;
        lite.leaving = false;
        dirty = true;
    }
    if (lite_settings() && lite.click_pending && now - lite.branch_at >= 80) {
        lite.click_pending = false;
        if (!cc.shade.visible() && now - lite.branch_at < 180) {
            emit_sound(MenuCue::Type);
        }
    }
    if (lite_settings() && lite.editor != LiteState::None && (lite.leaving || now - lite.editor_at < 450) &&
        preferences.animations) {
        if (now - lite.frame >= 16) {
            dirty = true;
            lite.frame = now;
        }
    }
    // The six clicks have their own cadence, independent of the four tiles.
    if (entering && preferences.animations && elapsed >= 1824 && elapsed < 2250) {
        const int index = std::min(5, int(elapsed - 1824) / 73);
        if (index != lite.last_tick) {
            lite.last_tick = index;
            if (!cc.shade.visible() && !bench_off("sound") && (!hardware.volume || hardware.volume_percent > 0)) {
                sounds.play(MenuCue::Type, now);
            }
        }
    }
    if (preferences.animations && now - lite.frame >= 16 && (now - lite.changed < 210 || entering || branch)) {
        dirty = true;
        lite.frame = now;
    }
}

// Keep the live upper panel on ordinary list pages. Dedicated previews, lock
// prompts and network status screens retain their full-size content.
void App::lite_detail(SDL_Renderer* r, int y, const std::string& title, const std::string& message) {
    lite_panel(r, y, false);
    LiteDraw d{*this, r, y, theme.at("accent")};
    d.frame(0, 146, 256, 46, d.grey, d.paper);
    world_icon(r, world_screen().icon, 6, y + 371, 102);
    d.text(title, 47, 154, 10, 205, d.ink, true);
    d.box(46, 161, 208, 29, d.help);
    const int width = 202;
    std::string line;
    std::istringstream words(message);
    int row = 0;
    for (std::string word; words >> word;) {
        auto next = line.empty() ? word : line + " " + word;
        if (!line.empty() && label_width(next, 20, false) > d.px(width)) {
            if (row == 2) {
                return;
            }
            d.text(line, 49, 166 + 9 * row++, 8, width, d.white, true);
            line = word;
        } else {
            line = next;
        }
    }
    d.text(line, 49, 166 + 9 * row, 8, width, d.white, true);
}
