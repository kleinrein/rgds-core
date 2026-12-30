#pragma once
// Key badges and hints, shoulder tabs, touch feedback, loading overlay and pill buttons.
// Members of App in main.cpp; included once, right after the class.

void App::centered_wrapped(SDL_Renderer* r, const std::string& value, int y, int pixels, int width, int rows,
                           const std::string& key) {
    std::string line;
    std::vector<std::string> lines;
    for (const auto& piece : line_pieces(value)) { // Japanese and Chinese have no spaces to break at
        std::string next = line.empty() ? piece.text : line + (piece.space_before ? " " : "") + piece.text;
        if (!line.empty() && label_width(next, pixels, false) > width) {
            lines.push_back(line);
            line = piece.text;
        } else {
            line = next;
        }
    }
    if (!line.empty()) {
        lines.push_back(line);
    }
    for (int i = 0; i < std::min<int>(rows, int(lines.size())); i++) {
        int w = std::min(width, label_width(lines[size_t(i)], pixels, false));
        raw_label(r, lines[size_t(i)], 320 - w / 2, y + i * (pixels + 8), pixels, key, width);
    }
}

void App::alpha_round(SDL_Renderer* r, int x, int y, int w, int h, int radius, Color fill, int alpha) {
    radius = std::clamp(radius, 0, std::min(w, h) / 2);
    s.SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    s.SetRenderDrawColor(r, fill.r, fill.g, fill.b, Uint8(std::clamp(alpha, 0, 255)));
    if (fill_round_on_panel(s, r, x, y, w, h, radius, panel_rows, &round_corners)) {
        return;
    }
    auto& rows = fill_rows; // one call for every row, as round_rect
    rows.clear();
    for (int dy = 0; dy < radius; dy++) {
        int inset = radius - int(std::sqrt(radius * radius - (radius - dy - 0.5) * (radius - dy - 0.5)));
        rows.push_back({x + inset, y + dy, w - inset * 2, 1});
        rows.push_back({x + inset, y + h - 1 - dy, w - inset * 2, 1});
    }
    rows.push_back({x, y + radius, w, h - radius * 2});
    s.RenderFillRects(r, rows.data(), int(rows.size()));
}

void App::shoulder_fill(SDL_Renderer* r, int x, int y, int w, int h, bool right, Color fill, int alpha) {
    const double rx = std::min(w * .45, h * .7), ry = h * .8;
    const int small = std::min(4, h / 2);
    const auto corner = [](double radius, int row) {
        return row >= radius ? 0 : int(radius - std::sqrt(radius * radius - (radius - row - .5) * (radius - row - .5)));
    };
    s.SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    s.SetRenderDrawColor(r, fill.r, fill.g, fill.b, Uint8(std::clamp(alpha, 0, 255)));
    // A larger panel (the RG DS Plus): the same shape worked out in panel pixels, so its curve steps one panel pixel
    // at a time rather than 1.6.
    if (const float k = panel_scale(s, r); k > 1.2f && s.RenderFillRectsF && panel_part("rounds")) {
        const int x0 = int(std::lround(x * k)), y0 = int(std::lround(y * k)), pw = int(std::lround((x + w) * k)) - x0,
                  ph = int(std::lround((y + h) * k)) - y0;
        const double prx = rx * k, pry = ry * k, psmall = small * k;
        const auto pcorner = [](double radius, int row) {
            return row >= radius ? 0
                                 : int(radius - std::sqrt(radius * radius - (radius - row - .5) * (radius - row - .5)));
        };
        panel_rows.clear();
        for (int dy = 0; dy < ph; dy++) {
            const double t = std::max(0.0, (pry - dy - .5) / pry);
            const int sweep = dy < pry ? int(std::lround(prx - prx * std::sqrt(std::max(0.0, 1 - t * t)))) : 0,
                      flat = std::max(pcorner(psmall, dy), pcorner(psmall, ph - 1 - dy)),
                      outer = std::max(sweep, pcorner(psmall, ph - 1 - dy)), inner = flat;
            panel_rows.push_back({(x0 + (right ? inner : outer)) / k, (y0 + dy) / k, (pw - inner - outer) / k, 1 / k});
        }
        s.RenderFillRectsF(r, panel_rows.data(), int(panel_rows.size()));
        return;
    }
    fill_rows.clear();
    for (int dy = 0; dy < h; dy++) {
        const double t = std::max(0.0, (ry - dy - .5) / ry);
        const int sweep = dy < ry ? int(std::lround(rx - rx * std::sqrt(std::max(0.0, 1 - t * t)))) : 0,
                  flat = std::max(corner(small, dy), corner(small, h - 1 - dy)),
                  outer = std::max(sweep, corner(small, h - 1 - dy)), inner = flat;
        fill_rows.push_back({x + (right ? inner : outer), y + dy, w - inner - outer, 1});
    }
    s.RenderFillRects(r, fill_rows.data(), int(fill_rows.size())); // one call, as alpha_round
}

int App::key_badge_width(const std::string& key) {
    return shoulder_key(key) ? std::max(34, label_width(key, 14, false) + 20)
                             : std::max(key_badge_size, label_width(key, 14, false) + 14);
}

int App::key_badge(SDL_Renderer* r, int x, int cy, const std::string& key, bool enabled, bool inverse) {
    const int w = key_badge_width(key), y = cy - key_badge_size / 2;
    const Color fill = theme.at(inverse   ? "on_accent"
                                : enabled ? "accent"
                                          : "slot"),
                ink = theme.at(inverse   ? "accent"
                               : enabled ? "on_accent"
                                         : "muted");
    if (shoulder_key(key)) {
        const bool right = key[0] == 'R';
        shoulder_fill(r, x, y, w, key_badge_size, right, fill);
        if (enabled && !inverse) {
            shoulder_fill(r, x + (right ? 3 : 8), y + 2, w - 11, 6, right, Color{255, 255, 255}, 56);
        }
        // The letter leans away from the deep curve, onto the flat part of the tab.
        const int text_x = x + (w - label_width(key, 14, false)) / 2 + (right ? -3 : 3);
        raw_label_colour(r, key, text_x, centred_label_y(key, 14, cy), 14, ink, w);
        return w;
    }
    fill_round(r, x, y, w, key_badge_size, key_badge_size / 2, fill);
    if (enabled && !inverse) {
        alpha_round(r, x + 4, y + 2, w - 8, 7, 3, Color{255, 255, 255}, 56);
    }
    raw_label_colour(r, key, x + (w - label_width(key, 14, false)) / 2, centred_label_y(key, 14, cy), 14, ink, w);
    return w;
}

int App::key_group(SDL_Renderer* r, int x, int cy, const std::string& keys, bool enabled, bool inverse) {
    int w = 0;
    std::istringstream words(keys);
    for (std::string key; words >> key;) {
        if (w) {
            w += 4;
        }
        w += r ? key_badge(r, x + w, cy, key, enabled, inverse) : key_badge_width(key);
    }
    return w;
}

int App::key_hints_width(const std::vector<KeyHint>& hints, int size) {
    int w = 0;
    for (auto& hint : hints) {
        w += (w ? 18 : 0) + key_group(nullptr, 0, 0, hint.key) +
             (hint.text.empty() ? 0 : 8 + label_width(hint.text, size));
    }
    return w;
}

int App::key_hints(SDL_Renderer* r, int x, int cy, const std::vector<KeyHint>& hints, int align, int size, int limit,
                   const std::string& ink, bool inverse) {
    while (size > 12 && key_hints_width(hints, size) > limit) {
        size -= 2;
    }
    const int width = key_hints_width(hints, size);
    int at = align < 0 ? x : align == 0 ? x - width / 2 : x - width;
    for (auto& hint : hints) {
        at += key_group(r, at, cy, hint.key, true, inverse);
        if (!hint.text.empty()) {
            const auto value = locale.text(hint.text);
            const int w = label_width(value, size, false);
            raw_label(r, value, at + 8, centred_label_y(value, size, cy), size, ink, w + 4);
            at += 8 + w;
        }
        at += 18;
    }
    return width;
}

void App::dsi_note(SDL_Renderer* r, int y, int screen, SettingsIcon symbol, const std::string& title) {
    const int x = 24, top = screen + top_card_y, w = 592, h = top_card_h;
    if (world_visible()) {
        world_case(r, {x, top, w, h}, false, false);
        const auto& screen_layout = world_screen();
        if (screen_layout.layout == ScreenLayout::Cove || screen_layout.layout == ScreenLayout::Ticket) {
            const bool right = screen_layout.layout == ScreenLayout::Ticket;
            const int cx = right ? 544 : 96, cy = y + 130;
            if (world().glass) {
                world_orb(r, cx - 40, cy - 40, 80, false);
            } else {
                world_case(r, {cx - 40, cy - 40, 80, 80}, true, true);
            }
            if (!world_icon(r, screen_layout.icon, cx - 29, cy - 29, 58)) {
                ui_icon(r, symbol, cx, cy, 40, "accent");
            }
            raw_label(r, title, right ? 56 : 154, centred_label_y(title, 26, cy), 26, "ink", 430);
            return;
        }
        if (world().glass) {
            world_orb(r, 288, y + 80, 64, false);
        } else {
            for (int i = 0; i < 12; ++i) {
                round_rect(r, x + 28 + i * 48, top + 10, 9, 12, 4, "line");
            }
        }
    } else {
        alpha_round(r, x, top + 3, w, h, 18, shadow_colour(), preferences.dark ? 60 : 20);
        fill_round(r, x, top, w, h, 18, theme.at("accent"));
        fill_round(r, x + 2, top + 2, w - 4, h - 4, 16, theme.at("panel"));
    }
    ui_icon(r, symbol, 320, y + 118, 40, "accent");
    centered_wrapped(r, title, y + 148, 24, 540, 1, "ink");
}

void App::shoulder_tab(SDL_Renderer* r, int y, bool right, const std::string& key, const std::string& text) {
    const int h = 36, top = y + top_card_y + top_card_h - h, cy = top + h / 2, size = 16;
    const int w = std::min(300, 14 + key_badge_width(key) + 8 + label_width(text, size, false) + 16),
              left = right ? 640 - w : 0;
    alpha_round(r, right ? left : left - 18, top + 3, w + 18, h, 14, shadow_colour(), preferences.dark ? 60 : 20);
    fill_round(r, right ? left : left - 18, top, w + 18, h, 14, theme.at("panel"));
    const int badge = right ? 640 - 14 - key_badge_width(key) : 14;
    key_badge(r, badge, cy, key);
    const int text_x = right ? left + 16 : badge + key_badge_width(key) + 8;
    raw_label(r, text, text_x, centred_label_y(text, size, cy), size, "ink", w - key_badge_width(key) - 38);
}

std::string App::system_row_name(int row) const {
    static const std::array<const char*, 8> names = {"Language",        "Timezone",         "Daylight saving",
                                                     "Date format",     "Time format",      "Device information",
                                                     "Return to stock", "Touch to continue"};
    if (row == (o.rgds_os ? 7 : 8)) {
        return "Run setup again";
    }
    if (row == 6 && o.rgds_os) {
        return "Touch to continue";
    }
    if (row == 6 && o.independent) {
        return "Restart menu";
    }
    return names[size_t(std::clamp(row, 0, 7))];
}

void App::feedback_arc(SDL_Renderer* r, int x, int y, int radius, double start, double amount, Color ink, int alpha,
                       int weight) {
    // A band from radius outwards, weight pixels wide, drawn anti-aliased in one piece: stacked one-pixel circles left
    // pinholes between them, so the rings never looked filled.
    if (weight <= 0 || amount <= 0) {
        return;
    }
    smooth_arc(r, x, y, radius + weight / 2, weight, start, amount, ink, alpha, amount < 1);
}

bool App::options_hold() const {
    if (home_hold()) {
        return true;
    }
    return pointer_down && !probe && !home_menu && settings.page == Page::Library && carousel.dragging &&
           !carousel.moved && !carousel.range && !model.games.empty() && pressed_game == model.selected &&
           carousel.tapped(down_x, model.games.size()) == pressed_game &&
           std::abs(carousel.position - pressed_game) < .08;
}

#include "launcher/world_touch.hpp"

bool App::touch_animating(Uint32 now) const {
    if (world_visible() && pointer_down && preferences.animations && !chat_open && now - pointer_at < 165) {
        return true;
    }
    for (const auto& bloom : blooms) {
        if (bloom.pack) {
            return true;
        }
    }
    return preferences.touch_indicator && preferences.animations &&
           ((pointer_down && (now - pointer_at < 100 || (options_hold() && now - pointer_at < 600))) ||
            (touch_tail && now - release_at < 140));
}

void App::touch_feedback(SDL_Renderer* r, int y) {
    gesture_cues(r, y);
    if (!preferences.touch_indicator || probe || launching || chat_open) {
        return;
    }
    auto now = s.GetTicks();
    SDL_Rect clip{0, y, 640, 480};
    if (world_visible()) {
        s.RenderSetClipRect(r, &clip);
        for (const auto& bloom : blooms) {
            if (bloom.pack == world_index && preferences.animations) {
                world_touch(r, bloom.x, y + bloom.y, std::min(1., (now - bloom.at) / double(TouchBloom::lifetime)),
                            false, false);
            }
        }
        if (pointer_down) {
            world_touch(r, finger_x, y + finger_y,
                        preferences.animations ? std::min(1., (now - pointer_at) / 160.) : 1., true, finger_dragged);
        }
        s.RenderSetClipRect(r, nullptr);
        if (!options_hold()) {
            return;
        }
    } else if (!pointer_down && !touch_tail) {
        return;
    }
    double release = pointer_down ? 0 : std::min(1.0, (now - release_at) / 140.0);
    if (release >= 1) {
        return;
    }
    int radius = preferences.animations ? (pointer_down ? 18 + int(4 * std::max(0.0, 1.0 - (now - pointer_at) / 100.0))
                                                        : 18 + int(release * 6))
                                        : 18;
    int alpha = int(220 * (1 - release));
    s.RenderSetClipRect(r, &clip);
    if (!world_visible()) {
        feedback_arc(r, contact_x, y + contact_y, radius + 2, 0, 1, theme.at("panel"), alpha, 2);
        feedback_arc(r, contact_x, y + contact_y, radius, 0, 1, theme.at("accent"), alpha, 2);
    }
    if (options_hold()) {
        double progress = std::min(1.0, (now - pointer_at) / 600.0);
        feedback_arc(r, contact_x, y + contact_y, radius + 5, 0,
                     preferences.animations ? progress
                     : progress >= 1        ? 1
                                            : 0,
                     theme.at("accent"), 255, 3);
        if (progress >= 1) {
            centered(r, "Release for options", y + 361, 1, "accent");
        }
    }
    s.RenderSetClipRect(r, nullptr);
}

double App::launch_opacity(Uint32 now) const {
    if (!preferences.animations) {
        return launch_phase == LaunchPhase::Exiting ? 0 : 1;
    }
    if (launch_phase == LaunchPhase::Exiting) {
        double t = std::min(1.0, (now - launch_exit_at) / 80.0);
        return launch_exit_opacity * (1 - t * t);
    }
    double t = std::min(1.0, (now - launch_at) / 110.0);
    return 1 - std::pow(1 - t, 3);
}

void App::loading_overlay(SDL_Renderer* r, int y, bool lower) {
    if (!launching) {
        return;
    }
    auto now = s.GetTicks();
    if (film_launching()) {
        return film_loading_overlay(r, y, lower, now);
    }
    double opacity = launch_opacity(now);
    SDL_Rect panel{0, y, 640, 480};
    s.SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    auto background = theme.at("background");
    double wash = launch_phase == LaunchPhase::Exiting && launch_handoff ? launch_exit_opacity : opacity;
    s.SetRenderDrawColor(r, background.r, background.g, background.b, Uint8((lower ? 224 : 172) * wash));
    s.RenderFillRect(r, &panel);
    if (world_visible() && (lower || !left_off.shown)) {
        world_layers(r, y, lower, true, opacity);
    }
    if (lower && opacity > 0 && world_visible()) {
        const double phase = preferences.animations ? (now - launch_at) * .006 : 0;
        const auto ink = theme.at("accent");
        for (int i = 0; i < 8; ++i) {
            if (world().tide) {
                const double a = phase + i * .785398;
                const int size = 6 + i;
                alpha_round(r, 320 + int(34 * std::cos(a)) - size / 2, y + 240 + int(34 * std::sin(a)) - size / 2, size,
                            size, size / 2, ink, int((72 + i * 24) * opacity));
            } else {
                const int rise = int(5 * std::max(0., std::sin(phase * 2 - i * .65))) * 3;
                blend_rect(r, 260 + 15 * i, y + 234 - rise, 11, 12 + rise, ink, int(240 * opacity));
            }
        }
    } else if (lower && opacity > 0) {
        // Eight small DS-style blocks: no card, labels, textures or artwork.
        static const std::array<std::pair<int, int>, 8> offsets = {
            {{0, -23}, {16, -16}, {23, 0}, {16, 16}, {0, 23}, {-16, 16}, {-23, 0}, {-16, -16}}};
        int head = preferences.animations ? int((now - launch_at) / 75) % 8 : 0;
        auto accent = theme.at("accent");
        for (int i = 0; i < 8; i++) {
            int age = (head - i + 8) % 8, alpha = preferences.animations ? 255 - age * 27 : 180;
            s.SetRenderDrawColor(r, accent.r, accent.g, accent.b, Uint8(alpha * opacity));
            SDL_Rect block{317 + offsets[i].first, y + 237 + offsets[i].second, 6, 6};
            s.RenderFillRect(r, &block);
        }
    }
    // A resumed game: where it was left, on the upper panel while it starts (journal_screen.hpp).
    if (!lower && left_off.shown && opacity > .5 && launch_phase != LaunchPhase::Exiting) {
        left_off_card(r, y);
    }
    if (launch_phase == LaunchPhase::Exiting && launch_handoff) {
        // Clear the library into the theme's neutral colour for handoff.
        double t = preferences.animations ? std::min(1.0, (now - launch_exit_at) / 80.0) : 1;
        s.SetRenderDrawColor(r, background.r, background.g, background.b, Uint8(255 * t * t));
        s.RenderFillRect(r, &panel);
    }
}

void App::glossy_pill(SDL_Renderer* r, int x, int y, int w, int h, int radius, Color base, double press, bool sheen) {
    if (world_visible() && w >= 32 && h >= 18) {
        return world_controls(r, {x, y, w, h}, base, press);
    }
    radius = std::clamp(radius, 0, std::min(w, h) / 2);
    const Color white{255, 255, 255}, black{0, 0, 0};
    const int lum = (base.r * 3 + base.g * 6 + base.b) / 10;
    // Pale bodies (white panels) need a visible rim; saturated ones a deeper one.
    fill_round(r, x, y, w, h, radius, blend(base, black, lum > 200 ? 16 : 26));
    if (w <= 2 || h <= 2) {
        return;
    }
    fill_round(r, x + 1, y + 1, w - 2, h - 2, std::max(0, radius - 1), base);
    auto inset_at = [&](int row) {
        double dy = row < radius ? radius - row - .5 : row >= h - radius ? row - (h - radius) + .5 : -1;
        return dy < 0 ? 0 : radius - int(std::sqrt(std::max(0.0, radius * radius - dy * dy)));
    };
    const double lift = lum > 200 ? 0.0 : lum < 90 ? 10.0 : 30.0, deepen = lum > 200 ? 9.0 : 14.0;
    for (int row = 1; row < h - 1; row++) {
        int inset = inset_at(row) + 1;
        if (w - 2 * inset <= 0) {
            continue;
        }
        double t = double(row - 1) / std::max(1, h - 3);
        if (press > 0) {
            t = t + (1 - 2 * t) * press * .8;
        }
        const Color c = t < .5 ? blend(base, white, int(std::lround(lift * (1 - 2 * t))))
                               : blend(base, black, int(std::lround(deepen * (2 * t - 1))));
        tint_rect(r, x + inset, y + row, w - 2 * inset, 1, c);
    }
    int inset = inset_at(1) + 2;
    if (sheen && w - 2 * inset > 0 && h > 6) {
        tint_rect(r, x + inset, y + 1, w - 2 * inset, 1, blend(base, white, int(55 * (1 - .7 * press))));
    }
}

void App::raised_pill(SDL_Renderer* r, int x, int y, int w, int h, int radius, Color fill, double press, bool shadow,
                      bool sheen) {
    const int sink = int(std::lround(2 * press));
    if (shadow) {
        alpha_round(r, x, y + 3, w, h, radius, shadow_colour(), int((preferences.dark ? 70 : 28) * (1 - .5 * press)));
    }
    glossy_pill(r, x, y + sink, w, h, radius, fill, press, sheen);
}

void App::footer_button(SDL_Renderer* r, int x, int y, int w, const std::string& text, const std::string& badge,
                        bool primary, bool pressed, Color* tint) {
    const Color fill = primary ? (tint ? *tint : theme.at("accent")) : theme.at(pressed ? "focus" : "panel"),
                ink = primary ? (tint ? tile_ink(*tint) : theme.at("on_accent")) : theme.at("ink");
    if (world_visible() && world().breeze && !tint) {
        breeze_surface(r, {x, y + (pressed ? 2 : 0), w, 40}, fill, primary, pressed);
    } else if (world_visible() && !tint && world().finish != World::Finish::Standard) {
        world_case(r, {x, y + (pressed ? 2 : 0), w, 40}, primary || pressed, false);
        if (primary) {
            fill_round(r, x + 2, y + 2 + (pressed ? 2 : 0), w - 4, 36, world().radius - 2, fill);
        }
    } else if (world_visible() && !tint && world().glass && !preferences.dark) {
        world_gel(r, {x, y + (pressed ? 2 : 0), w, 40}, primary);
    } else if (world_visible() && !world().glass) {
        round_rect(r, x, y + 4, w, 40, 6, preferences.dark ? "line" : "ink");
        fill_round(r, x, y + (pressed ? 2 : 0), w, 40, 6, fill);
        alpha_round(r, x + 6, y + 3, w - 12, 2, 1, {255, 255, 255}, 96);
    } else {
        raised_pill(r, x, y, w, 40, 12, fill, pressed ? 1 : 0);
    }
    const int sink = pressed ? 2 : 0;
    int tx = x + 18;
    if (!badge.empty()) {
        if (primary) {
            fill_round(r, x + w - 36, y + 9 + sink, 22, 22, 11, ink);
            raw_label_colour(r, badge, x + w - 36 + (22 - label_width(badge, 14, false)) / 2,
                             centred_label_y(badge, 14, y + 20 + sink), 14, fill, 22);
        } else {
            round_rect(r, x + 13, y + 9 + sink, 22, 22, 11, "slot");
            if (badge == "Up" || badge == "Down") {
                // The d-pad has no letter: a chevron pointing the way, two pixels thick.
                const int cx = x + 24, cy = y + 20 + sink, sign = badge == "Down" ? 1 : -1;
                const Color c = theme.at("ink");
                s.SetRenderDrawColor(r, c.r, c.g, c.b, 255);
                for (int i = 0; i <= 5; i++) {
                    const int row = cy - sign * 3 + sign * i;
                    SDL_Rect left{cx - 6 + i, row, 2, 2}, right{cx + 4 - i, row, 2, 2};
                    s.RenderFillRect(r, &left);
                    s.RenderFillRect(r, &right);
                }
            } else {
                raw_label(r, badge, x + 13 + (22 - label_width(badge, 14, false)) / 2,
                          centred_label_y(badge, 14, y + 20 + sink), 14, "ink", 22);
            }
            tx = x + 48;
        }
    }
    const std::string value = locale.text(text);
    const int room = w - (badge.empty() ? 36 : primary ? 58 : 60);
    int size = 20;
    while (size > 14 && label_width(value, size, false) > room) {
        size -= 2; // long translations step down before they clip
    }
    raw_label_colour(r, value, tx, centred_label_y(value, size, y + 20 + sink), size, ink, room);
}

void App::blend_rect(SDL_Renderer* r, int x, int y, int w, int h, Color c, int alpha) {
    if (w <= 0 || h <= 0 || alpha <= 0) {
        return;
    }
    s.SetRenderDrawColor(r, c.r, c.g, c.b, Uint8(std::min(alpha, 255)));
    SDL_Rect b{x, y, w, h};
    s.RenderFillRect(r, &b);
}

void App::hotkey_pill(SDL_Renderer* r, int x, int y, int w, int h, const std::string& text, KeyLook look, bool pressed,
                      const std::string& key, bool translate) {
    const Color accent = theme.at("accent"),
                fill = look == KeyLook::White   ? Color{255, 255, 255}
                       : look == KeyLook::Panel ? theme.at(pressed ? "focus" : "panel")
                                                : accent,
                ink = look == KeyLook::Accent ? tile_ink(accent) : accent;
    raised_pill(r, x, y, w, h, h / 2, fill, pressed ? 1 : 0);
    const int sink = pressed ? 2 : 0, badge = h - 14;
    fill_round(r, x + 7, y + 7 + sink, badge, badge, badge / 2, ink);
    raw_label_colour(r, key, x + 7 + (badge - label_width(key, 16, false)) / 2,
                     centred_label_y(key, 16, y + h / 2 + sink), 16, fill, badge);
    const std::string value = translate ? locale.text(text) : text;
    const int room = w - badge - 30;
    int size = h >= 44 ? 20 : 18;
    while (size > 14 && label_width(value, size, false) > room) {
        size -= 2; // long translations step down before they clip
    }
    const int tx = x + badge + 14 + std::max(0, (room - label_width(value, size, false)) / 2);
    raw_label_colour(r, value, tx, centred_label_y(value, size, y + h / 2 + sink), size, ink, room);
}
