#pragma once
// Shared drawing widgets: text, frames, footers, list rows, toggles, scrollbars, rounded rects and icons.
// Members of App in main.cpp; included once, right after the class.

void App::text(SDL_Renderer* r, std::string value, int x, int y, int size, const std::string& key, int max_chars,
               bool translate) {
    if (translate) {
        value = locale.text(value);
    }
    if (!preferences.pixel && font_ready) {
        rounded.draw(r, value, x, y, point_size(size), theme.at(key), max_chars, std::max(1, 612 - x));
        return;
    }
    color(r, key);
    const DotGrid grid(s, r, x, y, size); // whole panel pixels per dot on a larger panel
    pixel_dots(
        value, x, y, size, max_chars, [&](const SDL_Rect& p) { grid.fill(s, r, p); },
        [&](unsigned c, int cell_x, int baseline_y) {
            // The rounded glyph, centred in two cells and standing on the dot baseline.
            try {
                const auto glyph = utf8_encode(c);
                const int points = size * 10;
                const int w = static_cast<int>(std::lround(rounded.width(glyph, points)));
                rounded.draw(r, glyph, cell_x + size * 6 - w / 2, baseline_y + size * 7 - rounded.ascent(points),
                             points, theme.at(key), 1, 1000);
            } catch (const std::exception&) {}
        });
}

void App::centered(SDL_Renderer* r, const std::string& source, int y, int size, const std::string& key, int limit) {
    auto value = locale.text(source);
    auto count = std::min(static_cast<int>(RoundedFont::codepoints(value).size()), limit);
    if (!preferences.pixel && font_ready) {
        auto width = std::min(rounded.width(value, point_size(size), limit), 584.0f);
        text(r, value, static_cast<int>(320 - width / 2), y, size, key, limit);
        return;
    }
    while (count > 0 && pixel_cells(value, count) * size * 6 > 584) {
        count--;
    }
    text(r, value, 320 - pixel_cells(value, count) * size * 3, y, size, key, count);
}

void App::label(SDL_Renderer* r, const std::string& source, int x, int y, int pixels, const std::string& key, int width,
                bool translate) {
    if (bench_off("rowtext") && settings.page != Page::Library) {
        return;
    }
    auto value = translate ? locale.text(source) : source;
    if (!preferences.pixel && font_ready) {
        rounded.draw(r, value, x, y, pixels, theme.at(key), 1000, width);
        return;
    }
    int scale = pixel_scale(pixels);
    text(r, value, x, y, scale, key, std::min(80, width / (scale * 6)), false);
}

void App::raw_label(SDL_Renderer* r, const std::string& value, int x, int y, int pixels, const std::string& key,
                    int width) {
    label(r, value, x, y, pixels, key, width, false);
}

void App::raw_wrapped(SDL_Renderer* r, const std::string& value, int x, int y, int pixels, int width, int rows) {
    wrapped(r, value, x, y, pixels, width, rows, false);
}

void App::start_frame(SDL_Renderer* r, int x, int row, int tile, const std::string& word, int band) {
    const Color accent = theme.at("accent");
    raised_pill(r, x - 9, row - 9, tile + 18, tile + band + 17, card_radius + 6, accent);
    fill_round(r, x - 3, row - 3, tile + 6, tile + 8, card_radius + 2, blend(accent, Color{0, 0, 0}, 30));
    round_rect(r, x - 1, row - 1, tile + 2, tile + 2, card_radius, "panel");
    const int width = label_width(word, 20), word_y = centred_label_y(locale.text(word), 20, row + tile + 8 + band / 2);
    label_colour(r, word, x + (tile - width) / 2, word_y + 1, 20, blend(accent, Color{0, 0, 0}, 40), tile);
    label(r, word, x + (tile - width) / 2, word_y, 20, "on_accent", tile);
}

std::string App::category_title(size_t index) {
    static const std::array<std::string, home_count> titles = {
        "Settings", "Games", "Favourites", "Recents", "Chat", "Music", "Album", "Apps", "", "Last played"};
    if (const auto* pin = home_pin(index); pin && !pin->name.empty()) {
        return pin->name;
    }
    if (const auto game = home_game(index)) {
        return library_title(game->title);
    }
    if (const auto system = home_system(index); !system.empty()) {
        return system_info(system).name;
    }
    if (const int section = home_section(index); section >= 0) {
        return sections.at(size_t(section)).title;
    }
    if (index == last_played_tile) {
        return titles.back();
    }
    return store_at(index)   ? "Apps" // the app store, named Apps on Home (owner, 2026-12-01)
           : album_at(index) ? "Album"
           : media_at(index) ? "Media"
           : music_at(index) ? "Music"
                             : titles.at(index);
}

void App::category_icon(SDL_Renderer* r, size_t index, int x, int y, int size, Uint8 opacity) {
    static const std::array<SettingsIcon, home_count> symbols = {
        SettingsIcon::Sliders, SettingsIcon::Cartridge, SettingsIcon::Heart,  SettingsIcon::Clock, SettingsIcon::Chat,
        SettingsIcon::Music,   SettingsIcon::Art,       SettingsIcon::Volume, SettingsIcon::Play,  SettingsIcon::Play};
    if (const auto game = home_game(index)) {
        request_icon(r, *game);
        return game_icon(r, *game, x, y, size);
    }
    if (const auto system = home_system(index); !system.empty()) {
        return system_icon(r, system, x, y, size);
    }
    if (const int section = home_section(index); section >= 0) {
        if (!world_visible() || !preferences.rich_icons || !world_icon(r, world_section(section), x, y, size)) {
            ui_icon(r, settings_icon_for(sections.at(size_t(section)).title), x + size / 2, y + size / 2, size,
                    "accent");
        }
        return;
    }
    if (world_visible() && preferences.rich_icons) {
        const char* name = index == last_played_tile || media_at(index) ? "play"
                           : store_at(index)                            ? "apps"
                           : album_at(index)                            ? "album"
                           : music_at(index)                            ? "music"
                           : pictochat_at(index)                        ? "chat"
                           : index == 1                                 ? "games"
                           : index == 2                                 ? "heart"
                           : index == 3                                 ? "clock"
                                                                        : "settings";
        if (world_icon(r, name, x, y, size, opacity)) {
            if (store_at(index)) {
                store_badge(r, x + size, y, size);
            }
            return;
        }
    }
    if (index == last_played_tile) {
        return ui_icon(r, SettingsIcon::Play, x + size / 2, y + size / 2, size, "accent");
    }
    if (store_at(index)) { // drawn here, no SettingsIcon: a bag with its update count (store_screen.hpp)
        store_glyph(r, x + size / 2, y + size / 2, size, theme.at("accent"));
        store_badge(r, x + size, y, size);
        return;
    }
    // Media and Album have rich icons of their own (tools/build_app_icons.py) but no SettingsIcon: their simple-pixel
    // look is the nearest glyph (Play, Art).
    const char* art = media_at(index) ? "media" : album_at(index) ? "album" : nullptr;
    if (art && preferences.rich_icons && !world_visible() &&
        media.draw(r, asset_path(std::string("icons/") + art + ".bmp"), {x, y, size, size}, false)) {
        return;
    }
    ui_icon(r,
            media_at(index)   ? SettingsIcon::Play
            : music_at(index) ? SettingsIcon::Music
            : album_at(index) ? SettingsIcon::Art
                              : symbols.at(std::min(index, home_count - 1)),
            x + size / 2, y + size / 2, size, "accent");
}

void App::settings_footer(SDL_Renderer* r, int y) {
    if (settings.page == Page::ShaderPicker || settings.page == Page::Photo || settings.page == Page::Rewind ||
        (settings.page == Page::Album && album_viewing)) {
        return;
    }
    rect(r, 0, y + 424, 640, 56, "background");
    rect(r, 24, y + 424, 592, 1, "line");
    if (world_board()) {
        const int pitch = world().glass ? 18 : 16;
        for (int i = 0; i < board_count(); ++i) {
            const int x = 320 + (2 * i - board_count() + 1) * pitch / 2;
            const int d = board_slot() == i ? 12 : 6;
            round_rect(r, x - d / 2, y + 452 - d / 2, d, d, world().glass ? d / 2 : 1,
                       board_slot() == i ? "accent" : "line");
        }
    }
    const bool pressed = footer_pressed(true), a_pressed = footer_pressed(false);
    footer_button(r, 12, y + 432, 160, "Back", "B", false, pressed);
    if (settings.page == Page::Keyboard) {
        const bool searching = edit_field == 4 || edit_field == 6 || edit_field == 11;
        if (secret_field()) { // a password: L shows or hides it
            key_hints(r, 320, y + 452, {{"L", secret_shown ? "Hide" : "Show"}, {"X", "Delete"}}, 0, 16, 280);
        } else {
            key_hints(r, 320, y + 452, {{"X", "Delete"}, {"Start", searching ? "Search" : "Done"}}, 0, 16, 280);
        }
        footer_button(r, 468, y + 432, 160, searching ? "Search" : "Done", "", true, a_pressed);
        return;
    }
    if (settings.page == Page::Statistics || settings.page == Page::Passport) {
        const char* middle = settings.page == Page::Statistics ? "Passport" : passport.friends ? "Stamps" : "Friends";
        footer_button(r, 210, y + 432, 220, middle, "X", false,
                      pointer_down && contact_y >= 424 && contact_x >= 200 && contact_x < 440);
        footer_button(r, 468, y + 432, 160, "Journal", "A", true, a_pressed);
        return;
    }
    if (settings.page == Page::Microphone || settings.page == Page::BatteryHealth) {
        return;
    }
    if (settings.page == Page::Journal) {
        if (journal_count() > 1) {
            key_hints(r, 320, y + 452, {{"L R", "Day"}}, 0, 16, 200);
        }
        const auto* entry = journal_entry(settings.focus);
        const bool photo = entry ? !entry->photo.empty()
                                 : journal_recap_row(settings.focus) && !summary.journal.recap->first_photo.empty();
        if (photo) {
            footer_button(r, 468, y + 432, 160, "View", "A", true, a_pressed);
        }
        return;
    }
    if (settings.page == Page::GameInfo) {
        if (!picker_open && info_pictures.size() > 1) {
            key_hints(r, 320, y + 452, {{"L R", "Picture"}, {"A", "Next picture"}}, 0, 16, 280);
        }
        return;
    }
    if (settings.page == Page::GameSwitcher && !home_switcher) {
        key_hints(r, 320, y + 452, {{"X", "Game menu"}}, 0, 16, 280);
    }
    if (settings.page == Page::Album) {
        if (album_sharing) {
            footer_button(r, 468, y + 432, 160, "Done", "A", true, a_pressed);
            return;
        }
        if (!picker_open && !album_viewing) {
            if (album.empty()) {
                key_hints(r, 320, y + 452, {{"Y", "More"}}, 0, 16, 280);
            } else {
                key_hints(r, 320, y + 452, {{"X", "Delete"}, {"Y", "More"}}, 0, 16, 280);
                footer_button(r, 468, y + 432, 160, "View", "A", true, a_pressed);
            }
        }
        return;
    }
    if (settings.page == Page::Files) {
        if (files_setup.step == FilesSetup::Key) {
            footer_button(r, 468, y + 432, 160, "Continue", "A", true, a_pressed);
            return;
        }
        if (!picker_open) {
            const auto* row = files_focused();
            if (files_romm_folders()) {
                key_hints(r, 320, y + 452, {{"Y", "More"}}, 0, 16, 280);
            } else {
                key_hints(r, 320, y + 452, {{"X", "Mark"}, {"Y", "More"}}, 0, 16, 280);
            }
            if (row) {
                footer_button(r, 468, y + 432, 160, row->dir ? "Open" : "Choose", "A", true, a_pressed);
            }
        }
        return;
    }
    if (settings.page == Page::SaveGallery) {
        if (!picker_open) {
            std::vector<KeyHint> keys{{"Y", "More"}};
            if (slot_occupied(settings.focus) && settings.focus != auto_slot) {
                keys.insert(keys.begin(), {"X", "Delete"});
            }
            key_hints(r, 320, y + 452, keys, 0, 16, 280);
        }
        if (slot_primary_enabled(settings.focus)) {
            footer_button(r, 468, y + 432, 160, slot_primary_name(), "A", true, a_pressed);
        }
        return;
    }
    if (settings.page == Page::Cheats && !picker_open) {
        key_hints(r, 320, y + 452, {{"L R", "Tabs"}, {"X", "Search"}}, 0, 16, 280);
    }
    if (settings.page == Page::Maintenance && !picker_open) {
        const auto stage = update_stage();
        if (stage != UpdateStage::None && stage != UpdateStage::Running) {
            hotkey_pill(r, 184, y + 432, 272, 40, update_action_name(stage), KeyLook::Panel,
                        pointer_down && contact_y >= 424 && contact_x >= 200 && contact_x < 440);
        }
    }
    if ((settings.page == Page::EmulatorOptions && !emulator_option_enabled(settings.focus)) ||
        (settings.page == Page::Cheats && cheat_view != CheatView::Groups && !cheat_togglable(settings.focus)) ||
        (settings.page == Page::Motion && settings.focus >= 2) ||
        (settings.page == Page::Homebrew && list_count() == 0)) {
        return;
    }
    footer_button(
        r, 468, y + 432, 160,
        settings.page == Page::ShaderPicker ? "Apply"
        : settings.page == Page::Cheats     ? (cheat_view == CheatView::Groups ? "Open" : "Toggle")
        : settings.page == Page::Settings   ? "Open"
        : settings.page == Page::DeviceInfo ? "View"
        : settings.page == Page::Sound      ? (settings.focus >= 5            ? "Toggle"
                                               : settings.focus >= 3          ? "Open"
                                               : settings.focus == 2          ? "Test"
                                               : hardware.volume_percent == 0 ? "Unmute"
                                                                              : "Mute")
        : settings.page == Page::Display    ? "Done"
        : settings.page == Page::Motion     ? "Toggle"
        : settings.page == Page::Homebrew
            ? (device_status["hb_" + std::to_string(settings.focus) + "_installed"] == "1" ? "In library" : "Download")
            : "Select",
        "A", true, a_pressed);
}

void App::ui_icon(SDL_Renderer* r, SettingsIcon symbol, int x, int y, int size, const std::string& key) {
    if (drawing_elements && view_transitions_enabled() && view_motion.active()) {
        double pop = view_motion.accent(uint32_t(symbol), view_drawn_at);
        size = int(std::round(size * (1 + .14 * pop)));
        y -= int(std::round(3 * pop));
    }
    if (world_visible()) {
        if (const char* name = world_symbol(symbol); name && world_icon(r, name, x - size / 2, y - size / 2, size)) {
            return;
        }
        // Missing or unreadable pack art and navigation marks use the World's own ink.
        return draw_settings_icon(s, r, symbol, x, y, size, theme.at(key));
    }
    if (!preferences.rich_icons && draw_pixel_icon(s, r, symbol, x, y, size, theme.at(key))) {
        return;
    }
    auto name = icon_asset(symbol);
    if (preferences.rich_icons && name && size >= 20 &&
        media.draw(r, asset_path(std::string("icons/") + name + ".bmp"), {x - size / 2, y - size / 2, size, size},
                   false)) {
        return;
    }
    draw_settings_icon(s, r, symbol, x, y, size, theme.at(key));
}

void App::settings_card(SDL_Renderer* r, int x, int y, int w, int h, bool focused) {
    if (world_visible()) {
        if (world().detail_view() != World::MenuView::Grid) {
            return detail_surface(r, {x, y, w, h}, focused, world().detail_view());
        }
        // Reserve full material edges for the current action. A quiet opaque
        // face also keeps text readable over a high-frequency wallpaper.
        if (focused) {
            world_case(r, {x, y, w, h}, true, false);
        } else {
            const int rad = std::min(world().radius, h / 2);
            fill_round(r, x, y + 1, w, h, rad, blend(theme.at("panel"), theme.at("line"), 49));
            round_rect(r, x, y, w, h, rad, "panel");
        }
        return;
    }
    round_rect(r, x, y + 3, w, h, card_radius, "slot");
    round_rect(r, x, y, w, h, card_radius, focused ? "accent" : "panel");
    if (focused) {
        round_rect(r, x + 2, y + 2, w - 4, h - 4, card_radius - 2, "focus");
    }
}

void App::list_row(SDL_Renderer* r, int y, int index, const std::string& title, const std::string& value, bool enabled,
                   const Color* swatch, bool switches, const std::string& note, double bar) {
    int row = y + list_top + row_top(index) - list_scroll - list_shift();
    bool focused = index == list_selected();
    int dx = 24;
    move_element(uint32_t(index), dx, row, 566, 66, focused, list_top, list_top + list_height, 20, 595);
    dx -= 24;
    if (bench_off("rows")) {
        return;
    }
    settings_card(r, 24 + dx, row, 566, 66, focused);
    using M = World::MenuView;
    const auto style = world_visible() ? world().detail_view() : M::Grid;
    const bool numeric = style == M::Console || style == M::Contact || style == M::Timetable;
    const int inset = style == M::Splash                             ? 18
                      : style == M::Playhouse || style == M::Journal ? 10
                      : style == M::Console                          ? -10
                                                                     : 0;
    const int label_x = 98 + dx + inset;
    if (numeric) {
        const auto number = std::string(index < 9 ? "0" : "") + std::to_string(index + 1);
        raw_label(r, style == M::Console && focused ? ">_" : number, dx + 46, row + 19, 21,
                  focused ? "accent" : "muted", 40);
    } else if (world_visible()) {
        const bool compact =
            world().finish == World::Finish::Terminal || (world().finish == World::Finish::LCD && !world().breeze);
        if (compact || !preferences.rich_icons || world().icons.empty()) {
            round_rect(r, 39 + dx, row + 12, 42, 42, compact ? 4 : 12, "slot");
        }
    } else {
        round_rect(r, 38 + dx, row + 11, 44, 44, well_radius, focused && enabled ? "accent" : "slot");
    }
    // The Settings root's Files row has a rich icon of its own (tools/build_app_icons.py); the Folder glyph inside
    // Files stays the plain one.
    const bool files_art = !world_visible() && settings.page == Page::Settings && title == "Files" &&
                           preferences.rich_icons &&
                           media.draw(r, asset_path("icons/files.bmp"), {60 + dx - 13, row + 20, 26, 26}, false);
    const char* control = world_visible() ? world_control_icon(index) : nullptr;
    if (!numeric && !files_art && !(control && world_icon(r, control, 43 + dx, row + 16, 34))) {
        ui_icon(r,
                settings.page == Page::SaveGallery        ? gallery_icon()
                : settings.page == Page::ShaderPicker     ? SettingsIcon::Shader
                : settings.page == Page::Cheats           ? SettingsIcon::Spark
                : settings.page == Page::Timezone         ? SettingsIcon::Clock
                : settings.page == Page::ProfileGames     ? SettingsIcon::Cartridge
                : settings.page == Page::ProfileGameRules ? SettingsIcon::Heart
                : settings.page == Page::Files            ? files_row_icon(index)
                : settings.page == Page::GameAddons       ? addons_row_icon(index)
                : settings.page == Page::StickCalibration ? stick_row_icon(index)
                                                          : settings_icon_for(title),
                60 + dx, row + 33, world_visible() ? 34 : 25,
                enabled ? (focused && !world_visible() ? "on_accent" : "accent") : "muted");
    }
    const bool toggle = switches && (value == "On" || value == "Off");
    const bool named = settings.page == Page::Wifi || settings.page == Page::Bluetooth ||
                       settings.page == Page::Cheats || settings.page == Page::Homebrew ||
                       settings.page == Page::Timezone || settings.page == Page::ProfileGames ||
                       settings.page == Page::ProfileGameRules || settings.page == Page::Files ||
                       settings.page == Page::GameAddons; // names are data
    int word = 36; // the room for On or Off: more in the languages that need it, where the title can spare it
    if (toggle) {
        const int wide = std::max(label_width("On", 16), label_width("Off", 16));
        if (wide > word && wide <= 96 && label_width(title, note.empty() ? 24 : 22, !named) + wide + inset <= 402) {
            word = wide;
        }
    }
    const int dot = swatch ? 22 : 0;
    const int value_width = value.empty() ? 0
                            : toggle      ? word + 46
                                          : std::min(224, label_width(value, 18) + (enabled ? 46 : 28) + dot);
    const auto layout = world_visible() ? world_screen().layout : ScreenLayout::Native;
    const bool stack_values = layout == ScreenLayout::Ledger || layout == ScreenLayout::Cove ||
                              (layout == ScreenLayout::Native && world_visible() && !world().glass);
    const bool stacked = stack_values && !toggle && !swatch && !value.empty() && note.empty() && bar < 0;
    const int text_width = (stacked ? 446 : 464 - (value_width ? value_width + 16 : 28)) - inset;
    if (stacked) {
        label(r, value, label_x, row + 37, 16, "accent", 436 - inset);
        if (enabled) {
            ui_icon(r, SettingsIcon::Chevron, 562 + dx, row + 33, 16, "accent");
        }
    }
    // A note (the root's summaries) is a second line under a smaller title; it is data, not a translation key.
    if (!note.empty()) {
        label(r, note, label_x, row + 38, 15, focused ? "ink" : "muted", text_width, false);
    }
    label(r, title, label_x, note.empty() && !stacked ? row + 19 : row + 8,
          stacked        ? 20
          : note.empty() ? 24
                         : 22,
          enabled ? "ink" : "muted", text_width, !named);
    if (bar >= 0) {
        // A usage gauge under the title (Device information > Free space): sunken track, lit fill for the used part.
        const int track = std::max(40, text_width - 12), fill = int(std::lround(track * std::clamp(bar, 0., 1.)));
        sunken_track(r, label_x, row + 41, track, 12, 6);
        if (fill > 0) {
            raised_pill(r, label_x, row + 41, std::max(12, fill), 12, 6, theme.at("accent"), 0, false);
        }
    }
    if (stacked) {
        return;
    }
    if (toggle) {
        draw_toggle(r, 524 + dx, row + 19, title, value == "On", enabled, word);
    } else if (!value.empty()) {
        // Even 14 px margins; text, swatch and chevron on one centre line.
        int x = 574 - value_width + dx;
        round_rect(r, x, row + 18, value_width, 30, numeric || style == M::Garage || style == M::Binder ? 2 : 15,
                   focused ? "panel" : "slot");
        if (swatch) {
            accent_swatch(r, x + 22, row + 33, 8, *swatch);
        }
        label(r, value, x + 14 + dot, centred_label_y(locale.text(value), 18, row + 33), 18,
              enabled ? "accent" : "muted", value_width - (enabled ? 46 : 28) - dot);
        if (enabled) {
            ui_icon(r, SettingsIcon::Chevron, x + value_width - 17, row + 33, 12, "accent");
        }
    } else if (enabled) {
        ui_icon(r, SettingsIcon::Chevron, 570 + dx, row + 33, 14, focused ? "accent" : "muted");
    }
}

// word: the room for On or Off before the switch. Where the longer of them does not fit, the switch speaks for itself.
void App::draw_toggle(SDL_Renderer* r, int x, int y, const std::string& name, bool value, bool enabled, int word) {
    const auto say = [&] {
        if (std::max(label_width("On", 16), label_width("Off", 16)) <= word) {
            label(r, value ? "On" : "Off", x - 6 - word, centred_label_y(locale.text(value ? "On" : "Off"), 16, y + 14),
                  16, enabled ? "ink" : "muted", word);
        }
    };
    auto key = std::make_pair(int(settings.page), name);
    auto now = s.GetTicks();
    auto found = toggle_motion.find(key);
    if (found == toggle_motion.end()) {
        found = toggle_motion.emplace(key, ToggleMotion{value, float(value), now - 100}).first;
    }
    auto& motion = found->second;
    // 160 ms ease-out: long enough to read as a slide on the handheld's 60 Hz panel, and the lit track fades in
    // with the knob instead of popping on the first frame.
    const float duration = !world_visible()                            ? 160.f
                           : world().finish == World::Finish::Terminal ? 95.f
                           : world().finish == World::Finish::Leather  ? 180.f
                           : world().glass                             ? 165.f
                                                                       : 130.f;
    auto position = [&]() {
        float t = preferences.animations ? std::min(1.f, (now - motion.at) / duration) : 1.f;
        t = 1 - (1 - t) * (1 - t) * (1 - t);
        return motion.from + (float(motion.value) - motion.from) * t;
    };
    if (motion.value != value) {
        motion.from = position();
        motion.value = value;
        motion.at = now;
        micro_until = std::max(micro_until, now + Uint32(duration) + 10);
    }
    const float lit = position();
    if (world_visible()) {
        const bool glass = world().glass;
        const float slide = lit;
        const int knob = x + 3 + int(std::lround(slide * 16));
        const Color fill = blend(theme.at("line"), theme.at("accent"), int(slide * 100));
        using F = World::Finish;
        const auto finish = world().finish;
        if (world().breeze) {
            fill_round(r, x, y, 44, 28, 10, fill);
            alpha_round(r, x + 2, y + 2, 40, 12, 6, {255, 255, 255}, world().night ? 28 : 70);
            alpha_round(r, knob, y + 4, 22, 22, 8, shadow_colour(), 100);
            round_rect(r, knob, y + 3, 22, 22, 8, "panel");
            for (int i : {8, 13}) {
                rect(r, knob + i, y + 9, 2, 10, "muted");
            }
            say();
            return;
        }
        const bool square = finish == F::Terminal || finish == F::LCD;
        fill_round(r, x, y, 44, 28, glass ? 14 : square ? 3 : 6, fill);
        if (finish == F::Leather || finish == F::Orchard) {
            const bool brass = finish == F::Leather;
            alpha_round(r, knob, y + 4, 22, 22, 11, {61, 39, 13}, 152);
            alpha_round(r, knob, y + 2, 22, 22, 11, brass ? Color{245, 191, 105} : Color{255, 250, 199}, 255);
            alpha_round(r, knob + 4, y + 4, 14, 7, 3, {255, 255, 255}, 174);
            if (brass) {
                blend_rect(r, knob + 10, y + 7, 2, 12, {93, 53, 29}, 191);
            }
        } else if (finish == F::Neon || finish == F::Frost) {
            round_rect(r, knob, y + 3, 22, 22, glass ? 11 : 5, "background");
            alpha_round(r, knob + 5, y + 8, 12, 12, glass ? 6 : 2, {121, 247, 255}, int(85 + 170 * lit));
        } else if (glass) {
            alpha_round(r, x + 5, y + 2, 34, 10, 5, {255, 255, 255}, 82);
            round_rect(r, knob, y + 3, 22, 22, 11, "panel");
            round_rect(r, knob + 6, y + 9, 10, 10, 5, "slot");
        } else {
            round_rect(r, knob, y + 3, 22, 22, 3, "panel");
            for (int j = 0; j < 3; ++j) {
                rect(r, knob + 6 + j * 4, y + 8, 2, 12, "muted");
            }
        }
        say();
        return;
    }
    sunken_track(r, x, y, 44, 28, 14);
    if (enabled && lit > .02f) {
        raised_pill(r, x + 1, y + 1, 42, 26, 13,
                    blend(theme.at("slot"), theme.at("accent"), int(std::lround(lit * 100))), 0, false);
    }
    const int knob = x + 5 + int(std::lround(14 * lit));
    alpha_round(r, knob, y + 7, 18, 18, 9, shadow_colour(), preferences.dark ? 90 : 40);
    round_rect(r, knob, y + 5, 18, 18, 9, "panel");
    alpha_round(r, knob + 4, y + 7, 10, 5, 2, Color{255, 255, 255}, preferences.dark ? 40 : 150);
    say();
}

void App::draw_scrollbar(SDL_Renderer* r, int x, int y, int height, int thumb, int offset, bool dragging, bool hover,
                         int width) {
    const int cx = x + width / 2;
    if (world_visible() && width >= 16 && thumb >= 16) {
        // Keep the full touch target while shrinking the visual weight at rest.
        const int half = dragging ? 8 : hover ? 6 : 4;
        const int radius = world().glass || world().breeze ? half : 2;
        round_rect(r, cx - 3, y, 6, height, 3, "slot");
        fill_round(r, cx - half, y + offset, half * 2, thumb, radius,
                   blend(theme.at("line"), theme.at("accent"), dragging ? 100 : 72));
        return;
    }
    round_rect(r, x, y, width, height, width / 2, "slot");
    round_rect(r, cx - 4, y + 10, 8, height - 20, 4, "line");
    round_rect(r, cx - 3, y + 11, 6, height - 22, 3, "background");
    const int top = y + offset, tw = width - 10, left = cx - tw / 2;
    alpha_round(r, left, top + 3, tw, thumb, tw / 2, shadow_colour(), preferences.dark ? 70 : 30);
    if (dragging) {
        alpha_round(r, left - 3, top - 3, tw + 6, thumb + 6, tw / 2 + 3, theme.at("accent"),
                    preferences.dark ? 70 : 50);
    }
    glossy_pill(r, left, top, tw, thumb, tw / 2, theme.at("accent"), dragging ? .5 : 0);
    for (int line = -1; line <= 1; line++) {
        tint_rect(r, cx - 6, top + thumb / 2 + line * 6 + 1, 12, 2, blend(theme.at("accent"), Color{0, 0, 0}, 28));
        round_rect(r, cx - 6, top + thumb / 2 + line * 6, 12, 2, 1, "on_accent");
    }
}

// The rows of a rounded shape go to SDL as one list: on the handheld's GLES2 renderer each fill call was a draw of
// its own, and a screen of cards, pills and badges came to thousands a frame. Same rectangles, same order, same pixels.
void App::round_rect(SDL_Renderer* r, int x, int y, int w, int h, int radius, const std::string& key) {
    color(r, key);
    if (fill_round_on_panel(s, r, x, y, w, h, std::clamp(radius, 0, std::min(w, h) / 2), panel_rows, &round_corners)) {
        return;
    }
    auto& rows = fill_rows;
    rows.clear();
    rows.push_back({x + radius, y, w - 2 * radius, h});
    for (int dy = 0; dy < radius; dy++) {
        int inset = radius - static_cast<int>(std::sqrt(radius * radius - (radius - dy - 0.5) * (radius - dy - 0.5)));
        rows.push_back({x + inset, y + dy, w - inset * 2, 1});
        rows.push_back({x + inset, y + h - 1 - dy, w - inset * 2, 1});
    }
    rows.push_back({x, y + radius, w, h - radius * 2});
    s.RenderFillRects(r, rows.data(), int(rows.size()));
}

void App::fill_round(SDL_Renderer* r, int x, int y, int w, int h, int radius, Color fill) {
    theme["swatch"] = fill;
    round_rect(r, x, y, w, h, radius, "swatch");
}

void App::label_colour(SDL_Renderer* r, const std::string& value, int x, int y, int pixels, Color ink, int width) {
    theme["swatch_ink"] = ink;
    label(r, value, x, y, pixels, "swatch_ink", width);
}

void App::raw_label_colour(SDL_Renderer* r, const std::string& value, int x, int y, int pixels, Color ink, int width) {
    theme["swatch_ink"] = ink;
    raw_label(r, value, x, y, pixels, "swatch_ink", width);
}

void App::check_mark(SDL_Renderer* r, int cx, int cy, Color ink) {
    s.SetRenderDrawColor(r, ink.r, ink.g, ink.b, 255);
    for (int w = 0; w < 2; w++) {
        s.RenderDrawLine(r, cx - 5, cy + w, cx - 1, cy + 4 + w);
        s.RenderDrawLine(r, cx - 1, cy + 4 + w, cx + 6, cy - 4 + w);
    }
}

void App::stat_tiles(SDL_Renderer* r, int y, const std::array<std::string, 3>& values,
                     const std::array<std::string, 3>& captions, const std::array<int, 3>& icons, bool music) {
    const Color accent = theme.at("accent");
    constexpr int w = 176, h = 76, gap = 12, left = 44, text_x = 62, text_w = w - text_x - 10;
    for (int i = 0; i < 3; i++) {
        const int tx = left + i * (w + gap), bx = tx + 32, by = y + h / 2;
        round_rect(r, tx, y, w, h, 14, "slot");
        round_rect(r, tx + 1, y + 1, w - 2, h - 2, 13, "background");
        // The badge: a soft accent disc with the glyph in accent, one style for every tile.
        smooth_arc(r, bx, by, 9, 18, 0, 1, accent, preferences.dark ? 60 : 40);
        if (music) {
            music_glyph(r, MusicGlyph(icons[size_t(i)]), bx, by, 20, accent);
        } else {
            ui_icon(r, SettingsIcon(icons[size_t(i)]), bx, by, 18, "accent");
        }
        const auto& value = values[size_t(i)];
        const int value_size = label_width(value, 24, false) <= text_w ? 24 : 20;
        raw_label(r, value, tx + text_x, y + (value_size == 24 ? 10 : 13), value_size, "ink", text_w);
        // Long captions step down a size before they would be cut.
        const auto& caption = captions[size_t(i)];
        const int size = label_width(caption, 14) <= text_w ? 14 : 12;
        label(r, caption, tx + text_x, y + (size == 14 ? 44 : 46), size, "muted", text_w);
    }
}

std::string App::hours_minutes(uint64_t seconds) {
    const uint64_t hours = seconds / 3600, minutes = (seconds / 60) % 60;
    if (hours >= 100) {
        return std::to_string(hours) + "h";
    }
    if (hours) {
        return std::to_string(hours) + "h" + (minutes ? " " + std::to_string(minutes) + "m" : "");
    }
    return std::to_string(minutes) + "m";
}

void App::ring(SDL_Renderer* r, int x, int y, int radius, const std::string& key) {
    color(r, key);
    for (int i = 0; i < 48; i++) {
        double a = i * 6.2831853 / 48, b = (i + 1) * 6.2831853 / 48;
        s.RenderDrawLine(r, x + int(std::cos(a) * radius), y + int(std::sin(a) * radius), x + int(std::cos(b) * radius),
                         y + int(std::sin(b) * radius));
    }
}

void App::icon(SDL_Renderer* r, int kind, int x, int y, const std::string& key) {
    color(r, key);
    if (kind == 0) {
        ring(r, x, y, 11, key);
        ring(r, x - 4, y - 3, 2, key);
        ring(r, x + 4, y - 3, 2, key);
        ring(r, x, y + 5, 2, key);
    } else if (kind == 1) {
        ring(r, x, y + 2, 10, key);
        rect(r, x - 3, y - 12, 6, 15, "panel");
        color(r, key);
        s.RenderDrawLine(r, x, y - 12, x, y + 1);
    } else if (kind == 2) {
        rect(r, x - 11, y - 9, 24, 18, key, true);
        s.RenderDrawLine(r, x - 4, y - 9, x - 4, y + 9);
        s.RenderDrawLine(r, x + 4, y - 9, x + 4, y + 9);
    } else if (kind == 3) {
        rect(r, x - 10, y - 4, 5, 8, key);
        s.RenderDrawLine(r, x - 5, y - 4, x + 1, y - 9);
        s.RenderDrawLine(r, x + 1, y - 9, x + 1, y + 9);
        s.RenderDrawLine(r, x + 1, y + 9, x - 5, y + 4);
        s.RenderDrawLine(r, x + 6, y - 7, x + 10, y);
        s.RenderDrawLine(r, x + 10, y, x + 6, y + 7);
    } else if (kind == 4) {
        for (int i = 0; i < 3; i++) {
            int d = 5 + i * 5;
            s.RenderDrawLine(r, x - d, y - i * 5, x, y - 5 - i * 5);
            s.RenderDrawLine(r, x, y - 5 - i * 5, x + d, y - i * 5);
        }
        rect(r, x - 1, y + 5, 3, 3, key);
    } else {
        ring(r, x, y, 10, key);
        s.RenderDrawLine(r, x, y - 1, x, y + 6);
        rect(r, x - 1, y - 6, 2, 2, key);
    }
}

void App::gear(SDL_Renderer* r, int x, int y) {
    ring(r, x, y, 9, "accent");
    ring(r, x, y, 3, "accent");
    color(r, "accent");
    for (int i = 0; i < 8; i++) {
        double a = i * 6.2831853 / 8;
        s.RenderDrawLine(r, x + int(std::cos(a) * 9), y + int(std::sin(a) * 9), x + int(std::cos(a) * 13),
                         y + int(std::sin(a) * 13));
    }
}
