#pragma once
// The settings picker and detail rail: opening a choice list for a settings
// row, its keys, touch and scrolling, and drawing it on the bottom panel.
// Members of App in main.cpp; included once, right after the class.

void App::show_picker(std::string title, std::vector<std::string> options, int selected,
                      std::function<void(int)> apply) {
    picker_title = std::move(title);
    picker_options = std::move(options);
    picker_games.clear();
    picker_notes.clear();
    picker_note.clear();
    picker_selected = picker_focus = std::clamp(selected, 0, std::max(0, int(picker_options.size()) - 1));
    picker_apply = std::move(apply);
    picker_detail = picker_storage = false;
    picker_open = true;
    picker_scroll = 0;
    picker_motion.stop();
    picker_rail = picker_swipe = scroll_hover = false;
    reveal_picker_focus();
    picker_at = s.GetTicks();
    hold.clear();
    dirty = true;
}

void App::open_gallery_picker() {
    gallery_tabs = {{"All", {}}};
    std::map<std::string, std::vector<int>> categories;
    std::vector<std::string> names;
    for (int i = 0; i < int(worlds.size()); ++i) {
        const auto& pack = worlds[size_t(i)];
        names.push_back(pack.name);
        gallery_tabs.front().items.push_back(i);
        if (!pack.category.empty() && pack.category != "All") {
            categories[pack.category].push_back(i);
        }
    }
    for (auto& [name, items] : categories) {
        if (items.size() != worlds.size()) {
            gallery_tabs.push_back({name, std::move(items)});
        }
    }
    gallery_tab = 0;
    gallery_shuffle.clear();
    show_picker("CORE Worlds", std::move(names), int(world_index), [this](int slot) {
        preferences.world = worlds.at(size_t(gallery_world(slot))).id;
        remember_appearance();
    });
}

void App::gallery_switch(int tab) {
    const int count = int(gallery_tabs.size());
    tab = (tab + count) % count;
    if (tab == gallery_tab) {
        return;
    }
    auto& old = gallery_tabs[gallery_tab];
    old.scroll = picker_scroll;
    old.focus = picker_focus;
    gallery_tab = tab;
    const auto& next = gallery_tabs[tab];
    picker_options.clear();
    for (int index : next.items) {
        picker_options.push_back(worlds[size_t(index)].name);
    }
    picker_motion.stop();
    gallery_shuffle.clear();
    picker_scroll = next.scroll;
    picker_focus = next.focus;
    dirty = true;
}

bool App::open_setting_picker() {
    if ((settings.page == Page::GameOptions && settings.focus >= game_options_base() - 3) ||
        (settings.page == Page::EmulatorOptions && settings.focus >= list_count() - 2)) {
        return false;
    }
    int row = settings.focus;
    if (settings.page == Page::System && row == 0) {
        std::vector<std::string> names;
        int selected = 0;
        for (auto& item : locale.languages()) {
            if (item.first == preferences.language) {
                selected = int(names.size());
            }
            names.push_back(item.second);
        }
        show_picker("Language", names, selected, [this](int n) {
            preferences.language = locale.languages().at(n).first;
            locale.load(asset_path("locales"), preferences.language);
            rounded.prefer(preferences.language);
            remember_appearance();
        });
        return true;
    }
    if (settings.page == Page::System && row == 2) {
        show_picker("Daylight saving", {dst_names[0], dst_names[1], dst_names[2]}, system_preferences.dst,
                    [this](int n) { save_dst(n); });
        return true;
    }
    if (settings.page == Page::System && row == 3) {
        show_picker("Date format",
                    {date_format_names[0], date_format_names[1], date_format_names[2], date_format_names[3],
                     date_format_names[4]},
                    system_preferences.date_format, [this](int n) { save_date_format(n); });
        return true;
    }
    if (settings.page == Page::System && row == 4) {
        show_picker("Time format", {time_format_names[0], time_format_names[1]}, system_preferences.time_format,
                    [this](int n) { save_time_format(n); });
        return true;
    }
    if (settings.page == Page::EmulatorOptions && !emulator_option_enabled(row)) {
        return false;
    }
    if (settings.page == Page::LibraryOptions && library_row(row) == 5) {
        choose_browser_layout();
    } else if (settings.page == Page::GameOptions && row == 4 && experimental_game()) {
        show_experimental_resolution_picker();
    } else if (settings.page == Page::Scraper && row == 0) {
        if (worker > 0 && worker_action == "scrape") {
            notify("Stop scraping before changing source");
            return true;
        }
        show_picker("Artwork source", {"Automatic", "GameTDB", "Libretro", "ScreenScraper"},
                    preferences.artwork_provider, [this](int n) {
                        stop_worker();
                        preferences.artwork_provider = n;
                        remember_appearance();
                        // ScreenScraper needs your own account: ask for it straight away the first time.
                        if (n == 3 && screenscraper_user.empty()) {
                            begin_edit(0);
                        } else {
                            start_worker("status");
                        }
                    });
    } else if (settings.page == Page::Scraper && row == 4) {
        show_picker("Extra pictures", {"Off", "Screenshots", "Title screens", "Screenshots and title screens"},
                    preferences.extra_pictures, [this](int n) {
                        preferences.extra_pictures = n;
                        remember_appearance();
                    });
    } else if (settings.page == Page::Power && power_rows[size_t(row)] == 7) {
        if (!hardware.brightness) {
            return false;
        }
        show_picker("Dim when idle", {dim_name(0), dim_name(1), dim_name(2), dim_name(3), dim_name(4)},
                    system_preferences.dim, [this](int n) { change_system(7, n - system_preferences.dim); });
    } else if (settings.page == Page::Power && power_rows[size_t(row)] == 8) {
        if (!hardware.sleep) {
            return false;
        }
        show_picker(
            "Sleep timer in games",
            {game_sleep_name(0), game_sleep_name(1), game_sleep_name(2), game_sleep_name(3), game_sleep_name(4)},
            system_preferences.game_sleep, [this](int n) { change_system(8, n - system_preferences.game_sleep); });
    } else if ((settings.page == Page::Power && power_rows[size_t(row)] == 0) ||
               (settings.page == Page::EmulatorOptions && row == 2)) {
        if (!hardware.power) {
            return false;
        }
        show_power_picker();
    } else if (settings.page == Page::Power && power_rows[size_t(row)] == 1) {
        if (!hardware.sleep) {
            return false;
        }
        show_picker("Menu idle sleep", {idle_name(0), idle_name(1), idle_name(2), idle_name(3), idle_name(4)},
                    system_preferences.idle, [this](int n) { change_system(1, n - system_preferences.idle); });
    } else if (settings.page == Page::Controls && !control_capture && row == 0) {
        // Without a game there is nothing to attach a profile to: the list holds only All games so A still answers.
        std::vector<std::string> profiles = {"All games"};
        if (!model.games.empty()) {
            profiles.push_back("This game");
        }
        show_picker("Profile", profiles, controls_per_game, [this](int n) {
            controls_per_game = n;
            load_controls_editor();
            controls_notice.clear();
        });
    } else if (settings.page == Page::Controls && !control_capture && row >= 1 && row <= 3) {
        if (row == 1) {
            int selected = edited_controls.preset == "ab-swap" ? 1 : edited_controls.preset == "left-handed" ? 2 : 0;
            show_picker("Button layout", {"Default", "A / B swapped", "Left-handed"}, selected, [this](int n) {
                auto previous = edited_controls;
                bool inherit = controls_inherit;
                const char* values[] = {"default", "ab-swap", "left-handed"};
                edited_controls.apply({{"preset", values[n]}});
                controls_inherit = false;
                if (!save_controls_editor()) {
                    edited_controls = previous;
                    controls_inherit = inherit;
                }
            });
        } else if (row == 2) {
            int selected = edited_controls.shortcut == "anbernic"        ? 1
                           : edited_controls.shortcut == "startthenmenu" ? 2
                                                                         : 0;
            show_picker("Home shortcut", {"Start + Anbernic", "Anbernic", "Start, then Anbernic"}, selected,
                        [this](int n) {
                            auto previous = edited_controls;
                            bool inherit = controls_inherit;
                            const char* values[] = {"start+menu", "anbernic", "startthenmenu"};
                            edited_controls.shortcut = values[n];
                            controls_inherit = false;
                            if (!save_controls_editor()) {
                                edited_controls = previous;
                                controls_inherit = inherit;
                            }
                        });
        } else {
            show_picker("Shortcut action", {"Open menu", "Return home"}, edited_controls.shortcut_action == "home",
                        [this](int n) {
                            auto previous = edited_controls;
                            bool inherit = controls_inherit;
                            edited_controls.shortcut_action = n ? "home" : "menu";
                            controls_inherit = false;
                            if (!save_controls_editor()) {
                                edited_controls = previous;
                                controls_inherit = inherit;
                            }
                        });
        }
    } else if (settings.page == Page::EmulatorOptions && row == 5 && psp_frameskip()) {
        // -1 is Automatic, PPSSPP's own default; the first choice
        show_picker("Frameskip", {"Automatic", "Off", "1 frame", "2 frames", "3 frames"},
                    std::max(-1, game_preferences.frameskip) + 1,
                    [this](int n) { change_emulator_option(n - 1 - std::max(-1, game_preferences.frameskip)); });
    } else if (settings.page == Page::EmulatorOptions && row == 5) {
        show_picker("Frameskip", {"Off", "1 frame", "2 frames", "3 frames"}, std::max(0, game_preferences.frameskip),
                    [this](int n) { change_emulator_option(n - std::max(0, game_preferences.frameskip)); });
    } else if (settings.page == Page::EmulatorOptions && row == 4) {
        show_experimental_resolution_picker();
    } else {
        return false;
    }
    return true;
}

std::string App::device_info_name(int row) const {
    static const std::array<const char*, 5> names = {"RGDS build", "Kernel", "Free space", "Device address",
                                                     "Second card"};
    return names.at(row);
}

std::string App::device_info_value(int row) {
    if (row == 4) { // the second card's free space, read from the card itself (one statvfs)
        std::error_code ec;
        const auto space = games_card ? fs::space(games_card->point, ec) : fs::space_info{};
        if (!games_card || ec) {
            return "Not available";
        }
        char text[32];
        std::snprintf(text, sizeof text, "%.1f GB", double(space.available) / 1073741824.0);
        return text;
    }
    static const std::array<const char*, 4> keys = {"build", "kernel", "free_gb", "ip"};
    auto value = device_status[keys.at(row)];
    return value.empty() ? "Not available" : value + (row == 2 ? " GB" : "");
}

// Share of the data card in use, or -1 when the helper did not report a size (older status.ini).
double App::storage_used_fraction() {
    try {
        const double free_gb = std::stod(device_status["free_gb"]), total_gb = std::stod(device_status["total_gb"]);
        return total_gb > 0 ? std::clamp(1 - free_gb / total_gb, 0., 1.) : -1;
    } catch (...) {
        return -1;
    }
}

// The second card's share in use, or -1 without one.
double App::games_card_used_fraction() const {
    std::error_code ec;
    if (!games_card) {
        return -1;
    }
    const auto space = fs::space(games_card->point, ec);
    return ec || !space.capacity ? -1 : std::clamp(1 - double(space.available) / double(space.capacity), 0., 1.);
}

// A on the second card's row: flushed and unmounted (games-card eject), so it can be taken out cleanly.
void App::eject_games_card() {
    if (!games_card || worker > 0) {
        return;
    }
    show_picker("Second card", {"Cancel", "Eject"}, 0, [this](int n) {
        if (!n) {
            return;
        }
        games_card_ejected = true;
        start_worker("device.games-card-eject");
    });
}

std::string App::device_info_detail(int row) {
    auto text = device_info_value(row);
    const double used = row == 2 ? storage_used_fraction() : -1;
    if (used >= 0) {
        text += " / " + device_status["total_gb"] + " GB · " + std::to_string(int(std::lround(used * 100))) + "%";
    }
    return text;
}

void App::show_detail(const std::string& title, const std::string& value) {
    picker_title = title;
    picker_storage = false;
    std::string line;
    detail_lines.clear();
    detail_scroll = 0;
    // Break even unspaced build/kernel identifiers, without cutting UTF-8.
    for (size_t at = 0; at < value.size();) {
        size_t end = at + 1;
        while (end < value.size() && (static_cast<unsigned char>(value[end]) & 0xc0) == 0x80) {
            end++;
        }
        auto letter = value.substr(at, end - at);
        at = end;
        if (letter == "\n") {
            detail_lines.push_back(line);
            line.clear();
            continue;
        }
        if (letter == "\r") {
            continue;
        }
        if (letter == "\t") {
            letter = " ";
        }
        if (!line.empty() && label_width(line + letter, 20) > 516) {
            auto space = line.find_last_of(' ');
            if (space != std::string::npos) {
                detail_lines.push_back(line.substr(0, space));
                line.erase(0, space + 1);
            } else {
                detail_lines.push_back(line);
                line.clear();
            }
        }
        line += letter;
    }
    if (!line.empty()) {
        detail_lines.push_back(line);
    }
    picker_options.clear();
    picker_apply = {};
    picker_detail = picker_open = true;
    picker_at = s.GetTicks();
    hold.clear();
    dirty = true;
}

// The long text sheet's bar, in whole lines (eight show), where the sheet rests (picker_top).
ScrollRail App::detail_bar() const {
    return ScrollRail::of(164, 224, 8, detail_max_scroll(), 36);
}

void App::scroll_detail_rail(int y) {
    detail_scroll = detail_bar().seek(y, detail_grab);
    dirty = true;
}

int App::picker_max_scroll() const {
    return std::max(0, picker_rows() * picker_stride() - picker_height());
}

int App::picker_thumb() const {
    return std::max(54, picker_height() * picker_height() / std::max(1, picker_rows() * picker_stride()));
}

int App::picker_thumb_offset() const {
    return picker_max_scroll() ? picker_scroll * (picker_height() - picker_thumb()) / picker_max_scroll() : 0;
}

void App::reveal_picker_focus() {
    if (!picker_scrollable()) {
        return;
    }
    int row = picker_focus / picker_columns() * picker_stride();
    if (row < picker_scroll) {
        picker_scroll = row;
    }
    if (row + picker_stride() > picker_scroll + picker_height()) {
        picker_scroll = row + picker_stride() - picker_height();
    }
    picker_scroll = std::clamp(picker_scroll, 0, picker_max_scroll());
}

void App::scroll_picker(int position) {
    picker_scroll = std::clamp(position, 0, picker_max_scroll());
    if (gallery_sheet()) {
        // Track the scene crossing the middle of the screen, even between rows.
        const int row = picker_scroll == 0 ? 0
                        : picker_scroll == picker_max_scroll()
                            ? picker_rows() - 1
                            : (picker_scroll + picker_height() / 2) / picker_stride();
        picker_focus =
            std::min(row * picker_columns() + picker_focus % picker_columns(), int(picker_options.size()) - 1);
        dirty = true;
        return;
    }
    int first = (picker_scroll + picker_stride() - 1) / picker_stride();
    int last = (picker_scroll + picker_height()) / picker_stride() - 1;
    const int cols = picker_columns();
    const int row = std::clamp(picker_focus / cols, first, last);
    picker_focus = std::min(row * cols + picker_focus % cols, int(picker_options.size()) - 1);
    dirty = true;
}

void App::seek_picker(int y) {
    scroll_picker(int(std::lround((y - picker_top() - 64 - picker_grab) * double(picker_max_scroll()) /
                                  std::max(1, picker_height() - picker_thumb()))));
}

int App::picker_first() const {
    if (picker_scrollable()) {
        return picker_scroll / picker_stride();
    }
    return std::clamp(picker_focus - picker_visible() + 1, 0,
                      std::max(0, int(picker_options.size()) - picker_visible()));
}

int App::picker_top() const {
    if (gallery_sheet()) {
        return 40;
    }
    return picker_title == "Jump to letter" ? 32 : picker_detail ? 96 : 410 - picker_visible() * picker_stride() - 64;
}

void App::picker_action(int code) {
    motion_input(code);
    if (signature_picker() && code == 12) {
        replay_signature();
        return;
    }
    if (picker_storage) {
        storage_action(code);
        return;
    }
    if (picker_detail) {
        if (code == 2 || code == 3 || code == 4 || code == 7) {
            picker_open = false;
            detail_drag = detail_rail = false;
        } else if (code == 0 || code == 8) {
            detail_scroll = std::max(0, detail_scroll - 1);
        } else if (code == 1 || code == 9) {
            detail_scroll = std::min(detail_max_scroll(), detail_scroll + 1);
        }
        dirty = true;
        return;
    }
    if (picker_title == "Jump to letter") {
        if (code == 12 || (picker_options.empty() && (code == 2 || code == 4))) {
            quick_search();
            return;
        }
        if (code == 11) {
            picker_open = false;
            picker_apply = {};
            open_filter_sheet(true);
            return;
        }
        if (picker_options.empty() && code != 3 && code != 7) {
            return;
        }
    }
    if (gallery_sheet() &&
        (code == 0 || code == 1 || code == 8 || code == 9 || code == 12 || code == 13 || code == 14)) {
        if (code == 13 || code == 14) {
            return gallery_switch(gallery_tab + (code == 13 ? -1 : 1));
        }
        const int previous = gallery_offset();
        picker_motion.stop();
        const int cols = picker_columns(), count = int(picker_options.size());
        if (code == 12 && count > 1) {
            // Deal each other world once before starting another shuffle.
            if (!gallery_shuffle.empty() && gallery_shuffle.back() == picker_focus) {
                gallery_shuffle.pop_back();
            }
            if (gallery_shuffle.empty()) {
                for (int i = 0; i < count; ++i) {
                    if (i != picker_focus) {
                        gallery_shuffle.push_back(i);
                    }
                }
                std::shuffle(gallery_shuffle.begin(), gallery_shuffle.end(), std::minstd_rand(s.GetTicks()));
            }
            picker_focus = gallery_shuffle.back();
            gallery_shuffle.pop_back();
        } else if (code <= 1) {
            picker_focus = std::clamp(picker_focus + (code ? 1 : -1), 0, count - 1);
        } else if (code == 8 || code == 9) {
            const int row = std::clamp(picker_focus / cols + (code == 8 ? -1 : 1), 0, picker_rows() - 1);
            picker_focus = std::min(row * cols + picker_focus % cols, count - 1);
        }
        reveal_picker_focus();
        if (code != 12) {
            picker_motion.glide(s.GetTicks(), previous, picker_scroll, preferences.animations);
        }
        dirty = true;
        return;
    }
    if (picker_title == "Jump to letter" && (code == 8 || code == 9)) {
        picker_focus = std::clamp(picker_focus + (code == 8 ? -7 : 7), 0, int(picker_options.size()) - 1);
        dirty = true;
        return;
    }
    if (code == 3 || code == 7) {
        picker_open = false;
        picker_apply = {};
    } else if (code == 0 || code == 8) {
        picker_focus = std::max(0, picker_focus - 1);
    } else if (code == 1 || code == 9) {
        picker_focus = std::min(int(picker_options.size()) - 1, picker_focus + 1);
    } else if (code == 2 || code == 4) {
        auto apply = std::move(picker_apply);
        int selected = picker_focus;
        picker_open = false;
        if (apply) {
            apply(selected);
        }
    }
    if (code == 0 || code == 1 || code == 8 || code == 9) {
        reveal_picker_focus();
    }
    dirty = true;
}

void App::picker_touch(int x, int y) {
    if (y >= 424) {
        if (x < 200) {
            picker_action(3);
        } else if (x >= 440) {
            picker_action(2);
        } else if (signature_picker() || picker_title == "Jump to letter") {
            picker_action(12);
        }
        return;
    }
    if (gallery_sheet() && y < picker_top() + 64) {
        if (y < 52) {
            if (x >= 460 && picker_options.size() > 1) {
                picker_action(12);
            }
        } else if (x < 52 || x >= 588) {
            picker_action(x < 52 ? 13 : 14);
        } else {
            const int first = gallery_tab_start();
            for (int i = first; i < std::min(first + 5, int(gallery_tabs.size())); ++i) {
                if (point_in(gallery_tab_box(i), x, y)) {
                    return gallery_switch(i);
                }
            }
        }
        return;
    }
    if (y < picker_top()) {
        picker_action(3);
        return;
    }
    if (picker_storage) {
        storage_touch(x, y);
        return;
    }
    if (picker_detail) {
        return;
    }
    if (gallery_sheet()) {
        if (y >= picker_top() + 64 + picker_height()) {
            return;
        }
        for (int i = gallery_first(); i < gallery_end(); ++i) {
            if (point_in(gallery_card(i, picker_top()), x, y)) {
                const int previous = gallery_offset();
                picker_motion.stop();
                picker_focus = i;
                reveal_picker_focus();
                picker_motion.glide(s.GetTicks(), previous, picker_scroll, preferences.animations);
                dirty = true;
                break;
            }
        }
        return;
    }
    if (picker_title == "Jump to letter") {
        if (point_in({40, 96, 364, 52}, x, y)) {
            picker_action(12);
            return;
        }
        if (point_in({416, 96, 184, 52}, x, y)) {
            picker_action(11);
            return;
        }
        if (x >= 40 && x < 600 && y >= 164 && y < 404) {
            int index = (y - 164) / 60 * 7 + (x - 40) / 80;
            if (index < int(picker_options.size()) && (x - 40) % 80 < 72 && (y - 164) % 60 < 52) {
                picker_focus = index;
                picker_action(2);
            }
        }
        return;
    }
    if (picker_scrollable()) {
        int local = y - picker_top() - 64;
        if (picker_max_scroll() > 0 && x >= 572 && x < 604 && local >= 0 && local < picker_height()) {
            int offset = picker_thumb_offset();
            picker_grab = local >= offset && local < offset + picker_thumb() ? local - offset : picker_thumb() / 2;
            seek_picker(y);
            return;
        }
        int at = local + picker_scroll, row = at / picker_stride();
        if (x >= 40 && x < 560 && local >= 0 && local < picker_height() && at % picker_stride() < picker_stride() - 6 &&
            row < int(picker_options.size())) {
            picker_focus = row;
            if (signature_picker()) {
                replay_signature();
                return;
            }
            picker_action(2);
        }
        return;
    }
    int row = (y - picker_top() - 64) / picker_stride() + picker_first();
    if (x >= 40 && x <= 600 && y >= picker_top() + 64 && row >= picker_first() &&
        row < picker_first() + picker_visible() && row < int(picker_options.size())) {
        picker_focus = row;
        picker_action(2);
    }
}

void App::render_picker(SDL_Renderer* r, int y) {
    render_picker_body(r, y);
    s.RenderSetClipRect(r, nullptr);
}

void App::render_picker_body(SDL_Renderer* r, int y) {
    const bool closing = !picker_open;
    if (drawing_elements && !closing) {
        motion_hits.clear(); // The modal owns input, including its empty spaces.
    }
    // A sheet: it rises from below the panel and slides back down when closed, one rigid card on the same curve
    // and Speed as the Filter sheet. Input and persistence never wait for either.
    const Uint32 now = s.GetTicks();
    float progress = !preferences.animations ? 1.f
                     : closing               ? 1.f - std::min(1.f, (now - picker_closed_at) / sheet_out_ms())
                                             : std::min(1.f, (now - picker_at) / sheet_in_ms());
    const float ease = world_visible() ? progress * (2.f - progress)
                                       : progress * progress * progress * (progress * (6 * progress - 15) + 10);
    const int height = gallery_sheet() ? 424 : 414 - picker_top(); // the card at rest ends just above the footer
    int top = y + picker_top() + int(std::lround((height + 24) * (1 - ease)));
    s.SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    s.SetRenderDrawColor(r, 0, 0, 0, Uint8(std::lround(92 * ease)));
    SDL_Rect shade{0, y, 640, 424};
    s.RenderFillRect(r, &shade);
    s.SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);
    SDL_Rect sheet_clip{0, y, 640, 424}; // the footer line stays in front of a moving sheet
    s.RenderSetClipRect(r, &sheet_clip);
    if (gallery_sheet()) {
        gallery_bottom(r, y, top);
        s.RenderSetClipRect(r, nullptr);
        if (!closing) {
            render_picker_footer(r, y);
        }
        return;
    }
    settings_card(r, 24, top, 592, height);
    if (world_visible() && !world().glass && !world().breeze) {
        for (int x = 48; x < 600; x += 34) {
            round_rect(r, x, top + 5, 10, 8, 2, "line");
        }
    } else {
        round_rect(r, 294, top + 8, 52, 4, 2, "line");
    }
    bool library_modal = picker_title == "Browser layout" || picker_title == "Jump to letter";
    if (library_modal) {
        library_choice_icon(r, picker_title == "Jump to letter" ? 6 : 0, 62, top + 38, 28, "accent");
    }
    label(r, picker_title, library_modal ? 88 : 48, top + 24, 24, "ink", library_modal ? 500 : 540);
    if (picker_storage) {
        render_storage(r, y, top, closing);
        return;
    }
    if (picker_detail) {
        for (int i = detail_scroll; i < std::min(int(detail_lines.size()), detail_scroll + 8); i++) {
            label(r, detail_lines[i], 48, top + 68 + (i - detail_scroll) * 28, 20, "ink", 516);
        }
        if (detail_max_scroll() > 0) {
            const auto bar = detail_bar();
            draw_scrollbar(r, 582, top + 68, bar.height, bar.thumb, bar.offset(detail_scroll), detail_rail, false, 30);
        }
        s.RenderSetClipRect(r, nullptr);
        if (closing) {
            return; // leaving: the page's own footer shows through
        }
        rect(r, 0, y + 424, 640, 56, "background");
        rect(r, 24, y + 424, 592, 1, "line");
        footer_button(r, 12, y + 432, 160, "Close", "B", false, footer_pressed(true));
        footer_button(r, 468, y + 432, 160, "Done", "A", true, footer_pressed(false));
        return;
    }
    if (picker_title == "Jump to letter") {
        // Laid out from the card's top (32 at rest), so it all travels with the sheet.
        raised_pill(r, 40, top + 64, 364, 52, 10, theme.at("accent"));
        search_icon(r, 65, top + 89, 22, "on_accent");
        key_hints(r, 92, top + 90, {{"Y", "Quick search"}}, -1, 22, 296, "on_accent", true);
        secondary_button(r, 416, top + 64, 184, 52, 10, false, true);
        ui_icon(r, SettingsIcon::Sliders, 439, top + 90, 24, "accent");
        key_hints(r, 461, top + 90, {{"X", "Filter"}}, -1, 20, 130, "accent");
        if (picker_options.empty()) {
            wrapped(r, "No letters to jump to. Search for another game.", 56, top + 164, 22, 528, 3);
        }
        for (int i = 0; i < int(picker_options.size()); i++) {
            int x = 40 + (i % 7) * 80, row = top + 132 + (i / 7) * 60;
            if (i == picker_focus) {
                raised_pill(r, x, row, 72, 52, 8, theme.at("accent"));
            } else {
                round_rect(r, x, row, 72, 52, 8, "focus");
            }
            label(r, picker_options[i], x + (72 - label_width(picker_options[i], 24)) / 2,
                  centred_label_y(picker_options[i], 24, row + 26), 24, i == picker_focus ? "on_accent" : "ink", 64);
        }
    } else {
        SDL_Rect clip{40, top + 64, 564, picker_height()};
        if (picker_scrollable()) {
            const int bottom = std::min(clip.y + clip.h, sheet_clip.y + sheet_clip.h);
            // Wholly below the panel's footer line: a 1 px corner nothing is drawn in (an empty rect would not clip).
            SDL_Rect inside =
                bottom > clip.y ? SDL_Rect{clip.x, clip.y, clip.w, bottom - clip.y} : SDL_Rect{0, y, 1, 1};
            s.RenderSetClipRect(r, &inside);
        }
        render_picker_rows(r, top);
        if (picker_scrollable()) {
            s.RenderSetClipRect(r, &sheet_clip);
            if (picker_max_scroll() > 0) {
                draw_scrollbar(r, 572, top + 64, picker_height(), picker_thumb(), picker_thumb_offset(), picker_rail,
                               scroll_hover);
            }
        }
    }
    s.RenderSetClipRect(r, nullptr);
    if (closing) {
        return; // leaving: the page's own footer shows through
    }
    render_picker_footer(r, y);
}

void App::render_picker_footer(SDL_Renderer* r, int y) {
    rect(r, 0, y + 424, 640, 56, "background");
    rect(r, 24, y + 424, 592, 1, "line");
    footer_button(r, 12, y + 432, 160, "Cancel", "B", false, footer_pressed(true));
    if (picker_title == "Jump to letter") {
        key_hints(r, 320, y + 452, {{"Y", "Search"}, {"X", "Filter"}}, 0, 16, 280);
    } else if (signature_picker()) {
        if (preferences.animations) {
            key_hints(r, 320, y + 452, {{"Y", "Replay"}}, 0, 16, 252);
        }
    } else if (gallery_sheet()) {
        const auto& name = picker_options.at(size_t(picker_focus));
        const int width = std::min(264, label_width(name, 18, false));
        raw_label(r, name, 320 - width / 2, centred_label_y(name, 18, y + 452), 18, "ink", width);
    } else {
        label(r, "Choose an option", 202, y + 445, 16, "muted", 252);
    }
    footer_button(r, 468, y + 432, 160,
                  picker_title == "Jump to letter" ? (picker_options.empty() ? "Search" : "Jump") : "Apply", "A", true,
                  footer_pressed(false));
}

void App::render_picker_rows(SDL_Renderer* r, int top) {
    int end = std::min(int(picker_options.size()), picker_first() + picker_visible() + (picker_scrollable() ? 1 : 0));
    for (int i = picker_first(); i < end; i++) {
        int stride = picker_stride(),
            row = top + 64 +
                  (picker_scrollable() ? i * stride - picker_scroll - picker_shift() : (i - picker_first()) * stride),
            dx = 40, width = picker_scrollable() ? 520 : 560;
        bool focused = i == picker_focus;
        if (!picker_scrollable()) {
            move_element(uint32_t(i + 100), dx, row, width, stride - 6, focused, 0, 424);
        }
        dx -= 40;
        if (focused) {
            alpha_round(r, 40 + dx, row + 3, width, stride - 6, 10, shadow_colour(), preferences.dark ? 70 : 24);
        }
        const bool breeze = world_visible() && world().breeze;
        if (breeze) {
            world_case(r, {40 + dx, row, width, stride - 6}, focused, false);
        } else if (world_visible()) {
            world_controls(r, {40 + dx, row, width, stride - 6}, theme.at(focused ? "focus" : "panel"), 0);
        } else {
            round_rect(r, 40 + dx, row, width, stride - 6, 10, focused ? "focus" : "panel");
        }
        if (focused && !breeze) {
            round_rect(r, 40 + dx, row + (stride - 34) / 2, 4, 28, 2, "accent");
        }
        bool layout = picker_title == "Browser layout", swatch = picker_title == "Accent colour",
             palette = picker_title == "Screen colours" && play_colour_kind() == 1 && i < play::gb_palette_count;
        if (layout) {
            library_choice_icon(r, i + 3, 70 + dx, row + (stride - 6) / 2, 28, "accent");
        }
        if (swatch) {
            Theme preview = preferences.dark ? dark_theme : light_theme;
            apply_accent(preview, i - 1, preferences.dark);
            accent_swatch(r, 74 + dx, row + (stride - 6) / 2, 12, preview.at("accent"));
        }
        if (palette) {
            // The palette's four colours, lightest to darkest, as one outlined strip.
            const int top_y = row + (stride - 6) / 2 - 9;
            rect(r, 61 + dx, top_y - 1, 74, 20, "line");
            for (int shade = 0; shade < 4; shade++) {
                const uint32_t c = play::gb_palettes[i].shade[shade];
                tint_rect(r, 62 + dx + shade * 18, top_y, 18, 18, Color{uint8_t(c >> 16), uint8_t(c >> 8), uint8_t(c)});
            }
        }
        const bool icon = size_t(i) < picker_games.size();
        if (icon) { // the DS banner icon at its own 32 pixels, as the library draws it
            request_icon(r, picker_games[size_t(i)]);
            game_icon(r, picker_games[size_t(i)], 58 + dx, row + (stride - 6) / 2 - 16, 32);
        }
        const int text_left = palette ? 148 : layout || swatch ? 98 : icon ? 102 : 58;
        const int text_trim = palette ? 184 : layout || swatch ? 134 : icon ? 138 : 94;
        int room = width - text_trim, size = 22;
        if (size_t(i) < picker_notes.size() && !picker_notes[size_t(i)].empty()) { // whole; the name gives way
            const auto note = locale.text(picker_notes[size_t(i)]);
            const int wide = std::min(room * 3 / 5, label_width(note, 16, false));
            raw_label(r, note, text_left + dx + room - wide, centred_label_y(note, 16, row + (stride - 2) / 2), 16,
                      "muted", wide + 2);
            room -= wide + 12;
            while (size > 16 && label_width(picker_options[size_t(i)], size) > room) {
                size -= 2;
            }
        }
        label(r, picker_options[i], text_left + dx, row + (stride - 8 - size) / 2, size, "ink", room);
        if (i == picker_selected) {
            ui_icon(r, SettingsIcon::Check, 40 + width - 29 + dx, row + (stride - 6) / 2, 22, "accent");
        } else {
            ring(r, 40 + width - 29 + dx, row + (stride - 6) / 2, 8, focused ? "accent" : "line");
        }
    }
}
