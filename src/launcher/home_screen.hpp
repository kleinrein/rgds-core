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
    if (world_visible() && world().breeze && button >= 5) {
        home_selected = button == 5 ? album_tile() : button == 6 ? pictochat_tile : 2; // on Home or not
        open_category();
        return;
    }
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
    if (world_visible() && world().breeze && (home_bar_focus >= 0 || code == 8)) {
        const int previous = home_bar_focus;
        auto buttons = breeze_shortcuts();
        if (code == 9) {
            home_bar_focus = -1;
        } else if (home_bar_focus < 0) {
            home_bar_focus = buttons.front().button;
        } else if (code == 0 || code == 1) {
            auto it =
                std::find_if(buttons.begin(), buttons.end(), [&](const auto& b) { return b.button == home_bar_focus; });
            const int pos = int(it - buttons.begin()) + (code == 0 ? -1 : 1);
            home_bar_focus = buttons[size_t(std::clamp(pos, 0, int(buttons.size()) - 1))].button;
        }
        if (previous != home_bar_focus) {
            selected_at = s.GetTicks();
            breeze_motion.previous = home_selected;
            breeze_motion.previous_bar = previous;
            if (breeze_motion.distance && breeze_motion.offset(selected_at)) {
                // Finish the existing glide without restarting it for toolbar input.
                breeze_motion.previous_bar = home_bar_focus;
            } else {
                breeze_motion.distance = 0;
                breeze_motion.began = selected_at;
            }
        }
        dirty = true;
        return true;
    }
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
    if (world_visible() && world().breeze && code == 9) {
        return true;
    }
    if (code == 9 && row == last_row) {
        home_bar_focus = 0;
        dirty = true;
        return true;
    }
    const SDL_Rect here = boxes[size_t(row)][size_t(column)];
    const bool edge = (code == 0 && column == 0) || (code == 1 && column + 1 == int(rows[size_t(row)].size()));
    if (edge && home_turn(code == 0 ? -1 : 1, here)) {
        return true;
    }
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
        const int previous = column;
        const int next = column + (code == 0 ? -1 : 1);
        column = world_visible() && world().finish == World::Finish::LCD ? (next + count) % count
                                                                         : std::clamp(next, 0, count - 1);
        if (world_visible() && world().breeze && column != previous) {
            breeze_motion.select(previous, column, count, home_selected, -1, s.GetTicks());
        }
        // Only a place in the app dock is worth keeping; in the two-tile rows the side says it all.
        const auto& b = boxes[size_t(row)][size_t(column)];
        home_column_memory = row == last_row || world_visible() ? b.x + b.w / 2 : -1;
    } else {
        return false;
    }
    if (world_visible() && !world().breeze && world().finish == World::Finish::LCD &&
        (code == 0 || code == 1) && home_selected != rows[size_t(row)][size_t(column)]) {
        pearl_shift = code == 0 ? -136 : 136;
        pearl_at = s.GetTicks();
    }
    select_tile(rows[size_t(row)][size_t(column)], false);
    return true;
}

void App::home_column_touch(int x, int y) {
    const bool pearl = world_visible() && world().finish == World::Finish::LCD;
    const auto tiles = home_column_tiles();
    const bool breeze = pearl && world().breeze;
    if (breeze) {
        const bool left = x < 36 && !tiles.empty() && tiles.front().box.x < 0;
        const bool right = x >= 604 && !tiles.empty() && tiles.back().box.x + tiles.back().box.w > 640;
        if (y >= 186 && y < 304 && (left || right)) {
            home_bar_focus = -1;
            home_column_move(left ? 0 : 1);
            return;
        }
        for (const auto& item : breeze_shortcuts()) {
            if (point_in(item.box, x, y)) {
                return home_bar_activate(item.button);
            }
        }
        if (y >= 420) {
            if (home_bar_focus >= 0) {
                return home_bar_activate(home_bar_focus);
            }
            home_bar_focus = -1;
            if (x < 232) {
                home_selected = 0; // The Settings shortcut works even when its tile is hidden.
            }
            open_category();
            return;
        }
    }
    if (pearl && !breeze && world().home_view == World::HomeView::Rows && point_in({192, 315, 256, 69}, x, y)) {
        home_bar_focus = -1;
        open_category();
        return;
    }
    for (const auto& tile : tiles) {
        if (tile.contains(x, y)) {
            if (world_visible() && world().browse_covers() && tile.index != home_selected) {
                pearl_shift = x > 320 ? 70 : -70;
                pearl_at = s.GetTicks();
                select_tile(tile.index, false);
                return;
            }
            if (pearl && tile.index != home_selected) {
                if (breeze) {
                    const auto at = std::find_if(tiles.begin(), tiles.end(),
                                                 [&](const auto& t) { return t.index == home_selected; });
                    const int from = at == tiles.end() ? 0 : int(at - tiles.begin());
                    breeze_motion.select(from, int(&tile - tiles.data()), int(tiles.size()), home_selected,
                                         home_bar_focus, s.GetTicks());
                } else {
                    pearl_shift = tile.box.x + tile.box.w / 2 - 320;
                    pearl_at = s.GetTicks();
                }
                select_tile(tile.index, false);
                return;
            }
            select_tile(tile.index, false);
            open_category();
            return;
        }
    }
    if (breeze) {
        return;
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
    if (lite_home()) {
        return lite_panel(r, y, true);
    }
    if (world_visible() && world().breeze) {
        return breeze_home(r, y, true);
    }
    auto tiles = home_column_tiles();
    if (preferences.animations && home_page_at && s.GetTicks() - home_page_at < 220) { // the next page slides in
        const double left = 1 - (s.GetTicks() - home_page_at) / 220.;
        for (auto& tile : tiles) {
            tile.box.x += int(home_page_shift * left * left * left);
        }
    }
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
            const int half = std::min(13, 300 / int(tiles.size())), wide = std::max(3, 2 * half - 6);
            const int x = 320 + (2 * int(i) + 1 - int(tiles.size())) * half;
            round_rect(r, x - wide / 2, y + 281, wide, 13, std::min(3, wide / 2),
                       tiles[i].index == home_selected ? "accent" : "line");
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
            if (tile.index == last_played_tile && b.w >= 200) {
                const auto& group = summary.groups[0];
                if (summary_ready && group.last_game) {
                    game_icon(r, *group.last_game, bx + 16, by + 8 + sink, 64);
                    label(r, category_title(tile.index), bx + 96, by + 12 + sink, 14, "muted", b.w - 120);
                    raw_label(r, group.last_title, bx + 96, by + 34 + sink, 24, "ink", b.w - 120);
                } else {
                    round_rect(r, bx + 16, by + 8 + sink, 64, 64, well_radius, "slot");
                    ui_icon(r, SettingsIcon::Cartridge, bx + 48, by + 40 + sink, 32, "muted");
                    label(r, summary_ready ? "Nothing played yet" : "Preparing…", bx + 96, by + 18 + sink, 22, "muted",
                          b.w - 120);
                    if (summary_ready) {
                        label(r, "Your last game will appear here", bx + 96, by + 48 + sink, 14, "muted", b.w - 120);
                    }
                }
            } else if (b.w < 200) {
                // The app dock: the icon over its name, both centred, one size for every app.
                const std::string title = locale.text(category_title(tile.index));
                const int icon = 42;
                if (tile.index == last_played_tile && summary_ready && summary.groups[0].last_game) {
                    game_icon(r, *summary.groups[0].last_game, bx + (b.w - icon) / 2, by + 29 - icon / 2 + sink, icon);
                } else {
                    category_icon(r, tile.index, bx + (b.w - icon) / 2, by + 29 - icon / 2 + sink, icon);
                }
                const int size = label_width(title, 16, false) <= b.w - 12 ? 16 : 14;
                const int width = std::min(label_width(title, size, false), b.w - 12);
                raw_label(r, title, bx + (b.w - width) / 2, centred_label_y(title, size, by + 64 + sink), size, "ink",
                          b.w - 12);
            } else {
                const std::string title = locale.text(category_title(tile.index));
                category_icon(r, tile.index, bx + 16, by + (b.h - 48) / 2 + sink, 48);
                const std::string note = home_note(tile.index); // what is in it, where there is something to say
                const int size = label_width(title, 22, false) > b.w - 92 ? 18 : 22;
                raw_label(r, title, bx + 80, centred_label_y(title, size, by + b.h / 2 + sink - (note.empty() ? 0 : 9)),
                          size, "ink", b.w - 92);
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
    home_page_dots(r, y);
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
    if (lite_home()) {
        return lite_panel(r, y, false);
    }
    if (world_visible() && world().breeze) {
        return breeze_home(r, y, false);
    }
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

// Keep the icon positions, touch targets and focus order in sync as optional shortcuts appear.
std::vector<App::BreezeShortcut> App::breeze_shortcuts() {
    std::vector<BreezeShortcut> items;
    auto add = [&](int id, const char* icon, const char* title) {
        items.push_back({id, icon, locale.text(title), {}});
    };
    add(0, "display", "Display");
    add(5, "album", "Album");
    add(7, "heart", "Favourites");
    if (!pictochat_hidden()) {
        add(6, "chat", "Chat");
    }
    if (profiles.enabled()) {
        add(3, "profile", "Profiles");
    }
    if (update_stage() != UpdateStage::None) {
        add(1, "update", "Update");
    }
    add(4, "grid", world().activity_name());
    add(2, "clock", "Statistics");
    const int count = int(items.size());
    // Fixed end groups keep the display and utility controls in place as shortcuts appear.
    auto edge = [count](int i) {
        return i == 0 ? 0 : i >= count - 2 ? 640 - (count - i) * 76 : 96 + 392 * (i - 1) / (count - 3);
    };
    for (int i = 0; i < count; ++i) {
        items[size_t(i)].box = {edge(i), 0, edge(i + 1) - edge(i), 68};
    }
    return items;
}

// All upper-screen composites share one target. Each caller restores its own renderer target.
bool App::breeze_begin_canvas(SDL_Renderer* r) {
    if (!breeze_canvas) {
        breeze_canvas =
            s.CreateTexture(r, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_TARGET, breeze_side, breeze_side);
        if (breeze_canvas) {
            s.SetTextureBlendMode(breeze_canvas, SDL_BLENDMODE_BLEND);
        }
    }
    if (!breeze_canvas || s.SetRenderTarget(r, breeze_canvas) != 0) {
        return false;
    }
    s.SetRenderDrawColor(r, 0, 0, 0, 0);
    s.RenderClear(r);
    return true;
}

// An orbit of prints behind the Album wordmark. Draw the front print last.
void App::breeze_photos(SDL_Renderer* r, int cy, double time, double reveal) {
    auto previous = s.GetRenderTarget(r);
    std::array<double, 3> phases{time * .82, time * .82 + 2.0943951, time * .82 + 4.1887902};
    std::array<int, 3> order{0, 1, 2};
    std::sort(order.begin(), order.end(), [&](int a, int b) { return std::cos(phases[a]) < std::cos(phases[b]); });
    constexpr Color sky[] = {{85, 175, 225}, {243, 152, 103}, {114, 119, 190}};
    for (int i : order) {
        if (!breeze_begin_canvas(r)) {
            return;
        }
        fill_round(r, 3, 26, 248, 208, 5, {104, 110, 125});
        fill_round(r, 3, 22, 248, 208, 5, {253, 251, 245});
        tint_rect(r, 14, 33, 226, 168, sky[i]);
        fill_round(r, 45 + i * 60, 57, 46, 46, 23, {255, 240, 184});
        for (int x = 0; x < 226; x += 2) {
            const int h = 52 + int(29 * std::cos(x * .031 + i));
            tint_rect(r, 14 + x, 201 - h, 2, h, {91, 157, 146});
            const int hill = 32 + int(16 * std::sin(x * .024 + i));
            tint_rect(r, 14 + x, 201 - hill, 2, hill, {71, 126, 100});
        }
        s.SetRenderTarget(r, previous);
        const double a = phases[i];
        const int side = std::max(1, int((151 + 26 * std::cos(a)) * reveal));
        SDL_Rect dst{320 + int(86 * std::sin(a) * reveal) - side / 2, cy + int(84 * std::cos(a) * reveal) - side / 2,
                     side, side};
        s.SetTextureColorMod(breeze_canvas, 255, 255, 255);
        s.RenderCopyEx(r, breeze_canvas, nullptr, &dst, 23 * std::sin(a), nullptr, SDL_FLIP_NONE);
    }
}

// The leftmost toolbar control is the counterpart of HOME Menu Settings.
// Keep the five cubes independent of the selected profile and update state.
void App::breeze_tools(SDL_Renderer* r, int y, double time, double reveal) {
    const char* faces[] = {"heart", "chat", "grid", "clock", "album"};
    std::array<int, 5> order{0, 1, 2, 3, 4};
    std::array<BreezeOrbit, 5> cubes{};
    for (int i : order) {
        cubes[i] = BreezeOrbit::at(i, time);
    }
    std::sort(order.begin(), order.end(), [&](int a, int b) { return cubes[a].z < cubes[b].z; });
    for (int i : order) {
        auto art = world().icons.find(faces[i]);
        if (art == world().icons.end()) {
            continue;
        }
        const auto& pose = cubes[i];
        const int side = std::max(1, int(std::lround(pose.size * reveal)));
        const int cx = 320 + int(std::lround(pose.x * reveal));
        const int top = y + int(std::lround(pose.y)) - side / 2;
        const double a = std::fmod(pose.angle + 6.28318530718, 1.570796326795);
        const int left = int(std::lround(side * std::cos(a)));
        const int right = int(std::lround(side * std::sin(a)));
        int x = cx - (left + right) / 2;
        for (int w : {left, right}) {
            if (w > 0) {
                const int border = w / 10;
                const int radius = std::min(w / 3, 8);
                alpha_round(r, x, top, w, side, radius, {238, 246, 255}, int(120 * reveal));
                if (w > 6 && side > 6) {
                    alpha_round(r, x + 2, top + 2, w - 4, side - 4, std::max(0, radius - 2), {255, 255, 255},
                                int(65 * reveal));
                }
                media.rotate_art(r, art->second, {x + border, top + side / 10, w - 2 * border, side - 2 * (side / 10)},
                                 0., Uint8((135 + 120 * w / side) * reveal));
                x += w;
            }
        }
    }
}

// The back is unprinted. The title artwork belongs on the front only.
void App::breeze_cartridge(SDL_Renderer* r, const Game& game, int x, int y, double time, Uint8 opacity) {
    const double a = breeze_cartridge_angle(time);
    const double face = std::cos(a), scale = .68 + .32 * opacity / 255.;
    const int h = int(164 * scale), w = std::max(1, int(std::lround(204 * scale * std::abs(face))));
    const int depth = int(std::lround(20 * scale * std::sin(a))) * (face < 0 ? -1 : 1);
    const int left = x - w / 2 + depth / 2, top = y - h / 2;
    const int radius = std::min(w / 3, 13);
    alpha_round(r, std::min(left, left - depth), top, w + std::abs(depth), h, radius, {57, 62, 136}, opacity);
    alpha_round(r, left, top, w, h, radius, face < 0 ? Color{161, 171, 225} : Color{92, 102, 196}, opacity);
    if (face <= .04) {
        return;
    }
    const int inset = std::max(1, w / 11);
    SDL_Rect label{left + inset, top + 20, w - inset * 2, h - 40};
    alpha_round(r, label.x, label.y, label.w, label.h, std::min(4, label.w / 3), {35, 42, 81}, opacity);
    auto previous = s.GetRenderTarget(r);
    if (breeze_begin_canvas(r)) {
        bool printed = false;
        for (const char* file : game_icon_pictures) {
            const auto path = folder_for_game(game) / file;
            if (media.ready(r, path) && media.draw(r, path, {0, 0, breeze_side, breeze_side}, false)) {
                printed = true;
                break;
            }
        }
        if (!printed) {
            game_icon(r, game, 44, 44, 166);
        }
        s.SetRenderTarget(r, previous);
        s.SetTextureColorMod(breeze_canvas, 255, 255, 255);
        s.SetTextureAlphaMod(breeze_canvas, opacity);
        s.RenderCopyEx(r, breeze_canvas, nullptr, &label, 0, nullptr, SDL_FLIP_NONE);
        s.SetTextureAlphaMod(breeze_canvas, 255);
    }
}

void App::breeze_badge(SDL_Renderer* r, int bar, const char* icon, int x, int top, int size, double time,
                       Uint8 opacity) {
    const auto art = world().icons.find(icon);
    if (art == world().icons.end() || !preferences.animations) {
        world_icon(r, icon, x, top, size, opacity);
        return;
    }
    const double t = std::max(0., time - .28);
    const double turn = t * .62831853;
    auto draw = [&](int dx, int dy, int d, double roll) {
        media.rotate_art(r, art->second, {x + (size - d) / 2 + dx, top + (size - d) / 2 + dy, d, d}, roll, opacity);
    };
    switch (bar) {
    case 1: // Update: arrow lifts, then settles
        draw(0, -int(19 * std::pow(std::max(0., std::sin(t * 3.1)), 2)), size, 0);
        break;
    case 2: // Statistics: progress columns behind the dial
        for (int i = 0; i < 7; ++i) {
            const int h = int((36 + 23 * std::sin(t * 2.4 - i * .84)) * opacity / 255);
            alpha_round(r, x - 44 + 36 * i, top + size - h, 15, h, 6, theme.at("accent"), opacity * 2 / 3);
        }
        media.turn_icon(r, art->second, x, top, size, turn, opacity);
        break;
    case 3: // Profiles: exchange the two portraits in depth order
        for (int layer : {-1, 1}) {
            const int side = layer * (std::cos(turn) < 0 ? -1 : 1);
            const int d = int(size * (.78 + .16 * side * std::cos(turn)));
            draw(int(69 * side * std::sin(turn)), int(9 * side * std::sin(turn * 2)), d, 0);
        }
        break;
    case 4: { // Tile Shift: a quarter turn with a pause between moves
        const double step = t / 1.36;
        const double u = std::min(1., (step - std::floor(step)) * 2.4);
        draw(0, 0, size - int(16 * std::sin(u * 3.14159265)), 90 * (std::floor(step) + u * u * (3 - 2 * u)));
        break;
    }
    case 5: { // Album: fan out the prints, then flash.
        const double flash = std::max(0., 1 - std::abs(std::fmod(t, 3.8) - 1.24) * 7);
        const double fan = std::sin(turn) * std::sin(turn);
        draw(-int(38 * fan), 0, size - 12, -19 * fan);
        draw(int(24 * fan), 0, size - int(6 * flash), 7 * fan);
        alpha_round(r, x + 5 + int(24 * fan), top + 5, size - 10, size - 10, 26, {255, 255, 255}, int(180 * flash));
        break;
    }
    case 6: // Chat: travelling reply dots
        draw(0, int(4 * std::sin(4 * t)), size, -4 * std::sin(t * 2));
        for (int i = 0; i < 3; ++i) {
            const int hop = int(11 * std::max(0., std::sin(t * 5 - i * .8)));
            alpha_round(r, x + size + 9 + i * 17, top + size / 2 - hop, 11, 11, 5, theme.at("accent"), opacity);
        }
        break;
    default: // Both routes to Favourites show the same turning folder.
        media.turn_icon(r, art->second, x, top, size, turn, opacity);
        break;
    }
}

// Pinned games don't ship a HOME scene. Derive a repeatable choreography from
// the game's identity, independent of pin order, nickname or theme variation.
void App::breeze_game(SDL_Renderer* r, const Game& game, int x, int top, int size, double time, Uint8 opacity) {
    request_icon(r, game);
    const auto name = game.path.filename().string();
    const auto track = world().game_tracks.find(name);
    if (track == world().game_tracks.end() && game.system == "gba") {
        return breeze_cartridge(r, game, x + size / 2, top + size / 2, time, opacity);
    }
    auto previous = s.GetRenderTarget(r);
    if (!preferences.animations || !breeze_begin_canvas(r)) {
        game_icon(r, game, x, top, size);
        return;
    }
    game_icon(r, game, 0, 0, breeze_side);
    s.SetRenderTarget(r, previous);
    const auto pose = track == world().game_tracks.end() ? BreezeGame::at(name, time) : track->second.at(time);
    const int h = int(size * pose.scale), w = int(h * std::cos(pose.yaw));
    SDL_Rect dst{x + (size - w) / 2 + int(pose.x), top + (size - h) / 2 + int(pose.y), w, h};
    s.SetTextureAlphaMod(breeze_canvas, opacity);
    s.SetTextureColorMod(breeze_canvas, 103, 126, 151);
    const int depth = int(12 * std::sin(pose.yaw));
    for (int i = depth; i; i += i < 0 ? 1 : -1) {
        SDL_Rect rim = dst;
        rim.x -= i;
        s.RenderCopyEx(r, breeze_canvas, nullptr, &rim, pose.roll, nullptr, SDL_FLIP_NONE);
    }
    s.SetTextureColorMod(breeze_canvas, 255, 255, 255);
    s.RenderCopyEx(r, breeze_canvas, nullptr, &dst, pose.roll, nullptr, SDL_FLIP_NONE);
    s.SetTextureAlphaMod(breeze_canvas, 255);
}

// First light the disc in its own plane. Project the composite once, so the
// highlight, transparent hub and grooves all narrow to the same rim.
void App::breeze_disc(SDL_Renderer* r, int cy, double time, double reveal) {
    const auto pose = BreezeDisc::at(time);
    const double face = std::abs(pose.ratio);
    const int radius = std::max(1, int(std::lround(136 * reveal)));
    const int half = std::max(1, int(std::lround(radius * face)));
    cy += int(std::lround(pose.lift * reveal));
    SDL_Rect dst{320 - radius, cy - half, radius * 2, half * 2};
    const auto& art = world().icons;
    if (!preferences.rich_icons || !art.count("disc")) {
        return;
    }
    constexpr int side = breeze_side;
    SDL_Texture* previous = s.GetRenderTarget(r);
    if (!breeze_begin_canvas(r)) {
        media.rotate_art(r, art.at("disc"), dst, pose.roll);
        return;
    }
    world_icon(r, "disc", 0, 0, side);
    if (pose.strength > .01 && art.count("reflection")) {
        constexpr double rad = 3.141592653589793 / 180.;
        const double a = (pose.glint - pose.roll) * rad;
        const double shine = std::atan2(std::sin(a), face * std::cos(a)) / rad;
        // The bright lobe of the material starts 27 degrees above horizontal.
        media.rotate_art(r, art.at("reflection"), {0, 0, side, side}, shine + 27 + (pose.ratio < 0 ? 180 : 0),
                         Uint8(std::lround(255 * pose.strength)));
    }
    s.SetRenderTarget(r, previous);
    const int depth = int(std::lround(4 * reveal * (1 - face)));
    const double angle = pose.roll * .01745329252;
    for (int i = depth; i > 0; --i) {
        SDL_Rect rim = dst;
        rim.x += int(std::lround(i * std::sin(angle)));
        rim.y -= int(std::lround(i * std::cos(angle)));
        const Uint8 light = i == depth ? 96 : 214;
        s.SetTextureColorMod(breeze_canvas, light, light, light);
        s.RenderCopyEx(r, breeze_canvas, nullptr, &rim, pose.roll, nullptr, SDL_FLIP_NONE);
    }
    const Uint8 light = Uint8(101 + 154 * std::min(1., face * 2.7));
    s.SetTextureColorMod(breeze_canvas, light, light, light);
    s.RenderCopyEx(r, breeze_canvas, nullptr, &dst, pose.roll, nullptr, SDL_FLIP_NONE);
}

void App::breeze_instrument(SDL_Renderer* r, int cy, size_t tile, double time, double reveal) {
    const Color silver{171, 188, 204}, dark{41, 58, 74}, ice{229, 244, 251};
    constexpr double tau = 6.28318530718;
    auto dot = [&](double x, double y, double radius, Color ink) {
        const int d = int(std::lround(radius * reveal));
        if (d > 0) {
            fill_round(r, 320 + int(std::lround(x * reveal)) - d, cy + int(std::lround(y * reveal)) - d, 2 * d, 2 * d,
                       d, ink);
        }
    };
    if (tile == 3) {
        dot(0, 0, 122, dark);
        dot(0, -2, 119, silver);
        dot(0, 0, 111, ice);
        dot(0, 0, 107, {62, 101, 134});
        for (int i = 0; i < 60; i++) {
            const double a = i * tau / 60;
            dot(96 * std::sin(a), -96 * std::cos(a), i % 5 ? 1.7 : 4, ice);
        }
        auto hand = [&](double a, int length, int width, Color ink) {
            for (int i = -8; i <= length; i += 2) {
                dot(i * std::sin(a), -i * std::cos(a), width, ink);
            }
        };
        hand(-1.1 - time * .065, 66, 5, ice);
        hand(.47 - time * .78, 88, 3, {100, 238, 253});
        dot(0, 0, 9, silver);
    } else {
        auto gear = [&](int x, int y, int teeth, double a) {
            const double radius = teeth * 6.;
            for (int i = 0; i < teeth; i++) {
                const double theta = a + i * tau / teeth;
                dot(x + radius * std::cos(theta), y + radius * std::sin(theta), 14, dark);
                dot(x + radius * std::cos(theta), y - 3 + radius * std::sin(theta), 12, silver);
            }
            dot(x, y, radius, dark);
            dot(x, y - 3, radius - 2, silver);
            dot(x, y, radius - 11, dark);
            for (int i = 0; i < 6; i++) {
                const double theta = a + i * tau / 6;
                for (int k = 0; k < radius - 8; k += 6) {
                    dot(x + k * std::cos(theta), y + k * std::sin(theta), 8, silver);
                }
            }
            dot(x, y, 21, ice);
            dot(x, y, 12, dark);
        };
        gear(-32, -30, 14, .32 * time);
        gear(71, 67, 9, -.32 * time * 14 / 9 + .32);
    }
}

void App::breeze_banner(SDL_Renderer* r, int y, size_t tile, const std::string& title, double reveal, double time) {
    const Color accent = album_at(tile)                     ? Color{224, 128, 14}
                         : store_at(tile)                   ? Color{51, 148, 78}
                         : pictochat_at(tile)               ? Color{0, 146, 175}
                         : music_at(tile) || media_at(tile) ? Color{37, 137, 193}
                         : tile == last_played_tile         ? Color{223, 105, 14}
                         : tile == 1                        ? Color{0, 139, 156}
                         : tile == 3                        ? Color{0, 121, 216}
                                                            : Color{65, 114, 170};
    const int cy = y + 247;
    if (tile == last_played_tile || music_at(tile) || media_at(tile)) {
        if (tile != last_played_tile) {
            for (int i = -7; i <= 7; ++i) {
                const int h = int(reveal * (31 + 24 * std::sin(time * (4 + .14 * i) + i * 1.24)));
                if (h > 0) {
                    alpha_round(r, 314 + int(i * 22 * reveal), cy - h, 12, h * 2, 6, accent, 120);
                }
            }
        }
        breeze_disc(r, cy, time, reveal);
    } else if (album_at(tile)) {
        breeze_photos(r, cy, time, reveal);
    } else if (pictochat_at(tile) || store_at(tile)) {
        const int side = std::max(1, int(224 * reveal));
        const bool chat = pictochat_at(tile);
        const auto art = world().icons.find(chat ? "chat" : "apps");
        if (art != world().icons.end()) {
            const double turn = std::max(0., time - .28) * .62831853;
            const double hop = std::max(0., std::sin(time * 3.2));
            if (chat) {
                for (int i : {-1, 1}) {
                    const int d = side * 2 / 3;
                    const int lift = int(side * (.21 * i + .065 * std::sin(time * 3.4 + i)));
                    media.turn_icon(r, art->second, 320 - d / 2 + i * side / 4, cy - d / 2 + lift, d,
                                    .54 * std::sin(2 * turn + i), 255);
                }
            } else {
                media.turn_icon(r, art->second, 320 - side / 2, cy - side / 2 - int(22 * hop * hop), side, turn, 255);
            }
        }
    } else if (tile == 1) {
        const int radius = std::max(1, int(std::lround(124 * reveal)));
        const auto grid = world().icons.find("meridians");
        if (world_icon(r, "orb", 320 - radius, cy - radius, radius * 2) && grid != world().icons.end()) {
            media.rotate_art(r, grid->second, {320 - radius, cy - radius, radius * 2, radius * 2},
                             -23 + 12 * std::sin(time * .72));
        }
    } else {
        breeze_instrument(r, cy, tile, time, reveal);
    }
    // Keep the type rasterized at stable sizes throughout the short reveal.
    if (reveal < .46) {
        return;
    }
    auto lettering = [&](const std::string& text, int x, int center, int size, int w, Color ink) {
        const int top = centred_label_y(text, size, center);
        raw_label_colour(r, text, x + 2, top + 5, size, {31, 38, 48}, w);
        for (int dx : {-3, 0, 3}) {
            for (int dy : {-3, 0, 3}) {
                if (dx || dy) {
                    raw_label_colour(r, text, x + dx, top + dy, size, {255, 255, 255}, w);
                }
            }
        }
        raw_label_colour(r, text, x, top, size, ink, w);
        raw_label_colour(r, text, x + 1, top, size, ink, w);
    };
    int size = 84;
    while (size > 32 && label_width(title, size, false) > 460) {
        size -= 4;
    }
    const int w = std::min(460, label_width(title, size, false));
    const int left = 320 - (w + 106) / 2;
    const int offset = int((1 - reveal) * 68);
    lettering("RG DS", left - offset, cy - 52, 54, 208, blend(accent, {20, 40, 65}, 24));
    lettering(title, left + offset, cy + 24, size, w, accent);
    if (tile == last_played_tile && summary_ready && summary.groups[0].last_game) {
        game_icon(r, *summary.groups[0].last_game, left + w + 14 + offset, cy - 49, 98);
    } else {
        category_icon(r, tile, left + w + 14 + offset, cy - 49, 98);
    }
}

void App::breeze_home(SDL_Renderer* r, int y, bool lower) {
    auto centered = [&](const std::string& title, int x, int cy, int size, int max_width) {
        const int w = std::min(max_width, label_width(title, size, false));
        raw_label(r, title, x - w / 2, centred_label_y(title, size, y + cy), size, "ink", w);
    };
    const auto items = breeze_shortcuts();
    const auto tiles = world_tiles(breeze_frame);
    const auto active =
        std::find_if(tiles.begin(), tiles.end(), [&](const auto& t) { return t.index == home_selected; });
    const int index = active == tiles.end() ? 0 : int(active - tiles.begin());
    const int count = std::max(1, int(tiles.size()));
    const int cursor = BreezeMotion::center(index - breeze_motion.window(index, count), count);
    const bool moving = preferences.animations && breeze_motion.offset(breeze_frame) && home_bar_focus < 0;
    const unsigned age = preferences.animations ? breeze_motion.age(breeze_frame) : 1000;
    // Bottom text changes as the strip stops. The previous upper banner then shrinks away.
    const bool outgoing = moving || (!lower && age < 80);
    const bool valid = outgoing && std::any_of(tiles.begin(), tiles.end(),
                                               [&](const auto& t) { return t.index == breeze_motion.previous; });
    const size_t shown = valid ? breeze_motion.previous : home_selected;
    const int bar = valid ? breeze_motion.previous_bar : home_bar_focus;
    const bool resume = shown == last_played_tile && summary_ready && summary.groups[0].last_game;
    auto title = resume ? summary.groups[0].last_title : locale.text(category_title(shown));
    const char* shortcut = nullptr;
    for (const auto& item : items) {
        if (item.button == bar) {
            title = item.title;
            shortcut = item.icon;
        }
    }
    const double pulse = preferences.animations ? std::cos(world_frame * .00628318530718) : 0.;
    const bool night = world().night;
    const Color shade = night ? Color{2, 8, 19} : Color{65, 98, 146};
    const Color white{255, 255, 255}, panel = theme.at("panel"), edge = theme.at("line");
    auto strip = [&](int x, int top, int width, int height, bool pressed) {
        const Color base = pressed ? theme.at("focus") : night ? Color{7, 8, 10} : panel;
        const Color end = blend(base, edge, pressed || night ? 9 : 28);
        for (int i = 0; i < 16; ++i) {
            const int start = i * height / 16, stop = (i + 1) * height / 16;
            tint_rect(r, x, y + top + start, width, stop - start, blend(base, end, i * 100 / 15));
        }
        alpha_round(r, x, y + top, width, 2, 0, white, night ? 34 : 210);
        alpha_round(r, x, y + top + 2, width, height / 2 - 2, 0, white, night ? 10 : 58);
    };
    if (!lower) {
        const auto touch = world_response();
        // Real banners have a variable load gap. Keep it short and deterministic for local icons.
        const unsigned delay = home_bar_focus < 0 ? 330 : 135;
        const double reveal =
            outgoing ? 1. - std::min(1., age / 80.) : std::clamp((double(age) - delay) / 100., 0., 1.);
        const auto subject = std::make_pair(shown, bar);
        if (reveal == 0) {
            breeze_subject.reset();
        } else if (breeze_subject != subject) {
            breeze_subject = subject;
            breeze_started = breeze_frame;
        }
        const double time = preferences.animations ? (breeze_frame - breeze_started) * .001 : 0.;
        // Favourites keeps the star and caption of the reference folder. The other
        // built-ins use full banners, even when reached from a custom Home list.
        if (shortcut && bar == 0 && reveal > 0) {
            breeze_tools(r, y, time, reveal);
        } else if (!shortcut && shown < home_count && shown != 2 && reveal > 0) {
            breeze_banner(r, y, shown, title, reveal, time);
        } else if (reveal > 0) {
            const int size = int(std::lround((world().icon_size + touch.grow) * (.68 + .32 * reveal)));
            const int x = world().icon_x - size / 2 + touch.dx;
            const int top = y + world().icon_y - size / 2 + touch.dy;
            const Uint8 opacity = Uint8(std::lround(255 * reveal));
            if (shortcut || (shown == 2 && preferences.rich_icons)) {
                breeze_badge(r, bar, shortcut ? shortcut : "heart", x, top, size, time, opacity);
            } else if (const auto game = home_game(shown)) {
                breeze_game(r, *game, x, top, size, time, opacity);
            } else {
                category_icon(r, shown, x, top + int(world().drift * std::sin(time * 1.7)), size, opacity);
            }
            const auto pin = shortcut ? nullptr : home_pin(shown);
            if (reveal > .5 && pin && pin->system == "gba" && pin->target.rfind("game:", 0) == 0) {
                const int width = std::clamp(label_width(title, 25, false) + 138, 336, 572);
                const int left = 320 - width / 2;
                alpha_round(r, left, y + 285, width, 94, 9, edge, 168);
                alpha_round(r, left + 2, y + 287, width - 4, 90, 8, panel, 236);
                alpha_round(r, left + 3, y + 288, 96, 88, 7, shade, night ? 120 : 65);
                centered("GBA", left + 51, 332, 24, 86);
                centered(title, 369, 332, 25, width - 122);
            } else if (reveal > .5) {
                world_caption(r, y, title);
            }
        }
        if (banner_shown()) {
            update_banner(r, y + 402);
        } else if (!library_ready) {
            centered(locale.text("Preparing your cartridges…"), 320, 434, 20, 600);
        } else if (!nearby_home_row(r, y, s.GetTicks())) {
            const int pitch = std::min(15, 420 / count), width = 32 + int(tiles.size()) * pitch;
            if (!night) {
                alpha_round(r, -20, y + 430, width + 30, 76, 22, shade, 26);
                alpha_round(r, -20, y + 432, width + 28, 76, 21, panel, 188);
            }
            for (size_t i = 0; i < tiles.size(); ++i) {
                const bool current = tiles[i].index == shown;
                const int d = current ? 12 : std::min(8, pitch);
                round_rect(r, 22 + int(i) * pitch - d / 2, y + 456 - d / 2, d, d, d / 2, current ? "accent" : "line");
            }
            if (!night) {
                alpha_round(r, 476, y + 430, 192, 76, 22, shade, 26);
                alpha_round(r, 478, y + 432, 192, 76, 21, panel, 188);
            }
            key_hints(r, 559, y + 456, {{"A", "Open"}}, 0, 22, 148);
        }
        return;
    }

    strip(0, 0, 640, 68, false);
    rect(r, 0, y + 67, 640, 2, "line");
    for (const auto& group : {SDL_Rect{-18, y, 114, 60}, SDL_Rect{488, y, 170, 60}}) {
        alpha_round(r, group.x, group.y + 2, group.w, group.h, 16, edge, 148);
        const Color face = night ? Color{20, 21, 24} : panel;
        fill_round(r, group.x, group.y, group.w, group.h, 16, face);
        tint_rect(r, group.x, group.y, group.w, 16, face);
    }
    rect(r, 564, y, 1, 56, "slot");
    for (const auto& item : items) {
        if (item.button == home_bar_focus) {
            const int half = 37 + int(std::lround(pulse));
            world_icon(r, "cursor", item.box.x + item.box.w / 2 - half, y + 33 - half, 2 * half);
        }
    }
    for (const auto& item : items) {
        const auto b = item.box;
        const int cx = b.x + b.w / 2;
        const bool down = pointer_down && point_in(b, down_x, down_y) && point_in(b, contact_x, contact_y);
        if (down && item.button != home_bar_focus) {
            round_rect(r, b.x + 3, y + 2, b.w - 6, 63, 12, "accent");
            round_rect(r, b.x + 6, y + 5, b.w - 12, 57, 9, "focus");
        }
        // Use the same artwork as Home and Settings, including the optional profile and update buttons.
        const int half = item.button == home_bar_focus ? 27 + int(std::lround(2 * world_pop())) : 25;
        const int cy = y + (down ? 37 : 33);
        if (!world_icon(r, item.icon, cx - half, cy - half, 2 * half)) {
            world_icon(r, std::string("bar-") + item.icon, cx - 33, cy - 33, 66);
        }
    }

    const bool left = !tiles.empty() && tiles.front().box.x < 0;
    const bool right = !tiles.empty() && tiles.back().box.x + tiles.back().box.w > 640;
    // The small track follows the visible three-slot window, including partial steps.
    if (count > 3) {
        const int span = 624 * 3 / count;
        const int slide = moving ? breeze_motion.offset(breeze_frame) : 0;
        const int pos = breeze_motion.window(index, count) * BreezeMotion::pitch - slide;
        const int x = 8 + std::clamp(pos * 624 / (count * BreezeMotion::pitch), 0, 624 - span);
        alpha_round(r, x, y + 69, span, 5, 2, theme.at("accent"), moving ? 224 : 108);
    }
    // The caption stays within the panel while its stem points at the active slot.
    const int start = std::clamp(tiles.empty() ? 20 : tiles.front().box.x - 62, -28, 20);
    const int end = std::clamp(tiles.empty() ? 620 : tiles.back().box.x + BreezeMotion::tile + 62, 620, 668);
    alpha_round(r, start, y + 77, end - start, 345, 24, edge, night ? 94 : 118);
    alpha_round(r, start + 2, y + 79, end - start - 4, 341, 22, night ? Color{17, 18, 22} : theme.at("slot"),
                night ? 255 : 170);
    alpha_round(r, start + 3, y + 81, end - start - 6, 337, 20, shade, night ? 95 : 23);
    if (home_bar_focus < 0) {
        const int cx = std::clamp(cursor, 304, 336);
        for (int i = 8; i > 0; --i) {
            alpha_round(r, cx - 256 - i, y + 104 - i, 512 + i * 2, 118 + i * 2, 16 + i, shade, night ? 13 : 6);
        }
        rect(r, cursor - 2, y + 216, 4, 39, "panel");
        triangle(r, cursor, y + 241, 12, 12, "panel", false);
        round_rect(r, cx - 256, y + 98, 512, 120, 18, "panel");
        alpha_round(r, cx - 255, y + 99, 510, 118, 17, white, night ? 22 : 130);
        alpha_round(r, cx - 254, y + 101, 508, 116, 16, panel, 235);
        centered(title, cx, 158, 32, 478);
    }
    for (const auto& tile : tiles) {
        world_tile(r, y, tile);
    }
    if (home_bar_focus < 0) {
        const SDL_Rect slot{cursor - 70, 252, 140, 140};
        const bool pressed = pointer_down && point_in(slot, down_x, down_y) && point_in(slot, contact_x, contact_y);
        const int half = 88 + int(std::lround(3 * pulse)) - (pressed ? 3 : 0);
        if (!world_icon(r, "cursor", cursor - half, y + BreezeMotion::row - half, 2 * half)) {
            chat_brackets(r, slot.x, y + slot.y, slot.w, slot.h, theme.at("accent"), 5);
        }
    }
    for (int side : {-1, 1}) {
        if (side < 0 ? !left : !right) {
            continue;
        }
        const int slide = moving ? breeze_motion.offset(breeze_frame) : 0;
        if (side * slide < 0 && (side < 0 ? breeze_motion.first == 1 : breeze_motion.first == count - 4)) {
            continue; // Reveal the newly available arrow once the strip lands.
        }
        const int cx = 320 + side * 304;
        const bool down = pointer_down && point_in({cx - 18, 186, 36, 118}, contact_x, contact_y);
        const int x = side < 0 ? -43 : 608;
        alpha_round(r, x - 2, y + 184, 79, 122, 39, shade, 75);
        alpha_round(r, x, y + 186, 75, 118, 37, down ? theme.at("focus") : panel, down ? 255 : 243);
        for (int i = -11; i <= 11; ++i) {
            const int w = 12 - std::abs(i);
            rect(r, cx + (side < 0 ? 4 - w : -4), y + 245 + i, w, 1, "accent");
        }
    }
    rect(r, 0, y + 419, 640, 1, "line");
    if (home_bar_focus >= 0) {
        const bool down = pointer_down && down_y >= 420 && contact_y >= 420;
        strip(0, 420, 640, 60, down);
        alpha_round(r, 2, y + 422, 636, 74, 13, edge, 110);
        alpha_round(r, 4, y + 424, 632, 72, 11, down ? theme.at("focus") : panel, 245);
        alpha_round(r, 6, y + 425, 628, 24, 9, white, night ? 10 : 120);
        for (const auto& item : items) {
            if (item.button == home_bar_focus) {
                centered(item.title, 320, down ? 452 : 450, 32, 600);
            }
        }
        return;
    }
    for (int i : {0, 1}) {
        const SDL_Rect b{i ? 232 : 0, 420, i ? 408 : 232, 60};
        const bool down = pointer_down && point_in(b, down_x, down_y) && point_in(b, contact_x, contact_y);
        strip(b.x, b.y, b.w, b.h, down);
        alpha_round(r, b.x + 1, y + 422, b.w - 2, 74, 13, edge, 102);
        alpha_round(r, b.x + 3, y + 424, b.w - 6, 72, 11,
                    down    ? theme.at("focus")
                    : night ? Color{6, 7, 9}
                            : panel,
                    243);
        alpha_round(r, b.x + 5, y + 425, b.w - 10, 24, 9, white, night ? 10 : 120);
        centered(locale.text(i ? "Open" : "Settings"), b.x + b.w / 2, down ? 452 : 450, 32, b.w - 24);
    }
    rect(r, 231, y + 420, 2, 60, "line");
}
