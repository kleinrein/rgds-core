#pragma once

// Keep persisted section IDs and existing actions, with a layout shared by the painter and both input paths.
int App::board_slot() const {
    return settings.page == Page::Settings ? section_row(settings.section) : settings.focus;
}

void App::board_focus(int slot) {
    if (settings.page == Page::Settings) {
        settings.section = section_order.at(size_t(slot));
    } else {
        settings.focus = slot;
    }
    selected_at = s.GetTicks();
    dirty = true;
}

bool App::board_move(int code) {
    const int columns = board_columns(), current = board_slot();
    if (paged_board() && (code == 0 || code == 1)) {
        board_focus(current % 6 + code * 6);
        return true;
    }
    int next = current;
    if (code == 0 || code == 1) {
        next += code == 0 ? -1 : 1;
        if (next / columns != current / columns) {
            return true;
        }
    } else if (code == 8 || code == 9) {
        next += code == 8 ? -columns : columns;
    } else {
        return false;
    }
    if (next >= 0 && next < board_count()) {
        board_focus(next);
    }
    return true;
}

SDL_Rect App::board_box(int slot) const {
    const int columns = board_columns(), row = slot / columns, col = slot % columns;
    if (settings.page == Page::Appearance) {
        if (slot == 0) {
            return {20, 80, 600, 101};
        }
        const int pitch = std::min(77, 231 / std::max(1, board_count() - 1));
        return {28, 190 + (slot - 1) * pitch, 584, pitch - 9};
    }
    using M = World::MenuView;
    if (paged_board() && slot / 6 != board_slot() / 6) {
        return {0, 0, 0, 0};
    }
    switch (world().menu_view) {
    case M::Playhouse:
        return {16 + col * 154, 87 + row * 112, 144, 98};
    case M::Court:
        return {15 + col * 205, 83 + row * 83 + (col == 1 ? 0 : 8), 198, 74};
    case M::Splash:
        return {14 + col * 302 + (row % 2 ? 16 : 0), 82 + row * 56, 292, 51};
    case M::Contact:
        return {12 + col * 206, 85 + row * 83, 202, 80};
    case M::Postal:
        return {17 + col * 306, 83 + row * 55, 298, 52};
    case M::Garage:
        return {14 + col * 205, 84 + row * 83, 198, 77};
    case M::Bamboo:
        return {16 + col * 153, 80 + row * 112, 148, 108};
    case M::Observatory:
        return {12 + col * 154, 81 + row * 109 + ((col == 1 || col == 2) ? 11 : 0), 151, 104};
    case M::Timetable:
        return {16, 82 + slot % 6 * 55, 532, 55};
    case M::Journal:
        return {228, 89 + slot % 6 * 53, 342, 52};
    case M::Console:
        return {16 + col * 306, 91 + row * 53, 300, 50};
    case M::Stereo:
        return {16 + col * 152, 82 + row * 112, 152, 110};
    case M::Mixer:
        return {14 + col * 102, 82 + row * 167, 101, 164};
    case M::Binder:
        return {35 + col * 195, 88 + row * 81, 191, 78};
    case M::Cabinet:
        return {17 + col * 304, 83 + row * 55, 300, 53};
    case M::Market:
        return {12 + col * 155, 113 + row * 101, 151, 98};
    default:
        break;
    }
    const int pitch = 336 / ((board_count() + columns - 1) / columns);
    if (columns == 3) {
        return {14 + 206 * col, 82 + row * pitch, 200, pitch - 8};
    }
    if (world().finish == World::Finish::Neon) {
        return {6 + 152 * col + (row % 2) * 20, 82 + row * pitch, 152, pitch};
    }
    if (columns == 4) {
        return {12 + 154 * col, 82 + row * pitch, 154, pitch};
    }
    return {18 + 306 * col, 84 + row * pitch, 296, pitch - 10};
}

std::pair<std::string, std::string> App::board_item(int slot) {
    if (settings.page == Page::Settings) {
        const auto id = section_order.at(size_t(slot));
        const bool locked = kid_locked() && !section_open_to_kid(id);
        return {sections[size_t(id)].title, locked    ? locale.text("Locked")
                                            : id == 9 ? update_badge()
                                                      : section_summary(id)};
    }
    const auto& p = preferences;
    switch (appearance_row_id(Page::Appearance, slot, true)) {
    case 13:
        return {"Variation", world().variation_id.empty() ? locale.text("Original") : world().variation_name};
    case 3:
        return {"Typeface", locale.text(p.pixel ? "Pixel" : "Rounded")};
    case 14:
        return {"Home tiles", locale.text(p.home_tiles.empty() ? "Default" : "Custom")};
    case 6:
        return {"Animations", locale.text(!p.animations        ? "Off"
                                          : !p.view_animations ? "Subtle"
                                                               : view_style_titles.at(size_t(p.view_style)))};
    default:
        return {"CORE Worlds", world().name};
    }
}

void App::board_top(SDL_Renderer* r, int y) {
    auto [name, value] = board_item(board_slot());
    const auto title = locale.text(name);
    if (world().glass || world().finish == World::Finish::LCD) {
        world_caption(r, y, title);
        if (!value.empty()) {
            const int width = std::min(526, label_width(value, 18, false));
            world_gel(r, {300 - width / 2, y + 399, width + 40, 38}, false);
            raw_label_colour(r, value, 320 - width / 2, centred_label_y(value, 18, y + 418), 18, world_gel_ink(false),
                             width);
        }
    } else {
        const int width =
            std::clamp(std::max(label_width(title, 22, false), label_width(value, 17, false)) + 56, 212, 592);
        world_case(r, {24, y + 367, width, 86}, false, false);
        raw_label(r, title, 46, y + (value.empty() ? 395 : 380), 22, "ink", width - 44);
        raw_label(r, value, 46, y + 416, 17, "muted", width - 44);
    }
}

void App::board_draw(SDL_Renderer* r, int y) {
    const bool root = settings.page == Page::Settings;
    const bool ocean = world_tiles_vertical();
    const bool custom = root && world().menu_view != World::MenuView::Grid;
    if (custom) {
        menu_backdrop(r, y);
    } else if (ocean && root) {
        alpha_round(r, 0, y, 640, 424, 0, {2, 26, 89}, 110);
    }
    settings_header(r, y, root ? "Settings" : "Theme");
    for (int slot = 0; slot < board_count(); ++slot) {
        auto b = board_box(slot);
        if (!b.w) {
            continue;
        }
        const bool focus = slot == board_slot();
        const bool pressed = pointer_down && point_in(b, contact_x, contact_y) && point_in(b, down_x, down_y);
        const auto response = world_button(b);
        b.y += y;
        move_element(uint32_t(slot), b.x, b.y, b.w, b.h, focus, 78, 424);
        const int id = root ? section_order.at(size_t(slot)) : -1;
        const auto name = root ? sections[size_t(id)].title : board_item(slot).first;
        const std::string title = locale.text(name);
        const bool locked = root && kid_locked() && !section_open_to_kid(id);
        const auto symbol = locked ? SettingsIcon::Key : settings_icon_for(name);
        auto draw_icon = [&](int cx, int cy, int size) {
            size = std::max(12, size + response.grow);
            if (locked || !world_icon(r, root ? world_section(id) : appearance_symbols.at(size_t(slot)), cx - size / 2,
                                      cy - size / 2, size)) {
                ui_icon(r, symbol, cx, cy, size, "accent");
            }
        };
        if (custom) {
            menu_entry(r, b, slot, title, focus, pressed, draw_icon);
            continue;
        }
        if (!root) {
            menu_surface(r, b, focus);
            const bool gallery = slot == 0;
            const int cy = b.y + b.h / 2;
            draw_icon(b.x + (gallery ? 58 : 38), cy, gallery ? 72 : 42);
            const int left = b.x + (gallery ? 114 : 78);
            const bool preview = gallery && preferences.rich_icons && world().icons.count("games") &&
                                 world().icons.count("music") && world().icons.count("clock");
            if (preview) {
                const int lift = focus ? int(6 * world_pop()) : 0;
                int x = b.x + b.w - 216;
                for (const char* key : {"games", "music", "clock"}) {
                    world_icon(r, key, x, cy - 24 - lift, 48);
                    x += 54;
                }
            }
            const int gallery_width = preview ? 258 : 420;
            const auto value = board_item(slot).second;
            const int width = std::min(216, label_width(value, 18, false));
            raw_label(r, title, left, centred_label_y(title, gallery ? 25 : 20, cy - (gallery ? 14 : 0)),
                      gallery ? 25 : 20, "ink", gallery ? gallery_width : b.w - 142 - width);
            raw_label(r, value, gallery ? left : b.x + b.w - 54 - width,
                      centred_label_y(value, 18, cy + (gallery ? 17 : 0)), 18, "muted",
                      gallery ? gallery_width : width);
            ui_icon(r, SettingsIcon::Chevron, b.x + b.w - 28, cy, 18, focus ? "accent" : "muted");
            continue;
        }
        const double pop = focus ? world_pop() : 0;
        using F = World::Finish;
        if (board_columns() == 3) {
            const bool leather = world().finish == F::Leather;
            const int cy = b.y + b.h / 2 + (pressed ? 2 : 0);
            world_case(r, b, focus, false);
            const int size = (leather ? 49 : 42) + int(5 * pop);
            draw_icon(b.x + 36, cy, size);
            const int font = label_width(title, 17, false) > 121 ? 14 : 17;
            raw_label(r, title, b.x + 68, centred_label_y(title, font, cy), font, "ink", 121);
            if (leather) {
                for (int x = b.x + 18; x < b.x + b.w - 18; x += 12) {
                    blend_rect(r, x, b.y + b.h - 10, 7, 1, theme.at("muted"), 130);
                }
            } else if (focus && !world().breeze) {
                rect(r, b.x + 68, cy + 17, 26 + int(74 * pop), 3, "accent");
            }
            continue;
        }
        if (root && ocean && world().finish != World::Finish::Standard) {
            const int cx = b.x + b.w / 2, cy = b.y + 40 + (pressed ? 3 : 0);
            const int side = focus ? 70 + int(pop * 5) : 64;
            world_case(r, {cx - side / 2, cy - side / 2, side, side}, focus, false);
            draw_icon(cx, cy, side - 8);
            const int font = label_width(title, 17, false) > 132 ? 14 : 17;
            const int width = std::min(136, label_width(title, font, false));
            alpha_round(r, cx - width / 2 - 6, b.y + 81, width + 12, 27, 8, theme.at("panel"), 239);
            raw_label(r, title, cx - width / 2, centred_label_y(title, font, b.y + 94), font, focus ? "accent" : "ink",
                      width);
            continue;
        }
        if (root && ocean) {
            const int cx = b.x + b.w / 2, cy = b.y + 41 + (pressed ? 3 : 0);
            const int size = focus ? 76 + int(6 * pop) : 62;
            if (focus) {
                alpha_round(r, cx - size / 2 - 4, cy - size / 2 - 4, size + 8, size + 8, size / 2 + 4, {188, 255, 72},
                            240);
                alpha_round(r, cx - size / 2, cy - size / 2, size, size, size / 2, {255, 255, 255}, 238);
            } else if (!preferences.rich_icons || locked) {
                round_rect(r, cx - 33, cy - 33, 66, 66, 33, "panel");
            }
            draw_icon(cx, cy, size);
            const int font = label_width(title, 17, false) > 135 ? 14 : 17;
            const int w = std::min(136, label_width(title, font, false));
            int text_y = centred_label_y(title, font, b.y + 94);
            if (focus) {
                world_gel(r, {cx - w / 2 - 9, b.y + 80, w + 18, 28}, true);
            } else {
                alpha_round(r, cx - w / 2 - 8, b.y + 80, w + 16, 28, 14, {0, 30, 83}, 175);
            }
            raw_label_colour(r, title, cx - w / 2, text_y, font, {255, 255, 255}, w);
            continue;
        }
        if (focus) {
            b.x += int(4 * pop);
        }
        const int cx = b.x + 28, cy = b.y + b.h / 2;
        world_case(r, b, focus, false);
        if (world().finish == F::Terminal) {
            const auto number = std::to_string(slot + 1);
            raw_label(r, slot < 9 ? "0" + number : number, b.x + 14, centred_label_y(number, 15, cy), 15,
                      focus ? "accent" : "muted", 28);
            draw_icon(b.x + 62, cy, 26);
            raw_label(r, title, b.x + 86, centred_label_y(title, 18, cy), 18, "ink", b.w - 118);
            if (focus) {
                rect(r, b.x + b.w - 24, cy + 7, 13, 3, "accent");
            }
            continue;
        }
        draw_icon(cx, cy, 28);
        raw_label(r, title, b.x + 54, centred_label_y(title, 18, cy), 18, "ink", b.w - 102);
        if (world().finish == F::Standard && !world().glass) {
            // Recessed drawer pull, with a lit brass lip on the open drawer.
            round_rect(r, b.x + b.w - 43, cy - 6, 32, 12, 4, "line");
            round_rect(r, b.x + b.w - 41, cy - 4, 28, 7, 3, focus ? "accent" : "muted");
            rect(r, b.x + b.w - 37, cy - 3, 20, 2, "slot");
        } else {
            ui_icon(r, SettingsIcon::Chevron, b.x + b.w - 19, cy, 15, focus ? "accent" : "muted");
        }
    }
}

void App::world_game(SDL_Renderer* r, int y, const fs::path& box, const std::string& developer) {
    if (world().library_view != World::MenuView::Grid) {
        return library_info(r, y, box, developer);
    }
    const auto& game = model.games[model.selected];
    const auto& stats = library_cache.stats(game);
    const bool glass = world().glass;
    const int offset = int(world_pop() * 18);
    const int x = glass ? 24 : 350;
    const int text_x = glass ? 302 : 24;
    const int top = y + 104 - offset;
    const int cy = top + 128;
    const bool cover = media.ready(r, box);
    if (cover) {
        const auto fit = media.fitted_box(r, box, {x + 8, top - 7, 244, 270});
        world_case(r, {fit.x - 8, fit.y - 8, fit.w + 16, fit.h + 16}, true, false);
        media.draw(r, box, fit, false, 255, false, 6);
    } else {
        if (glass) {
            world_orb(r, x + 10, top + 8, 240, true);
        } else {
            world_case(r, {x + 12, top + 8, 236, 240}, true, true);
        }
        game_icon(r, model.selected, x + 50, cy - 80, 160);
    }
    if (stage_crowned) {
        spine_ribbon(r, {x + 8, top, 244, 256});
    }
    if (stage_favourite) {
        favourite_badge(r, x + 237, top + 16, 38);
    }
    if (stage_dual) {
        dual_badge(r, x + 26, top + 237, 42);
    }
    if (stage_manual) {
        manual_badge(r, x + 235, top + 237, 42);
    }
    world_case(r, {text_x, y + 94, 314, 298}, false, false);
    const int left = text_x + 21;
    raw_label(r, system_info(game.system).name, left, y + 117, 17, "accent", 272);
    rect(r, left, y + 149, 270, 2, "line");
    raw_wrapped(r, game_title(model.selected), left, y + 165, 25, 272, 3);
    raw_label(r, developer, left, y + 267, 16, "muted", 270);
    rect(r, left, y + 302, 270, 2, "line");
    ui_icon(r, SettingsIcon::Play, left + 12, y + 329, 19, "accent");
    raw_label(r, caption_plays(stats.sessions), left + 31, y + 318, 17, "ink", 225);
    ui_icon(r, SettingsIcon::Clock, left + 12, y + 361, 19, "accent");
    raw_label(r, caption_time(stats.seconds), left + 31, y + 350, 17, "ink", 225);
    if (!stage_aged.empty()) {
        aged_note(r, stage_aged, x + 130, y + 410, 256);
    }
    cover_line(r, y, stats.seconds);
}

// Preview without changing the active palette, saved selection or audio player.
// Controls retain their semantic fill (destructive, inactive, custom inks) and physical press travel.
void App::world_controls(SDL_Renderer* r, SDL_Rect b, Color base, double press) {
    const auto [x, y, w, h] = b;
    if (press > 0) {
        // The finish changes under load, including controls whose label is drawn separately.
        const auto response = world_response();
        const int strength = 6 + int(9 * response.energy);
        base = blend(base, theme.at(world().glass ? "on_accent" : "ink"), strength);
    }
    if (world().breeze) {
        return breeze_surface(r, b, base, false, press > 0);
    }
    const bool aqua = world().glass;
    const int radius = std::min({aqua ? world().radius : 6, w / 2, h / 2});
    const Color light{255, 255, 255}, dark = theme.at(preferences.dark ? "background" : "ink");
    using F = World::Finish;
    if (world().finish == F::Terminal) {
        fill_round(r, x, y, w, h, 1, theme.at(press > 0 ? "accent" : "line"));
        fill_round(r, x + 1, y + 1, w - 2, h - 2, 0, base);
        if (w > 16 && h > 15) {
            tint_rect(r, x + 1, y + 1, 6, 2, theme.at("accent"));
            tint_rect(r, x + w - 7, y + h - 3, 6, 2, theme.at("accent"));
        }
        return;
    }
    if (world().finish == F::Neon || world().finish == F::Leather) {
        const bool neon = world().finish == F::Neon;
        const int rad = std::min(radius, neon ? 7 : 10);
        fill_round(r, x, y, w, h, rad, theme.at(press > 0 ? "accent" : "line"));
        fill_round(r, x + 2, y + 2, w - 4, h - 4, rad - 2, base);
        if (w >= 16 && h >= 14) {
            if (neon) {
                blend_rect(r, x + 6, y + 1, w - 12, 1, {100, 248, 255}, press > 0 ? 255 : 129);
                blend_rect(r, x + 6, y + h - 3, w - 12, 2, {250, 46, 202}, 146);
            } else {
                alpha_round(r, x + 3, y + 2, w - 6, h / 2, rad - 2, {255, 245, 218}, press > 0 ? 12 : 55);
                blend_rect(r, x + 6, y + h - 5, w - 12, 3, {74, 35, 9}, 88);
            }
        }
        return;
    }
    fill_round(r, x, y, w, h, radius, blend(base, dark, aqua ? 32 : 81));
    fill_round(r, x + 2, y + 2, w - 4, h - 4, radius - 2, press > 0 ? blend(base, dark, 10) : base);
    if (aqua) {
        alpha_round(r, x + 5, y + 3, w - 10, h / 2 - 1, std::min(radius - 2, h / 4), light, press > 0 ? 16 : 45);
        alpha_round(r, x + w / 4, y + h - 5, w / 2, 2, 1, {110, 231, 255}, 130);
    } else {
        tint_rect(r, x + 6, y + 3, w - 12, 2, blend(base, light, 35));
        tint_rect(r, x + 5, y + h - 5, w - 10, 3, blend(base, dark, 24));
    }
}

pictochat::Box App::world_chat_room(int i) const {
    if (!world_visible()) {
        return pictochat::layout::room(i);
    }
    if (world().glass) {
        return {16 + 310 * (i % 2), 12 + 170 * (i / 2), 298, 158};
    }
    return {18 + i * 154, 16, 142, 322};
}

App::WorldArea App::world_area() const {
    if (playing_world()) {
        return {"activity", "", "heart"};
    }
    if (chat_open) {
        return {"chat", "Chat", "chat"};
    }
    if (vt.open) {
        return {"voice", "Sound toy", "sound"};
    }
    if (music_open && mu.section == 1) {
        return {"videos", "Videos", "play"};
    }
    if (music_open && mu.section == 2) {
        return {"books", "Books", "library"};
    }
    if (music_open) {
        return {"music", "Music", "music"};
    }
    if (settings.page == Page::Library && home_menu) {
        return {"home", "Home", "globe"};
    }
    switch (settings.page) {
    case Page::Library:
    case Page::LibraryOptions:
    case Page::SystemDefaults:
    case Page::StartingGames:
    case Page::Homebrew:
    case Page::RomSetup:
    case Page::Discover:
        return {"library", "Library", "library"};
    case Page::Settings:
    case Page::Placeholder:
    case Page::Confirm:
    case Page::Timezone:
    case Page::System:
    case Page::DeviceInfo:
    case Page::Maintenance:
    case Page::Startup:
    case Page::BootWarning:
    case Page::Welcome:
        return {"settings", "Settings", "settings"};
    case Page::Display:
    case Page::DisplayOptions:
    case Page::Colours:
    case Page::Motion:
        return {"display", "Display", "display"};
    case Page::Appearance:
        return {"settings", "Theme", "palette"};
    case Page::Power:
    case Page::BatteryHealth:
        return {"power", "Power", "power"};
    case Page::Sound:
    case Page::MenuSounds:
    case Page::Haptics:
    case Page::Microphone:
        return {"sound", "Sound", "sound"};
    case Page::Controls:
    case Page::DSControls:
    case Page::StickCalibration:
        return {"control", "Controls", "games"};
    case Page::Network:
    case Page::Wifi:
    case Page::Bluetooth:
    case Page::PlayTogether:
    case Page::Nearby:
        return {"network", "Network", "wifi"};
    case Page::Profiles:
    case Page::ProfilePicker:
    case Page::ProfileEdit:
    case Page::ProfileChoose:
    case Page::ProfileGames:
    case Page::ProfileGameRules:
    case Page::PinPad:
    case Page::KidHome:
        return {"profiles", "Profiles", "profile"};
    case Page::QuickMenu:
    case Page::LeaveGame:
    case Page::GameOptions:
    case Page::GameAddons:
    case Page::GameSwitcher:
    case Page::Rewind:
    case Page::Cheats:
    case Page::GameInfo:
    case Page::SaveGallery:
    case Page::EmulatorOptions:
    case Page::Graphics:
    case Page::PlayGraphics:
    case Page::ShaderPicker:
    case Page::ApplyShader:
    case Page::KidMenu:
        return {"game", "Game menu", "games"};
    case Page::Album:
    case Page::Photo:
    case Page::GameArtwork:
    case Page::Scraper:
        return {"album", "Album", "album"};
    case Page::Files:
    case Page::PortFiles:
        return {"files", "Files", "files"};
    case Page::Journal:
    case Page::Passport:
    case Page::Statistics:
    case Page::Achievements:
        return {"journal", "Playtime", "clock"};
    case Page::Store:
        return {"apps", "Apps", "apps"};
    case Page::Keyboard:
        return {"keyboard", "Keyboard", "type"};
    }
    return {"settings", "Settings", "settings"};
}

WorldView App::world_view() const {
    const auto& pack = world();
    const auto& screen = world_screen();
    if (screen.layout != ScreenLayout::Native) {
        return screen.view;
    }
    auto it = pack.views.find(world_area().key);
    return it == pack.views.end() ? WorldView{false, pack.glass, 64} : it->second;
}

App::QuickLabels App::quick_labels() {
    // In a local-wireless session there are no checkpoints: those tiles are the session's (Play together).
    const bool session = net_session_live();
    const std::array<std::string, 16> names = {"Resume",
                                               session ? "Play together" : "Save checkpoint",
                                               session ? "Leave session" : "Load checkpoint",
                                               experimental_game() || active_engine() == play_core ? "Graphics"
                                                                                                   : "Shaders",
                                               "Emulator",
                                               "Sound",
                                               "Brightness",
                                               port_game()                      ? "Restart port"
                                               : session || !save_tiles_shown() ? "Restart game"
                                                                                : "Save & restart",
                                               "Return home",
                                               "Controls",
                                               "Game switcher",
                                               "Cheats",
                                               "Screenshot",
                                               "Rewind",
                                               manual_reading_open() ? "Close manual" : "Manual",
                                               companion_open() ? "Close companion" : "Companion"};
    const std::array<SettingsIcon, 16> symbols = {SettingsIcon::Play,
                                                  session ? SettingsIcon::Wifi : SettingsIcon::Save,
                                                  session ? SettingsIcon::Back : SettingsIcon::Load,
                                                  SettingsIcon::Shader,
                                                  SettingsIcon::Sliders,
                                                  SettingsIcon::Volume,
                                                  SettingsIcon::Sun,
                                                  SettingsIcon::Restart,
                                                  SettingsIcon::Home,
                                                  SettingsIcon::Controller,
                                                  SettingsIcon::Library,
                                                  SettingsIcon::Spark,
                                                  SettingsIcon::Art,
                                                  SettingsIcon::Clock,
                                                  SettingsIcon::Book,
                                                  SettingsIcon::Info};

    return {names, symbols};
}

std::vector<int> App::world_quick_items() {
    std::vector<int> items{0, 12};
    if (rewind_tile_shown()) {
        items.push_back(13);
    }
    if (save_tiles_shown()) {
        items.push_back(1);
        items.push_back(2);
    }
    for (int i = 3; i <= 11; ++i) {
        items.push_back(i);
    }
    if (companion_tile_shown()) {
        items.push_back(15);
    }
    if (manual_tile_shown()) {
        items.push_back(14);
    }
    return items;
}

SDL_Rect App::world_quick_box(int slot, int count) const {
    const int cols = world_tiles_vertical() ? 4 : 2;
    const int rows = (count + cols - 1) / cols, pitch = 336 / rows;
    const int line = (slot / cols) * cols;
    const int span = std::min(cols, count - line);
    const int cell = 608 / span;
    return {20 + slot % cols * cell, 84 + slot / cols * pitch, cell - 8, pitch - 6};
}

bool App::world_quick_move(int code) {
    if (code != 0 && code != 1 && code != 8 && code != 9) {
        return false;
    }
    const auto items = world_quick_items();
    const int slot = int(std::find(items.begin(), items.end(), settings.focus) - items.begin());
    const int cols = world_tiles_vertical() ? 4 : 2;
    int next = slot;
    if (code == 0 && slot % cols) {
        --next;
    }
    if (code == 1 && slot % cols != cols - 1) {
        ++next;
    }
    if (code == 8 || code == 9) {
        const int target = (slot / cols + (code == 8 ? -1 : 1)) * cols;
        const int count = int(items.size());
        if (target >= 0 && target < count) {
            const auto box = world_quick_box(slot, count);
            next = target + (box.x + box.w / 2 - 16) * std::min(cols, count - target) / 608;
        }
    }
    if (next >= 0 && next < int(items.size())) {
        settings.focus = items[size_t(next)];
    }
    dirty = true;
    return true;
}

void App::world_quick_panel(SDL_Renderer* r, int y, bool lower) {
    const auto actions = quick_labels();
    const auto& names = actions.first;
    const auto& symbols = actions.second;
    const bool ocean = world_tiles_vertical();
    auto name = [&](int i) {
        return locale.text(names[i]);
    };
    const auto items = world_quick_items();
    if (!lower) {
        const int i = std::find(items.begin(), items.end(), settings.focus) == items.end() ? 0 : settings.focus;
        const int icon_x = ocean ? 146 : 494, left = ocean ? 260 : 30;
        if (ocean) {
            world_orb(r, 48, y + 133, 196, true);
        } else {
            world_case(r, {394, y + 124, 200, 214}, true, true);
        }
        ui_icon(r, symbols[i], icon_x, y + 230, 116, "accent");
        world_case(r, {left, y + 119, 350, 218}, false, false);
        raw_label(r, model.games.empty() ? locale.text("Game menu") : game_title(0), left + 20, y + 141, 18, "muted",
                  310);
        rect(r, left + 20, y + 177, 310, 2, "line");
        raw_wrapped(r, name(i), left + 20, y + 197, 27, 310, 2);
        const auto note = i == 11               ? cheats_note()
                          : !save_tiles_shown() ? locale.text("No mid-game saves")
                                                : std::string(core_names[active_engine()]);
        raw_label(r, note, left + 20, y + 286, 16, "accent", 310);
        if (!save_tiles_shown()) {
            centered_wrapped(r, locale.text(save_slots_note()), y + 380, 16, 530, 2, "ink");
        }
        return;
    }
    for (int slot = 0; slot < int(items.size()); ++slot) {
        const int i = items[size_t(slot)];
        auto b = world_quick_box(slot, int(items.size()));
        const bool focus = settings.focus == i;
        const bool enabled =
            (i != 11 || cheats_available()) && (i != 13 || rewind_available()) && (!port_game() || port_tile(i));
        const std::string key = i == 0 ? "B" : i == 4 ? "X" : i == 8 ? "Y" : "";
        b.y += y;
        move_element(uint32_t(i), b.x, b.y, b.w, b.h, focus, 78, 424);
        menu_surface(r, b, focus);
        const int cx = ocean ? b.x + b.w / 2 : b.x + 25;
        const int cy = ocean ? b.y + b.h / 2 - 10 : b.y + b.h / 2;
        ui_icon(r, symbols[i], cx, cy, ocean ? 36 : 23, enabled ? "accent" : "muted");
        const auto title = name(i);
        const int font = ocean ? (label_width(title, 15, false) > 132 ? 13 : 15) : 17;
        const int width = b.w - (ocean ? 12 : key.empty() ? 58 : 94);
        const int x = ocean ? cx - std::min(width, label_width(title, font, false)) / 2 : b.x + 48;
        const int ty = ocean ? b.y + b.h - 19 : cy;
        raw_label(r, title, x, centred_label_y(title, font, ty), font, enabled ? "ink" : "muted", width);
        if (!key.empty()) {
            key_badge(r, b.x + b.w - 9 - key_badge_width(key), ocean ? b.y + 18 : cy, key, enabled);
        }
    }
}

// Slider endpoints stay identical to the physical drag range. Only the graphics move.
void App::world_level(SDL_Renderer* r, int left, int cy, int width, int position, bool held, bool available) {
    const int x = std::clamp(position, left, left + width);
    const auto ink = available ? "accent" : "muted";
    using M = World::MenuView;
    const auto style = world().detail_view();
    if (world().breeze) {
        round_rect(r, left - 5, cy - 5, width + 10, 10, 5, "line");
        round_rect(r, left - 4, cy - 4, x - left + 8, 8, 4, ink);
        for (int i = 1; i < 10; ++i) {
            const int tick = left + i * width / 10;
            round_rect(r, tick - 1, cy - 2, 3, 4, 1, tick < x ? "on_accent" : "panel");
        }
        breeze_surface(r, {x - 12, cy - 13, 24, 26}, theme.at(held ? "focus" : "panel"), true, held);
        for (int mark : {-3, 2}) {
            rect(r, x + mark, cy - 6, 2, 12, ink);
        }
        return;
    }
    if (style == M::Court) {
        for (int dy : {-3, 3}) {
            rect(r, left, cy + dy, width, 2, ink);
        }
        for (int j = -13; j <= 13; ++j) {
            const int half = 13 - std::abs(j);
            rect(r, x - half, cy + j, 2 * half + 1, 1, ink);
        }
        round_rect(r, x - 3, cy - 4, 6, 6, 3, "on_accent");
        return;
    }
    if (style == M::Playhouse || style == M::Splash) {
        round_rect(r, left - 5, cy - 5, width + 10, 11, 5, "slot");
        round_rect(r, left - 5, cy - 5, x - left + 10, 11, 5, ink);
        world_icon(r, style == M::Playhouse ? "heart" : "games", x - 17, cy - 17, 34);
        return;
    }
    if (style == M::Garage || style == M::Contact || style == M::Timetable || style == M::Stereo) {
        for (int j = 0; j < 40; ++j) {
            const int at = left + j * width / 40;
            const int h = style == M::Garage ? 6 + j / 3 : j % 5 ? 9 : 17;
            rect(r, at, cy - h / 2, std::max(1, width / 40 - 3), h, at < x ? ink : "line");
        }
        rect(r, x - 5, cy - 13, 10, 26, ink);
        rect(r, x - 1, cy - 8, 2, 16, "on_accent");
        return;
    }
    if (world().finish == World::Finish::Leather) {
        round_rect(r, left - 4, cy - 4, width + 8, 10, 5, "line");
        round_rect(r, left - 4, cy - 4, x - left + 8, 9, 4, ink);
        alpha_round(r, x - 14, cy - 11, 28, 28, 14, {44, 21, 5}, 136);
        alpha_round(r, x - 14, cy - 14, 28, 28, 14, {145, 92, 40}, 255);
        alpha_round(r, x - 12, cy - 12, 24, 24, 12, {240, 191, 110}, 255);
        alpha_round(r, x - 10, cy - 10, 20, 12, 6, {255, 248, 215}, held ? 120 : 210);
        blend_rect(r, x - 1, cy - 8, 2, 16, {97, 54, 23}, 208);
    } else if (world().finish == World::Finish::Neon) {
        rect(r, left, cy - 3, width, 6, "line");
        rect(r, left, cy - 3, x - left, 6, ink);
        alpha_round(r, x - 16, cy - 16, 32, 32, 16, theme.at(ink), held ? 180 : 96);
        round_rect(r, x - 9, cy - 12, 18, 24, 4, ink);
        rect(r, x - 2, cy - 8, 4, 16, "on_accent");
    } else if (world().glass) {
        round_rect(r, left - 5, cy - 5, width + 10, 10, 5, "slot");
        round_rect(r, left - 5, cy - 5, x - left + 10, 10, 5, ink);
        for (int tick = 1; tick < 10; ++tick) {
            const int at = left + width * tick / 10;
            round_rect(r, at - 2, cy - 2, 4, 4, 2, at <= x ? "on_accent" : "line");
        }
        world_orb(r, x - 12, cy - 12, 24, held);
    } else {
        const int step = width / 32;
        for (int i = 0; i < 32; ++i) {
            const int at = left + i * width / 32;
            const int h = i % 4 ? 10 : 16;
            rect(r, at, cy - h / 2, step - 3, h, at < x ? ink : "line");
        }
        world_controls(r, {x - 10, cy - 12, 20, 24}, theme.at(ink), held);
        rect(r, x - 1, cy - 6, 2, 12, "on_accent");
    }
}

SDL_Rect App::gallery_tab_box(int tab) const {
    const int count = std::min(5, int(gallery_tabs.size()));
    const int slot = tab - gallery_tab_start();
    return {52 + slot * 536 / count, 52, (slot + 1) * 536 / count - slot * 536 / count, 52};
}

SDL_Rect App::gallery_card(int index, int top) const {
    const int cols = picker_columns(), pitch = 608 / cols;
    return {12 + index % cols * pitch, top + 64 + index / cols * picker_stride() - gallery_offset() + 4, pitch - 8,
            picker_stride() - 8};
}

void App::gallery_bottom(SDL_Renderer* r, int y, int top) {
    const int origin = top - picker_top();
    rect(r, 0, origin, 640, 424, "background");
    const int title_width = std::min(310, label_width(picker_title, 26));
    label(r, picker_title, 18, centred_label_y(picker_title, 26, origin + 28), 26, "ink", title_width);
    const auto count = std::to_string(picker_options.size());
    raw_label(r, count, 30 + title_width, centred_label_y(count, 18, origin + 29), 18, "muted", 90);
    if (picker_options.size() > 1) {
        key_hints(r, 620, origin + 28, {{"Y", "Shuffle"}}, 1, 18, 158, "accent");
    }
    const int tabs = int(gallery_tabs.size()), first = gallery_tab_start();
    if (tabs > 1) {
        key_badge(r, 10, origin + 76, "L");
        key_badge(r, 630 - key_badge_width("R"), origin + 76, "R");
    }
    for (int i = first; i < std::min(tabs, first + 5); ++i) {
        const auto b = gallery_tab_box(i);
        const bool selected = i == gallery_tab;
        const auto name = locale.text(gallery_tabs[i].name);
        const int font = label_width(name, 18, false) > b.w - 12 ? 15 : 18;
        const int width = std::min(b.w - 8, label_width(name, font, false));
        const int cx = b.x + b.w / 2, cy = origin + 75;
        if (selected) {
            round_rect(r, cx - width / 2, origin + 95, width, 4, 2, "accent");
        }
        raw_label(r, name, cx - width / 2, centred_label_y(name, font, cy), font, selected ? "accent" : "muted", width);
    }
    const int start = top + 64;
    if (start >= y + 424) {
        return;
    }
    SDL_Rect clip{0, start, 640, y + 424 - start};
    s.RenderSetClipRect(r, &clip);
    if (picker_scrollable()) {
        round_rect(r, 626, start + picker_thumb_offset(), 5, picker_thumb(), 2,
                   picker_rail || scroll_hover ? "accent" : "line");
    }
    for (int i = gallery_first(); i < gallery_end(); ++i) {
        const int index = gallery_world(i);
        const auto& pack = resolved_world(size_t(index));
        const bool classic_dark = preferences.classic_look ? preferences.classic_look->dark : preferences.dark;
        const auto& palette = index ? pack.palette : (classic_dark ? dark_theme : light_theme);
        const auto [x, row, w, h] = gallery_card(i, top);
        if (i == picker_focus) {
            round_rect(r, x, row, w, h, 15, "accent");
            round_rect(r, x + 3, row + 3, w - 6, h - 6, 12, "background");
        }
        const SDL_Rect art{x + 5, row + 5, w - 10, h - 10};
        fill_round(r, art.x, art.y, art.w, art.h, 10, palette.at("background"));
        if (!index || !preferences.background || !media.draw_scene(r, pack.scene, art, 10)) {
            const int cy = row + 48;
            static constexpr SettingsIcon icons[] = {SettingsIcon::Heart, SettingsIcon::Music, SettingsIcon::Cartridge,
                                                     SettingsIcon::Chat, SettingsIcon::Clock};
            for (int j = 0; j < 5; ++j) {
                const int left = x + w / 2 - 111 + j * 46;
                round_rect(r, left, cy - 19, 38, 38, 9, "line");
                fill_round(r, left + 1, cy - 18, 36, 36, 8, palette.at(j == 2 ? "accent" : "panel"));
                draw_settings_icon(s, r, icons[j], left + 19, cy, 24, palette.at(j == 2 ? "on_accent" : "accent"));
            }
        }
        // Fade only the caption area, leaving the scene unobstructed.
        for (int k = 0; k < 30; ++k) {
            const int inset = k < 26 ? 0 : k == 29 ? 6 : k - 25;
            blend_rect(r, art.x + inset, art.y + art.h - 60 + k * 2, art.w - 2 * inset, 2, {6, 12, 24},
                       std::min(222, k * 11));
        }
        const int font = label_width(pack.name, 21, false) > w - 38 ? 17 : 21;
        raw_label_colour(r, pack.name, x + 19, centred_label_y(pack.name, font, row + h - 26), font, {255, 255, 255},
                         w - 38);
        if (index == picker_selected) {
            round_rect(r, x + w - 45, row + 13, 32, 32, 16, "panel");
            round_rect(r, x + w - 43, row + 15, 28, 28, 14, "accent");
            check_mark(r, x + w - 29, row + 29, theme.at("on_accent"));
        }
    }
}
