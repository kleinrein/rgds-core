#pragma once
// Home: the DSi-style column of tiles on the lower screen and its top panel.
// Members of App in main.cpp; included once, right after the class.

// A focused update mark that leaves (the update finished) hands its focus to brightness, ring and A included.
void App::home_bar_settle() {
    if (home_bar_focus != 1 || update_stage() != UpdateStage::None) {
        return;
    }
    home_bar_focus = 0;
    dirty = true;
}

void App::home_bar_activate(int button) {
    home_bar_focus = -1;
    if (button == 4 && world_visible()) {
        toy_start();
        return;
    }
    if (button == 3) {
        open_profile_picker(false);
        return;
    }
    if (button == 1 && update_stage() == UpdateStage::None) {
        button = 0; // the mark left while it was focused
    }
    if (button == 0 || button == 2) {
        settings.section = button == 0 ? 10 : 7;
        settings.page = button == 0 ? Page::Display : Page::Statistics;
        settings.focus = 0;
        settings.from_home = true;
        dirty = true;
    } else if (!update_now()) {
        dirty = true;
    }
}

bool App::home_column_move(int code) {
    home_bar_settle();
    if (home_bar_focus >= 0) {
        if (code == 8) {
            home_bar_focus = -1;
        } else if (code == 0 || code == 1) {
            std::vector<int> buttons = {0};
            if (profiles.enabled()) {
                buttons.push_back(3);
            }
            if (update_stage() != UpdateStage::None) {
                buttons.push_back(1);
            }
            if (world_visible()) {
                buttons.push_back(4);
            }
            buttons.push_back(2);
            auto at = std::find(buttons.begin(), buttons.end(), home_bar_focus);
            if (at == buttons.end()) {
                at = buttons.begin();
            }
            const auto next =
                std::clamp<long>((at - buttons.begin()) + (code == 0 ? -1 : 1), 0, long(buttons.size()) - 1);
            home_bar_focus = buttons[size_t(next)];
        }
        dirty = true;
        return true;
    }
    if (world_visible() && world().home_view != World::HomeView::Rows) {
        return arranged_move(code);
    }
    // The rows as home_column_tiles lays them out (by their top edge), each left to right. The rows differ in
    // width (one, two, then the app dock), so up and down land on the tile under the one you leave: the nearest to
    // the column you last moved sideways into while it still lies inside this tile, else to this tile's centre.
    std::array<std::vector<SDL_Rect>, 4> boxes;
    std::array<std::vector<size_t>, 4> rows;
    int last_row = -1, previous_y = -1;
    for (const auto& tile : home_column_tiles()) {
        if (tile.box.y != previous_y) {
            ++last_row;
            previous_y = tile.box.y;
        }
        const size_t at = size_t(last_row);
        rows[at].push_back(tile.index);
        boxes[at].push_back(tile.box);
    }
    int row = 0, column = 0;
    for (int i = 0; i < 4; i++) {
        const auto at = std::find(rows[size_t(i)].begin(), rows[size_t(i)].end(), home_selected);
        if (at != rows[size_t(i)].end()) {
            row = i;
            column = int(at - rows[size_t(i)].begin());
            break;
        }
    }
    if (code == 9 && row == last_row) {
        home_bar_focus = 0;
        dirty = true;
        return true;
    }
    const SDL_Rect here = boxes[size_t(row)][size_t(column)];
    if (code == 8 || code == 9) {
        const int target = std::clamp(row + (code == 8 ? -1 : 1), 0, last_row);
        const auto& line = boxes[size_t(target)];
        int best = 0;
        if (home_column_memory >= here.x && home_column_memory < here.x + here.w) {
            const int want = home_column_memory;
            const auto distance = [&](int k) {
                const auto& b = line[size_t(k)];
                return want < b.x ? b.x - want : want >= b.x + b.w ? want - (b.x + b.w) + 1 : 0;
            };
            for (int i = 1; i < int(line.size()); i++) {
                if (distance(i) < distance(best)) {
                    best = i;
                }
            }
        } else {
            // No column to keep: the outer tile on this tile's side, so Recents leads down to the first app and
            // Settings to the last, and the full-width last game to Games.
            const bool right = here.x + here.w / 2 > 320;
            for (int i = 0; i < int(line.size()); i++) {
                const auto& b = line[size_t(i)];
                if (b.x < here.x + here.w && b.x + b.w > here.x) {
                    best = i;
                    if (!right) {
                        break;
                    }
                }
            }
        }
        row = target;
        column = best;
    } else if (code == 0 || code == 1) {
        const int count = int(rows[size_t(row)].size());
        const int next = column + (code == 0 ? -1 : 1);
        column = world_visible() && world().finish == World::Finish::LCD ? (next + count) % count
                                                                         : std::clamp(next, 0, count - 1);
        // Only a place in the app dock is worth keeping; in the two-tile rows the side says it all.
        const auto& b = boxes[size_t(row)][size_t(column)];
        home_column_memory = row == last_row || world_visible() ? b.x + b.w / 2 : -1;
    } else {
        return false;
    }
    if (world_visible() && world().finish == World::Finish::LCD && (code == 0 || code == 1) &&
        home_selected != rows[size_t(row)][size_t(column)]) {
        pearl_shift = code == 0 ? -136 : 136;
        pearl_at = s.GetTicks();
    }
    select_navigation(rows[size_t(row)][size_t(column)], false);
    return true;
}

void App::home_column_touch(int x, int y) {
    const bool pearl = world_visible() && world().finish == World::Finish::LCD;
    if (pearl && world().home_view == World::HomeView::Rows && point_in({192, 315, 256, 69}, x, y)) {
        home_bar_focus = -1;
        open_category();
        return;
    }
    for (const auto& tile : home_column_tiles()) {
        if (tile.contains(x, y)) {
            if (world_visible() && world().browse_covers() && tile.index != home_selected) {
                pearl_shift = x > 320 ? 70 : -70;
                pearl_at = s.GetTicks();
                select_navigation(tile.index, false);
                return;
            }
            if (pearl && tile.index != home_selected) {
                pearl_shift = tile.box.x - 260;
                pearl_at = s.GetTicks();
                select_navigation(tile.index, false);
                return;
            }
            select_navigation(tile.index, false);
            open_category();
            return;
        }
    }
    if (profiles.enabled() && point_in(home_bar_chip, x, y)) {
        return home_bar_activate(3);
    }
    if (world_visible() && point_in(world_play_button, x, y)) {
        return home_bar_activate(4);
    }
    if (point_in(home_bar_left, x, y)) {
        return home_bar_activate(0);
    }
    if (point_in(home_bar_right, x, y)) {
        return home_bar_activate(2);
    }
    if (point_in(home_bar_mark, x, y) && update_now()) {
        return;
    }
}

void App::home_column_bottom(SDL_Renderer* r, int y) {
    const auto tiles = home_column_tiles();
    if (world_visible() && world().home_view == World::HomeView::Rows && world().finish == World::Finish::LCD) {
        const auto title = home_selected == last_played_tile && summary_ready && summary.groups[0].last_game
                               ? summary.groups[0].last_title
                               : locale.text(category_title(home_selected));
        world_case(r, {64, y + 23, 512, 83}, false, false);
        const int w = std::min(480, label_width(title, 26, false));
        raw_label(r, title, 320 - w / 2, centred_label_y(title, 26, y + 64), 26, "ink", w);
        for (int i = 0; i < 13; ++i) {
            rect(r, 307 + i, y + 105 + i, 26 - i * 2, 1, "panel");
        }
        for (size_t i = 0; i < tiles.size(); ++i) {
            const int x = 320 + (2 * int(i) + 1 - int(tiles.size())) * 13;
            round_rect(r, x - 10, y + 281, 20, 13, 3, tiles[i].index == home_selected ? "accent" : "line");
        }
        if (world().dark_lcd() && home_bar_focus < 0) {
            round_rect(r, 192, y + 315, 256, 69, 8, "accent");
            alpha_round(r, 195, y + 318, 250, 63, 6, {205, 15, 91}, 255);
            blend_rect(r, 202, y + 317, 236, 2, {255, 191, 222}, 125);
        } else {
            world_case(r, {192, y + 315, 256, 69}, home_bar_focus < 0, false);
        }
        const auto action = locale.text("Open");
        const int width = std::min(204, label_width(action, 24, false));
        raw_label(r, action, 320 - width / 2, centred_label_y(action, 24, y + 349), 24,
                  world().dark_lcd() ? "ink" : "accent", width);
    }
    if (world_visible() && world().home_view != World::HomeView::Rows) {
        arranged_home(r, y, tiles);
    } else {
        for (const auto& tile : tiles) {
            if (world_visible()) {
                world_tile(r, y, tile);
                continue;
            }
            const SDL_Rect b = tile.box;
            const bool selected = home_selected == tile.index && home_bar_focus < 0;
            int bx = b.x, by = y + b.y;
            move_element(uint32_t(tile.index), bx, by, b.w, b.h, selected);
            const bool pressed = pointer_down && point_in(b, contact_x, contact_y) && point_in(b, down_x, down_y);
            const int sink = pressed ? 2 : 0;
            alpha_round(r, bx, by + 3, b.w, b.h, card_radius, shadow_colour(), preferences.dark ? 60 : 20);
            glossy_pill(r, bx, by + sink, b.w, b.h, card_radius, theme.at("panel"), pressed ? 1 : 0,
                        false); // the brackets mark it
            if (tile.index == last_played_tile) {
                const auto& group = summary.groups[0];
                if (summary_ready && group.last_game) {
                    game_icon(r, *group.last_game, bx + 16, by + 8 + sink, 64);
                    label(r, "Last played", bx + 96, by + 12 + sink, 14, "muted", 480);
                    raw_label(r, group.last_title, bx + 96, by + 34 + sink, 24, "ink", 480);
                } else {
                    round_rect(r, bx + 16, by + 8 + sink, 64, 64, well_radius, "slot");
                    ui_icon(r, SettingsIcon::Cartridge, bx + 48, by + 40 + sink, 32, "muted");
                    label(r, summary_ready ? "Nothing played yet" : "Preparing…", bx + 96, by + 18 + sink, 22, "muted",
                          480);
                    if (summary_ready) {
                        label(r, "Your last game will appear here", bx + 96, by + 48 + sink, 14, "muted", 480);
                    }
                }
            } else if (b.w < 200) {
                // The app dock: the icon over its name, both centred, one size for every app.
                const std::string title = locale.text(category_title(tile.index));
                const int icon = 42;
                category_icon(r, tile.index, bx + (b.w - icon) / 2, by + 29 - icon / 2 + sink, icon);
                const int size = label_width(title, 16, false) <= b.w - 12 ? 16 : 14;
                const int width = std::min(label_width(title, size, false), b.w - 12);
                raw_label(r, title, bx + (b.w - width) / 2, centred_label_y(title, size, by + 64 + sink), size, "ink",
                          b.w - 12);
            } else {
                const std::string title = locale.text(category_title(tile.index));
                category_icon(r, tile.index, bx + 16, by + (b.h - 48) / 2 + sink, 48);
                raw_label(r, title, bx + 80, centred_label_y(title, 22, by + b.h / 2 + sink - 9), 22, "ink", b.w - 92);
                // The wide tiles are the collections and Settings.
                std::string note = locale.text("Theme, sound and Wi-Fi");
                if (tile.index >= 1 && tile.index <= 3) {
                    const auto& g = summary.groups[tile.index - 1];
                    note = summary_ready ? locale.text(std::to_string(g.games) + (g.games == 1 ? " game" : " games"))
                                         : "…";
                }
                raw_label(r, note, bx + 80, by + b.h / 2 + 8 + sink, 14, "muted", b.w - 96);
            }
            if (selected) {
                chat_brackets(r, bx, by + sink, b.w, b.h, theme.at("accent"), 4);
            }
        }
    }
    // The DSi's bottom bar: brightness on the left, the mark in the middle, the clock (statistics) on the right.
    rail_bar(r, y);
    for (int i = 0; i < 2; i++) {
        const SDL_Rect b = i ? home_bar_right : home_bar_left;
        const bool pressed = pointer_down && point_in(b, contact_x, contact_y) && point_in(b, down_x, down_y);
        const bool ocean = world_visible() && world().glass;
        if (world_visible() && world().finish != World::Finish::Standard) {
            world_case(r, {b.x, y + b.y, b.w, b.h}, pressed, false);
        } else if (ocean) {
            world_gel(r, {b.x, y + b.y, b.w, b.h}, pressed);
        } else {
            raised_pill(r, b.x, y + b.y, b.w, b.h, control_radius, theme.at(pressed ? "focus" : "panel"),
                        pressed ? 1 : 0, true, false);
        }
        ui_icon(r, i ? SettingsIcon::Clock : SettingsIcon::Sun, b.x + b.w / 2, y + b.y + b.h / 2 + (pressed ? 2 : 0),
                ocean ? 42 : 26, "accent");
        if (home_bar_focus == (i ? 2 : 0)) {
            chat_brackets(r, b.x, y + b.y, b.w, b.h, theme.at("accent"), 4);
        }
    }
    if (world_visible()) {
        auto b = world_play_button;
        const bool active = home_bar_focus == 4 || (pointer_down && point_in(b, contact_x, contact_y));
        world_button(b);
        const auto name = world().activity_name();
        const bool gel = world().glass && world().finish == World::Finish::Standard;
        if (gel) {
            world_gel(r, {b.x, y + b.y, b.w, b.h}, active);
        } else {
            world_case(r, {b.x, y + b.y, b.w, b.h}, active, false);
        }
        const Color ink = gel ? world_gel_ink(active) : theme.at("ink");
        if (world().challenge()) {
            raw_label_colour(r, name, b.x + (b.w - label_width(name, 17, false)) / 2,
                             centred_label_y(name, 17, y + b.y + 24), 17, ink, b.w - 8);
        } else if (world().reef() && world().finish == World::Finish::Terminal) {
            raw_label(r, ">_", b.x + 14, y + b.y + 10, 19, "accent", 34);
        } else if (world().reef()) {
            world_fish(r, b.x + 28, y + b.y + 24, 27, 1, true);
        } else {
            for (int i = 0; i < 4; ++i) {
                rect(r, b.x + 16 + i * 6, y + b.y + 32 - (i * 7 % 15 + 7), 4, i * 7 % 15 + 7, "accent");
            }
        }
        if (!world().challenge()) {
            raw_label_colour(r, name, b.x + 51, centred_label_y(name, 17, y + b.y + 24), 17, ink, 94);
        }
    }
    if (profiles.enabled()) {
        // Who's playing: their picture and name, and the way to change it.
        const SDL_Rect b = home_bar_chip;
        const bool pressed = pointer_down && point_in(b, contact_x, contact_y) && point_in(b, down_x, down_y);
        raised_pill(r, b.x, y + b.y, b.w, b.h, control_radius, theme.at(pressed ? "focus" : "panel"), pressed ? 1 : 0,
                    true, false);
        const auto& who = profiles.profiles()[size_t(profiles.active_index())];
        draw_profile_tile(r, who, b.x + 8, y + b.y + 8 + (pressed ? 2 : 0), 32);
        raw_label(r, who.name, b.x + 48, centred_label_y(who.name, 18, y + b.y + b.h / 2 + (pressed ? 2 : 0)), 18,
                  "ink", b.w - 56);
        if (home_bar_focus == 3) {
            chat_brackets(r, b.x, y + b.y, b.w, b.h, theme.at("accent"), 4);
        }
    }
    if (home_bar_focus == 1 && update_stage() != UpdateStage::None) {
        chat_brackets(r, home_bar_mark.x, y + home_bar_mark.y, home_bar_mark.w, home_bar_mark.h, theme.at("accent"), 4);
    }
    if (world_visible() && world().dark_lcd()) {
        // Draw the dock globe on a three-pixel grid.
        for (int row = -8; row <= 8; ++row) {
            const int span = int(std::round(std::sqrt(64 - row * row)));
            for (int col = -span; col <= span; ++col) {
                const bool grid = row % 4 == 0 || col == 0 || std::abs(col) == span / 2 || std::abs(col) == span;
                rect(r, 319 + col * 3, y + 443 + row * 3, 3, 3, grid ? "focus" : "accent");
            }
        }
    } else if (!world_visible() || !world_icon(r, "globe", 289, y + 413, 62)) {
        brand(r, 296, y + 420, 48);
    }
    // An update waiting: a small accent glass badge on the mark, like a DSi notice.
    if (update_stage() != UpdateStage::None) {
        const int bx = 332, by = y + 413;
        const Color accent = theme.at("accent");
        alpha_round(r, bx, by + 2, 22, 22, 11, shadow_colour(), preferences.dark ? 70 : 36);
        fill_round(r, bx - 2, by - 2, 26, 26, 13, theme.at("panel"));
        glossy_pill(r, bx, by, 22, 22, 11, accent);
        update_glyph(r, bx + 11, by + 11, 22, tile_ink(accent), update_stage() == UpdateStage::Ready);
        s.SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);
    }
}

void App::home_column_top(SDL_Renderer* r, int y) {
    if (world_stage() && world().finish != World::Finish::LCD && media.ready(r, world().scene)) {
        if (banner_shown()) {
            update_banner(r, y + 402);
        } else if (!library_ready) {
            world_caption(r, y, locale.text("Preparing your cartridges…"));
        } else if (!nearby_home_row(r, y, s.GetTicks())) {
            auto title = locale.text(category_title(home_selected));
            if (home_selected == last_played_tile && summary_ready && summary.groups[0].last_game) {
                title = summary.groups[0].last_title;
            }
            world_caption(r, y,
                          home_bar_focus == 4  ? world().activity_name()
                          : home_bar_focus < 0 ? title
                                               : time_text(clock_now()));
        }
        return;
    }
    const auto now = std::time(nullptr);
    const std::tm t = *std::localtime(&now);
    // Two square cards of 272 px on the upper screen's 16 px grid: x 32 and 336, y 112..384.
    constexpr int card = 272, card_top = 112, corner = card_radius;
    const int cx = 32 + card / 2, cy = y + card_top + card / 2, radius = card / 2 - 12;
    alpha_round(r, cx - card / 2, cy - card / 2 + 3, card, card, corner, shadow_colour(), preferences.dark ? 60 : 18);
    round_rect(r, cx - card / 2, cy - card / 2, card, card, corner, "line");
    round_rect(r, cx - card / 2 + 1, cy - card / 2 + 1, card - 2, card - 2, corner - 1, "panel");
    for (int i = 0; i < 12; i++) {
        const double a = i * 3.14159265358979 / 6;
        const int mx = cx + int(std::lround(std::sin(a) * (radius - 24))),
                  my = cy - int(std::lround(std::cos(a) * (radius - 24)));
        if (i % 3 == 0) {
            const std::string n = i == 0 ? "12" : std::to_string(i);
            raw_label(r, n, mx - label_width(n, 34, false) / 2, centred_label_y(n, 34, my), 34, "muted", 48);
        } else {
            rect(r, mx - 3, my - 3, 6, 6, "line"); // the DSi's small square marks
        }
    }
    auto hand = [&](double angle, int length, int weight, Color c) {
        s.SetRenderDrawColor(r, c.r, c.g, c.b, 255);
        const int ex = cx + int(std::lround(std::sin(angle) * length)),
                  ey = cy - int(std::lround(std::cos(angle) * length));
        for (int w = -weight / 2; w <= weight / 2; w++) {
            for (int v = -weight / 2; v <= weight / 2; v++) {
                s.RenderDrawLine(r, cx + w, cy + v, ex + w, ey + v);
            }
        }
    };
    hand((t.tm_hour % 12 + t.tm_min / 60.0) * 3.14159265358979 / 6, int(radius * .5), 4, theme.at("ink"));
    hand((t.tm_min + t.tm_sec / 60.0) * 3.14159265358979 / 30, int(radius * .78), 3, theme.at("ink"));
    hand(t.tm_sec * 3.14159265358979 / 30, int(radius * .84), 2, theme.at("accent"));
    rect(r, cx - 4, cy - 4, 8, 8, "ink");
    rect(r, cx - 2, cy - 2, 4, 4, "accent");
    // The calendar: month and year, weekday row, one cell per day, today lit.
    const int left = 336, top = y + card_top;
    // Seven columns share the card's inner width; the odd pixels go to the later ones.
    auto col_x = [&](int i) {
        return left + 1 + i * (card - 2) / 7;
    };
    alpha_round(r, left, top + 3, card, card, corner, shadow_colour(), preferences.dark ? 60 : 18);
    round_rect(r, left, top, card, card, corner, "line");
    round_rect(r, left + 1, top + 1, card - 2, card - 2, corner - 1, "panel");
    {
        char month[16];
        std::snprintf(month, sizeof(month), "%02d/%04d", t.tm_mon + 1, t.tm_year + 1900);
        raw_label(r, month, left + card / 2 - label_width(month, 22, false) / 2, top + 10, 22, "ink", 200);
    }
    static const std::array<const char*, 7> days = {"Su", "Mo", "Tu", "We", "Th", "Fr", "Sa"};
    const Color sunday = preferences.dark ? Color{235, 110, 110} : Color{200, 56, 56},
                saturday = preferences.dark ? Color{120, 160, 240} : Color{56, 96, 200};
    for (int i = 0; i < 7; i++) {
        const int x = col_x(i), cell = col_x(i + 1) - x;
        tint_rect(r, x, top + 44, cell, 26, i == 0 ? sunday : i == 6 ? saturday : theme.at("slot"));
        const std::string d = locale.text(days[size_t(i)]);
        raw_label_colour(r, d, x + cell / 2 - label_width(d, 14, false) / 2, centred_label_y(d, 14, top + 57), 14,
                         i == 0 || i == 6 ? Color{255, 255, 255} : theme.at("ink"), cell);
    }
    std::tm first = t;
    first.tm_mday = 1;
    first.tm_hour = 12;
    std::mktime(&first);
    std::tm next = t;
    next.tm_mon += 1;
    next.tm_mday = 0;
    next.tm_hour = 12;
    std::mktime(&next);
    const int start = first.tm_wday, days_in_month = next.tm_mday, rows = (start + days_in_month + 6) / 7;
    // The weeks share the card down to its bottom edge, as on the DSi: the
    // last row takes the odd pixels and the washes follow the corners.
    const int weeks_top = top + 70, weeks_bottom = top + card - 1, row_height = (weeks_bottom - weeks_top) / rows;
    auto row_top = [&](int row) {
        return row == rows ? weeks_bottom : weeks_top + row * row_height;
    };
    auto wash = [&](int x, int width, Color c) {
        for (int py = weeks_top; py < weeks_bottom; py++) {
            const int dy = py - (weeks_bottom - (corner - 1));
            const int inset =
                dy < 0 ? 0
                       : (corner - 1) - int(std::sqrt(std::max(0, (corner - 1) * (corner - 1) - (dy + 1) * (dy + 1))));
            const int from = x == left + 1 ? x + inset : x,
                      to = x + width == left + card - 1 ? x + width - inset : x + width;
            if (to > from) {
                tint_rect(r, from, py, to - from, 1, c);
            }
        }
    };
    // Like the DSi: the Sunday column washed pink, Saturday pale blue, a
    // fine grid between the days and today in a dotted frame.
    const Color grid = blend(theme.at("panel"), theme.at("line"), preferences.dark ? 70 : 55);
    wash(col_x(0), col_x(1) - col_x(0), blend(theme.at("panel"), sunday, preferences.dark ? 14 : 12));
    wash(col_x(6), col_x(7) - col_x(6), blend(theme.at("panel"), saturday, preferences.dark ? 14 : 12));
    for (int i = 1; i < 7; i++) {
        tint_rect(r, col_x(i), top + 44, 1, weeks_bottom - top - 44, grid);
    }
    for (int row = 0; row < rows; row++) {
        tint_rect(r, left + 1, row_top(row), card - 2, 1, grid);
    }
    for (int day = 1; day <= days_in_month; day++) {
        const int slot = start + day - 1, col = slot % 7, row = slot / 7;
        const int x = col_x(col), cell = col_x(col + 1) - x, ry = row_top(row), rh = row_top(row + 1) - ry;
        const bool today = day == t.tm_mday;
        if (today) {
            // In a bottom corner cell the dotted frame keeps clear of the card's rounded corner.
            const int p = row == rows - 1 && (col == 0 || col == 6) ? 6 : 3;
            fill_round(r, x + p, ry + p, cell - 2 * p + 1, rh - 2 * p + 1, 3, theme.at("panel"));
            const Color mark = theme.at("accent");
            for (int d = 0; d < cell - 2 * p; d += 3) {
                tint_rect(r, x + p + d, ry + p, 2, 2, mark);
                tint_rect(r, x + p + d, ry + rh - p - 1, 2, 2, mark);
            }
            for (int d = 0; d < rh - 2 * p + 1; d += 3) {
                tint_rect(r, x + p, ry + p + d, 2, 2, mark);
                tint_rect(r, x + cell - p - 1, ry + p + d, 2, 2, mark);
            }
        }
        const std::string n = std::to_string(day);
        raw_label_colour(r, n, x + cell / 2 - label_width(n, 16, false) / 2, centred_label_y(n, 16, ry + rh / 2 + 1),
                         16,
                         today      ? theme.at("accent")
                         : col == 0 ? sunday
                         : col == 6 ? saturday
                                    : theme.at("ink"),
                         cell);
    }
    // The clock and calendar speak for themselves; the tiles below already
    // say what they hold. Only a first scan and an update get a line.
    if (banner_shown()) {
        update_banner(r, y + 402);
        return;
    }
    if (library_ready) {
        nearby_home_row(r, y, s.GetTicks()); // friends nearby (nearby_screen.hpp)
    }
    if (!library_ready) {
        const std::string line = locale.text("Preparing your cartridges…");
        const int w = std::min(600, label_width(line, 16, false));
        raw_label(r, line, 320 - w / 2, y + 432, 16, "muted", 600);
    }
}
