#pragma once
// Themes and the appearance page.
// Members of App in main.cpp; included once, right after the class.

std::map<fs::path, std::optional<std::string>> App::read_theme_source() {
    std::map<fs::path, std::optional<std::string>> result;
    std::vector<fs::path> paths{o.themes / "light.ini", o.themes / "dark.ini", o.theme};
    if (world_index) {
        for (auto file : {"world.ini", "palette.ini", "light.ini", "layers.txt", "home.txt", "positions.txt",
                          "views.txt", "screens.txt"}) {
            paths.push_back(world().root / file);
        }
        for (const auto& variant : worlds[world_index].variations) {
            const auto folder = world().root / "variants" / variant.variation_id;
            paths.push_back(folder / "palette.ini");
            paths.push_back(folder / "grade.txt");
        }
    }
    for (const auto& path : paths) {
        if (path.empty()) {
            continue;
        }
        std::ifstream file(path, std::ios::binary);
        result[path] =
            file ? std::optional<std::string>(std::string(std::istreambuf_iterator<char>(file), {})) : std::nullopt;
    }
    return result;
}

void App::select_theme() {
    world_index = 0;
    for (size_t i = 1; i < worlds.size(); ++i) {
        if (worlds[i].id == preferences.world) {
            world_index = i;
            break;
        }
    }
    preferences.use_world_look(world_index != 0, world_index && world().night);
    if (settings.page == Page::Appearance && settings.focus >= theme_rows()) {
        settings.focus = 0;
    }
    if (world_index) {
        theme = world().palette;
    } else {
        theme = preferences.dark ? dark_theme : light_theme;
    }
    // The favourite colour on every surface, then the hour, then the accent settled against what they left.
    if (preferences.accent >= 0 && preferences.accent < int(ds_colours.size()) && !preferences.high_contrast) {
        apply_colour_wash(theme, ds_colours[size_t(preferences.accent)].rgb, preferences.dark);
    }
    day_light_applied = preferences.time_of_day && !preferences.high_contrast ? current_day_light() : DayLight{};
    apply_day_light(theme, day_light_applied, preferences.dark);
    if (preferences.accent < 0 && day_light_applied.day < 1) {
        theme["accent"] = readable_accent(theme.at("accent"), theme, preferences.dark);
        settle_accent(theme, preferences.dark, 4.5);
    }
    apply_accent(theme, preferences.accent, preferences.dark);
    if (preferences.high_contrast) {
        apply_high_contrast(theme, preferences.dark);
    }
}

void App::update_world_grades() {
    std::map<fs::path, WorldGrade> grades;
    for (size_t i = 1; i < worlds.size(); ++i) {
        const auto& pack = resolved_world(i);
        if (pack.grade.strength) {
            for (const auto* path : {&pack.scene, &pack.base, &pack.hide, &pack.paper}) {
                if (!path->empty()) {
                    grades.emplace(*path, pack.grade);
                }
            }
        }
    }
    media.set_world_grades(std::move(grades));
}

void App::reload_themes() {
    auto light = fs::exists(o.themes / "light.ini") ? load_theme(o.themes / "light.ini") : default_theme();
    auto dark = fs::exists(o.themes / "dark.ini") ? load_theme(o.themes / "dark.ini", default_dark_theme())
                                                  : default_dark_theme();
    if (!o.theme.empty()) {
        bool is_dark = dark_theme_file(o.theme);
        auto custom = load_theme(o.theme, is_dark ? dark : light);
        if (is_dark) {
            dark = std::move(custom);
        } else {
            light = std::move(custom);
        }
    }
    worlds = discover_worlds(o.themes.parent_path() / "worlds");
    update_world_grades();
    light_theme = std::move(light);
    dark_theme = std::move(dark);
    select_theme();
    if (picker_open && gallery_sheet()) {
        open_gallery_picker();
    }
}

void App::remember_appearance(bool announce) {
    select_theme();
    try {
        save_preferences(o.preferences, preferences);
        (void)announce; // the changed value shows the change: no "Settings saved" toast (owner, 2026-11-25)
    } catch (const std::exception& e) {
        status = "Could not save all settings. Check storage.";
        std::cerr << e.what() << std::endl;
        // Base and additive UI preferences have separate atomic files.
        // A partial failure must display what actually reached storage.
        try {
            preferences = load_preferences(o.preferences);
            select_theme();
        } catch (const std::exception&) {}
    }
    locale.load(asset_path("locales"), preferences.language);
    rounded.prefer(preferences.language);
    configure_sounds();
    dirty = true;
}

SDL_Rect App::segment_bounds(int index, int option) {
    const auto& names = appearance_row_id(settings.page, index, world_index != 0) == 0 ? mode_names : typeface_names;
    int width = std::clamp(std::max(label_width(names[0], 18), label_width(names[1], 18)) + 34, 100, 150),
        left = 574 - 2 * width - 8;
    return {left + 4 + option * width, list_top + row_top(index) - list_scroll + 17, width, 32};
}

void App::segment_row(SDL_Renderer* r, int y, int index, const std::string& title, bool second) {
    int row = y + list_top + row_top(index) - list_scroll - list_shift();
    bool focused = index == list_selected();
    int dx = 24;
    move_element(uint32_t(index), dx, row, 566, 66, focused, list_top, list_top + list_height, 20, 595);
    dx -= 24;
    settings_card(r, 24 + dx, row, 566, 66, focused);
    round_rect(r, 38 + dx, row + 11, 44, 44, well_radius, focused ? "accent" : "slot");
    ui_icon(r,
            appearance_row_id(settings.page, index, world_index != 0) == 0
                ? (second ? SettingsIcon::Moon : SettingsIcon::Sun)
                : SettingsIcon::Type,
            60 + dx, row + 33, 25, focused ? "on_accent" : "accent");
    const auto& names = appearance_row_id(settings.page, index, world_index != 0) == 0 ? mode_names : typeface_names;
    // From the drawn row, so the pill rides along with a flick, a bounce or a glide like the rest of the card.
    auto first = segment_bounds(index, 0);
    first.x += dx;
    first.y = row + 17;
    label(r, title, 98 + dx, row + 19, 24, "ink", first.x - 16 - (98 + dx));
    sunken_track(r, first.x - 4, first.y - 4, first.w * 2 + 8, first.h + 8, 13);
    const float slide = segment_position(index, second ? 1 : 0);
    raised_pill(r, first.x + int(std::lround(slide * first.w)), first.y, first.w, first.h, 10, theme.at("accent"), 0,
                false);
    for (int option = 0; option < 2; option++) {
        SDL_Rect box{first.x + option * first.w, first.y, first.w, first.h};
        bool on = std::abs(slide - option) < .5f;
        int width = std::min(box.w - 12, label_width(names[size_t(option)], 18));
        label(r, names[size_t(option)], box.x + (box.w - width) / 2,
              centred_label_y(locale.text(names[size_t(option)]), 18, box.y + box.h / 2), 18, on ? "on_accent" : "ink",
              box.w - 12);
    }
}

std::optional<App::ChoiceSpec> App::choice_spec(Page page, int row) {
    if (page == Page::System) {
        if (row == 2) {
            return ChoiceSpec{{dst_names.begin(), dst_names.end()}, system_preferences.dst};
        }
        if (row == 4) {
            return ChoiceSpec{{time_format_names.begin(), time_format_names.end()}, system_preferences.time_format};
        }
        return std::nullopt;
    }
    if (page != Page::Appearance && page != Page::DisplayOptions) {
        return std::nullopt;
    }
    switch (appearance_row_id(page, row, world_index != 0)) {
    case 4:
        return ChoiceSpec{{"Simple pixel", "Rich"}, preferences.rich_icons ? 1 : 0};
    case 8:
        return ChoiceSpec{{"Carousel", "Column"}, preferences.home_layout};
    case 9:
        return ChoiceSpec{{"Plain", world_index ? "Theme" : "Grid"}, preferences.background};
    default:
        return std::nullopt;
    }
}

void App::choose_choice(Page page, int row, int option) {
    if (page == Page::System) {
        if (row == 2) {
            save_dst(option);
        } else if (row == 4) {
            save_time_format(option);
        }
        dirty = true;
        return;
    }
    switch (appearance_row_id(page, row, world_index != 0)) {
    case 4:
        preferences.rich_icons = option == 1;
        break;
    case 8:
        preferences.home_layout = option;
        home_layout_changed();
        break;
    case 9:
        preferences.background = option;
        break;
    default:
        return;
    }
    remember_appearance();
}

// Left and Right step through the options and stop at the ends; A and tap-to-confirm move on and wrap round.
bool App::step_choice(int code) {
    auto spec = choice_spec(settings.page, settings.focus);
    if (!spec) {
        return false;
    }
    const int count = int(spec->names.size()), at = spec->value;
    const int next = code == 0 ? std::max(0, at - 1) : code == 1 ? std::min(count - 1, at + 1) : (at + 1) % count;
    if (next != at) {
        choose_choice(settings.page, settings.focus, next);
    }
    return true;
}

SDL_Rect App::choice_bounds(int index, const std::vector<std::string>& names, int option) {
    int widest = 0;
    for (auto& name : names) {
        widest = std::max(widest, label_width(name, 18));
    }
    const int count = int(names.size()), width = std::clamp(widest + 30, 72, count == 2 ? 130 : 100),
              left = 574 - count * width - 8;
    return {left + 4 + option * width, list_top + row_top(index) - list_scroll + 17, width, 32};
}

void App::choice_row(SDL_Renderer* r, int y, int index, const std::string& title, const ChoiceSpec& spec) {
    int row = y + list_top + row_top(index) - list_scroll - list_shift();
    bool focused = index == list_selected();
    int dx = 24;
    move_element(uint32_t(index), dx, row, 566, 66, focused, list_top, list_top + list_height, 20, 595);
    dx -= 24;
    settings_card(r, 24 + dx, row, 566, 66, focused);
    round_rect(r, 38 + dx, row + 11, 44, 44, well_radius, focused ? "accent" : "slot");
    ui_icon(r, settings_icon_for(title), 60 + dx, row + 33, 25, focused ? "on_accent" : "accent");
    auto first = choice_bounds(index, spec.names, 0);
    first.x += dx;
    first.y = row + 17;
    const int count = int(spec.names.size());
    label(r, title, 98 + dx, row + 19, 24, "ink", first.x - 16 - (98 + dx));
    sunken_track(r, first.x - 4, first.y - 4, first.w * count + 8, first.h + 8, 13);
    const float slide = segment_position(index, spec.value);
    raised_pill(r, first.x + int(std::lround(slide * first.w)), first.y, first.w, first.h, 10, theme.at("accent"), 0,
                false);
    for (int option = 0; option < count; option++) {
        SDL_Rect box{first.x + option * first.w, first.y, first.w, first.h};
        const auto& name = spec.names[size_t(option)];
        label(r, name, box.x + (box.w - std::min(box.w - 12, label_width(name, 18))) / 2,
              centred_label_y(locale.text(name), 18, box.y + box.h / 2), 18,
              std::abs(slide - option) < .5f ? "on_accent" : "ink", box.w - 12);
    }
}

void App::appearance_row(SDL_Renderer* r, int y, int i) {
    switch (appearance_row_id(settings.page, i, world_index != 0)) {
    case 0:
        segment_row(r, y, i, "Colour mode", preferences.dark);
        break;
    case 1: {
        Color swatch = theme.at("accent");
        list_row(r, y, i, "Accent colour", accent_name(preferences.accent), true, &swatch);
        break;
    }
    case 2:
        list_row(r, y, i, "High contrast", preferences.high_contrast ? "On" : "Off");
        break;
    case 3:
        segment_row(r, y, i, "Typeface", preferences.pixel);
        break;
    case 4:
        choice_row(r, y, i, "Icon style", *choice_spec(settings.page, i));
        break;
    case 5:
        list_row(r, y, i, "Screen brightness", std::to_string(system_preferences.brightness) + "%");
        break;
    // Animations opens its own page, so even "Off" is a value, not a switch.
    case 6:
        list_row(r, y, i, "Animations",
                 !preferences.animations       ? "Off"
                 : preferences.view_animations ? view_style_titles.at(size_t(preferences.view_style))
                                               : "Subtle",
                 true, nullptr, false);
        break;
    case 7:
        list_row(r, y, i, "Touch indicator", preferences.touch_indicator ? "On" : "Off");
        break;
    case 8:
        choice_row(r, y, i, "Home layout", *choice_spec(settings.page, i));
        break;
    case 9:
        choice_row(r, y, i, "Background", *choice_spec(settings.page, i));
        break;
    case 14:
        list_row(r, y, i, "Home tiles", preferences.home_tiles.empty() ? "Default" : "Custom", true, nullptr, false);
        break;
    case 13:
        list_row(r, y, i, "Variation", world().variation_name, true, nullptr, false);
        break;
    case 12:
        list_row(r, y, i, "CORE Worlds", world().name, true, nullptr, false);
        break;
    case 11:
        list_row(r, y, i, "Time of day", preferences.time_of_day ? "On" : "Off");
        break;
    default:
        list_row(r, y, i, "Touch gestures", preferences.gestures ? "On" : "Off");
        break;
    }
}

void App::accent_swatch(SDL_Renderer* r, int cx, int cy, int radius, Color fill) {
    for (int dy = -radius; dy <= radius; dy++) {
        int half = int(std::sqrt(double(radius * radius - dy * dy)));
        tint_rect(r, cx - half, cy + dy, half * 2 + 1, 1, fill);
    }
    ring(r, cx, cy, radius, "line");
}

void App::show_sharing_picker() {
    int current = device_status["sharing"] != "1" ? 0 : device_status["sharing_mode"] == "open" ? 1 : 2;
    show_picker("Network file sharing", {"Off", "Open on this Wi-Fi", "Password protected"}, current,
                [this, current](int n) {
                    if (n == current) {
                        return;
                    }
                    start_worker(n == 0 ? "device.sharing-off" : n == 1 ? "device.sharing-open" : "device.sharing-on");
                });
}

void App::choose_appearance(int choice) {
    const int row = appearance_row_id(settings.page, settings.focus, world_index != 0);
    const bool step = choice != 2;
    switch (row) {
    case 0:
        preferences.dark = step ? choice == 1 : !preferences.dark;
        break;
    case 1:
        if (!step) {
            open_colours();
            return;
        }
        preferences.accent = std::clamp(preferences.accent + (choice == 1 ? 1 : -1), -1, int(ds_colours.size()) - 1);
        break;
    case 2:
        preferences.high_contrast = step ? choice == 1 : !preferences.high_contrast;
        emit_sound(preferences.high_contrast ? MenuCue::Enable : MenuCue::Disable);
        break;
    case 3: {
        bool pixel = step ? choice == 1 : !preferences.pixel;
        if (!pixel) {
            check_fonts();
        }
        if (!pixel && !font_ready) {
            status = "ROUNDED FONT UNAVAILABLE";
            dirty = true;
            return;
        }
        preferences.pixel = pixel;
        break;
    }
    case 4:
        if (!step) {
            show_picker("Icon style", {"Simple pixel", "Rich"}, preferences.rich_icons ? 1 : 0, [this](int n) {
                preferences.rich_icons = n == 1;
                remember_appearance();
            });
            return;
        }
        preferences.rich_icons = choice == 1;
        break;
    case 5:
        if (step) {
            change_system(4, choice == 0 ? -1 : 1);
            return;
        }
        settings.enter();
        dirty = true;
        return;
    case 14:
        if (!step) {
            settings.page = Page::Library;
            return_home();
            home_editor_open();
        }
        return;
    case 6:
        settings.motion_row = settings.focus;
        settings.page = Page::Motion;
        settings.focus = 0;
        dirty = true;
        return;
    case 7:
        preferences.touch_indicator = step ? choice == 1 : !preferences.touch_indicator;
        break;
    case 8:
        if (!step) {
            show_picker("Home layout", {"Carousel", "Column"}, preferences.home_layout, [this](int n) {
                preferences.home_layout = n;
                home_layout_changed();
                remember_appearance();
            });
            return;
        }
        preferences.home_layout = choice;
        home_layout_changed();
        break;
    case 9:
        if (!step) {
            show_picker("Background", {"Plain", world_index ? "Theme" : "Grid"}, preferences.background, [this](int n) {
                preferences.background = n;
                remember_appearance();
            });
            return;
        }
        preferences.background = choice;
        break;
    case 10:
        preferences.gestures = step ? choice == 1 : !preferences.gestures;
        if (preferences.gestures) {
            gesture_intro();
        }
        break;
    case 13: {
        const auto& pack = worlds[world_index];
        std::vector<std::string> names{"Original"};
        int current = 0;
        for (const auto& variant : pack.variations) {
            if (variant.variation_id == world().variation_id) {
                current = int(names.size());
            }
            names.push_back(variant.variation_name);
        }
        auto apply = [this](int n) {
            const auto& base = worlds[world_index];
            if (n == 0) {
                preferences.variations.erase(base.id);
            } else {
                preferences.variations[base.id] = base.variations.at(size_t(n - 1)).variation_id;
            }
            remember_appearance();
            update_world_grades();
        };
        if (step) {
            apply(std::clamp(current + (choice ? 1 : -1), 0, int(names.size()) - 1));
        } else {
            show_picker("Variation", names, current, apply);
        }
        return;
    }
    case 12: {
        if (!step) {
            open_gallery_picker();
            return;
        }
        const auto next = std::clamp(int(world_index) + (choice ? 1 : -1), 0, int(worlds.size()) - 1);
        preferences.world = worlds[size_t(next)].id;
        break;
    }
    case 11:
        preferences.time_of_day = step ? choice == 1 : !preferences.time_of_day;
        emit_sound(preferences.time_of_day ? MenuCue::Enable : MenuCue::Disable);
        break;
    default:
        return;
    }
    remember_appearance();
}
