#pragma once
// Nearby stamp cards. Included after the launcher class from nearby_screen.hpp.

// The other panel of the stamp book. The two little handhelds wear their owners' colours.
void App::nearby_postcard(SDL_Renderer* r, int y) {
    const auto* f = nearby_friend(nearby.stamp_key);
    if (!f) {
        return;
    }
    const auto* here = nearby::find(nearby.status, f->key);
    const auto me = nearby::split_tabs(nearby.me_line);
    const std::string my_name = me.size() == 4 ? me[3] : "RG DS";
    const int my_colour = me.size() == 4 ? nearby::small(me[1], 0, 15) : preferences.accent;
    const Color sky = preferences.dark ? Color{39, 46, 94} : Color{117, 200, 250};
    const Color low = preferences.dark ? Color{133, 107, 164} : Color{227, 250, 255};
    const Color cloud = blend(low, Color{255, 255, 255}, preferences.dark ? 12 : 90);
    const Color grass = preferences.dark ? Color{58, 121, 120} : Color{141, 219, 157};
    const Color outline{43, 57, 82}, white{255, 255, 255};
    const auto now = s.GetTicks();
    const double t = preferences.animations ? std::min(1.0, (now - nearby.view_at) / 800.0) : 1;
    if (t < 1) {
        micro_until = std::max(micro_until, now + 40);
    }
    for (int i = 0; i < 30; ++i) {
        tint_rect(r, 0, y + i * 10, 640, 10, blend(sky, low, i * 100 / 29));
    }
    for (const auto& p : {SDL_Point{24, 76}, SDL_Point{170, 34}, SDL_Point{412, 54}, SDL_Point{522, 108}}) {
        const int x = p.x + int(10 * t), h = y + p.y;
        tint_rect(r, x, h, 80, 10, cloud);
        tint_rect(r, x + 10, h - 10, 52, 10, cloud);
        tint_rect(r, x + 22, h - 20, 26, 10, cloud);
    }
    for (int x = 0; x < 640; x += 8) {
        const int ridge = 176 + 8 * int(std::sin(x * .026) * 3);
        tint_rect(r, x, y + ridge, 8, 300 - ridge, blend(grass, sky, 44));
        const int hill = 236 + 4 * int(std::cos(x * .019) * 4);
        tint_rect(r, x, y + hill, 8, 300 - hill, grass);
        tint_rect(r, x, y + hill, 8, 6, blend(grass, white, 24));
    }
    for (int i = 0; i < 17; ++i) {
        const int x = 11 + i * 38, h = y + 258 + i * 19 % 33;
        tint_rect(r, x, h, 12, 4, i % 2 ? white : Color{255, 227, 114});
        tint_rect(r, x + 4, h - 4, 4, 12, i % 2 ? white : Color{255, 227, 114});
    }
    for (int side = 0; side < 2; ++side) {
        const int cx = side ? 428 : 212;
        const int colour = side ? (here ? here->colour : f->colour) : my_colour;
        const Color shell = rgds::ds_colours[size_t(std::clamp(colour, 0, 15))].rgb;
        const int top = y + 122 - int(20 * std::sin(std::clamp(2.0 * t - side * .45, 0., 1.) * 3.14159));
        fill_round(r, cx - 74, y + 248, 148, 16, 8, blend(grass, outline, 22));
        for (int half = 0; half < 2; ++half) {
            const int sy = top + half * 66;
            fill_round(r, cx - 69, sy, 138, 70, 12, outline);
            fill_round(r, cx - 65, sy + 4, 130, 62, 9, shell);
            tint_rect(r, cx - 55, sy + 5, 110, 3, blend(shell, white, 36));
            fill_round(r, cx - 40, sy + 10, 80, 50, 6, outline);
            fill_round(r, cx - 36, sy + 14, 72, 42, 3, half ? blend(white, sky, 30) : white);
        }
        for (int sign : {-1, 1}) {
            tint_rect(r, cx + sign * 18 - 4, top + 24, 8, 13, outline);
            tint_rect(r, cx + sign * 25 - 5, top + 40, 10, 5, Color{255, 155, 168});
            fill_round(r, cx + 49 + sign * 5, top + 97 - sign * 4, 8, 8, 4, outline);
        }
        tint_rect(r, cx - 61, top + 98, 18, 6, outline);
        tint_rect(r, cx - 55, top + 92, 6, 18, outline);
        tint_rect(r, cx - 8, top + 39, 16, 5, outline);
        tint_rect(r, cx - 12, top + 35, 4, 5, outline);
        tint_rect(r, cx + 8, top + 35, 4, 5, outline);
        beam_avatar(r, cx, top + 101, 16, side ? nearby_name(f->key) : my_name, colour, false);
    }
    static constexpr int heart[] = {0x66, 0xff, 0xff, 0xff, 0x7e, 0x3c, 0x18};
    for (int row = 0; row < 7; ++row) {
        for (int col = 0; col < 8; ++col) {
            if (heart[row] & (1 << col)) {
                tint_rect(r, 288 + col * 8, y + 62 + row * 8 + int(32 * (1 - t)), 8, 8,
                          row < 2 ? Color{255, 125, 149} : Color{240, 71, 112});
            }
        }
    }
    const auto names = my_name + "  &  " + nearby_name(f->key);
    raw_label(r, names, 320 - std::min(560, label_width(names, 28, false)) / 2, y + 320, 28, "ink", 560);
    const auto since = locale.text("Friends since " + f->since);
    raw_label(r, since, 320 - std::min(560, label_width(since, 18, false)) / 2, y + 364, 18, "muted", 560);
    if (nearby.pocket.confirm) {
        key_hints(r, 320, y + 438, {{"B", "Back"}}, 0, 16, 560);
    } else if (nearby.friends.size() > 1) {
        key_hints(r, 320, y + 438, {{"L", "Previous"}, {"R", "Next"}, {"B", "Back"}}, 0, 16, 560);
    } else {
        key_hints(r, 320, y + 438, {{"B", "Back"}}, 0, 16, 560);
    }
}

// X opens the newest encounter. Page through the saved roster, so a friend going offline never moves the card.
constexpr int nearby_book = 400000, nearby_prev = 400001, nearby_next = 400002, nearby_play = 400003;
constexpr int nearby_walk = 400004, nearby_begin = 400005;

void App::nearby_turn_card(int step) {
    if (nearby_visibility() == nearby::Off || nearby.friends.empty() || nearby_card()) {
        return;
    }
    const int count = int(nearby.friends.size());
    auto index = [&](const std::string& key) {
        for (int i = 0; i < count; ++i) {
            if (nearby.friends[size_t(i)].key == key) {
                return i;
            }
        }
        return -1;
    };
    int page = index(nearby.stamp_key);
    if (page < 0) {
        page = index(nearby.fresh_stamp);
        const int focus = cc.sheet_focus - 2;
        if (page < 0 && focus >= 0 && focus < int(nearby.status.here.size())) {
            page = index(nearby.status.here[size_t(focus)].key);
        }
    }
    nearby.stamp_key = nearby.friends[size_t((std::max(page, 0) + step + count) % count)].key;
    if (nearby.fresh_stamp == nearby.stamp_key) {
        nearby.fresh_stamp.clear();
        if (preferences.menu_haptics) {
            haptics.play(Haptic::Favourite);
        }
    }
    nearby.view_at = s.GetTicks();
    sound_intent(step ? MenuCue::Navigate : MenuCue::Open);
    dirty = true;
}

void App::nearby_draw_album(SDL_Renderer* r, SDL_Rect box, bool live) {
    const auto* f = nearby_friend(nearby.stamp_key);
    if (!f) {
        return;
    }
    const auto it = nearby.album.find(f->key);
    const nearby::StampCard card = it == nearby.album.end() ? nearby::StampCard{} : it->second;
    const auto* here = nearby::find(nearby.status, f->key);
    const int x = box.x, y = box.y, cx = x + box.w / 2;
    const Color ink = theme.at("ink"), panel = theme.at("panel"), accent = theme.at("accent");
    const int colour = here ? here->colour : f->colour;
    const Color tint = rgds::ds_colours[size_t(std::clamp(colour, 0, 15))].rgb;
    const bool pressing = live && cc.touch == cc::Ui::Touch::Press && pointer_down;
    const auto name = nearby_name(f->key);
    const auto page = std::to_string(f - nearby.friends.data() + 1) + " / " + std::to_string(nearby.friends.size());
    const auto& walk = nearby.pocket;
    const int w = (box.w - 48) / 2;
    if (walk.confirm) {
        const auto reason = pocket_blocked();
        auto middle = [&](const std::string& text, int ty, int size, const char* colour) {
            const auto words = locale.text(text);
            raw_label(r, words, cx - std::min(526, label_width(words, size, false)) / 2, y + ty, size, colour, 526);
        };
        fill_round(r, x + 16, y + 14, box.w - 32, 244, 16, blend(panel, accent, preferences.dark ? 20 : 8));
        fill_round(r, cx - 25, y + 29, 50, 50, 25, accent);
        cc_glyph(r, CcGlyph::Bluetooth, cx, y + 54, 28, theme.at("on_accent"));
        middle("Pocket encounters", 87, 24, "ink");
        middle("Both friends start a walk. No Wi-Fi needed.", 128, 17, "ink");
        middle("Stays awake with the lid closed. Uses more battery.", 158, 16, "muted");
        middle(reason.empty() ? "15 " + locale.text("min") : reason, 202, reason.empty() ? 24 : 17, "ink");
        footer_button(r, x + 16, y + box.h - 56, w, "Cancel", "B", false, pressing && cc.press == nearby_walk);
        if (reason.empty()) {
            footer_button(r, cx + 8, y + box.h - 56, w, "Start", "A", true, pressing && cc.press == nearby_begin);
        }
        return;
    }
    label(r, "Stamps", x + 24, y + 14, 22, "ink", 146);
    const auto action = walk.active ? locale.text("Stop") + "   " + walk.clock() : locale.text("Pocket encounters");
    secondary_button(r, x + 184, y + 8, 302, 38, 19, pressing && cc.press == nearby_walk);
    const int bx = x + 335 - std::min(238, label_width(action, 16, false)) / 2;
    fill_round(r, bx - 27, y + 16, 22, 22, 11, accent);
    raw_label_colour(r, "Y", bx - 16 - label_width("Y", 14, false) / 2, centred_label_y("Y", 14, y + 27), 14,
                     theme.at("on_accent"), 22);
    raw_label(r, action, bx + 6, y + 16, 16, "ink", 238);
    raw_label(r, page, x + box.w - 24 - label_width(page, 16, false), y + 19, 16, "muted", 105);
    fill_round(r, x + 16, y + 54, box.w - 32, 212, 16, blend(panel, tint, preferences.dark ? 16 : 10));
    beam_avatar(r, x + 104, y + 99, 27, name, colour, false);
    raw_label(r, name, x + 146, y + 72, 22, "ink", 220);
    const std::string status = here ? locale.text(nearby::doing_text(*here))
                                    : locale.text(walk.seen(f->key) ? "Met on this walk" : "Not nearby");
    raw_label(r, status, x + 146, y + 103, 15, "muted", 224);
    label(r, "Days together", x + 378, y + 76, 14, "muted", 135);
    raw_label(r, std::to_string(card.days), x + 378, y + 95, 22, "ink", 105);
    if (nearby.friends.size() > 1) {
        for (int i = 0; i < 2; ++i) {
            const int ax = i ? x + box.w - 46 : x + 46;
            const bool down = pressing && cc.press == (i ? nearby_next : nearby_prev);
            fill_round(r, ax - 18, y + 81, 36, 36, 18, down ? accent : panel);
            cc_symbol(r, i ? SettingsIcon::Chevron : SettingsIcon::Back, ax, y + 99, 18,
                      down ? theme.at("on_accent") : ink);
        }
    }

    // Eight tiny two-ink prints. After eight days each new encounter re-inks one stamp.
    static constexpr const char* prints[][9] = {{".##...##.", "#++#.#++#", "#++######", "#########", ".#######.",
                                                 "..#####..", "...###...", "....#....", "........."},
                                                {"....#....", "...#+#...", "...#+#...", "###+#####", ".#+++++#.",
                                                 "..#+###..", "..##.##..", ".##...##.", "........."},
                                                {"...###...", "..#+++#..", ".#+##++#.", ".#++##+#.", "..#+++#..",
                                                 "...###...", ".#..#..#.", "..#####..", "....#...."},
                                                {"...###...", "..#+++#..", ".#+#.#.#.", "#++#.#++#", "#+++++++#",
                                                 ".#######.", "..#...#..", ".##...##.", "........."},
                                                {"...###...", "..#++#...", ".#++#....", ".#+#.....", ".#+#...#.",
                                                 "..#++##..", "...###...", ".........", "........."},
                                                {"......##.", "...#####.", "..###..#.", "..#....#.", "..#....#.",
                                                 "..#..###.", "###..#+#.", "#+#..##..", "##......."},
                                                {"....#....", "...#+#...", "..#+++#..", "..#+#++#.", ".##+++##.",
                                                 "#+#####+#", "##.#+#.##", "...#.#...", "....+...."},
                                                {"#...#...#", "##.###.##", "#+++#+++#", ".#+++++#.", ".#######.",
                                                 ".#+++++#.", ".#######.", ".........", "........."}};
    static constexpr Color inks[] = {{226, 61, 99},  {228, 147, 10}, {26, 155, 104}, {39, 143, 216},
                                     {124, 92, 213}, {209, 81, 176}, {38, 153, 176}, {221, 112, 32}};
    const int earned = std::min(8, card.days);
    const double t = preferences.animations ? std::min(1.0, (s.GetTicks() - nearby.view_at) / 360.0) : 1;
    if (live && t < 1) {
        micro_until = std::max(micro_until, s.GetTicks() + 40);
    }
    for (int i = 0; i < 8; ++i) {
        const int sx = cx - 258 + i * 66;
        const int sy = y + 139 - (i == (card.days - 1) % 8 ? int(8 * std::sin(t * 3.14159)) : 0);
        if (i >= earned) {
            fill_round(r, sx, sy, 54, 58, 8, blend(panel, tint, 4));
            raw_label(r, std::to_string(i + 1), sx + 22, sy + 18, 15, "muted", 20);
            continue;
        }
        const int motif = i;
        const Color dye = inks[(i + (card.days - i - 1) / 8) % 8];
        alpha_round(r, sx, sy + 3, 54, 58, 8, shadow_colour(), 35);
        fill_round(r, sx, sy, 54, 58, 8, Color{255, 252, 240});
        fill_round(r, sx + 5, sy + 6, 44, 46, 4, blend(Color{255, 255, 255}, dye, 14));
        for (int j = 0; j < 5; ++j) {
            for (int dy : {0, 58}) {
                fill_round(r, sx + 9 + j * 8, sy + dy - 2, 4, 4, 2, blend(panel, tint, 10));
            }
        }
        for (int row = 0; row < 9; ++row) {
            for (int col = 0; col < 9; ++col) {
                const char dot = prints[motif][row][col];
                if (dot != '.') {
                    tint_rect(r, sx + 9 + col * 4, sy + 12 + row * 4, 4, 4,
                              dot == '#' ? blend(dye, Color{31, 28, 52}, 22) : dye);
                }
            }
        }
    }
    const auto hint = walk.active ? (walk.ready ? locale.text("Pocket encounters") + "   ·   " +
                                                      locale.text("Friends") + "  " + std::to_string(walk.met.size())
                                                : locale.text("Starting…"))
                                  : locale.text("One stamp per day with each nearby friend.");
    raw_label(r, hint, cx - std::min(510, label_width(hint, 15, false)) / 2, y + 220, 15, "muted", 510);
    const bool play = here && nearby_can_play(*here);
    footer_button(r, x + 16, y + box.h - 56, w, "Back", "B", false, pressing && cc.press == nearby_book);
    if (play) {
        const auto action = nearby.asked.key == f->key ? "Cancel" : nearby_can_join(*here) ? "Join" : "Play together";
        footer_button(r, cx + 8, y + box.h - 56, w, action, "A", true, pressing && cc.press == nearby_play);
    } else if (!card.day.empty()) {
        raw_label(r, card.day, x + box.w - 26 - label_width(card.day, 16, false), y + box.h - 47, 16, "muted", w);
    }
}
