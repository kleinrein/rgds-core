#pragma once

bool App::world_stage() const {
    return world_visible() && !o.game_menu && preferences.background && !chat_open && !music_open && !vt.open &&
           !launching &&
           ((settings.page == Page::Library && home_menu && preferences.home_layout == 1) || world_board());
}

void App::world_background(SDL_Renderer* r, int y, int height, bool lower) {
    const auto& pack = world();
    const bool stage = world_stage();
    const bool hero = stage && !lower;
    const bool library = !vt.open && !chat_open && !music_open && settings.page == Page::Library && !home_menu &&
                         !systems_menu && !model.games.empty();
    const bool full = (chat_open && chat.view == pictochat::View::Lobby && lower) ||
                      (!lower && (settings.page == Page::Album || settings.page == Page::Profiles ||
                                  settings.page == Page::ProfilePicker || vt.open || (music_open && music.loaded())));
    // Blend straight onto the cleared panel. Folding the background veil into the bitmap alpha
    // saves a second full-panel blend on both screens.
    const int opacity = stage || full ? 255 : library ? (lower ? 204 : 196)
                                                   : (world_view().opacity * (lower ? 187 : 197) + 127) / 255;
    if (!opacity || !media.draw(r, lower ? pack.base : pack.scene, {0, y, 640, height}, false, opacity, true)) {
        return;
    }
    if (lower && settings.page != Page::Library && !world_board()) {
        return;
    }
    if (!stage) {
        if (library && !lower) {
            // Keep the controls readable across full-colour artwork without veiling the collection.
            alpha_round(r, 0, y + 382, 640, 50, 0, theme.at("background"), 244);
        }
        return;
    }
    s.SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    const double t = preferences.animations ? world_frame * .001 : 0;
    if (hero) {
        const int night = int(78 * day_light_applied.night + 24 * day_light_applied.evening);
        blend_rect(r, 0, y, 640, height, {18, 12, 59}, night + (preferences.dark ? 50 : 0));
    }
    world_layers(r, lower ? y : y - 48, lower, false, 1);
    using F = World::Finish;
    if (hero && pack.finish == F::Terminal) {
        const int scan = y + 14 + int(std::fmod(t * 85, 390.));
        blend_rect(r, 0, scan - 10, 640, 11, {22, 255, 93}, 22);
        blend_rect(r, 0, scan, 640, 1, {97, 255, 112}, 168);
        const double level = 12 + 26 * world_pop();
        for (int i = 0; i < 20; ++i) {
            const int h = 4 + int(level * (1 + std::sin(t * 5 + i * 1.92)));
            blend_rect(r, 478 + 7 * i, y + 395 - h, 4, h, theme.at("accent"), 188);
        }
    } else if (hero && pack.finish == F::Neon) {
        for (int i = 0; i < 4; ++i) {
            const int x = int(std::fmod(t * (32 + 14 * i) + i * 247, 720.)) - 40;
            const int lane = y + 66 + i * 54;
            const auto colour = i % 2 ? Color{255, 71, 190} : Color{79, 246, 255};
            blend_rect(r, x - 31, lane, 34, 2, colour, 128);
            blend_rect(r, x - 6, lane - 2, 12, 5, colour, 182);
            blend_rect(r, x, lane, 5, 2, {255, 255, 255}, 255);
        }
    } else if (hero && pack.finish == F::Leather) {
        // Small brass studs reflect the current selection.
        for (int side : {-1, 1}) {
            const int x = 320 + side * 106;
            alpha_round(r, x - 6, y + 176, 12, 12, 6, {81, 44, 15}, 238);
            alpha_round(r, x - 5, y + 176, 10, 10, 5, {228, 171, 85}, 255);
            alpha_round(r, x - 3, y + 177, 5, 4, 2, {255, 248, 190}, 133 + int(world_pop() * 121));
        }
    } else if (hero && pack.reef && home_menu && settings.page == Page::Library) {
        for (int i = 0; i < 3; ++i) {
            const double phase = t * .46 + i * .57;
            const int side = home_selected % 2 ? 1 : -1;
            const int cx = 320 + side * (164 + i * 46 + int(17 * std::sin(phase)));
            world_fish(r, cx, y + 208 + i * 31 + int(7 * std::cos(phase * 3)) - int(world_pop() * 8), 44 - i * 5, i,
                       side < 0);
        }
    }
    if (hero && pack.finish == F::Standard && !pack.reef && home_menu && settings.page == Page::Library && preferences.animations) {
        // A drowsy companion. Choosing a cartridge interrupts its sleep.
        const double p = world_pop();
        if (p > .05) {
            ui_icon(r, SettingsIcon::Heart, 322, y + 218 - int(30 * p), 16 + int(10 * p), "accent");
        } else {
            for (int i = 0; i < 3; ++i) {
                const double age = std::fmod(t * .36 + i / 3., 1.);
                const int x = 314 + int(43 * age), top = y + 229 - int(52 * age);
                if (age < .87) {
                    raw_label_colour(r, "z", x, top, 13 + int(6 * age), {255, 243, 191}, 25);
                }
            }
        }
    }
    if (hero && ((settings.page == Page::Library && home_bar_focus < 0) || world_board())) {
        const int size = pack.icon_size;
        const int cx = pack.icon_x, cy = y - 48 + pack.icon_y + int(pack.drift * std::sin(t * 1.7));
        const int x = cx - size / 2, top = cy - size / 2;
        if (pack.finish != F::Standard) {
            if (pack.finish != F::Leather || !preferences.rich_icons || pack.icons.empty())
                world_case(r, {x - 10, top - 10, size + 20, size + 20}, true, false);
        } else if (pack.glass && !pack.icons.empty() && preferences.rich_icons) {
            alpha_round(r, x - 6, top - 6, size + 12, size + 12, size / 2 + 6, {255, 255, 255}, 100);
            alpha_round(r, x - 2, top - 2, size + 4, size + 4, size / 2 + 2, {255, 255, 255}, 170);
        } else if (pack.glass) {
            world_orb(r, x - 12, top - 12, size + 24, true);
        } else {
            alpha_round(r, x - 9, top - 6, size + 18, size + 12, pack.radius, theme.at("panel"), 245);
        }
        if (settings.page == Page::Appearance) {
            const auto item = board_item(board_slot());

            if (!world_icon(r, appearance_symbols.at(size_t(settings.focus)), x, top, size)) {
                ui_icon(r, settings_icon_for(item.first), cx, cy, size, "accent");
            }
        } else if (settings.page == Page::Settings) {
            const char* special = world_section(settings.section);
            if (!special || !world_icon(r, special, x, top, size)) {
                ui_icon(r, settings_icon_for(sections[size_t(settings.section)].title), cx, cy, size, "accent");
            }
        } else if (home_selected == last_played_tile && summary_ready && summary.groups[0].last_game) {
            game_icon(r, *summary.groups[0].last_game, x, top, size);
        } else {
            category_icon(r, home_selected, x, top, size);
        }
        s.SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
        if (!pack.glass && pack.finish != F::Leather) {
            for (int scan = 0; scan < size; scan += 3) {
                blend_rect(r, x - 4, top + scan, size + 8, 1, theme.at("ink"), 32);
            }
            blend_rect(r, x - 5, top + int(world_pop() * size), size + 10, 3, {255, 255, 255}, int(190 * world_pop()));
        }
    }
    // A wake traces the focused bubble up from its actual touch target, across the hinge.
    if (pack.tide && preferences.animations && settings.page == Page::Library && home_bar_focus < 0 && selected_at) {
        const auto age = s.GetTicks() - selected_at;
        if (age < 350) {
            for (const auto& tile : home_column_tiles()) {
                if (tile.index != home_selected) {
                    continue;
                }
                const double origin = tile.box.x + tile.box.w / 2;
                for (int i = 0; i < 6; ++i) {
                    const double u = std::clamp((double(age) - i * 16) / 270., 0., 1.);
                    const double arc = std::sin(u * 3.14159);
                    if (arc < .02) {
                        continue;
                    }
                    const int x = int(origin + (pack.icon_x - origin) * u + (i % 2 ? -24 : 24) * arc);
                    const int cy = int((480 + tile.box.y + 48) * (1 - u) + pack.icon_y * u) - (lower ? 480 : 48);
                    const int d = int(arc * (21 - 2 * i)) + 3;
                    if (cy < d / 2 || cy + d / 2 >= height) {
                        continue;
                    }
                    alpha_round(r, x - d / 2, y + cy - d / 2, d, d, d / 2, {204, 255, 255}, int(134 * arc));
                    alpha_round(r, x - d / 4, y + cy - d / 4, 4, 4, 2, {255, 255, 255}, int(235 * arc));
                }
            }
        }
    }
    // One coordinate space and clock across the hinge. Depth controls drift, rise and brightness.
    for (int i = 0; i < pack.particles; ++i) {
        const double depth = .65 + (i * 17 % 11) * .055;
        const double phase = t * depth + i * 2.4;
        const int row = int(912 * (1 - std::fmod(i * .618034 + t * depth / pack.period, 1.0))) - (lower ? 432 : 0);
        if (row < 7 || row >= height - 7) {
            continue;
        }
        const int x = 30 + i * 233 % 580 + int(19 * std::sin(phase));
        const int a = int(125 + 115 * std::sin(2 * phase));
        if (pack.sparkles && i % 3 == 0 && row > 16 && row < height - 16) {
            const int d = 8 + i % 11;
            alpha_round(r, x - d / 2, y + row - d / 2, d, d, d / 2, {217, 255, 255}, 40 + a / 4);
            alpha_round(r, x - d / 2 + 1, y + row - d / 2 + 1, d - 2, d - 2, d / 2 - 1, {0, 141, 231}, 88);
            alpha_round(r, x - d / 4, y + row - d / 4, 3, 2, 1, {255, 255, 255}, 128 + a / 2);
        } else if (pack.sparkles) {
            blend_rect(r, x - 3, y + row, 7, 1, {255, 255, 255}, a);
            blend_rect(r, x, y + row - 4, 1, 9, {255, 255, 255}, a);
            blend_rect(r, x - 1, y + row - 1, 3, 3, {255, 255, 255}, a / 2);
        } else {
            blend_rect(r, x - 2, y + row - 2, 6, 6, {255, 179, 59}, a / 4);
            blend_rect(r, x, y + row, 2, 2, {255, 248, 171}, a);
        }
    }
}

// Four compositions for single-subject panels. Text stays stationary as the subject reacts to focus.
void App::world_summary(SDL_Renderer* r, int y, SettingsIcon symbol, const std::string& heading,
                        const std::string& message) {
    const auto& screen = world_screen();
    const bool detail = !message.empty();
    const int lift = int(12 * world_pop());
    auto badge = [&](int cx, int cy, int size) {
        const int d = size * 3 / 4;
        if (world().glass) {
            world_orb(r, cx - size / 2, cy - size / 2, size, true);
        } else {
            world_case(r, {cx - size / 2, cy - size / 2, size, size}, true, true);
        }
        if (!world_icon(r, screen.icon, cx - d / 2, cy - d / 2, d)) {
            ui_icon(r, symbol, cx, cy, size / 2, "accent");
        }
    };
    auto title = [&](int x, int cy, int width) {
        raw_label(r, heading, x, centred_label_y(heading, 26, cy), 26, "ink", width);
    };
    switch (screen.layout) {
    case ScreenLayout::Cove: {
        // Leave a window on the reef above a floating information tray.
        const int top = y + (detail ? 284 : 338);
        world_case(r, {24, top, 592, detail ? 170 : 94}, false, false);
        badge(104, top + 26 - lift, 114);
        title(178, top + 38, 414);
        if (detail) {
            centered_wrapped(r, locale.text(message), top + 78, 19, 544, 3, "ink");
        }
        break;
    }
    case ScreenLayout::Island:
        badge(320, y + 179 - lift, 148);
        if (detail) {
            world_case(r, {32, y + 282, 576, 172}, false, false);
            centered_wrapped(r, heading, y + 302, 26, 530, 1, "ink");
            centered_wrapped(r, locale.text(message), y + 350, 20, 524, 3, "ink");
        } else {
            world_caption(r, y, heading);
        }
        break;
    case ScreenLayout::Ledger: {
        // A clipped notebook with the page subject on the left and a ruled description on the right.
        const int top = y + (detail ? 256 : 314);
        world_case(r, {28, top, 584, detail ? 194 : 134}, false, false);
        for (int i = 0; i < 14; ++i) {
            round_rect(r, 48 + i * 41, top - 6, 8, 17, 4, "muted");
        }
        badge(102, top + (detail ? 98 : 68) - lift, 98);
        title(174, top + (detail ? 46 : 68), 414);
        if (detail) {
            rect(r, 174, top + 71, 410, 2, "line");
            wrapped(r, message, 174, top + 84, 18, 408, 4);
        }
        break;
    }
    case ScreenLayout::Ticket: {
        const int top = y + (detail ? 248 : 338);
        world_case(r, {22, top, 596, detail ? 208 : 104}, false, false);
        for (int i = 0; i < 8; ++i) {
            rect(r, 508, top + 12 + i * 10, 2, 6, "line");
        }
        badge(562, top + 52 - lift, 72);
        title(50, top + 51, 436);
        if (detail) {
            rect(r, 46, top + 100, 548, 2, "line");
            wrapped(r, message, 50, top + 116, 19, 540, 3);
        }
        break;
    }
    case ScreenLayout::Native:
        break;
    }
}

void App::world_caption(SDL_Renderer* r, int y, const std::string& title) {
    if (world().finish != World::Finish::Standard) {
        const bool terminal = world().finish == World::Finish::Terminal;
        const auto text = terminal ? "> " + title + " _" : title;
        const int width = std::min(520, label_width(text, 26, false));
        const int x = terminal ? 42 : 320 - width / 2;
        world_case(r, {x - 20, y + 316, width + 40, 58}, true, false);
        raw_label(r, text, x, centred_label_y(text, 26, y + 345), 26, "ink", width);
        return;
    }
    if (world().glass) {
        const int w = std::clamp(label_width(title, 28, false) + 78, 178, 580);
        world_gel(r, {320 - w / 2, y + 332, w, 58}, true);
        const int width = std::min(w - 54, label_width(title, 28, false));
        raw_label_colour(r, title, 320 - width / 2, centred_label_y(title, 28, y + 361), 28, {255, 255, 255}, width);
        return;
    }
    const int width = std::clamp(label_width(title, 22, false) + 48, 120, 560);
    const int x = world().centered ? (640 - width) / 2 : 22;
    const int radius = world().radius;
    alpha_round(r, x, y + 394, width, 60, radius, shadow_colour(), 76);
    alpha_round(r, x, y + 390, width, 60, radius, theme.at("panel"), 246);
    raw_label(r, title, x + 24, centred_label_y(title, 22, y + 420), 22, "ink", width - 48);
}

// All rows are emitted in visual order. Touch, D-pad focus and painting share these bounds.
std::vector<App::HomeTile> App::world_tiles() const {
    std::vector<HomeTile> tiles;
    const auto& pack = world();
    auto row = [&](const std::vector<size_t>& ids, int y, int height, int inset, int max_width) {
        if (ids.empty()) {
            return;
        }
        int count = int(ids.size());
        int width = std::min(max_width, (640 - 2 * inset - (count - 1) * pack.gap) / count);
        int x = (640 - width * count - (count - 1) * pack.gap) / 2;
        for (auto id : ids) {
            tiles.push_back({{x, y, width, height}, id});
            x += width + pack.gap;
        }
    };
    auto apps = home_apps();
    if (!pack.rows.empty()) {
        for (const auto& spec : pack.rows) {
            std::vector<size_t> ids;
            for (int id : spec.slots) {
                if (id == -2) {
                    ids = apps;
                } else {
                    ids.push_back(id == -1 ? last_played_tile : size_t(id));
                }
            }
            row(ids, spec.y, spec.height, pack.margin, spec.width);
        }
    } else if (pack.orbit) {
        row({1, last_played_tile, 2}, 8, 126, pack.margin, 150);
        row({3, 0}, 140, 124, pack.margin, 150);
        row(apps, 270, 126, pack.margin, 150);
    } else {
        row({last_played_tile}, 18, 74, pack.margin, 600);
        row({1, 2, 3, 0}, 126, 134, pack.margin, 150);
        row(apps, 296, 90, pack.margin, 152);
    }
    return tiles;
}

double App::world_pop() const {
    if (!preferences.animations) {
        return 0;
    }
    const double t = std::min(1.0, (s.GetTicks() - selected_at) / 340.0);
    if (view_motion.running) return 0;
    return (1 - t) * (1 - t) * t * 6.75;
}

void App::world_orb(SDL_Renderer* r, int x, int y, int size, bool selected) {
    if (world().finish != World::Finish::Standard) {
        world_case(r, {x, y, size, size}, selected, false);
        return;
    }
    const int radius = size / 2;
    if (selected) {
        alpha_round(r, x - 7, y - 7, size + 14, size + 14, radius + 7, theme.at("accent"), 120);
        alpha_round(r, x - 3, y - 3, size + 6, size + 6, radius + 3, {255, 255, 255}, 246);
    }
    alpha_round(r, x, y + 4, size, size, radius, shadow_colour(), 84);
    alpha_round(r, x, y, size, size, radius, theme.at(selected ? "accent" : "line"), 240);
    alpha_round(r, x + 3, y + 3, size - 6, size - 6, radius - 3, theme.at(selected ? "focus" : "panel"), 231);
    alpha_round(r, x + size / 4, y + 6, size / 2, size / 5, radius / 3, {255, 255, 255}, 94);
    alpha_round(r, x + size / 5, y + size * 3 / 4, size * 3 / 5, size / 7, radius / 4, {66, 225, 255}, 59);
    alpha_round(r, x + size / 6, y + size / 5, 7, 7, 3, {255, 255, 255}, 215);
}

void App::world_case(SDL_Renderer* r, SDL_Rect b, bool selected, bool cartridge) {
    const auto [x, y, w, h] = b;
    const int radius = std::min({world().radius, h / 2, w / 2});
    const auto edge = selected ? "accent" : "line";
    const auto face = selected ? "focus" : "panel";
    using F = World::Finish;
    if (world().finish == F::Terminal) {
        round_rect(r, x, y, w, h, 2, edge);
        round_rect(r, x + 1, y + 1, w - 2, h - 2, 1, face);
        if (selected) {
            for (int cx : {x, x + w - 12})
                for (int cy : {y, y + h - 3}) rect(r, cx, cy, 12, 3, "accent");
            rect(r, x + 1, y + 1, 3, h - 2, "accent");
        }
        return;
    }
    if (world().finish == F::Neon) {
        alpha_round(r, x, y + 3, w, h, radius, {9, 0, 28}, 210);
        if (selected) alpha_round(r, x - 3, y - 3, w + 6, h + 6, radius + 3, {255, 30, 171}, 132);
        round_rect(r, x, y, w, h, radius, edge);
        alpha_round(r, x + 2, y + 2, w - 4, h - 4, radius - 2, theme.at(face), 249);
        blend_rect(r, x + radius, y, w - 2 * radius, 2, {92, 249, 255}, selected ? 254 : 130);
        return;
    }
    if (world().finish == F::Leather) {
        alpha_round(r, x, y + 3, w, h, radius, {25, 10, 3}, 178);
        alpha_round(r, x, y, w, h, radius, selected ? Color{255, 201, 105} : Color{130, 85, 46}, 255);
        round_rect(r, x + 2, y + 2, w - 4, h - 4, radius - 2, face);
        if (w > 104 && h >= 40 && !world().paper.empty() && !preferences.dark)
            media.draw(r, world().paper, {x + 5, y + 5, w - 10, h - 10}, false, selected ? 65 : 214, true);
        alpha_round(r, x + 3, y + 2, w - 6, h / 2, radius - 3, {255, 246, 215}, preferences.dark ? 21 : 52);
        blend_rect(r, x + radius, y + 3, w - 2 * radius, 2, {255, 255, 241}, 160);
        blend_rect(r, x + radius, y + h - 5, w - 2 * radius, 3, {122, 62, 24}, 58);
        return;
    }
    if (world().glass) {
        alpha_round(r, x, y + 3, w, h, radius, shadow_colour(), 52);
        alpha_round(r, x, y, w, h, radius, theme.at(edge), 232);
        alpha_round(r, x + 2, y + 2, w - 4, h - 4, radius - 2, theme.at(face), 234);
        alpha_round(r, x + 5, y + 3, w - 10, std::min(h / 2, 32), std::min(h / 4, 16), {255, 255, 255},
                    preferences.dark ? 18 : 85);
        alpha_round(r, x + radius, y + 3, w - 2 * radius, 3, 1, {255, 255, 255}, 162);
        alpha_round(r, x + radius, y + h - 6, w - 2 * radius, 3, 1, {56, 214, 255}, 125);
        return;
    }
    // Stepped bevel, ink outline, inset label and injection-moulded grip.
    const auto ink = preferences.dark ? "background" : "ink";
    round_rect(r, x, y + 4, w, h, radius, ink);
    round_rect(r, x, y, w, h, radius, selected ? "accent" : ink);
    round_rect(r, x + 3, y + 3, w - 6, h - 6, radius - 3, cartridge ? "slot" : face);
    rect(r, x + radius, y + 4, w - 2 * radius, 2, "panel");
    if (cartridge) {
        round_rect(r, x + 10, y + 15, w - 20, h - 40, 4, face);
        for (int i = 0; i < 3; i++) {
            rect(r, x + w / 2 - 20, y + h - 20 + 4 * i, 40, 2, edge);
        }
    } else if (selected) {
        rect(r, x + 5, y + 10, 4, h - 20, "accent");
    }
}

void App::world_tile(SDL_Renderer* r, int y, const HomeTile& tile) {
    auto b = tile.box;
    const auto id = tile.index;
    const bool selected = home_selected == id && home_bar_focus < 0;
    const bool pressed = pointer_down && point_in(b, contact_x, contact_y) && point_in(b, down_x, down_y);
    const bool resume = id == last_played_tile;
    const bool recent = resume && summary_ready && summary.groups[0].last_game;
    auto title = locale.text(category_title(id));
    const double pop = selected ? world_pop() : 0;
    b.y += y;
    move_element(uint32_t(id), b.x, b.y, b.w, b.h, selected);
    const int cx = b.x + b.w / 2;
    b.y += pressed ? 3 : 0;
    auto icon = [&](int x, int top, int size) {
        if (recent) {
            game_icon(r, *summary.groups[0].last_game, x, top, size);
        } else {
            category_icon(r, id, x, top, size);
        }
    };
    using F = World::Finish;
    const auto finish = world().finish;
    if (finish != F::Standard) {
        const int lift = int(pop * 7);
        const int cy = b.y + b.h / 2;
        if (finish == F::Terminal) {
            world_case(r, b, selected, false);
            const int size = std::min(58, b.h - 38);
            if (b.w >= 210) {
                icon(b.x + 21, cy - size / 2, size);
                raw_label(r, selected ? "> " + title : title, b.x + 96 + lift,
                          centred_label_y(title, 21, cy), 21, "ink", b.w - 118);
            } else {
                icon(cx - size / 2, cy - size / 2 - 12, size);
                const int w = std::min(b.w - 14, label_width(title, 16, false));
                raw_label(r, title, cx - w / 2, b.y + b.h - 30, 16, "ink", w);
            }
            if (selected) rect(r, b.x + 9, b.y + 8, 14 + lift * 3, 3, "accent");
        } else {
            const bool neon = finish == F::Neon;
            const int size = std::min(b.w - 22, b.h - 43) + lift;
            const int top = cy - size / 2 - 15 + (neon && preferences.animations ? int(3 * std::sin(world_frame * .002 + id)) : 0);
            if (neon || selected || !preferences.rich_icons)
                world_case(r, {cx - size / 2 - 5, top - 5, size + 10, size + 10}, selected, false);
            icon(cx - size / 2, top, size);
            const int font = label_width(title, 17, false) > b.w - 14 ? 14 : 17;
            const int width = std::min(b.w - 14, label_width(title, font, false));
            const int baseline = b.y + b.h - 15;
            alpha_round(r, cx - width / 2 - 6, baseline - 13, width + 12, 27, 9,
                        selected ? theme.at("accent") : Color{17, 8, 25}, selected ? 255 : 180);
            raw_label_colour(r, title, cx - width / 2, centred_label_y(title, font, baseline), font,
                             selected ? theme.at("on_accent") : Color{255, 255, 255}, width);
        }
        return;
    }
    if (world().orbit) {
        const int bob = selected ? -int(pop * 4) : 0;
        const int size = std::min(b.w - 8, (selected ? 94 : 78) + int(8 * pop));
        const int cy = b.y + 51 + bob;
        if (preferences.rich_icons && !world().icons.empty() && !recent) {
            if (selected) {
                const int halo = size + 8 + int(6 * pop);
                alpha_round(r, cx - halo / 2, cy - halo / 2, halo, halo, halo / 2, {194, 255, 73}, 233);
                alpha_round(r, cx - size / 2 - 1, cy - size / 2 - 1, size + 2, size + 2, size / 2 + 1, {255, 255, 255},
                            255);
            }
            icon(cx - size / 2, cy - size / 2, size);
        } else {
            world_orb(r, cx - size / 2, cy - size / 2, size, selected);
            const int glyph = size * 3 / 5;
            icon(cx - glyph / 2, cy - glyph / 2, glyph);
        }
        const int width = std::min(b.w + 4, label_width(title, 16, false) + 30);
        world_gel(r, {cx - width / 2, b.y + 94, width, 30}, selected);
        raw_label_colour(r, title, cx - (width - 30) / 2, centred_label_y(title, 16, b.y + 109), 16,
                         selected ? Color{255, 255, 255} : Color{9, 51, 100}, width - 24);
        return;
    }
    const bool cart = !resume && id <= 3;
    b.y -= selected && !pressed ? (cart ? 10 : 4) + int(14 * pop) : 0;
    world_case(r, b, selected, cart);
    if (resume) {
        icon(b.x + 15, b.y + 13, 48);
        raw_label(r, title, b.x + 80, b.y + 10, 15, "accent", b.w - 102);
        raw_label(r, recent ? summary.groups[0].last_title : locale.text("Nothing played yet"), b.x + 80, b.y + 33, 20,
                  "ink", b.w - 102);
        return;
    }
    if (cart) {
        constexpr Color labels[] = {{102, 167, 158}, {85, 155, 177}, {222, 112, 109}, {230, 162, 64}};
        const Color color = labels[id];
        for (int i = 0; i < 3; ++i) {
            tint_rect(r, b.x + 13, b.y + 19 + i * 6, b.w - 26, 5,
                      blend(theme.at(selected ? "focus" : "panel"), color, 65 - i * 18));
        }
    }
    const int size = cart ? 46 : 36;
    icon(cx - size / 2, b.y + (cart ? 29 : 10), size);
    const int width = std::min(b.w - 22, label_width(title, 16, false));
    raw_label(r, title, cx - width / 2, centred_label_y(title, 16, b.y + (cart ? 89 : 64)), 16, "ink", b.w - 20);
    if (selected) {
        if (!resume) {
            triangle(r, cx, b.y - 12, 8, 9, "panel");
        }
    }
}

void App::world_layers(SDL_Renderer* r, int y, bool lower, bool launch, double opacity, bool unlock) {
    if (!preferences.animations) {
        return;
    }
    const Uint32 now = s.GetTicks();
    for (const auto& l : world().layers) {
        using Event = WorldLayer::Event;
        if (unlock != (l.event == Event::Unlock) || launch != (l.event == Event::Launch)) {
            continue;
        }
        double phase;
        if (l.event == Event::Idle) {
            phase = std::fmod(double(world_frame) + l.delay, double(l.duration)) / l.duration;
        } else {
            const auto age = unlock ? reveal_age : now - (launch ? launch_at : selected_at);
            if (age < Uint32(l.delay) || age >= Uint32(l.delay + l.duration)) {
                continue;
            }
            phase = double(age - l.delay) / l.duration;
        }
        const double t =
            l.event == Event::Idle ? (1 - std::cos(6.283185 * phase)) * .5 : phase * phase * (3 - 2 * phase);
        auto mix = [t](int a, int b) {
            return int(std::round(a + t * (b - a)));
        };
        const int x = mix(l.x, l.to_x), row = mix(l.y, l.to_y) - (lower ? 480 : 0);
        const int size = mix(l.size, l.end_size), a = int(opacity * mix(l.alpha, l.end_alpha));
        if (a < 1 || row < (lower || launch || unlock ? 0 : 48) + size / 2 || row + size / 2 >= 480) {
            continue;
        }
        const int cy = row + y, left = x - size / 2, top = cy - size / 2;
        switch (l.shape) {
        case WorldLayer::Shape::Glow:
            for (int d = size; d > 1; d -= std::max(1, size / 4)) {
                alpha_round(r, x - d / 2, cy - d / 2, d, d, d / 2, l.colour, a / 4);
            }
            break;
        case WorldLayer::Shape::Spark:
            blend_rect(r, x, top, 1, size, l.colour, a);
            blend_rect(r, left, cy, size, 1, l.colour, a);
            blend_rect(r, x - 1, cy - 1, 3, 3, l.colour, a / 2);
            break;
        case WorldLayer::Shape::Block:
            blend_rect(r, left, top, size, size, l.colour, a);
            break;
        case WorldLayer::Shape::Bubble:
            alpha_round(r, left, top, size, size, size / 2, l.colour, a / 3);
            alpha_round(r, x - size / 4, cy - size / 4, size / 4 + 1, size / 4 + 1, size / 8, l.colour, a);
            break;
        }
    }
}

const char* App::world_section(int section) const {
    if (section == 6 && world().icons.count("controls")) return "controls";
    static constexpr std::array<const char*, 13> names = {"globe",    "power",   "library", "sound",    "wifi",
                                                          "settings", "games",   "clock",   "shutdown", "update",
                                                          "display",  "profile", "files"};
    return names.at(size_t(section));
}

bool App::world_icon(SDL_Renderer* r, const std::string& name, int x, int y, int size) {
    const auto& icons = world().icons;
    auto it = icons.find(name);
    // Animated sizes must not allocate a new CPU-filtered texture for every intermediate pixel.
    return preferences.rich_icons && it != icons.end() &&
           media.draw(r, it->second, {x, y, size, size}, false, 255, true);
}

// The highlight and the darker equator share the silhouette of the capsule.
void App::world_gel(SDL_Renderer* r, SDL_Rect b, bool active) {
    const auto [x, y, w, h] = b;
    if (world().finish != World::Finish::Standard) {
        const int rad = std::min(world().radius, h / 2);
        alpha_round(r, x, y + 3, w, h, rad, {14, 5, 22}, 145);
        round_rect(r, x, y, w, h, rad, "accent");
        alpha_round(r, x + 2, y + 2, w - 4, h - 4, rad - 2,
                    active ? (world().finish == World::Finish::Neon ? Color{113, 27, 154} : Color{107, 55, 23})
                           : (world().finish == World::Finish::Neon ? Color{232, 207, 255} : Color{255, 232, 192}), 255);
        alpha_round(r, x + 3, y + 2, w - 6, h / 2, rad - 2, {255, 255, 255}, 53);
        return;
    }
    const int radius = std::min(w, h) / 2;
    alpha_round(r, x, y + 3, w, h, radius, {0, 43, 99}, 106);
    alpha_round(r, x, y, w, h, radius, {255, 255, 255}, 230);
    const Color blue{0, 52, 127}, ice{90, 191, 235}, white{255, 255, 255};
    const Color base = active ? blue : ice;
    alpha_round(r, x + 1, y + 1, w - 2, h - 2, radius - 1, base, 239);
    alpha_round(r, x + 2, y + 2, w - 4, h - 4, radius - 2, active ? Color{0, 79, 156} : Color{204, 244, 255}, 230);
    alpha_round(r, x + 4, y + 2, w - 8, h / 2, h / 4, white, active ? 36 : 105);
    alpha_round(r, x + radius / 2, y + 3, w - radius, 2, 1, white, 190);
    alpha_round(r, x + radius / 2, y + h - 6, w - radius, 3, 1, active ? Color{27, 231, 255} : white, 144);
}
