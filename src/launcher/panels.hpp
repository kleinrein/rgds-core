#pragma once
// The two panels: top() and bottom() pick what each page draws on the upper
// and lower screen; the pages themselves live in the *_screen headers.
// Members of App in main.cpp; included once, right after the class.

void App::top(SDL_Renderer* r, int y) {
    if (!world_gallery()) {
        return draw_top_panel(r, y);
    }

    // Draw Home with Games focused, including the candidate's status bar placement.
    // Restore the live settings before the lower panel draws. No navigation or save.
    auto saved_preferences = preferences;
    auto saved_theme = std::move(theme);
    const auto saved_daylight = day_light_applied;
    const auto saved_world = world_index;
    const auto saved_page = settings.page;
    const auto saved_home = home_menu, saved_systems = systems_menu;
    const auto saved_tile = home_selected;
    const auto saved_bar = home_bar_focus;
    settings.page = Page::Library;
    home_menu = true;
    systems_menu = false;
    home_selected = 1;
    home_bar_focus = -1;
    preferences.world = worlds[size_t(gallery_world(picker_focus))].id;
    select_theme();
    draw_top_panel(r, y);
    home_bar_focus = saved_bar;
    home_selected = saved_tile;
    systems_menu = saved_systems;
    home_menu = saved_home;
    settings.page = saved_page;
    world_index = saved_world;
    day_light_applied = saved_daylight;
    theme = std::move(saved_theme);
    preferences = std::move(saved_preferences);
}

void App::draw_top_panel(SDL_Renderer* r, int y) {
    // Only the non-touch panel moves. Full-screen content owns every pixel.
    defer_status = world_visible() && !o.game_menu && !o.port_menu && !launching &&
                   !(o.boot_startup && !library_ready) && settings.page != Page::BootWarning &&
                   settings.page != Page::Welcome && settings.page != Page::Photo && settings.page != Page::KidHome &&
                   !(settings.page == Page::Album && album_viewing) && world_view().bottom;
    page_top(r, y - (defer_status ? 48 : 0));
    if (defer_status) {
        defer_status = false;
        status_bar(r, y + 432);
    }
}

void App::page_top(SDL_Renderer* r, int y) {
    if (playing_world()) {
        return toy_panel(r, y, false);
    }
    if (o.port_menu) {
        return; // under the port, which covers this panel
    }
    if (settings.page == Page::BootWarning) {
        boot_top(r, y);
        return;
    }
    if (settings.page == Page::Welcome) {
        welcome_top(r, y);
        return;
    }
    if (settings.page == Page::ProfilePicker) {
        rect(r, 0, y, 640, 480, "background");
        status_bar(r, y);
        profile_picker_top(r, y);
        return;
    }
    if (o.boot_startup && !library_ready) {
        boot_scene(r, y);
        return;
    }
    if (settings.page == Page::KidHome) {
        kid_home_top(r, y);
        return;
    }
    if (chat_open) {
        chat_top(r, y);
        return;
    }
    if (music_open) {
        music_top(r, y);
        return;
    }
    if (vt.open) {
        voice_top(r, y);
        return;
    }
    if (home_editing()) {
        return home_editor_top(r, y);
    }
    if (o.game_menu && settings.page == Page::KidMenu) {
        kid_menu_top(r, y);
        return;
    }
    if (o.game_menu) {
        rect(r, 0, y, 640, 480, "background");
        media.draw(r, o.data / "session/menu-background.bmp", {0, y + 48, 640, 432}, false, 70);
        status_bar(r, y);
        if (world_visible() && settings.page == Page::QuickMenu && menu_status["state"] != "busy") {
            world_quick_panel(r, y, false);
            return;
        }
        if (settings.page != Page::LeaveGame) {
            if (settings.page == Page::Keyboard && edit_field == 6) {
                cheat_search_top(r, y);
                return;
            }
            settings_top(r, y);
            if (settings.page != Page::ShaderPicker && settings.page != Page::SaveGallery &&
                settings.page != Page::Cheats && !model.games.empty()) {
                if (world_visible() && world_screen().layout != ScreenLayout::Native) {
                    const int top = y + top_card_y + top_card_h - 100;
                    const bool right = world_screen().layout == ScreenLayout::Ticket;
                    world_case(r, {40, top, 560, 76}, false, right);
                    game_icon(r, model.games[0], right ? 536 : 56, top + 14, 48);
                    raw_wrapped(r, game_title(0), right ? 60 : 120, top + 10, 22, 458, 2);
                    return;
                }
                // Inside the card, 24 px up from its lower edge
                round_rect(r, 40, y + top_card_y + top_card_h - 24 - 76, 560, 76, 14, "panel");
                raw_wrapped(r, game_title(0), 60, y + top_card_y + top_card_h - 24 - 60, 24, 520, 2);
            }
            return;
        }
        round_rect(r, 24, y + 366, 596, 94, card_radius, "panel");
        raw_label(r, model.games.empty() ? locale.text("Game menu") : game_title(0), 40, y + 377, 24, "ink", 560);
        std::string message = menu_status["message"];
        if (message.empty()) {
            message = std::string(core_names[active_engine()]) + "  ·  " +
                      (menu_status["live"] == "1" ? "Live background" : "Paused");
        }
        wrapped(r, message, 40, y + 416, 16, 560, 2);
        return;
    }
    rect(r, 0, y, 640, 480, "background");
    pattern(r, y + 48, 432);
    status_bar(r, y);
    if (probe) {
        label(r, "Top display", 30, y + 96, 36, "ink");
        label(r, top_name, 30, y + 145, 20, "accent");
        for (int i = 0; i < 7; i++) {
            rect(r, 44 + i * 78, y + 210, 60, 56, i % 2 ? "accent" : "ink");
        }
        label(r, "Check panel order and controller input", 30, y + 340, 20, "muted");
        label(r, "B / Escape returns to stock", 30, y + 410, 20, "ink");
        return;
    }
    if (picker_open && !picker_note.empty()) {
        start_note_top(r, y);
        return;
    }
    if (settings.page == Page::Keyboard && edit_field == 4) {
        search_keyboard_top(r, y);
        return;
    }
    if (settings.page == Page::Keyboard && edit_field == 6) {
        cheat_search_top(r, y);
        return;
    }
    if (settings.page == Page::Store) {
        store_top(r, y);
        return;
    }
    if (settings.page != Page::Library) {
        settings_top(r, y);
        return;
    }
    if (lite_home() || (home_menu && preferences.home_layout == 1)) {
        home_column_top(r, y);
        return;
    }
    if (systems_menu) {
        // As Home's collections: the system and its three numbers, centred in the card.
        SDL_Rect picture{264, y + 100, 112, 112};
        if (wall_styled()) { // the carousel's own card and tile
            int corner = 0;
            detail_surface(r, {24, y + 80, 592, 326}, false, world().library_view);
            picture = wall_face(r, {254, y + 92, 132, 132}, true, false, corner);
        } else {
            round_rect(r, 22, y + 82, 596, 320, card_radius + 2, "line");
            round_rect(r, 24, y + 84, 592, 316, card_radius, "panel");
        }
        if (world_visible() && !wall_styled()) {
            world_case(r, {20, y + 78, 600, 332}, false, false);
            if (world().glass) {
                world_orb(r, 255, y + 88, 130, true);
            } else {
                world_case(r, {249, y + 89, 142, 130}, true, true);
            }
        }
        system_icon(r, systems_selected, picture.x, picture.y, picture.w);
        centered(r, system_info(listed_systems[systems_selected]).name, y + 228, 2, "ink");
        if (listed_systems[systems_selected] == "homebrew") {
            centered_wrapped(r, "Free DS, GBA and NES games, picked for RG DS.", y + 290, 18, 500, 2, "muted");
            return;
        }
        const SystemStats& stats = system_stats_for(systems_selected);
        const bool played = stats.played_ready;
        stat_tiles(r, y + 300,
                   {std::to_string(stats.games), played ? std::to_string(stats.sessions) : "…",
                    played ? hours_minutes(stats.seconds) : "…"},
                   {"Games", "Times played", "Time played"},
                   {int(SettingsIcon::Cartridge), int(SettingsIcon::Play), int(SettingsIcon::Clock)});
        return;
    }
    if (home_menu) {
        round_rect(r, 22, y + 82, 596, 320, card_radius + 2, "line");
        round_rect(r, 24, y + 84, 592, 316, card_radius, "panel");
        if (home_selected == 0) {
            category_icon(r, 0, 282, y + 162, 76);
            centered(r, category_title(0), y + 261, 2, "ink");
            return;
        }
        if (home_selected >= home_pin_base || home_selected == last_played_tile) {
            home_pin_top(r, y);
            return;
        }
        if (pictochat_at(home_selected)) {
            pictochat_top(r, y);
            return;
        }
        if (music_at(home_selected)) {
            music_home_top(r, y);
            return;
        }
        if (media_at(home_selected)) {
            media_home_top(r, y);
            return;
        }
        if (store_at(home_selected)) {
            store_home_top(r, y);
            return;
        }
        if (album_at(home_selected)) {
            category_icon(r, home_selected, 272, y + 132, 96);
            centered(r, category_title(home_selected), y + 261, 2, "ink");
            centered_wrapped(r, "Your screenshots and photos, by game and date", y + 312, 18, 500, 2, "muted");
            return;
        }
        // The collection and its three numbers, centred in the card.
        category_icon(r, home_selected, 288, y + 148, 64);
        centered(r, category_title(home_selected), y + 228, 2, "ink");
        const auto& stats = summary.groups[home_selected > 1 ? home_selected - 1 : 0];
        stat_tiles(r, y + 300,
                   {summary_ready ? std::to_string(stats.games) : "…",
                    summary_ready ? std::to_string(stats.sessions) : "…",
                    summary_ready ? hours_minutes(stats.seconds) : "…"},
                   {"Games", "Times played", "Time played"},
                   {int(SettingsIcon::Cartridge), int(SettingsIcon::Play), int(SettingsIcon::Clock)});
        if (banner_shown()) {
            update_banner(r, y + 408);
        } else if (!library_ready) {
            centered(r, "Preparing your cartridges…", y + 423, 1, "muted");
        } else if (return_writes_slow()) {
            centered(r, "Restoring settings…", y + 423, 1, "muted");
        }
        return;
    }
    if (model.games.empty()) {
        label(r,
              library_ready && !collection_loading ? (discovery_active()      ? "No matching games"
                                                      : preferences.view == 1 ? "No favourites yet"
                                                      : preferences.view == 2 ? "Nothing played yet"
                                                                              : "No games")
                                                   : "Preparing the library…",
              30, y + 160, 28, "ink");
        return;
    }
    auto item = item_folder(model.selected);
    auto& info = library_cache.metadata(model.games[model.selected]).info;
    auto seconds = library_cache.stats(model.games[model.selected]).seconds;
    stage_favourite = game_loved(model.selected);
    stage_dual = game_dual(model.selected);
    stage_manual = game_manual(model.selected);
    stage_aged = cover_age_note(library_cache.stats(model.games[model.selected]).last_played);
    stage_crowned = game_most_played(model.selected);
    if (world_visible()) {
        world_game(r, y, item / "box.bmp", info["developer"]);
        return;
    }
    if (!cover_stage(r, y, item / "box.bmp")) {
        icon_stage(r, y, info["developer"]);
    }
    cover_line(r, y, seconds);
}

void App::bottom(SDL_Renderer* r, int y) {
    if (playing_world()) {
        return toy_panel(r, y, true);
    }
    if (chat_open) {
        chat_bottom(r, y);
        return;
    }
    if (music_open) {
        music_bottom(r, y);
        return;
    }
    if (vt.open) {
        voice_bottom(r, y);
        return;
    }
    if (home_editing() && !he.preview) {
        return home_editor_bottom(r, y);
    }
    if (o.port_menu && port_idle) {
        port_companion(r, y);
        return;
    }
    if (o.port_menu && port_manager() && settings.page == Page::QuickMenu) {
        port_manager_menu(r, y);
        return;
    }
    if (settings.page == Page::KidMenu) {
        kid_menu_bottom(r, y);
        return;
    }
    if (settings.page == Page::BootWarning) {
        boot_bottom(r, y);
        return;
    }
    if (settings.page == Page::Welcome) {
        welcome_bottom(r, y);
        return;
    }
    if (settings.page == Page::ProfilePicker) {
        rect(r, 0, y, 640, 480, "background");
        profile_picker_bottom(r, y);
        return;
    }
    if (o.boot_startup && !library_ready) {
        boot_scene(r, y);
        return;
    }
    if (settings.page == Page::KidHome) {
        kid_home_bottom(r, y);
        return;
    }
    rect(r, 0, y, 640, 480, "background");
    if (!probe && !sheet_underlay && (filter_sheet_active() || filter_sheet_closing())) {
        // The Filter sheet rises over the library and slides back down; the library shows dimmed beneath it meanwhile.
        const Uint32 now = s.GetTicks();
        const double shown = filter_sheet_shown(now);
        if (shown < 1) {
            sheet_underlay = true;
            bottom(r, y);
            sheet_underlay = false;
            motion_hits.clear(); // the sheet owns the touches
            s.SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
            s.SetRenderDrawColor(r, 0, 0, 0, Uint8(std::lround(92 * shown)));
            SDL_Rect shade{0, y, 640, 480};
            s.RenderFillRect(r, &shade);
            s.SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);
            sheet_frames++;
        }
        const int lift = int(std::lround(480 * (1 - shown)));
        SDL_Rect clip{0, y, 640, 480};
        s.RenderSetClipRect(r, &clip);
        filter_sheet_render(r, y + lift);
        s.RenderSetClipRect(r, nullptr);
        if (picker_open || picker_closing()) {
            render_picker(r, y);
        }
        return;
    }
    if (!probe && settings.page == Page::Store) {
        store_bottom(r, y);
        if (picker_open || picker_closing()) {
            render_picker(r, y);
        }
        return;
    }
    if (!probe && settings.page != Page::Library) {
        settings_bottom(r, y);
        if (!lite_settings() && !(o.game_menu && menu_status["state"] == "busy")) {
            settings_footer(r, y);
        }
        if (picker_open || picker_closing()) {
            render_picker(r, y);
        }
        return;
    }
    pattern(r, y, 480, true);

    if (probe) {
        label(r, "Bottom display", 28, y + 29, 24, "ink", 440);
        label(r, bottom_name, 28, y + 85, 16, "muted", 480);
        for (int row = 0; row < 4; row++) {
            for (int col = 0; col < 8; col++) {
                rect(r, 32 + col * 72, y + 146 + row * 46, 66, 40, (col + row) % 2 ? "slot" : "panel");
            }
        }
        if (touch_x >= 0) {
            color(r, "accent");
            s.RenderDrawLine(r, touch_x - 20, y + touch_y, touch_x + 20, y + touch_y);
            s.RenderDrawLine(r, touch_x, y + touch_y - 20, touch_x, y + touch_y + 20);
        }
        label(r, last_input, 30, y + 355, 20, "ink");
        label(r, "Home / F1 switches probe", 30, y + 410, 16, "muted");
        return;
    }
    if (lite_home() || (home_menu && preferences.home_layout == 1)) {
        home_column_bottom(r, y);
        if (!he.preview && (picker_open || picker_closing())) {
            render_picker(r, y);
        }
        return;
    }
    auto header = library_header_layout();
    auto card = header.card;
    if (world_visible()) {
        world_case(r, {card.x, y + card.y, card.w, card.h}, false, false);
    } else {
        round_rect(r, card.x, y + card.y + 3, card.w, card.h, 14, "slot");
        round_rect(r, card.x, y + card.y, card.w, card.h, 14, "line");
        round_rect(r, card.x + 1, y + card.y + 1, card.w - 2, card.h - 2, 13, "panel");
        triangle(r, 320, y + 128, 17, 19, "line");
        triangle(r, 320, y + 126, 15, 19, "panel");
    }
    if (home_menu) {
        centered(r, category_title(home_selected), y + 56, 3, "ink");
    } else if (systems_menu) {
        auto back = header.back;
        back_button(r, back.x, y + back.y, library_control_active(LibraryPress::Back, back));
        centered(r, system_info(listed_systems[systems_selected]).name, y + 56, 3, "ink");
        if (header.zoom.w) {
            zoom_button(r, y, header.zoom); // grid or carousel (systems_grid.hpp)
        }
    } else {
        // With Show all systems, All shows one system's games: name it.
        const std::array<std::string, 3> views = {all_view_name(), "Favourites", "Recents"};
        auto back = header.back;
        bool back_pressed = library_control_active(LibraryPress::Back, back);
        back_button(r, back.x, y + back.y, back_pressed);
        // One quiet row: the collection (or the active search), the
        // count and a search glyph. The row is the touch target for search.
        auto search = header.search;
        bool pressed = library_control_active(LibraryPress::Search, search);
        if (pressed) {
            round_rect(r, search.x - 6, y + search.y + 4, search.w + 12, search.h - 8, 10, "focus");
        }
        const int row_cy = y + back.y + back.h / 2;
        const std::string collection =
            discovery_active() ? discovery_description() : locale.text(views[preferences.view]);
        const std::string count = collection_loading
                                      ? locale.text("Searching…")
                                      : locale.text(std::to_string(listed_games()) +
                                                    (discovery_active() ? (listed_games() == 1 ? " match" : " matches")
                                                                        : (listed_games() == 1 ? " game" : " games")));
        const int right_edge = discovery_active() ? header.clear.x - 6 : search.x + search.w - 40,
                  count_width = label_width(count, 14, false);
        raw_label(r, count, right_edge - count_width, centred_label_y(count, 14, row_cy), 14, "muted", count_width + 4);
        raw_label(r, collection, header.category_x, centred_label_y(collection, 16, row_cy), 16,
                  discovery_active() ? "accent" : "ink",
                  std::max(40, right_edge - count_width - 12 - header.category_x));
        if (discovery_active()) {
            auto clear = header.clear;
            bool active = library_control_active(LibraryPress::Clear, clear);
            round_rect(r, clear.x + 4, y + clear.y + 6, clear.w - 8, clear.h - 12, 10, active ? "accent" : "slot");
            int cx = clear.x + clear.w / 2, cy = y + clear.y + clear.h / 2;
            color(r, active ? "on_accent" : "accent");
            for (int w = 0; w < 2; w++) {
                s.RenderDrawLine(r, cx - 4, cy - 4 + w, cx + 4, cy + 4 + w);
                s.RenderDrawLine(r, cx + 4, cy - 4 + w, cx - 4, cy + 4 + w);
            }
        } else {
            search_icon(r, search.x + search.w - 18, row_cy, 18, "accent");
        }
        rect(r, card.x + 20, y + 73, card.w - 40, 1, "slot");
        auto title = header.view;
        bool title_pressed = library_control_active(LibraryPress::View, title);
        if (title_pressed) {
            round_rect(r, title.x - 8, y + title.y - 5, title.w + 16, title.h + 10, 8, "focus");
        }
        if (!model.games.empty()) {
            if (world_visible()) {
                const auto name = locale.text(zoom.target > 0        ? "Grid"
                                              : browse_layout() == 2 ? "List"
                                              : browse_layout() == 1 ? "Covers"
                                                                     : "Cartridges");
                raw_label(r,
                          name + "   ·   " + std::to_string(model.selected + 1) + " / " +
                              std::to_string(model.games.size()),
                          header.title.x, y + header.title.y, 20, "ink", header.title.w);
            } else {
                raw_label(r, game_title(model.selected), header.title.x, y + header.title.y, 20, "ink", header.title.w);
            }
        }
        if (header.zoom.w) {
            zoom_button(r, y, header.zoom);
        }
    }

    if (!home_menu && model.games.empty() && library_ready && !collection_loading && discovery_active()) {
        search_icon(r, 320, y + 200, 36, "muted");
        centered(r, "No matching games", y + 243, 2, "ink");
        centered(r, "Try another title or clear your filters", y + 282, 1, "muted");
        raised_pill(r, 80, y + 326, 232, 48, 12, theme.at("accent"));
        label(r, "Edit search", 124, y + 338, 20, "on_accent", 200);
        raised_pill(r, 328, y + 326, 232, 48, 12, theme.at("panel"));
        label(r, "Clear filters", 368, y + 338, 20, "accent", 200);
    }
    if (favourites_empty()) {
        const bool recents = preferences.view == 2;
        if (recents) {
            category_icon(r, 3, 292, y + 168, 56);
        } else {
            favourite_badge(r, 320, y + 196, 56);
        }
        centered(r, recents ? "Nothing played yet" : "No favourites yet", y + 243, 2, "ink");
        centered(r, recents ? "Games you play appear here" : "Favourite a game and it waits for you here", y + 282, 1,
                 "muted");
        const std::string go = preferences.show_systems && !games_all_view() ? "Browse systems" : "Browse games";
        raised_pill(r, 160, y + 326, 320, 48, 12, theme.at("accent"));
        label(r, go, 320 - label_width(go, 20) / 2, y + 338, 20, "on_accent", 296);
    }
    // Zoomed out by a pinch across both screens: the wall of games takes the stage (library_zoom_screen.hpp).
    if (zoom_render(r, y)) {
        if (picker_open || picker_closing()) {
            render_picker(r, y);
        }
        return;
    }
    if (systems_grid_render(r, y)) {
        if (picker_open || picker_closing()) {
            render_picker(r, y);
        }
        return;
    }
    size_t count = navigation_count(), selection = navigation_selected();
    home_loop();
    const auto home_ids_now = home_menu ? home_list() : std::vector<size_t>{};
    if (count && !home_menu && browse_layout() == 2) {
        SDL_Rect clip{24, y + LibraryViewport::top, 568, LibraryViewport::height};
        s.RenderSetClipRect(r, &clip);
        for (int index = browser_list.first(); index < browser_list.last(count); index++) {
            int row =
                y + LibraryViewport::top + index * LibraryViewport::stride - browser_list.scroll - browser_shift();
            bool selected = size_t(index) == model.selected;
            SDL_Rect bounds{24, row - y, 568, 48};
            bool pressed = library_press_row == index && library_control_active(LibraryPress::Row, bounds);
            int dx = 24;
            move_element(uint32_t(index), dx, row, 568, 48, selected, LibraryViewport::top,
                         LibraryViewport::top + LibraryViewport::height, 24, 592);
            dx -= 24;
            int inset = pressed ? 1 : 0;
            if (world_visible()) {
                detail_surface(r, {24 + dx + inset, row + inset, 568 - 2 * inset, 48 - 2 * inset}, pressed || selected,
                               world().library_view);
            } else {
                round_rect(r, 24 + dx + inset, row + inset, 568 - 2 * inset, 48 - 2 * inset, 7,
                           selected  ? "focus"
                           : pressed ? "line"
                                     : "panel");
                if (selected || pressed) {
                    rect(r, 24 + dx, row + 8, 4, 32, "accent");
                }
            }
            game_icon(r, size_t(index), 38 + dx, row + 6, 36);
            raw_label(r, game_title(size_t(index)), 88 + dx, row + 10, 20, "ink",
                      game_loved(size_t(index)) ? 456 : 488);
            if (game_loved(size_t(index))) {
                favourite_badge(r, 568 + dx, row + 24, 20);
            }
        }
        s.RenderSetClipRect(r, nullptr);
        if (browser_list.maximum(count) > 0) {
            bool pressed = library_control_active(LibraryPress::Vertical,
                                                  {596, LibraryViewport::top, 32, LibraryViewport::height});
            draw_scrollbar(r, 594, y + LibraryViewport::top, LibraryViewport::height, browser_list.thumb(count),
                           browser_list.thumb_top(count) - LibraryViewport::top, browser_rail || pressed, browser_hover,
                           36);
        }
    } else if (count && !home_menu && browse_layout() == 1) {
        SDL_Rect clip{0, y + LibraryViewport::top, 640, LibraryViewport::height};
        s.RenderSetClipRect(r, &clip);
        std::vector<int> visible;
        int first = int(std::floor(carousel.position)) - 3;
        for (int index = std::max(0, first); index < std::min(int(count), first + 7); index++) {
            visible.push_back(index);
        }
        // Draw distant covers first so the focused box owns every overlapping pixel.
        std::stable_sort(visible.begin(), visible.end(), [&](int a, int b) {
            return std::abs(a - carousel.position) > std::abs(b - carousel.position);
        });
        for (int index : visible) {
            double distance = index - carousel.position, depth = std::min(2.0, std::abs(distance));
            int size = int(std::lround(224 - depth * 34)),
                x = int(std::lround(320 + distance * carousel.item_spacing)) - size / 2,
                row = y + 151 + int(depth * 18);
            bool selected = index == int(selection);
            move_element(uint32_t(index), x, row, size, size, selected, LibraryViewport::top,
                         LibraryViewport::top + LibraryViewport::height);
            if (world_visible() && world().library_view != World::MenuView::Grid) {
                detail_surface(r, {x - 5, row - 5, size + 10, size + 10}, selected, world().library_view);
            }
            if (auto path = item_folder(size_t(index)) / "box.bmp";
                !cover_art(r, path, {x, row, size, size}, selected)) {
                game_icon(r, size_t(index), x + (size - 64) / 2, row + 20, 64);
                if (!media.pending(path)) {
                    label(r, "No cover yet", x + 10, row + size - 43, 16, "muted", size - 20);
                }
            }
            if (game_loved(size_t(index))) {
                favourite_badge(r, x + size - 14, row + 14, selected ? 28 : 22);
            }
        }
        // A stable action badge sits below the artwork, clear of its frame.
        // Midway between the cover and the rail.
        int play_width = std::max(92, label_width("Play", 16) + 48), play_x = 320 - play_width / 2;
        raised_pill(r, play_x, y + 386, play_width, 28, 14, theme.at("accent"));
        ring(r, play_x + 16, y + 400, 8, "on_accent");
        raw_label(r, "A", play_x + 16 - label_width("A", 12) / 2, centred_label_y("A", 12, y + 400), 12, "on_accent",
                  18);
        label(r, "Play", play_x + 32, centred_label_y(locale.text("Play"), 16, y + 400), 16, "on_accent",
              play_width - 38);
        s.RenderSetClipRect(r, nullptr);
    } else if (count) {
        SDL_Rect clip{0, y + LibraryViewport::top, 640, LibraryViewport::height};
        s.RenderSetClipRect(r, &clip);
        int first = int(std::floor(carousel.position)) - 3;
        for (int tile_pass = 0; tile_pass < 2; tile_pass++) {
            for (int offset = 0; offset < 7; offset++) {
                const int tile_size = 128, icon_size = 72;
                const int place = first + offset;
                const int index = carousel.loop ? int(carousel.item(place)) : place;
                if ((index == int(selection)) != (tile_pass == 1)) {
                    continue;
                }
                double distance = place - carousel.position;
                int x = int(std::round(320 + distance * carousel.item_spacing)) - tile_size / 2;
                bool selected = index == int(selection);
                bool pressed = selected && pointer_down && carousel.dragging && !carousel.moved && !carousel.range &&
                               carousel.tapped(down_x, count) == selection;
                int lift = pressed ? -3
                           : selected && preferences.animations
                               ? int(std::max(0.0, 1.0 - (s.GetTicks() - selected_at) / 190.0) * 4)
                               : 0,
                    row = y + 196 - lift;
                if (index < 0 || index >= int(count)) {
                    if (world_visible()) {
                        continue;
                    }
                    round_rect(r, x, row, tile_size, tile_size, card_radius, "line");
                    round_rect(r, x + 2, row + 2, tile_size - 4, tile_size - 4, card_radius - 2, "background");
                    continue;
                }
                move_element(uint32_t(index), x, row, tile_size, tile_size, selected, LibraryViewport::top,
                             LibraryViewport::top + LibraryViewport::height);
                if (world_visible()) {
                    if (!home_menu && world().library_view != World::MenuView::Grid) {
                        library_tile(r, index, x + 64, row - 196, distance, selected);
                        continue;
                    }
                    const bool ocean = world().current;
                    const double depth = std::min(1.0, std::abs(distance));
                    const double pop = selected ? world_pop() : 0;
                    const int cx = x + 64;
                    const int bob = preferences.animations ? int(5 * std::sin(world_frame * .002 + index * 2.0)) : 0;
                    const int cy = row + 64 + (ocean ? int(54 * depth) + bob : int(36 * depth)) - int(14 * pop);
                    int glyph = 72;
                    if (ocean) {
                        const int diameter = 156 - int(62 * depth) + int(10 * pop);
                        glyph = diameter * 3 / 5;
                        world_orb(r, cx - diameter / 2, cy - diameter / 2, diameter, selected);
                        if (selected) {
                            for (int j = 0; j < 3; ++j) {
                                int d = 10 + 5 * j;
                                int bx = cx + diameter / 2 + 7 + j * 7, by = cy - 18 - j * 24 + bob;
                                alpha_round(r, bx, by, d, d, d / 2, {231, 255, 255}, 174);
                                alpha_round(r, bx + 2, by + 2, d - 4, d - 4, d / 2 - 2, {0, 144, 230}, 160);
                            }
                        }
                    } else {
                        const int h = selected ? 170 : 148;
                        world_case(r, {cx - 62, cy - h / 2, 124, h}, selected, true);
                        glyph = selected ? 72 : 58;
                        for (int stripe = 0; stripe < 3; ++stripe) {
                            rect(r, cx - 48, cy - h / 2 + 19 + stripe * 5, 96, 4,
                                 stripe == 0   ? "accent"
                                 : stripe == 1 ? "line"
                                               : "slot");
                        }
                        const auto number = std::to_string(index + 1);
                        raw_label(r, number, cx - 40, cy + h / 2 - 49, 15, "muted", 80);
                    }
                    if (home_menu) {
                        category_icon(r, home_ids_now[size_t(index)], cx - glyph / 2, cy - glyph / 2, glyph);
                    } else if (systems_menu) {
                        system_icon(r, size_t(index), cx - glyph / 2, cy - glyph / 2, glyph);
                    } else {
                        game_icon(r, size_t(index), cx - glyph / 2, cy - glyph / 2, glyph);
                        if (game_loved(size_t(index))) {
                            favourite_badge(r, cx + 44, cy - 45, 24);
                        }
                    }
                    if (selected) {
                        const bool open = home_menu || systems_menu || is_tool_entry(model.games[size_t(index)].path);
                        const auto action = locale.text(open ? "OPEN" : "PLAY");
                        const int w = std::min(126, label_width(action, 18, false));
                        if (ocean) {
                            world_gel(r, {cx - w / 2 - 20, y + 356, w + 40, 38}, true);
                        } else {
                            round_rect(r, cx - w / 2 - 20, y + 356, w + 40, 38, world().radius, "accent");
                        }
                        raw_label_colour(r, action, cx - w / 2, centred_label_y(action, 18, y + 375), 18,
                                         ocean ? world_gel_ink(true) : theme.at("on_accent"), w);
                    }
                    continue;
                } else {
                    if (selected) {
                        start_frame(r, x, row, tile_size,
                                    home_menu ? (home_ids_now[size_t(index)] == last_played_tile ||
                                                         home_game(home_ids_now[size_t(index)])
                                                     ? "PLAY"
                                                     : "OPEN")
                                    : systems_menu || is_tool_entry(model.games[size_t(index)].path) ? "OPEN"
                                                                                                     : "PLAY");
                    }
                    round_rect(r, x, row + 4, tile_size, tile_size, card_radius, "line");
                    round_rect(r, x, row, tile_size, tile_size, card_radius, "line");
                    round_rect(r, x + 2, row + 2, tile_size - 4, tile_size - 4, card_radius - 2, "panel");
                    rect(r, x + 14, row + 7, tile_size - 28, 1, "background"); // the sheen and lip clear the corners
                    rect(r, x + 14, row + tile_size - 6, tile_size - 28, 1, "slot");
                }
                if (home_menu) {
                    category_icon(r, home_ids_now[size_t(index)], x + (tile_size - icon_size) / 2,
                                  row + (tile_size - icon_size) / 2, icon_size);
                } else if (systems_menu) {
                    system_icon(r, size_t(index), x + (tile_size - icon_size) / 2, row + (tile_size - icon_size) / 2,
                                icon_size);
                } else {
                    game_icon(r, size_t(index), x + (tile_size - icon_size) / 2, row + (tile_size - icon_size) / 2,
                              icon_size);
                    if (game_loved(size_t(index))) {
                        favourite_badge(r, x + tile_size - 14, row + 14, 22);
                    }
                }
            }
        }
        s.RenderSetClipRect(r, nullptr);
    }
    // The list uses this space for rows; paging controls belong to the
    // layouts that actually page horizontally.
    if (home_menu || browse_layout() != 2) {
        // One edge-to-edge rail for Home, cartridges and covers, after the
        // DSi menu: glass end buttons, a pip per item in a recessed groove,
        // a glass window over the visible range and a glossy thumb that
        // lifts while held, with the position floating above it.
        // Shared hit bounds.
        const auto now_ticks = s.GetTicks();
        draw_rail(r, y, count, carousel.place(),
                  {rail_press[0].value(now_ticks, preferences.animations),
                   rail_press[1].value(now_ticks, preferences.animations),
                   rail_press[2].value(now_ticks, preferences.animations)},
                  !home_menu && !systems_menu);
    }

    if (!he.preview && (picker_open || picker_closing())) {
        render_picker(r, y);
    }
}
