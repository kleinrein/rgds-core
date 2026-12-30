#pragma once
// The status bar: battery, Wi-Fi and clock icons, plus the sheen helpers and artwork loader icon.
// Members of App in main.cpp; included once, right after the class.

void App::sheen(SDL_Renderer* r, int x, int y, int w, int h, const std::string& key, int strength) {
    auto base = theme.at(key);
    for (int i = 0; i < 12; i++) {
        int top = y + h * i / 12, bottom = y + h * (i + 1) / 12;
        auto shade = blend(base, i < 6 ? theme.at("panel") : theme.at("background"), strength * std::abs(6 - i) / 6);
        tint_rect(r, x, top, w, bottom - top, shade);
    }
}

void App::horizontal_sheen(SDL_Renderer* r, int x, int y, int w, int h, const std::string& key, int strength) {
    auto base = theme.at(key), highlight = theme.at("panel");
    int span = std::max(1, w - 1);
    for (int column = 0; column < w; column++) {
        tint_rect(r, x + column, y, 1, h, blend(base, highlight, strength * (w - 1 - column) / span));
    }
}

void App::triangle(SDL_Renderer* r, int x, int y, int half, int height, const std::string& key, bool down) {
    color(r, key);
    fill_rows.clear(); // the rows as one call, as round_rect
    for (int i = 0; i < height; i++) {
        int width = half * (height - i) / height;
        int row = down ? y + i : y + height - 1 - i;
        fill_rows.push_back({x - width, row, 2 * width + 1, 1});
    }
    s.RenderFillRects(r, fill_rows.data(), int(fill_rows.size()));
}

void App::battery_icon(SDL_Renderer* r, int y, int x) {
    const int top = y + 14;
    round_rect(r, x, top, 38, 20, 3, "muted");
    round_rect(r, x + 2, top + 2, 34, 16, 2, "slot");
    rect(r, x + 38, top + 6, 3, 8, "muted");
    int bars = hardware.battery < 0    ? 0
               : hardware.battery > 75 ? 4
               : hardware.battery > 45 ? 3
               : hardware.battery > 15 ? 2
               : hardware.battery > 0  ? 1
                                       : 0;
    drawn_charge_phase = hardware.charging ? int((s.GetTicks() / 420) % 4) : -1;
    if (hardware.charging) {
        bars = 1 + drawn_charge_phase;
    }
    auto level = hardware.battery >= 0 && hardware.battery <= 15 && !hardware.charging ? Color{239, 129, 75}
                                                                                       : theme.at("accent");
    if (world_visible() && world().breeze && hardware.battery > 15) {
        level = {41, 187, 236};
    }
    for (int i = 0; i < 4; i++) {
        tint_rect(r, x + 5 + i * 7, top + 5, 5, 10, i < bars ? level : blend(theme.at("slot"), theme.at("muted"), 16));
    }
    if (hardware.charging) {
        color(r, "accent");
        s.RenderDrawLine(r, x - 10, top + 1, x - 16, top + 10);
        s.RenderDrawLine(r, x - 16, top + 10, x - 9, top + 10);
        s.RenderDrawLine(r, x - 9, top + 10, x - 15, top + 19);
    } else if (hardware.external_power) {
        color(r, "accent");
        s.RenderDrawLine(r, x - 15, top + 3, x - 15, top + 8);
        s.RenderDrawLine(r, x - 10, top + 3, x - 10, top + 8);
        s.RenderDrawLine(r, x - 17, top + 8, x - 8, top + 8);
        s.RenderDrawLine(r, x - 17, top + 8, x - 17, top + 12);
        s.RenderDrawLine(r, x - 8, top + 8, x - 8, top + 12);
        s.RenderDrawLine(r, x - 17, top + 12, x - 8, top + 12);
        s.RenderDrawLine(r, x - 13, top + 12, x - 13, top + 18);
    }
}

fs::path App::status_asset(const std::string& name) {
    // In a world, follow the bar's own colour: a pack's light palette can be dark (Zero Trace) and its
    // dark palette light.
    bool light_symbols = preferences.dark;
    if (world_visible()) {
        const auto bar = theme.at(world().glass ? "background" : "panel");
        light_symbols = bar.r * 299 + bar.g * 587 + bar.b * 114 < 128 * 1000;
    }
    return sharp_asset(std::string("status/") + (light_symbols ? "dark-" : "light-") + name + ".bmp");
}

// The @2x file beside a small picture (status/light-sound@2x.bmp), on panels larger than the layout, when it exists.
fs::path App::sharp_asset(const std::string& relative) {
    if (!large_panels) {
        return asset_path(relative);
    }
    static std::map<std::string, fs::path> chosen;
    auto found = chosen.find(relative);
    if (found != chosen.end()) {
        return found->second;
    }
    const auto dot = relative.rfind('.');
    fs::path wide = asset_path(relative.substr(0, dot) + "@2x" + relative.substr(dot));
    std::error_code ec;
    return chosen[relative] = fs::is_regular_file(wide, ec) ? wide : asset_path(relative);
}

std::string App::wifi_asset() {
    if (device_status["wifi"] != "1") {
        return "wifi-off";
    }
    int signal = -1;
    if (!device_status["wifi_signal"].empty()) {
        signal = std::atoi(device_status["wifi_signal"].c_str());
    }
    if (probed_signal >= 0 && device_status["wifi_connected"] == "1") {
        signal = probed_signal;
    }
    int level = signal >= 67 ? 3 : signal >= 34 ? 2 : signal > 0 ? 1 : 0;
    return "wifi-" + std::to_string(level);
}

bool App::artwork_busy() const {
    auto found = service.find("state");
    return found != service.end() && found->second == "scraping";
}

void App::artwork_loader(SDL_Renderer* r, int y, int shift) {
    static const int dx[8] = {0, 5, 7, 5, 0, -5, -7, -5}, dy[8] = {-7, -5, 0, 5, 7, 5, 0, -5};
    const int head = drawn_loader_phase = loader_phase(s.GetTicks()), cx = 232 + shift, cy = y + 24;
    const Color ink = theme.at("accent");
    s.SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    for (int i = 0; i < 8; i++) {
        static const Uint8 tail[8] = {255, 200, 150, 105, 70, 50, 40, 40};
        s.SetRenderDrawColor(r, ink.r, ink.g, ink.b, tail[(head - i + 8) % 8]);
        SDL_Rect dot{cx + dx[i] - 2, cy + dy[i] - 2, 4, 4};
        s.RenderFillRect(r, &dot);
    }
    s.SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);
    auto count = [&](const char* key) {
        auto found = service.find(key);
        return found == service.end() ? std::string("0") : found->second;
    };
    const std::string progress = count("completed") + "/" + count("total");
    label(r, progress, 246 + shift, status_label_y(progress, 16, y), 16, "muted", 110 - shift, false);
}

int App::label_width(const std::string& source, int size, bool translate) {
    auto value = translate ? locale.text(source) : source;
    return preferences.pixel ? pixel_cells(value) * pixel_scale(size) * 6 : int(std::ceil(rounded.width(value, size)));
}

std::string App::status_stamp() {
    auto now = std::time(nullptr);
    char stamp[32];
    const auto& local = *std::localtime(&now);
    std::strftime(stamp, sizeof(stamp), date_format_patterns.at(system_preferences.date_format), &local);
    return std::string(stamp) + "  " + time_text(local);
}

int App::centred_label_y(const std::string& value, int size, int cy) {
    auto bounds = preferences.pixel ? std::pair<int, int>{pixel_scale(size) * 3, pixel_scale(size) * 10}
                                    : rounded.ink_bounds(value, size);
    return cy - (bounds.first + bounds.second + 1) / 2;
}

// Music is playing: four little bars beside the clock, dancing to the low, low-mid, high-mid and top of what plays.
// -1 hides it, 0 is a still picture (animations off), above 0 a frame number for the upper screen's redraw check.
int App::music_badge_phase(Uint32 now) const {
    if (!music_ready || !music.alive || !music.playing() || o.game_menu || probe) {
        return -1;
    }
    return preferences.animations ? int(now / 100) + 1 : 0;
}

void App::music_badge(SDL_Renderer* r, int y, int right) {
    const Uint32 now = s.GetTicks();
    const bool moving = music_badge_phase(now) > 0;
    const Color ink = theme.at("accent");
    const int bars = 4, w = preferences.pixel ? 4 : 3, gap = 2, tall = 16, x0 = right - bars * (w + gap) + gap,
              floor = y + 24 + tall / 2;
    static constexpr float still[4] = {.55f, .9f, .7f, .4f};
    for (int i = 0; i < bars; i++) {
        float level = still[i];
        if (moving) {
            float heard = 0;
            if (music.shared) {
                // Each bar takes the loudest of its quarter of the spectrum.
                for (int b = i * music::viz_bands / bars; b < (i + 1) * music::viz_bands / bars; b++) {
                    heard = std::max(heard, music.shared->viz.bands[b]);
                }
            }
            // A little sway of its own, so a quiet passage still shows the music is on.
            const float sway = .5f + .5f * std::sin(float(now) * .009f + float(i) * 1.9f);
            level = std::clamp(.22f + heard * .78f * (.8f + .2f * sway) + (heard < .05f ? sway * .3f : 0), .2f, 1.f);
        }
        int h = std::max(3, int(std::lround(level * tall)));
        if (preferences.pixel) {
            h = std::max(4, h / 4 * 4); // whole dots, as the pixel style's symbols
        }
        tint_rect(r, x0 + i * (w + gap), floor - h, w, h, ink);
    }
}

void App::status_bar(SDL_Renderer* r, int y) {
    if (defer_status) {
        return;
    }
    const bool breeze = world_visible() && world().breeze;
    if (!breeze) {
        sheen(r, 0, y, 640, 48, "background", 24);
    }
    if (breeze) {
        if (world().night && preferences.background) {
            tint_rect(r, 0, y, 640, 48, {54, 55, 59});
        } else {
            rect(r, 0, y, 640, 48, "background");
        }
    } else if (world_visible() && !world().glass) {
        rect(r, 0, y, 640, 48, "panel");
        rect(r, 0, y, 640, 3, "ink");
        for (int i = 0; i < 40; i++) {
            rect(r, 6 + i * 16, y + 43, 8, 2, "line");
        }
    }
    if (world_visible() && world().finish == World::Finish::Neon) {
        rect(r, 0, y + 46, 640, 2, "accent");
    } else if (world_visible() && world().glass) {
        alpha_round(r, 0, y, 640, 23, 0, {255, 255, 255}, preferences.dark ? 22 : 106);
        alpha_round(r, 0, y + 42, 640, 5, 0, {35, 188, 247}, 46);
        rect(r, 0, y + 47, 640, 1, "line");
    }
    const bool wifi_on = device_status["wifi_connected"] == "1";
    const int slot = wifi_on ? 0 : 34;
    if (breeze) {
        const Color rim = world().night ? Color{203, 227, 239} : Color{50, 126, 165};
        const Color blue{31, 168, 237};
        const auto signal = wifi_asset();
        const int level = wifi_on && signal != "wifi-off" ? signal.back() - '0' : 0;
        for (int i = 0; i < 3; ++i) {
            const int h = 12 + i * 9, x = 5 + 11 * i;
            fill_round(r, x, y + 37 - h, 10, h, 2, rim);
            tint_rect(r, x + 2, y + 39 - h, 6, h - 4, i < level ? blue : theme.at("slot"));
        }
        const auto state = locale.text(wifi_on ? "Connected" : "Offline");
        fill_round(r, 42, y + 5, 175, 34, 7, rim);
        fill_round(r, 44, y + 7, 171, 30, 5, wifi_on ? blue : Color{82, 105, 129});
        fill_round(r, 45, y + 8, 169, 14, 4, wifi_on ? Color{58, 182, 246} : Color{104, 127, 150});
        const int w = std::min(160, label_width(state, 23, false));
        raw_label_colour(r, state, 129 - w / 2, centred_label_y(state, 23, y + 22), 23, {255, 255, 255}, w);
        if (!artwork_busy()) {
            media.draw(r, status_asset(sound_asset()), {228, y + 7, 30, 30}, false);
            if (bluetooth_on) {
                media.draw(r, status_asset("bluetooth"), {260, y + 7, 30, 30}, false);
            }
        }
    } else if (!preferences.rich_icons) {
        // The pixel style's own status symbols, at the same 24 px as its icons.
        draw_pixel_glyph(s, r, pixel_status_glyph(sound_asset()), 24, y + 24, 24, theme.at("ink"));
        if (wifi_on) {
            draw_pixel_glyph(s, r, pixel_status_glyph(wifi_asset()), 58, y + 24, 24, theme.at("ink"));
        }
        if (bluetooth_on) {
            draw_pixel_glyph(s, r, pixel_status_glyph("bluetooth"), 90 - slot, y + 24, 24, theme.at("ink"));
        }
    } else {
        media.draw(r, status_asset(sound_asset()), {10, y + 10, 28, 28}, false);
        if (wifi_on) {
            media.draw(r, status_asset(wifi_asset()), {44, y + 10, 28, 28}, false);
        }
        if (bluetooth_on) {
            media.draw(r, status_asset("bluetooth"), {74 - slot, y + 10, 28, 28}, false);
        }
    }
    // the wordmark (and the artwork loader beside it) make room for the Bluetooth rune
    const int shift = (bluetooth_on ? 28 : 0) - slot;
    // Rendered at its drawn size; its capitals match the clock's (14 px),
    // centred on the bar's text line (y + 24) like the labels.
    if (world_visible() && !breeze) {
        const auto area = world_area();
        const auto text = playing_world()                   ? std::string(world().activity_name())
                          : area.key == std::string("home") ? world().name
                                                            : locale.text(area.title);
        const int x = 84 + shift;
        if (world().glass) {
            world_gel(r, {x, y + 6, 132, 36}, true);
            const auto& screen = world_screen();
            const bool icon = world_icon(r, screen.icon.empty() ? area.icon : screen.icon, x + 4, y + 9, 30);
            raw_label_colour(r, text, x + (icon ? 38 : 12), centred_label_y(text, 15, y + 24), 15, world_gel_ink(true),
                             icon ? 88 : 112);
        } else {
            rect(r, x, y + 12, 4, 24, "accent");
            raw_label(r, text, x + 11, centred_label_y(text, 17, y + 24), 17, "ink", 120);
        }
    } else if (!breeze && !preferences.rich_icons) {
        // The simple pixel style sets the name in its own dots, not from the rendered wordmark.
        const int dot = pixel_scale(20);
        color(r, "ink");
        const int word_x = 84 + shift, word_y = status_label_y("RG DS CORE", 20, y);
        const DotGrid grid(s, r, word_x, word_y, dot);
        pixel_dots(
            "RG DS CORE", word_x, word_y, dot, 12, [&](const SDL_Rect& p) { grid.fill(s, r, p); },
            [](unsigned, int, int) {});
    } else if (!breeze) {
        media.draw(r, sharp_asset(preferences.dark ? "brand/status-dark.bmp" : "brand/status-light.bmp"),
                   {84 + shift, y + 13, 129, 22}, false);
    }
    if (artwork_busy()) {
        artwork_loader(r, y, breeze ? 0 : shift);
    }
    drawn_status_stamp = status_stamp();
    const auto& stamp = drawn_status_stamp;
    int right = hardware.battery >= 0 && system_preferences.battery_percent ? 494 : 550;
    const int font = breeze && !artwork_busy() && label_width(stamp, 24) < right - 310 ? 24 : 20;
    label(r, stamp, right - label_width(stamp, font), status_label_y(stamp, font, y), font, "ink", right - 180);
    int before_clock = right - label_width(stamp, font) - 14;
    if (music_badge_phase(s.GetTicks()) >= 0) {
        music_badge(r, y, before_clock);
        before_clock -= 30;
    }
    update_status_chip(r, y, before_clock);
    battery_icon(r, y);
    if (system_preferences.battery_percent && hardware.battery >= 0) {
        auto percent = std::to_string(hardware.battery) + "%";
        label(r, percent, 554 - label_width(percent, 20), status_label_y(percent, 20, y), 20, "muted", 65);
    }
    if (!breeze) {
        rect(r, 0, y + 47, 640, 1, "line");
    }
}
