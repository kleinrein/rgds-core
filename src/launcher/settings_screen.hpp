#pragma once
// Settings screens: the top panel (title, hint, network card) and the
// scrolling settings list on the bottom panel. Members of App in main.cpp;
// included once, right after the class definition.

void App::list_scrollbar(SDL_Renderer* r, int y) {
    if (list_max_scroll() <= 0) {
        return;
    }
    int thumb = std::max(54, list_height * list_height / std::max(1, list_content()));
    draw_scrollbar(r, 596, y + list_top, list_height, thumb, list_scroll * (list_height - thumb) / list_max_scroll(),
                   scroll_drag, scroll_hover);
}

std::string App::section_summary(int section) {
    const auto on_off = [&](const std::string& name, const std::string& key) {
        return locale.text(name) + " " + locale.text(device_status[key] == "1" ? "On" : "Off");
    };
    const auto join = [](const std::string& a, const std::string& b) {
        return a.empty() ? b : b.empty() ? a : a + " · " + b;
    };
    switch (section) {
    case 11:
        return profiles.enabled()
                   ? join(active_profile().name, locale.text(std::to_string(profiles.profiles().size()) + " profiles"))
                   : locale.text("Just you");
    case 0:
        if (world_index) {
            return world().name;
        }
        return join(locale.text(preferences.dark ? "Dark" : "Light"), locale.text(accent_name(preferences.accent)));
    case 10:
        return locale.text("Brightness") + " " + std::to_string(system_preferences.brightness) + "%";
    case 3:
        if (!hardware.volume) {
            return "";
        }
        return hardware.volume_percent == 0
                   ? locale.text("Muted")
                   : locale.text("Volume") + " " + std::to_string(hardware.volume_percent) + "%";
    case 2:
        return !library_ready
                   ? locale.text("Scanning…")
                   : locale.text(std::to_string(all_games.size()) + (all_games.size() == 1 ? " game" : " games"));
    case 6:
        return locale.text("Buttons, shortcut and fast-forward");
    case 12:
        return locale.text("Games, saves and music on the card");
    case 4: {
        std::string wifi;
        if (device_status["wifi_supported"] != "0" && !device_status["wifi"].empty()) {
            wifi = device_status["wifi_connected"] == "1" && !device_status["connection"].empty()
                       ? device_status["connection"] // a network name is data
                       : on_off("Wi-Fi", "wifi");
        }
        const std::string bt =
            device_status["bt_supported"] != "0" && !device_status["bt"].empty() ? on_off("Bluetooth", "bt") : "";
        return join(wifi, bt);
    }
    case 1:
        return join(hardware.power ? locale.text(power_name(system_preferences.power)) : "",
                    hardware.battery >= 0 ? std::to_string(hardware.battery) + "%" : "");
    case 5:
        return join(locale.name(), timezone_summary());
    case 9: {
        const auto automatic = experience["auto_update"];
        return join(locale.text(update_status["channel"] == "testing" ? "Testing" : "Stable"),
                    locale.text(automatic == "0"   ? "Off"
                                : automatic == "2" ? "Download automatically"
                                                   : "Check automatically"));
    }
    default:
        return "";
    }
}

// Sound's first list row: the same card as its neighbours with the volume slider inside it.
void App::volume_row(SDL_Renderer* r, int y) {
    int row = y + list_top - list_scroll - list_shift();
    const int value = hardware.volume_percent;
    const bool focused = settings.focus == 0;
    int dx = 24;
    move_element(0, dx, row, 566, 66, focused, list_top, list_top + list_height, 20, 595);
    dx -= 24;
    settings_card(r, 24 + dx, row, 566, 66, focused);
    ui_icon(r, SettingsIcon::Volume, 50 + dx, row + 19, 22, "accent");
    label(r, "Volume", 72 + dx, row + 7, 22, "ink", 300);
    {
        const std::string shown = hardware.volume ? std::to_string(value) + "%" : locale.text("Unavailable");
        raw_label(r, shown, 566 - label_width(shown, hardware.volume ? 22 : 18, false) + dx,
                  row + (hardware.volume ? 7 : 10), hardware.volume ? 22 : 18, "accent", 200);
    }
    const int track = row + 46, position = sound_track_x + value * sound_track_width / 100 + dx;
    if (world_visible()) {
        world_level(r, sound_track_x + dx, track + 5, sound_track_width, position, volume_drag, hardware.volume);
        return;
    }
    sunken_track(r, sound_track_x - 4 + dx, track - 2, sound_track_width + 8, 14, 7);
    if (position - sound_track_x - dx > 8) {
        glossy_pill(r, sound_track_x + dx, track, std::max(10, position - sound_track_x - dx), 10, 5,
                    theme.at("accent"));
    }
    raised_pill(r, std::clamp(position - 14, 40 + dx, 548 + dx), track - 10, 28, 30, 10,
                theme.at(hardware.volume ? "accent" : "muted"), volume_drag ? .6 : 0);
    ui_icon(r, SettingsIcon::Sliders, std::clamp(position, sound_track_x + dx, sound_track_x + sound_track_width + dx),
            track + 5 + (volume_drag ? 1 : 0), 14, "on_accent");
}

void App::choice(SDL_Renderer* r, int x, int y, const std::string& title, bool selected, bool focused) {
    move_element(uint32_t(x + y), x, y, 280, 48, focused && selected);
    if (world_visible() && world().breeze) {
        breeze_surface(r, {x, y, 280, 48}, theme.at(selected ? "accent" : "panel"), focused && selected, false);
    } else if (world_visible()) {
        world_controls(r, {x, y, 280, 48}, theme.at(selected ? "accent" : focused ? "focus" : "panel"), 0);
    } else {
        alpha_round(r, x, y + 3, 280, 48, 12, shadow_colour(), preferences.dark ? 70 : 26);
        round_rect(r, x, y, 280, 48, 12, focused ? "accent" : "line");
        if (selected) {
            raised_pill(r, x + 2, y + 2, 276, 44, 10, theme.at("accent"), 0, false);
        } else {
            round_rect(r, x + 2, y + 2, 276, 44, 10, "panel");
        }
    }
    ui_icon(r,
            title == "Cancel"     ? SettingsIcon::Back
            : title == "Continue" ? SettingsIcon::Check
                                  : settings_icon_for(title),
            x + 28, y + 24, 21, selected ? "on_accent" : "muted");
    label(r, title, x + 50, y + 9, 20, selected ? "on_accent" : "ink", 182);
    if (selected) {
        color(r, "on_accent");
        s.RenderDrawLine(r, x + 248, y + 24, x + 253, y + 29);
        s.RenderDrawLine(r, x + 253, y + 29, x + 263, y + 18);
    }
}

// The upper panel follows the control under the cursor. Keep the labels in
// the same order as the lower panel, including the reordered power actions.
static constexpr const char* power_titles[] = {
    "Power mode", "Menu idle sleep", "Sleep on lid close", "Battery percentage",   "Sleep now",
    "Power off",  "Restart",         "Dim when idle",      "Sleep timer in games", "Battery health"};
static constexpr const char* audio_titles[] = {"Menu effects", "Effects volume", "Menu music", "Music volume",
                                               "Preview sound"};
static constexpr const char* haptic_titles[] = {"Menu haptics", "Haptic strength", "Button presses",
                                                "Game rumble",  "Rumble strength", "Try a pattern"};
static constexpr const char* motion_titles[] = {"Interface animations", "View transitions", "Transition style",
                                                "Speed"};

void App::settings_top(SDL_Renderer* r, int y) {
    if (lite_settings()) {
        return lite_panel(r, y, false);
    }
    if (world_board() && world_stage() && media.ready(r, world().scene)) {
        if (world().lite && !world_gallery()) {
            const auto item = board_item(board_slot());
            return lite_detail(r, y, locale.text(item.first), item.second);
        }
        board_top(r, y);
        return;
    }
    if (picker_storage && settings.page == Page::DeviceInfo && (picker_open || picker_closing())) {
        storage_top(r, y);
        return;
    }
    if (settings.page == Page::GameInfo) {
        game_info_top(r, y);
        return;
    }
    if (settings.page == Page::ShaderPicker) {
        render_shader_preview(r, y);
        return;
    }
    if (settings.page == Page::Homebrew) {
        homebrew_top(r, y);
        return;
    }
    if (settings.page == Page::Album && album_viewing) {
        album_top(r, y);
        return;
    }
    if (settings.page == Page::Photo) {
        photo_top(r, y);
        return;
    }
    if (settings.page == Page::Rewind) {
        rewind_top(r, y);
        return;
    }
    // Classic keeps its page identity independent of row focus.
    std::string title = "Settings";
    SettingsIcon symbol = SettingsIcon::System;
    Page page = settings.page == Page::Confirm ? confirm_return : settings.page;
    switch (page) {
    case Page::MenuSounds:
        title = "Sounds & music";
        symbol = SettingsIcon::Volume;
        break;
    case Page::Haptics:
        title = "Vibration";
        symbol = SettingsIcon::Vibrate;
        break;
    case Page::Motion:
        title = "Animations";
        symbol = SettingsIcon::Spark;
        break;
    case Page::Colours:
        colours_top(r, y);
        return;
    case Page::BatteryHealth:
        battery_top(r, y);
        return;
    case Page::StickCalibration:
        stick_top(r, y);
        return;
    case Page::Profiles:
        profiles_top(r, y);
        return;
    case Page::ProfileEdit:
        profile_edit_top(r, y);
        return;
    case Page::PinPad:
        pin_top(r, y);
        return;
    case Page::ProfileGames:
        profile_games_top(r, y);
        return;
    case Page::ProfileGameRules:
        profile_game_rules_top(r, y);
        return;
    case Page::ProfileChoose:
        profile_choose_top(r, y);
        return;
    case Page::Appearance:
        title = "Theme";
        symbol = SettingsIcon::Display;
        break;
    case Page::DisplayOptions:
        title = "Display";
        symbol = SettingsIcon::Sun;
        break;
    case Page::Display:
        title = "Screen brightness";
        symbol = SettingsIcon::Sun;
        break;
    case Page::Power:
        title = "Power";
        symbol = SettingsIcon::Power;
        break;
    case Page::LibraryOptions:
    case Page::Homebrew:
        title = "Library";
        symbol = SettingsIcon::Library;
        break;
    case Page::Scraper:
    case Page::GameArtwork:
        title = "Artwork";
        symbol = SettingsIcon::Art;
        break;
    case Page::Achievements:
        title = "RetroAchievements";
        symbol = SettingsIcon::Spark;
        break;
    case Page::Album:
        title = "Album";
        symbol = SettingsIcon::Art;
        break;
    case Page::Files:
        title = "Files";
        symbol = SettingsIcon::Library;
        break;
    case Page::Keyboard:
        title = edit_field == 21                       ? "Edit Home"
                : edit_field == 8 || edit_field == 9   ? "Profiles"
                : edit_field == 10                     ? "DS name"
                : edit_field == 7                      ? "Your name"
                : edit_field == 5                      ? "DS nickname"
                : edit_field == 2                      ? "Connectivity"
                : edit_field == 3                      ? "Artwork"
                : edit_field == 4                      ? "Search"
                : edit_field == 11                     ? "Games"
                : edit_field == 6                      ? "Cheats"
                : edit_field == 12 || edit_field == 13 ? "RetroAchievements"
                : edit_field >= 14 && edit_field <= 19 ? "Files"
                                                       : "ScreenScraper";
        symbol = edit_field == 2                                           ? SettingsIcon::Wifi
                 : edit_field == 6 || edit_field == 12 || edit_field == 13 ? SettingsIcon::Spark
                 : edit_field == 7                                         ? SettingsIcon::Type
                                                                           : SettingsIcon::Art;
        break;
    case Page::Microphone:
        title = "Test microphone";
        symbol = SettingsIcon::Volume;
        break;
    case Page::Sound:
        title = "Sound";
        symbol = SettingsIcon::Volume;
        break;
    case Page::Network:
    case Page::Wifi:
    case Page::Bluetooth:
        title = "Connectivity";
        symbol = SettingsIcon::Wifi;
        break;
    case Page::Timezone:
        title = "Timezone";
        symbol = SettingsIcon::Clock;
        break;
    case Page::System:
    case Page::DeviceInfo:
    case Page::Maintenance:
        title = "System";
        break;
    case Page::SaveGallery:
        title = gallery_title();
        symbol = gallery_icon();
        break;
    case Page::PortFiles:
        title = beam_files ? "Beam" : "Add game files";
        symbol = SettingsIcon::Load;
        break;
    case Page::DSControls:
        title = "DS controls";
        symbol = SettingsIcon::Controller;
        break;
    case Page::PlayTogether:
        title = "Play together";
        symbol = SettingsIcon::Wifi;
        break;
    case Page::Nearby:
        title = "Nearby";
        symbol = SettingsIcon::Wifi;
        break;
    case Page::Passport:
        title = "CORE Passport";
        symbol = SettingsIcon::Book;
        break;
    case Page::Statistics:
        title = "Statistics";
        symbol = SettingsIcon::Clock;
        break;
    case Page::Journal:
        title = "Journal";
        symbol = SettingsIcon::Clock;
        break;
    case Page::Controls:
        title = "Controls";
        symbol = SettingsIcon::Controller;
        break;
    case Page::GameOptions:
        title = "Game options";
        symbol = SettingsIcon::Cartridge;
        break;
    case Page::Graphics:
    case Page::PlayGraphics:
        title = "Graphics";
        symbol = SettingsIcon::Display;
        break;
    case Page::SystemDefaults:
        title = "System defaults";
        symbol = SettingsIcon::Cartridge;
        break;
    case Page::StartingGames:
        title = "Starting games";
        symbol = SettingsIcon::Play;
        break;
    case Page::GameAddons:
        title = addons_heading();
        symbol = SettingsIcon::Cartridge;
        break;
    case Page::EmulatorOptions:
        title = std::string(core_names[active_engine()]) + " settings";
        symbol = SettingsIcon::Cartridge;
        break;
    case Page::Cheats:
        title = "Cheats";
        symbol = SettingsIcon::Spark;
        break;
    case Page::QuickMenu:
    case Page::ApplyShader:
        title = "Game menu";
        symbol = SettingsIcon::Controller;
        break;
    default:
        break;
    }
    if (page == Page::Cheats) {
        cheats_top(r, y);
        return;
    }
    if (page == Page::GameSwitcher && !switch_games.empty()) {
        // In the game menu the game's name takes the card's lower part, so the words sit above it.
        const int dy = o.game_menu ? 24 : 72;
        settings_card(r, 24, y + top_card_y, 592, top_card_h);
        const auto& game = switch_games[std::min(settings.focus, int(switch_games.size()) - 1)];
        if (!cover_art(r, folder_for_game(game) / "box.bmp", {46, y + 104 + dy, 174, 174}, true)) {
            game_icon(r, game, 89, y + 147 + dy, 88);
        }
        label(r,
              home_switcher         ? std::string(system_info(game.system).name)
              : settings.focus == 0 ? "Resume"
                                    : "Switch game",
              246, y + 103 + dy, 18, "accent", 344);
        raw_wrapped(r, library_title(game.title), 246, y + 139 + dy, 26, 344, 2);
        if (!home_switcher) {
            wrapped(r, save_tiles_shown() ? "Your current game is saved before switching." : save_slots_note(), 246,
                    y + 222 + dy, 16, 344, 2);
        }
        if (!menu_status["message"].empty()) {
            wrapped(r, menu_status["message"], 40, o.game_menu ? y + 318 : y + 420, 16, 560, 2);
        }
        return;
    }
    if (page == Page::MenuSounds) {
        settings_card(r, 24, y + top_card_y, 592, top_card_h);
        ui_icon(r, settings.focus >= 2 && settings.focus <= 3 ? SettingsIcon::Spark : SettingsIcon::Volume, 320,
                y + 186, 48, "accent");
        centered(r, "A little handheld magic", y + 231, 2, "ink");
        std::string note =
            settings.focus >= 2 && settings.focus <= 3
                ? (preferences.menu_music
                       ? (sounds.error.empty() ? "A soft tune plays while you browse. It fades out when a game starts."
                                               : sounds.error)
                       : "Turn on menu music for a soft tune while you browse.")
            : preferences.menu_sounds
                ? (sounds.error.empty() ? "Playful sounds for browsing, choosing and starting games." : sounds.error)
                : "Turn on menu sounds to hear the previews.";
        wrapped(r, note, 52, y + 284, 20, 536, 3);
        return;
    }
    if (page == Page::Haptics) {
        settings_card(r, 24, y + top_card_y, 592, top_card_h);
        ui_icon(r, SettingsIcon::Vibrate, 320, y + 186, 48, "accent");
        const bool games = settings.focus == 3 || settings.focus == 4;
        centered(r, games ? "Feel the game" : "Feel every move", y + 231, 2, "ink");
        std::string note =
            !haptics.available() ? "No vibration motor was found on this device."
            : games              ? (preferences.game_rumble
                                        ? "Rumble Pak games on DS, rumble cartridges on Game Boy and Game Boy Advance."
                                        : "Turn on game rumble for games made for a rumble accessory.")
            : !preferences.menu_haptics ? "Turn on menu haptics to feel the menus."
            : settings.focus == 2
                ? (preferences.button_haptics ? "Buttons and touch both tap back. Turn this off to feel touch only."
                                              : "Only touch taps back. Buttons, the stick and the D-pad stay still.")
                : "A light tap for every move, a firmer one when you choose, open or save.";
        wrapped(r, note, 52, y + 284, 20, 536, 3);
        return;
    }
    if (page == Page::Album) {
        album_top(r, y);
        return;
    }
    if (page == Page::Files) {
        files_top(r, y);
        return;
    }
    if (page == Page::SaveGallery) {
        settings_card(r, 24, y + top_card_y, 592, top_card_h);
        auto key = std::to_string(settings.focus);
        const bool occupied = slot_occupied(settings.focus);
        if (!media.draw(r, slots["image_" + key], {40, y + 116, 320, 240}, false)) {
            ui_icon(r, gallery_icon(), 200, y + 232, 70, "muted");
        }
        label(r,
              settings.focus == auto_slot ? locale.text("Auto-save")
                                          : locale.text("Slot") + " " + std::to_string(settings.focus + 1),
              388, y + 134, 28, "ink", 208);
        raw_label(r, core_names[gallery_core], 388, y + 185, 20, "accent", 208);
        raw_wrapped(r, occupied ? slots["slot_" + key] : locale.text("Empty slot"), 388, y + 231, 20, 208, 2);
        wrapped(r, slot_hint(occupied), 388, y + 284, 16, 208, 5);
        wrapped(r, o.game_menu ? menu_status["message"] : device_status["message"], 36, y + 392, 16, 568, 2);
        return;
    }
    if (page == Page::Microphone) {
        round_rect(r, 24, y + top_card_y, 592, top_card_h, 12, "panel");
        ui_icon(r, SettingsIcon::Volume, 320, y + 167, 52, "accent");
        centered(r, "Test microphone", y + 224, 2, "ink");
        wrapped(r, "Blow or speak into the microphone. Watch the level rise, then fall when you stop.", 54, y + 277, 22,
                532, 4);
        return;
    }
    if (page == Page::PlayTogether) {
        play_together_top(r, y);
        return;
    }
    if (page == Page::Nearby) {
        nearby_top(r, y);
        return;
    }
    const bool wireless_locked = kid_locked() && !active_profile().allow_wireless;
    const char* online_hint = wireless_locked
                                  ? "Not on this profile"
                                  : "Choose a service, then connect from the game's Nintendo WFC menu over Wi-Fi.";
    if (page == Page::DSControls) {
        round_rect(r, 24, y + top_card_y, 592, top_card_h, 12, "panel");
        ui_icon(r, SettingsIcon::Controller, 320, y + 148, 48, "accent");
        centered(r, "DS controls", y + 203, 2, "ink");
        wrapped(
            r,
            !ds_supported() ? "Use the engine's native controls for microphone and DS settings."
            : settings.focus == 5
                ? online_hint
                : "Real microphone is enabled by default. Blow and lid actions return to the game for two seconds. Language changes apply after restarting.",
            54, y + 264, 22, 532, 5);
        return;
    }
    if (page == Page::PortFiles) {
        port_files_top(r, y);
        return;
    }
    if (page == Page::Passport) {
        passport_top(r, y);
        return;
    }
    if (page == Page::Statistics) {
        playtime_top(r, y);
        return;
    }
    if (page == Page::Journal) {
        journal_top(r, y);
        return;
    }
    if (page == Page::Maintenance) {
        if (update_stage() != UpdateStage::None) {
            update_card(r, y);
            return;
        }
        ui_icon(r, SettingsIcon::System, 320, y + 112, 40, "accent");
        centered(r, "Updates & recovery", y + 157, 2, "ink");
        round_rect(r, 32, y + 211, 576, 177, 12, "panel");
        label(r, "Installed version", 52, y + 226, 16, "muted", 530);
        raw_label(r, o.app.empty() ? "Development" : o.app.filename().string(), 52, y + 251, 20, "ink", 530);
        std::string message =
            update_status["message"].empty() ? "Check for updates when you are ready." : update_status["message"];
        // Errors and notices are toasts (toast_screen.hpp); the card keeps what is under way.
        if (worker_action.rfind("device.update-", 0) != 0 && !device_status["message"].empty() &&
            device_status["state"] != "error") {
            message = device_status["message"];
        }
        wrapped(r, message, 52, y + 288, 20, 530, 3);
        int progress = std::clamp(std::atoi(update_status["progress"].c_str()), 0, 100);
        bool busy = worker > 0 && worker_action.rfind("device.update-", 0) == 0;
        if (busy) {
            round_rect(r, 52, y + 367, 494, 6, 3, "slot");
            round_rect(r, 52, y + 367, std::max(3, 494 * progress / 100), 6, 3, "accent");
            raw_label(r, std::to_string(progress) + "%", 552, y + 354, 16, "muted", 48);
        }
        if (!update_status["version"].empty()) {
            raw_label(r, update_status["version"], 52, y + 408, 20, "accent", 530);
        }
        return;
    }
    // The DSi's top screen: a tinted note about where you are, with the
    // shoulder buttons as tabs in the lower corners when they do something.
    const bool zone = page == Page::Timezone && !timezones.empty();
    const std::string focused_zone =
        zone ? timezones[size_t(std::clamp(settings.focus, 0, int(timezones.size()) - 1))] : "";
    // Pages that draw a card or prompt inside the note keep their words near its top.
    const bool crowded = page == Page::Network || page == Page::Wifi || page == Page::Bluetooth ||
                         page == Page::Homebrew || page == Page::GameArtwork ||
                         (page == Page::Keyboard && edit_field == 3) ||
                         (settings.page == Page::Controls && control_capture);
    // Work under way stays in the note; errors and notices are toasts on the lower screen (toast_screen.hpp).
    std::string message;
    if (o.game_menu && menu_status["state"] == "busy") {
        message = menu_status["message"];
    } else if (page == Page::GameOptions && game_play_row() >= 0 && ds_supported()) {
        if (settings.focus == game_play_row()) {
            message = online_hint;
        } else if (settings.focus < game_play_row() && !wireless_locked && !picker_open) {
            message = "For Nintendo WFC games, scroll down to Online play.";
        }
    } else if (settings.page == Page::Graphics) {
        static const char* hints[] = {
            "True 3D resolution. 3x balances quality and speed; 5x is experimental.",
            "Smooth combines 3D samples at the panel resolution. 2D artwork stays crisp.",
            "Adaptive renders heavy 3D scenes at native for a few seconds to hold 60 fps. Applies during play.",
            "Resamples 2D art, text and menus. Crisp smooths pixel steps. HD rebuilds edges on both screens. HD soft also smooths shading. These work alongside 3D scaling.",
            "Screen filters change the final picture, including 2D artwork.",
            "Keep off for smooth motion. Skipping display frames can help demanding games.",
            "Every DS pixel the same size on the panel. Fit leaves a border, Fill crops the edges. Applies at the next start.",
            "The renderer currently running. Graphics changes apply during play.",
            "Save a checkpoint and restart with your chosen graphics settings."};
        message = hints[std::clamp(settings.focus, 0, 8)];
    } else if (settings.page == Page::EmulatorOptions) {
        if (settings.focus == list_count() - 1) {
            message = "Restart from the title screen. In-game saves and save slots are kept.";
        } else if (settings.focus == list_count() - 2) {
            message = locale.text("Microphone, simulated blowing, lid and DS language.");
            if (ds_supported() && !wireless_locked) {
                message += " " + locale.text("Online play");
            }
        } else if (settings.focus == 0) {
            message = "Counts emulated game frames. Changes immediately.";
        } else if (settings.focus == 1) {
            message = "Changes immediately. Map a button in Controls for quick access.";
        } else if (settings.focus == 2) {
            message = "Applies immediately. Higher clocks use more battery.";
        } else if (settings.focus == 3) {
            message = "3D rendering automatically uses worker threads.";
        } else if (settings.focus == 4 && experimental_game()) {
            message = "Higher resolution costs GPU time. Changes apply during play; Native uses software rendering.";
        } else if (settings.focus == 4) {
            message = "This emulator uses native resolution. No resolution switch is available.";
        } else if (settings.focus == 5) {
            message = emulator_option_enabled(5)
                          ? "Off gives smooth motion. Skipping frames can help speed. Restart to apply."
                          : "This emulator does not expose a frameskip setting.";
        } else {
            message = "Save & restart keeps your checkpoint and applies pending settings.";
        }
    } else if (settings.page == Page::StartingGames) {
        message = settings.focus == 0   ? "Every system without a choice of its own below. Ask each time lets you "
                                          "pick when a game with a checkpoint starts."
                  : settings.focus == 1 ? "Keeps a checkpoint when you return home, so the game can continue later."
                                        : "This system's own choice. Default follows When a game starts.";
    } else if (settings.page == Page::Controls && settings.focus == 0 && model.games.empty()) {
        message = "Per-game controls appear once a game is in your library.";
    } else if (settings.page == Page::Controls && !control_capture &&
               controls_action_of(controls_row_at(settings.focus)) == 1) {
        message = "Saves the same checkpoint as the game menu, without opening it.";
    } else if (settings.page == Page::Controls && !control_capture &&
               controls_action_of(controls_row_at(settings.focus)) == 2) {
        message = "While playing, hold the button for half a second to load.";
    } else if (settings.page == Page::LibraryOptions) {
        if (backup_requested && worker_action == "device.library") {
            if (worker > 0) {
                message = "Backing up your saves…";
            } else if (device_status["state"] != "error" && !device_status["message"].empty()) {
                message = device_status["message"];
            }
        }
        if (message.empty()) {
            const int row = library_row(settings.focus);
            if (row == 10) {
                message = "Looks through your games card again. It also runs by itself when games change.";
            } else if (row == 11) {
                message = "What each system's games share until a game says otherwise: bezel, screen, shader.";
            } else if (row == 9) {
                message = "Adds Game Boy and Game Boy Advance games: Games then opens a Systems page.";
            } else if (row == 12) {
                message = "All games: every game in one list, sorted by name. Y narrows it to one system.";
            } else if (row == 8) {
                message = "Copies every save and checkpoint into one zip in userdata/exports.";
            } else if (row == 1) {
                message = "Where covers and titles come from.";
            } else if (row == 2) {
                message = "Continue where you left off, start over, or ask each time: for all games, or one system.";
            } else if (row == 13) {
                message = "Earn achievements from retroachievements.org while you play.";
            }
        }
    } else if (page == Page::Achievements) {
        if (worker > 0 && worker_action == "achievements.login") {
            message = "Signing in…";
        } else if (worker > 0 && worker_action == "achievements.logout") {
            message = "Signing out…";
        } else if (settings.focus == 1 && achievements_status["state"] != "error") {
            message = achievements_status["message"];
        }
    } else if (page == Page::Scraper || page == Page::GameArtwork) {
        if (service["state"] == "scraping") {
            message = service["completed"] + " / " + service["total"] + " games";
        } else if (page == Page::Scraper && service["state"] == "error") {
            message.clear();
        } else {
            message = page == Page::GameArtwork ? artwork_result["message"] : service["message"];
        }
    }
    if (message.empty()) {
        message =
            zone ? offset_text(zone_offset(focused_zone)) + "  ·  " + zone_time(focused_zone) : settings_tip(page);
    }
    // The icon and title (and the tip under them, when there is one) centred in the card; the crowded pages
    // keep the words at the top, over what they draw below.
    const bool network = page == Page::Network || page == Page::Wifi || page == Page::Bluetooth;
    const bool titled = o.game_menu && !model.games.empty(); // the game's name takes the card's lower part
    if (world_visible() && !zone && !crowded && !o.game_menu && preferences.background &&
        media.ready(r, world().scene)) {
        const auto& pack = world();
        // Let the subject and its caption carry the contrast on detailed scenes.
        const int strength = pack.finish == World::Finish::Terminal ? 122
                             : pack.finish == World::Finish::LCD    ? 255
                                                                    : 194;
        media.draw(r, pack.scene, {0, y + 48, 640, 432}, false, strength, true);
        const auto& screen = world_screen();
        const int row = settings.focus;
        if (settings.page == page && row >= 0 && row < list_count()) {
            switch (page) {
            case Page::Controls:
                title = controls_row_name(row);
                break;
            case Page::Power:
                title = power_titles[power_rows[size_t(row)]];
                break;
            case Page::MenuSounds:
                title = audio_titles[row];
                break;
            case Page::Haptics:
                title = haptic_titles[row];
                break;
            case Page::DisplayOptions:
                title = row == 0 ? "Screen brightness" : row == 1 ? "Touch indicator" : "Touch gestures";
                break;
            case Page::Sound:
                title = row == 0                 ? "Volume"
                        : row == 1               ? (hardware.volume_percent ? "Mute" : "Unmute")
                        : row == 2               ? "Test microphone"
                        : row == 3               ? "Sounds & music"
                        : row == 4               ? "Vibration"
                        : row == sound_toy_row() ? "Sound toy"
                                                 : "Play with the lid closed";
                break;
            default:
                break;
            }
        }
        if (page == Page::Motion && row >= 0 && row < 4) {
            title = motion_titles[row];
        }
        const auto heading = page == Page::System ? locale.text(system_row_name(row)) : locale.text(title);
        if (pack.lite && !network && settings.page != Page::Confirm && !world_gallery()) {
            return lite_detail(r, y, heading, locale.text(message));
        }
        if (screen.layout != ScreenLayout::Native) {
            world_summary(r, y, symbol, heading, message);
            return;
        }
        const int cx = pack.icon_x, cy = y + (pack.glass ? 174 : pack.icon_y);
        const int size = pack.glass ? 126 : pack.icon_size;
        if (pack.glass) {
            world_orb(r, cx - size / 2, cy - size / 2, size, true);
        } else {
            round_rect(r, cx - size / 2 - 6, cy - size / 2 - 6, size + 12, size + 12, 6, "panel");
        }
        ui_icon(r, symbol, cx, cy, pack.glass ? 68 : size - 4, "accent");
        if (message.empty()) {
            world_caption(r, y, heading);
        } else {
            world_case(r, {24, y + 302, 592, 154}, false, false);
            centered_wrapped(r, heading, y + 318, 24, 540, 1, "ink");
            centered_wrapped(r, locale.text(message), y + 357, 20, 528, 3, "ink");
        }
        return;
    }
    const int note_y = network ? y + 24 : crowded ? y + 8 : titled ? y + 72 : message.empty() ? y + 128 : y + 96;
    dsi_note(r, note_y, y, symbol,
             zone                   ? timezone_place(focused_zone)
             : page == Page::System ? locale.text(system_row_name(settings.focus))
                                    : locale.text(title));
    if (zone) {
        const auto [previous, next] = timezone_neighbours();
        if (!previous.empty()) {
            shoulder_tab(r, y, false, "L", previous);
        }
        if (!next.empty()) {
            shoulder_tab(r, y, true, "R", next);
        }
    }
    if ((page == Page::GameArtwork || (page == Page::Keyboard && edit_field == 3)) && !model.games.empty()) {
        auto name = game_title(model.selected);
        int name_width = std::min(576, label_width(name, 20));
        label(r, name, 320 - name_width / 2, y + 326, 20, "ink", 576);
    }
    if (page == Page::Network || page == Page::Wifi) {
        network_status_card(r, y);
    }
    if (settings.page == Page::Controls && control_capture) {
        const std::string prompt =
            capture_logical == 13   ? std::string("Press a button for saving")
            : capture_logical == 14 ? std::string("Press a button for loading")
                                    : "Press a button for " + (capture_logical == 12 ? std::string("fast-forward")
                                                                                     : control_title(capture_logical));
        label(r, prompt, 320 - label_width(prompt, 20) / 2, y + 328, 20, "ink", 584);
        key_hints(r, 320, y + 371, {{"Anbernic", "Cancel"}}, 0);
    }
    if (!message.empty()) {
        centered_wrapped(r, locale.text(message), note_y + 196, 20, 528, 3, "ink");
    }
}

void App::network_status_card(SDL_Renderer* r, int y) {
    const bool connected = device_status["wifi_connected"] == "1", radio = device_status["wifi"] == "1",
               busy = network_busy(), failed = !busy && device_status["state"] == "error";
    // wpa_supplicant joining or looking for a saved network by itself (at boot, after Wi-Fi on): runtime/wpa_wifi.py
    const bool joining = !busy && !connected && radio && !device_status["wifi_joining"].empty(),
               looking = !busy && !connected && !joining && radio && device_status["wifi_looking"] == "1";
    const int left = 40, width = 560, height = 116, top = y + top_card_y + top_card_h - 16 - height;
    const Color green = preferences.dark ? Color{36, 128, 76} : Color{44, 160, 92}, white{255, 255, 255};
    const Color tone = busy || joining ? theme.at("accent") : green;
    const bool lit = busy || connected || joining;
    alpha_round(r, left, top + 4, width, height, 16, shadow_colour(), preferences.dark ? 60 : 22);
    if (lit) {
        glossy_pill(r, left, top, width, height, 16, tone);
    } else {
        round_rect(r, left, top, width, height, 16, "line");
        round_rect(r, left + 1, top + 1, width - 2, height - 2, 15, failed ? "focus" : "panel");
    }
    const Color ink = lit ? white : theme.at("ink"), soft = lit ? blend(white, tone, 22) : theme.at("muted");
    // The badge on the left: a spinner, signal bars, or the radio glyph.
    const int bx = left + 54, by = top + height / 2;
    fill_round(r, bx - 30, by - 30, 60, 60, 30, lit ? blend(tone, white, 18) : theme.at("slot"));
    if (busy || joining || looking) {
        feedback_arc(r, bx, by, 19, preferences.animations ? (s.GetTicks() % 1400) / 1400.0 : 0, .7,
                     lit ? white : theme.at("accent"), 255, 3);
    } else if (connected) {
        int signal = device_status["wifi_signal"].empty() ? -1 : std::atoi(device_status["wifi_signal"].c_str());
        if (probed_signal >= 0) {
            signal = probed_signal;
        }
        const int level = signal >= 67 ? 3 : signal >= 34 ? 2 : signal > 0 ? 1 : 0;
        for (int i = 0; i < 4; i++) {
            const int h = 8 + i * 6;
            fill_round(r, bx - 16 + i * 9, by + 12 - h, 6, h, 2, i <= level ? white : blend(green, white, 45));
        }
    } else {
        if (!world_visible() || !world_icon(r, "wifi", bx - 15, by - 15, 30)) {
            draw_settings_icon(s, r, SettingsIcon::Wifi, bx, by, 30, theme.at(radio ? "accent" : "muted"));
        }
        if (!radio) {
            color(r, "muted");
            for (int w = 0; w < 3; w++) {
                s.RenderDrawLine(r, bx - 16 + w, by - 16, bx + 14 + w, by + 16);
            }
        }
    }
    const int tx = left + 104;
    std::string headline, detail, extra;
    bool translate_headline = true;
    if (busy) {
        headline = worker_action == "device.scan"      ? "Looking for networks…"
                   : worker_action == "device.wifi-on" ? "Turning Wi-Fi on…"
                   : worker_action == "device.bt-on"   ? "Turning Bluetooth on…"
                   : worker_action == "device.bt-off"  ? "Turning Bluetooth off…"
                   : worker_action == "device.bt-scan" ? "Looking for devices…"
                   : worker_action == "device.bt-pair" || worker_action == "device.bt-forget" ||
                           worker_action == "device.usb-on" || worker_action == "device.usb-off"
                       ? "Working…"
                   : worker_action == "device.homebrew-get" ? "Downloading…"
                   : worker_action == "device.wifi-off"
                       ? "Turning Wi-Fi off…"
                       : locale.text("Connecting to") + " " +
                             (network_id.empty() ? device_status["connection"] : network_id) + "…";
        translate_headline = worker_action != "device.connect";
        detail = locale.text("This can take a few seconds");
    } else if (connected) {
        headline = device_status["connection"];
        translate_headline = false;
        detail = device_status["ip"].empty() ? locale.text("Waiting for an address…")
                                             : locale.text("IP address") + "  " + device_status["ip"];
        int signal = device_status["wifi_signal"].empty() ? -1 : std::atoi(device_status["wifi_signal"].c_str());
        if (probed_signal >= 0) {
            signal = probed_signal;
        }
        if (signal >= 0) {
            extra = locale.text("Signal") + "  " + std::to_string(signal) + "%";
        }
    } else if (joining) {
        headline = locale.text("Connecting to") + " " + device_status["wifi_joining"] + "…";
        translate_headline = false;
        detail = locale.text("This can take a few seconds");
    } else if (failed) {
        headline = "Could not connect";
        detail = device_status["message"];
    } else if (!radio) {
        headline = "Wi-Fi is off";
        detail = device_status["wifi_supported"] == "0" ? device_status["wifi_reason"]
                                                        : locale.text("Turn it on to find networks");
    } else if (looking) {
        headline = "Looking for networks…";
        detail = locale.text("Choose a network from the list");
    } else {
        headline = "Not connected";
        detail = locale.text("Choose a network from the list");
    }
    raw_label_colour(r, translate_headline ? locale.text(headline) : headline, tx, top + 22, 26, ink, width - 120);
    raw_label_colour(r, detail, tx, top + 60, 18, soft, width - 120);
    if (!extra.empty()) {
        raw_label_colour(r, extra, tx, top + 86, 16, soft, width - 120);
    }
}

void App::settings_bottom(SDL_Renderer* r, int y) {
    if (lite_settings()) {
        return lite_panel(r, y, true);
    }
    if (settings.page == Page::Photo) {
        photo_bottom(r, y);
        return;
    }
    if (settings.page == Page::Rewind) {
        rewind_bottom(r, y);
        return;
    }
    if (settings.page == Page::Album && album_viewing) {
        // The picture's lower screen where it was taken; a single-screen picture leaves this panel dark.
        s.SetRenderDrawColor(r, 0, 0, 0, 255);
        SDL_Rect all{0, y, 640, 480};
        s.RenderFillRect(r, &all);
        media.draw(r, o.data / "session/album-view-bottom.bmp", {0, y, 640, 480});
        key_hints(r, 320, y + 452, {{"A", "Photo mode"}, {"B", "Back"}}, 0, 16, 280);
        return;
    }
    rect(r, 0, y, 640, 480, "background");
    pattern(r, y, 480, true);
    if (settings.page == Page::PortFiles && beam_files) {
        return beam_transfer_bottom(r, y);
    }
    if (world_board()) {
        board_draw(r, y);
        return;
    }
    if (o.game_menu && menu_status["state"] == "busy") {
        feedback_arc(r, 320, y + 195, 30, preferences.animations ? (s.GetTicks() % 1600) / 1600.0 : 0, .72,
                     theme.at("accent"), 255, 3);
        ui_icon(r, SettingsIcon::Save, 320, y + 195, 25, "accent");
        wrapped(r, menu_status["message"].empty() ? "Saving your progress…" : menu_status["message"], 72, y + 257, 26,
                496, 3);
        centered(r, "Please keep your handheld on", y + 371, 1, "muted");
        return;
    }
    if (settings.page == Page::GameInfo) {
        game_info_bottom(r, y);
        return;
    }
    if (settings.page == Page::Passport) {
        passport_bottom(r, y);
        return;
    }
    if (settings.page == Page::Statistics) {
        playtime_bottom(r, y);
        return;
    }
    if (settings.page == Page::BatteryHealth) {
        battery_bottom(r, y);
        return;
    }
    if (settings.page == Page::GameSwitcher) {
        sync_list();
        settings_header(r, y, "Game switcher");
        SDL_Rect clip{20, y + list_top, 575, list_height};
        s.RenderSetClipRect(r, &clip);
        visible_rows(list_count(), [&](int i, int top, const char*) {
            int row = y + list_top + top;
            if (i == int(switch_games.size())) {
                list_row(r, y, i, "Game menu");
                return;
            }
            int x = 24;
            bool selected = settings.focus == i;
            move_element(uint32_t(i), x, row, 566, 66, selected, list_top, list_top + list_height, 24, 590);
            settings_card(r, x, row, 566, 66, selected); // the same card as every other list
            const bool ticket = world_visible() && world_screen().layout == ScreenLayout::Ticket;
            const int text_x = x + (ticket ? 20 : 76);
            game_icon(r, switch_games[i], x + (ticket ? 504 : 14), row + 9, 48);
            raw_label(r, library_title(switch_games[i].title), text_x, row + 6, 22, "ink", 464);
            // In a game the first is the one playing; from the launcher every row is a recent game, by system.
            label(r,
                  home_switcher ? std::string(system_info(switch_games[i].system).name)
                  : i == 0      ? "Resume"
                                : "Switch game",
                  text_x, row + 38, 14, selected ? "accent" : "muted", 464);
        });
        s.RenderSetClipRect(r, nullptr);
        list_scrollbar(r, y);
        return;
    }
    if (settings.page == Page::ShaderPicker) {
        render_shader_carousel(r, y);
        return;
    }
    if (settings.page == Page::Files) {
        files_bottom(r, y); // its own desktop-style layout
        return;
    }
    sync_list();
    int count = list_count();
    if (world_visible() && !count && settings.page == Page::Album) {
        settings_header(r, y, "Album");
        world_case(r, {64, y + 138, 512, 192}, false, false);
        ui_icon(r, SettingsIcon::Art, 320, y + 198, 64, "accent");
        centered_wrapped(r, locale.text("No screenshots yet"), y + 252, 22, 472, 2, "ink");
        return;
    }
    // Pages that keep their header and controls while their list is empty.
    if (count > 0 || settings.page == Page::Wifi || settings.page == Page::Bluetooth ||
        settings.page == Page::Homebrew || settings.page == Page::Cheats || settings.page == Page::ProfileGames ||
        settings.page == Page::Files) {
        std::string title = settings.page == Page::Graphics || settings.page == Page::PlayGraphics ? "Graphics"
                            : settings.page == Page::SystemDefaults                                ? "System defaults"
                            : settings.page == Page::StartingGames                                 ? "Starting games"
                            : settings.page == Page::GameAddons                                    ? "Updates & mods"
                            : settings.page == Page::ProfileGames                                  ? "Games"
                            : settings.page == Page::ProfileGameRules                              ? "Visible to…"
                            : settings.page == Page::Cheats                                        ? cheats_title()
                            : settings.page == Page::Sound                                         ? "Sound"
                            : settings.page == Page::MenuSounds                                    ? "Sounds & music"
                            : settings.page == Page::Haptics                                       ? "Vibration"
                            : settings.page == Page::SaveGallery                                   ? gallery_title()
                            : settings.page == Page::PortFiles       ? (beam_files ? "Beam" : "Add game files")
                            : settings.page == Page::DSControls      ? "DS controls"
                            : settings.page == Page::PlayTogether    ? "Play together"
                            : settings.page == Page::Nearby          ? "Nearby"
                            : settings.page == Page::Settings        ? "Settings"
                            : settings.page == Page::Appearance      ? "Theme"
                            : settings.page == Page::DisplayOptions  ? "Display"
                            : settings.page == Page::Power           ? "Power"
                            : settings.page == Page::LibraryOptions  ? "Library"
                            : settings.page == Page::GameOptions     ? "Game options"
                            : settings.page == Page::System          ? "System"
                            : settings.page == Page::Network         ? "Connectivity"
                            : settings.page == Page::Wifi            ? "Available networks"
                            : settings.page == Page::Bluetooth       ? "Bluetooth devices"
                            : settings.page == Page::Homebrew        ? "Homebrew"
                            : settings.page == Page::Timezone        ? "Timezone"
                            : settings.page == Page::ShaderPicker    ? "Shaders"
                            : settings.page == Page::EmulatorOptions ? "Emulator settings"
                            : (settings.page == Page::Scraper || settings.page == Page::GameArtwork) ? "Artwork"
                            : settings.page == Page::Achievements     ? "RetroAchievements"
                            : settings.page == Page::Album            ? "Album"
                            : settings.page == Page::Journal          ? "Journal"
                            : settings.page == Page::Files            ? "Files"
                            : settings.page == Page::DeviceInfo       ? "Device information"
                            : settings.page == Page::Controls         ? "Controls"
                            : settings.page == Page::StickCalibration ? "Stick calibration"
                                                                      : "Updates & recovery";
        if (settings.page == Page::Timezone) {
            title = timezone_title();
        }
        if (settings.page == Page::ProfileEdit && edited_profile()) {
            title = edited_profile()->name;
        }
        settings_header(r, y, title,
                        settings.page == Page::Cheats         ? cheat_tabs_left() - 88 - 16
                        : settings.page == Page::Homebrew     ? 616 - int(homebrew_shelves().size()) * 72 - 88 - 16
                        : settings.page == Page::ProfileGames ? games_pill_x[0] - 88 - 16
                        : settings.page == Page::Timezone     ? 600 - 88
                                                              : 475,
                        settings.page != Page::Cheats && settings.page != Page::ProfileEdit); // names are data
        if (settings.page == Page::Cheats) {
            cheat_header(r, y);
        }
        if (settings.page == Page::ProfileGames) {
            profile_games_header(r, y);
        }
        if (settings.page == Page::Homebrew) {
            // the shelves as tabs, L and R between them (the Cheats page's strip)
            std::vector<std::string> names;
            int selected = 0;
            for (const auto& id : homebrew_shelves()) {
                if (id == homebrew_system) {
                    selected = int(names.size());
                }
                names.push_back(id == "nds" ? "DS" : id == "gba" ? "GBA" : "NES");
            }
            tab_strip(r, 616 - int(names.size()) * 72, y + 77, 72, names, selected);
        }
        if (settings.page == Page::Wifi || settings.page == Page::Bluetooth) {
            secondary_button(r, 476, y + 24, 150, 42, 12,
                             pointer_down && contact_x >= 476 && contact_y >= 24 && contact_y <= 66);
            ui_icon(r, SettingsIcon::Refresh, 498, y + 45, 18, "accent");
            label(r, "Scan", 518, y + 34, 20, "accent", 91);
        }
        if (settings.page == Page::ShaderPicker) {
            secondary_button(r, 368, y + 24, 120, 42, 12,
                             pointer_down && contact_x >= 368 && contact_x <= 488 && contact_y >= 24 &&
                                 contact_y <= 66);
            ui_icon(r, SettingsIcon::Art, 386, y + 45, 18, "accent");
            label(r, "Scene", 403, y + 35, 17, "ink", 74);
            secondary_button(r, 496, y + 24, 128, 42, 12,
                             pointer_down && contact_x >= 496 && contact_y >= 24 && contact_y <= 66);
            ui_icon(r, SettingsIcon::Shader, 514, y + 45, 18, "accent");
            label(r, "Compare", 530, y + 35, 16, "ink", 85);
        }
        SDL_Rect clip{20, y + list_top, 575, list_height};
        s.RenderSetClipRect(r, &clip);
        visible_rows(count, [&](int i, int top, const char* group) {
            if (group && *group) {
                label(r, group, 44, y + list_top + top - 25, 15, "muted", 520);
            }
            if (settings.page == Page::Settings) {
                const int id = section_order[size_t(i)];
                const bool locked = kid_locked() && !section_open_to_kid(id);
                list_row(r, y, i, sections[size_t(id)].title,
                         locked    ? locale.text("Locked")
                         : id == 9 ? update_badge()
                                   : "",
                         true, nullptr, true, locked ? "" : section_summary(id));
            } else if (settings.page == Page::Appearance || settings.page == Page::DisplayOptions) {
                appearance_row(r, y, i);
            } else if (settings.page == Page::ShaderPicker) {
                int value = shader_choices[i];
                list_row(r, y, i, shader_name(value), shader_current() == value ? "Selected" : "");
            } else if (settings.page == Page::Power) {
                const std::array<std::string, 10> values = {power_name(system_preferences.power),
                                                            idle_name(system_preferences.idle),
                                                            system_preferences.lid ? "On" : "Off",
                                                            system_preferences.battery_percent ? "On" : "Off",
                                                            "Sleep",
                                                            "Power off",
                                                            "Restart",
                                                            dim_name(system_preferences.dim),
                                                            game_sleep_name(system_preferences.game_sleep),
                                                            battery.health >= 0 ? std::to_string(battery.health) + "%"
                                                                                : ""};
                const std::array<bool, 10> enabled = {hardware.power,        hardware.sleep,      hardware.lid,
                                                      hardware.battery >= 0, hardware.sleep,      hardware.poweroff,
                                                      hardware.poweroff,     hardware.brightness, hardware.sleep,
                                                      hardware.battery >= 0};
                const int id = power_rows[size_t(i)];
                list_row(r, y, i, power_titles[id], enabled[id] ? values[id] : "Unavailable", enabled[id]);
            } else if (settings.page == Page::LibraryOptions) {
                // Rows 0 and 6 are retired; library_row never shows them.
                const std::array<std::string, 17> names = {"",
                                                           "Artwork sources",
                                                           "Starting games",
                                                           "",
                                                           "Default shader",
                                                           "Browser layout",
                                                           "",
                                                           "",
                                                           "Back up all saves",
                                                           "Systems",
                                                           "Scan for games",
                                                           "System defaults",
                                                           "Games opens",
                                                           "RetroAchievements",
                                                           "Album",
                                                           "Files",
                                                           "Rewind"};
                const std::array<std::string, 17> values = {
                    "",
                    "",
                    start_name(global_start()),
                    "",
                    shader_name(preferences.filter),
                    preferences.layout == 0   ? "Cartridges"
                    : preferences.layout == 1 ? "Covers"
                                              : "List",
                    "",
                    "",
                    "",
                    preferences.show_systems ? "All systems" : "DS only",
                    !library_ready
                        ? locale.text("Scanning…")
                        : locale.text(std::to_string(all_games.size()) + (all_games.size() == 1 ? " game" : " games")),
                    "",
                    preferences.all_games ? "All games" : "Systems",
                    !preferences.achievements   ? "Off"
                    : achievements_user.empty() ? "Not signed in"
                                                : achievements_user,
                    "",
                    "",
                    preferences.rewind ? "On" : "Off"};
                // RetroAchievements, Album and Files open their pages: no switch.
                const int id = library_row(i);
                list_row(r, y, i, names[size_t(id)], values[size_t(id)], true, nullptr,
                         (id < 13 && id != 2) || id == 16);
            } else if (settings.page == Page::PlayGraphics) {
                const bool palette = play_colour_kind() == 1;
                const int id = play_graphics_row(i);
                const std::array<std::string, 11> names = {
                    "Game screen",     "Second screen",      "Bezel",
                    "Shader",          "Screen colours",     "Save as system default",
                    "3D resolution",   "3DS controls",       "Position and borders",
                    "Detail distance", "Internal resolution"};
                // A choice equal to the system's default follows it: say so, and name what that is.
                const auto shown = [&](bool follows, const std::string& name) {
                    return follows ? inherited_label(locale.text(name)) : name;
                };
                const std::array<std::string, 11> values = {
                    shown(play_fit == play_default.fit, play_fit_name(play_fit)),
                    shown(play_second == play_default.second, play_second_name(play_second, play_system())),
                    shown(play_frame == play_default.frame, play_frame_label(play_frame)),
                    game_preferences.filter < 0 ? inherited_label(shader_name(default_shader(play_system())))
                                                : shader_name(game_preferences.filter),
                    palette
                        ? shown(play_palette == play_default.palette, play::gb_palettes[play_palette].name)
                        : shown(play_correction == play_default.correction, play::gb_corrections[play_correction].name),
                    system_info(play_system()).badge,
                    play_scale_label(),
                    "",
                    "",
                    id == 9 ? vice_city_distance() : "",
                    id == 10 ? switch_size() : ""};
                // A palette's row wears its second-lightest colour, so the choice shows at a glance.
                const uint32_t tone = play::gb_palettes[play_palette].shade[1];
                const Color dot{uint8_t(tone >> 16), uint8_t(tone >> 8), uint8_t(tone)};
                list_row(r, y, i, names[size_t(id)], values[size_t(id)], true, palette && id == 4 ? &dot : nullptr);
            } else if (settings.page == Page::StartingGames) {
                if (i == 0) {
                    list_row(r, y, i, "When a game starts", start_name(global_start()));
                } else if (i == 1) {
                    list_row(r, y, i, "Save when you leave", preferences.auto_save ? "On" : "Off");
                } else {
                    const auto ids = start_systems();
                    const std::string system = ids[size_t(std::min(i - 2, int(ids.size()) - 1))];
                    const int own = system_view(system).start;
                    list_row(r, y, i, system_info(system).name,
                             own < 0 ? "Default" : start_name(own)); // the first row says what that is
                }
            } else if (settings.page == Page::SystemDefaults) {
                const auto view = system_view(defaults_system);
                const bool palette = defaults_colour_kind() == 1;
                const std::array<std::string, 6> names = {"System", "Game screen", "Second screen",
                                                          "Bezel",  "Shader",      "Screen colours"};
                const std::array<std::string, 6> values = {
                    system_info(defaults_system).name,
                    play_fit_name(view.fit),
                    play_second_name(view.second, defaults_system),
                    play_frame_label(view.frame),
                    view.filter < 0 ? inherited_label(shader_name(default_shader(defaults_system)))
                                    : shader_name(view.filter),
                    palette ? play::gb_palettes[view.palette].name : play::gb_corrections[view.correction].name};
                const uint32_t tone = play::gb_palettes[view.palette].shade[1];
                const Color dot{uint8_t(tone >> 16), uint8_t(tone >> 8), uint8_t(tone)};
                list_row(r, y, i, names[size_t(i)], values[size_t(i)], true, palette && i == 5 ? &dot : nullptr);
            } else if (settings.page == Page::GameOptions && i == game_visibility_row()) {
                const bool hidden = load_visibility(o.player).count(game_key(model.games[model.selected].path)) > 0;
                if (profiles.enabled()) {
                    list_row(r, y, i, "Visible to…", "");
                } else {
                    list_row(r, y, i, "Hide this game", hidden ? "On" : "Off");
                }
            } else if (settings.page == Page::GameOptions && i == game_home_row()) {
                list_row(r, y, i, "Show on Home", game_on_home() ? "On" : "Off");
            } else if (settings.page == Page::GameOptions && i == game_play_row()) {
                const auto local = fields(player_item_folder(model.selected) / "ds-input.ini");
                const int online = std::atoi(local.count("online") ? local.at("online").c_str() : "0");
                list_row(r, y, i, "Online play", online_names()[size_t(online > 0 && online <= 2 ? online : 0)]);
            } else if (settings.page == Page::GameOptions && i == game_remove_row()) {
                list_row(r, y, i, game_is_app() ? "Remove app" : "Remove game", ""); // when game_removable()
            } else if (settings.page == Page::GameOptions && i == addons_row) {
                addons_option_row(r, y, i);
            } else if (settings.page == Page::GameAddons) {
                addons_row_draw(r, y, i);
            } else if (settings.page == Page::GameOptions && engine_3ds_row() && i == game_options_base() - 1) {
                list_row(r, y, i, "3DS engine", engine_3ds_name());
            } else if (settings.page == Page::GameOptions && other_system_selected() && i == game_options_base() - 1) {
                list_row(r, y, i, "DS controls", "Unavailable", false);
            } else if (settings.page == Page::GameOptions && i == game_options_base() - 3) {
                const bool have = !model.games.empty() &&
                                  !library_cache.metadata(model.games[model.selected]).info["info_version"].empty();
                list_row(r, y, i, "Game info", have ? "Available" : "Not downloaded");
            } else if (settings.page == Page::GameOptions && i >= game_options_base() - 2) {
                list_row(r, y, i, i == game_options_base() - 2 ? "Save gallery" : "DS controls");
            } else if (settings.page == Page::GameOptions && i == 4 && experimental_game()) {
                list_row(r, y, i, "3D resolution", experimental_resolution_name());
            } else if (settings.page == Page::GameOptions) {
                const std::array<std::string, 4> names = {"Favourite", "Shader", "Controls", "Artwork"},
                                                 values = {game_preferences.favourite ? "On" : "Off",
                                                           game_preferences.filter < 0
                                                               ? inherited_label(shader_name(default_shader_for(
                                                                     picker_game_system().c_str(), preferences.filter)))
                                                               : shader_name(game_preferences.filter),
                                                           "", ""};
                list_row(r, y, i, names[size_t(i)], values[size_t(i)]);
            } else if (settings.page == Page::Controls) {
                list_row(r, y, i, controls_row_name(i), controls_row_value(i));
            } else if (settings.page == Page::StickCalibration) {
                stick_row(r, y, i);
            } else if (settings.page == Page::Sound) {
                if (i == 0) {
                    volume_row(r, y);
                } else if (!o.game_menu && !probe && i == sound_toy_row()) {
                    list_row(r, y, i, "Sound toy", preferences.sound_toy ? "On" : "Off");
                } else if (i >= 5) {
                    list_row(r, y, i, "Play with the lid closed", preferences.music_lid ? "On" : "Off");
                } else {
                    const bool on = i == 4 ? preferences.menu_haptics || preferences.game_rumble
                                           : preferences.menu_sounds || preferences.menu_music;
                    list_row(r, y, i,
                             i == 4   ? "Vibration"
                             : i == 3 ? "Sounds & music"
                             : i == 2 ? "Test microphone"
                                      : (hardware.volume_percent == 0 ? "Unmute" : "Mute"),
                             i >= 3 ? (on ? "On" : "Off") : "", true, nullptr, false);
                }
            } else if (settings.page == Page::MenuSounds) {
                list_row(r, y, i, audio_titles[i],
                         i == 0   ? (preferences.menu_sounds ? "On" : "Off")
                         : i == 1 ? std::to_string(preferences.sound_volume) + "%"
                         : i == 2 ? (preferences.menu_music ? "On" : "Off")
                         : i == 3 ? std::to_string(preferences.music_volume) + "%"
                                  : "");
            } else if (settings.page == Page::Haptics) {
                list_row(r, y, i, haptic_titles[i],
                         i == 0   ? (preferences.menu_haptics ? "On" : "Off")
                         : i == 1 ? std::to_string(preferences.haptic_strength) + "%"
                         : i == 2 ? (preferences.button_haptics ? "On" : "Off")
                         : i == 3 ? (preferences.game_rumble ? "On" : "Off")
                         : i == 4 ? std::to_string(preferences.rumble_strength) + "%"
                                  : "",
                         i == 0 || i == 3 || (i == 4 ? preferences.game_rumble : preferences.menu_haptics));
            } else if (settings.page == Page::System && choice_spec(Page::System, i)) {
                choice_row(r, y, i, system_row_name(i), *choice_spec(Page::System, i));
            } else if (settings.page == Page::System) {
                list_row(r, y, i, system_row_name(i),
                         i == 0                     ? locale.name()
                         : i == 1                   ? timezone_summary()
                         : i == 2                   ? dst_names.at(system_preferences.dst)
                         : i == 3                   ? date_format_names.at(system_preferences.date_format)
                         : i == 4                   ? time_format_names.at(system_preferences.time_format)
                         : i == (o.rgds_os ? 6 : 7) ? (device_status["boot_warning"] == "1" ? "On" : "Off")
                                                    : "");
            } else if (settings.page == Page::Album) {
                album_row(r, y, i);
            } else if (settings.page == Page::Journal) {
                journal_row(r, y, i);
            } else if (settings.page == Page::Files) {
                files_row(r, y, i);
            } else if (settings.page == Page::SaveGallery) {
                list_row(r, y, i,
                         i == auto_slot ? locale.text("Auto-save") : locale.text("Slot") + " " + std::to_string(i + 1),
                         slot_occupied(i) ? slots["slot_" + std::to_string(i)] : "Empty slot", slot_primary_enabled(i));
            } else if (settings.page == Page::PortFiles) {
                port_files_row(r, y, i);
            } else if (settings.page == Page::Cheats) {
                cheat_row(r, y, i);
            } else if (settings.page == Page::DSControls) {
                ds_controls_row(r, y, i);
            } else if (settings.page == Page::PlayTogether) {
                play_together_row(r, y, i);
            } else if (settings.page == Page::Nearby) {
                nearby_row(r, y, i);
            } else if (settings.page == Page::Network && i == 9) {
                const int friends_here =
                    int(std::count_if(nearby.status.here.begin(), nearby.status.here.end(),
                                      [this](const nearby::Person& p) { return nearby_friend(p.key) != nullptr; }));
                list_row(r, y, i, "Nearby",
                         nearby_visibility() == nearby::Off        ? "Off"
                         : friends_here == 1                       ? "1 friend here"
                         : friends_here > 1                        ? std::to_string(friends_here) + " friends here"
                         : nearby_visibility() == nearby::Everyone ? "Everyone"
                                                                   : "Friends");
            } else if (settings.page == Page::Network) {
                const std::array<std::string, 9> names = {"Wi-Fi",
                                                          "Available networks",
                                                          "Bluetooth",
                                                          "Bluetooth devices",
                                                          "Refresh connection",
                                                          "Network file sharing",
                                                          "Sharing details",
                                                          "USB data transfer",
                                                          "Use as USB drive"};
                const bool bt_working = worker > 0 && worker_action.rfind("device.bt-", 0) == 0;
                std::string value = i == 0   ? (device_status["wifi_supported"] == "0" ? "Unavailable"
                                                : device_status["wifi"] == "1"         ? "On"
                                                                                       : "Off")
                                    : i == 1 ? (network_busy()                           ? "Working…"
                                                : device_status["wifi_connected"] == "1" ? device_status["connection"]
                                                : !device_status["wifi_joining"].empty() ? "Connecting…"
                                                                                         : "")
                                    : i == 2 ? (device_status["bt_supported"] == "0" ? "Unavailable"
                                                : bt_working                         ? "Working…"
                                                : device_status["bt"] == "1"         ? "On"
                                                                                     : "Off")
                                    : i == 3 ? (device_status["bt_supported"] == "0" ? "" : device_status["bt_count"])
                                    : i == 5 ? (device_status["sharing"] != "1"           ? "Off"
                                                : device_status["sharing_mode"] == "open" ? "Open"
                                                                                          : "Password")
                                    : i == 6 ? "SMB"
                                    : i == 7 ? (device_status["usb_supported"] == "0"   ? "Unavailable"
                                                : device_status["usb_connected"] == "1" ? "Connected"
                                                : device_status["usb"] == "1"           ? "On"
                                                                                        : "Off")
                                             : "";
                list_row(r, y, i, names[i], value,
                         i == 2 || i == 3 ? device_status["bt_supported"] != "0"
                         : i == 7         ? device_status["usb_supported"] != "0"
                         : i == 8         ? device_status["usb_supported"] != "0" && device_status["usb"] != "0"
                                          : i != 6 || device_status["sharing"] == "1");
            } else if (settings.page == Page::Wifi) {
                auto prefix = "network_" + std::to_string(i) + "_";
                const bool joining =
                    worker > 0 && worker_action == "device.connect" && device_status[prefix + "id"] == network_id;
                list_row(r, y, i, device_status[prefix + "ssid"],
                         joining ? "Connecting…"
                         : device_status[prefix + "connected"] == "1"
                             ? "Connected"
                             : (device_status[prefix + "saved"] == "1" ? "Saved · " : "") +
                                   device_status[prefix + "signal"] + "%");
            } else if (settings.page == Page::ProfileEdit) {
                profile_edit_row(r, y, i);
            } else if (settings.page == Page::ProfileGames) {
                profile_games_row(r, y, i);
            } else if (settings.page == Page::ProfileGameRules) {
                profile_game_rules_row(r, y, i);
            } else if (settings.page == Page::Homebrew) {
                list_row(r, y, i, device_status["hb_" + std::to_string(i) + "_title"], homebrew_row_value(i));
            } else if (settings.page == Page::Bluetooth) {
                auto prefix = "bt_" + std::to_string(i) + "_";
                const bool working = worker > 0 &&
                                     (worker_action == "device.bt-pair" || worker_action == "device.bt-forget") &&
                                     device_status[prefix + "address"] == bluetooth_address;
                list_row(r, y, i, device_status[prefix + "name"],
                         working                                      ? "Working…"
                         : device_status[prefix + "connected"] == "1" ? "Connected"
                         : device_status[prefix + "paired"] == "1"    ? "Paired"
                                                                      : "",
                         true, nullptr, true,
                         // a connected headset's codec (SBC, aptX, aptX HD, LDAC) under its name
                         device_status[prefix + "connected"] == "1" ? device_status[prefix + "codec"] : "");
            } else if (settings.page == Page::Timezone) {
                const std::string zone = timezones[size_t(i)];
                const auto offset = offset_text(zone_offset(zone));
                list_row(r, y, i, timezone_place(zone),
                         system_preferences.timezone == zone ? locale.text("Selected") + " · " + offset
                                                             : offset + " · " + zone_time(zone));
            } else if (settings.page == Page::Maintenance) {
                bool busy = worker > 0 && worker_action.rfind("device.update-", 0) == 0;
                const std::array<std::string, 8> names = {"Check for updates",
                                                          update_status["prepared"] == "1"        ? "Restart & install"
                                                          : update_stage() == UpdateStage::Paused ? "Resume download"
                                                                                                  : "Download update",
                                                          busy ? "Pause download" : "Release notes",
                                                          "Use previous build",
                                                          "Clear temporary cache",
                                                          "Save device report",
                                                          "Automatic updates",
                                                          "Cancel update"};
                bool enabled = !busy || (i == 2 && worker_action == "device.update-download");
                if (i == 1) {
                    enabled = enabled && (update_status["state"] == "available" || update_status["prepared"] == "1" ||
                                          update_status["state"] == "cancelled" || update_status["state"] == "error");
                }
                if (i == 7) {
                    enabled = !busy && update_stage() != UpdateStage::None;
                }
                list_row(r, y, i, names[i],
                         i == 0   ? (update_status["channel"] == "testing" ? "Testing" : "Stable")
                         : i == 1 ? update_status["version"]
                         : i == 3 ? device_status["previous_version"]
                         : i == 6 ? experience["auto_update"] == "0"   ? "Off"
                                    : experience["auto_update"] == "2" ? "Download automatically"
                                                                       : "Check automatically"
                                  : "",
                         enabled);
            } else if (settings.page == Page::GameArtwork) {
                const std::array<std::string, 3> names = {
                    "Matching title", worker > 0 && worker_action == "scrape" ? "Stop fetching" : "Fetch artwork",
                    "Use ROM identity"};
                list_row(r, y, i, names[i], i == 0 ? (artwork_match.empty() ? "Automatic" : artwork_match) : "");
            } else if (settings.page == Page::Achievements) {
                if (i == 0) {
                    list_row(r, y, i, "RetroAchievements", preferences.achievements ? "On" : "Off");
                } else {
                    list_row(r, y, i, "Account", achievements_user.empty() ? "Not signed in" : achievements_user);
                }
            } else if (settings.page == Page::Scraper) {
                const std::array<std::string, 4> providers = {"Automatic", "GameTDB", "Libretro", "ScreenScraper"};
                const std::array<std::string, 4> pictures = {"Off", "Screenshots", "Title screens", "Both"};
                const std::array<std::string, 7> names = {
                    "Artwork source",
                    worker > 0 && worker_action == "scrape" ? "Stop scraping" : "Fetch missing artwork",
                    "Review unmatched",
                    "Game info",
                    "Extra pictures",
                    "Auto-fetch new games",
                    "ScreenScraper account"};
                list_row(r, y, i, names[i],
                         i == 0   ? providers.at(size_t(std::clamp(preferences.artwork_provider, 0, 3)))
                         : i == 6 ? (screenscraper_user.empty() ? "Not signed in" : screenscraper_user)
                         : i == 3 ? (preferences.game_info ? "On" : "Off")
                         : i == 5 ? (preferences.auto_scrape ? "On" : "Off")
                         : i == 4 ? pictures.at(size_t(std::clamp(preferences.extra_pictures, 0, 3)))
                                  : "");
            } else if (settings.page == Page::DeviceInfo) {
                list_row(r, y, i, device_info_name(i), device_info_value(i), true, nullptr, true,
                         i == 2 || i == 4 ? " " : "",
                         i == 2   ? storage_used_fraction()
                         : i == 4 ? games_card_used_fraction()
                                  : -1);
            } else if (settings.page == Page::Graphics) {
                const std::array<std::string, 9> names = {"3D resolution", "3D edge smoothing", "Heavy 3D scenes",
                                                          "2D scaling",    "Screen filter",     "Frameskip",
                                                          "Whole pixels",  "Running now",       "Save & restart"};
                const std::array<std::string, 9> values = {experimental_resolution_name(),
                                                           game_preferences.rgds_smooth ? "Smooth" : "Sharp",
                                                           game_preferences.rgds_adaptive ? "Adaptive" : "Always sharp",
                                                           filter2d_name(game_preferences.rgds_2d),
                                                           shader_name(game_preferences.filter),
                                                           game_preferences.frameskip > 0
                                                               ? std::to_string(game_preferences.frameskip) + " frames"
                                                               : "Off (smooth)",
                                                           integer_scale_name(game_preferences.integer_scale),
                                                           active_graphics_name(),
                                                           ""};
                list_row(r, y, i, names[i], values[i], i != 7);
            } else if (settings.page == Page::EmulatorOptions && i >= count - 2) {
                list_row(r, y, i, i == count - 2 ? "DS controls" : "Reset state");
            } else if (settings.page == Page::EmulatorOptions) {
                int engine = active_engine();
                const std::array<std::string, 7> names = {"Game FPS",      "Fast-forward",  "Power profile",
                                                          "Threaded 3D",   "3D resolution", "Frameskip",
                                                          "Save & restart"};
                bool enabled = emulator_option_enabled(i);
                const std::array<std::string, 7> values = {
                    menu_status["fps"] == "1" ? "On" : "Off",
                    menu_status["fast_forward"] == "1" ? "On" : "Off",
                    power_name(system_preferences.power),
                    engine == dscore_core ? "Automatic" : "Engine managed",
                    experimental_game() ? experimental_resolution_name() : "Native",
                    game_preferences.frameskip > 0 ? std::to_string(game_preferences.frameskip) + " frames"
                    : game_preferences.frameskip < 0 && engine == play_core ? "Automatic" // PPSSPP's own default
                                                                            : "Off (smooth)",
                    ""};
                list_row(r, y, i, names[i], enabled || i == 3 ? values[i] : "Unavailable", enabled);
            }
        });
        s.RenderSetClipRect(r, nullptr);
        list_scrollbar(r, y);
        if (settings.page == Page::Wifi && !count) {
            wrapped(r,
                    worker > 0                              ? "Looking for networks…"
                    : !device_status["message"].empty()     ? device_status["message"]
                    : !device_status["wifi_reason"].empty() ? device_status["wifi_reason"]
                                                            : "No networks found",
                    30, y + 145, 24, 560, 4);
        }
        if (settings.page == Page::ProfileGames && !count) {
            if (games_reader.pending()) {
                busy_ring(r, 320, y + 250, 26, 4);
            } else {
                wrapped(r, games_query.empty() ? "No games here." : "No games match. Try a shorter word.", 30, y + 145,
                        24, 560, 2);
            }
        }
        if (settings.page == Page::Homebrew && !count) {
            if (homebrew_loading()) {
                busy_ring(r, 320, y + 250, 26, 4);
            } else {
                wrapped(r, !device_status["message"].empty() ? device_status["message"] : "Nothing on this shelf yet.",
                        30, y + 145, 24, 560, 4);
            }
        }
        if (settings.page == Page::Bluetooth && !count) {
            wrapped(r,
                    worker > 0                             ? "Looking for devices…"
                    : device_status["bt_supported"] == "0" ? "Bluetooth is not available on this handheld."
                    : device_status["bt"] != "1"           ? "Turn Bluetooth on to find devices."
                    : !device_status["message"].empty() ? device_status["message"]
                                                        : "No devices found. Put the device in pairing mode and scan.",
                    30, y + 145, 24, 560, 4);
        }
        if (settings.page == Page::Cheats && !count) {
            wrapped(r,
                    cheat_view == CheatView::On    ? "No cheats are on. Switch one on under All or Groups."
                    : cheat_view == CheatView::All ? "No cheats match. Try a shorter word."
                                                   : "No cheats in this group.",
                    30, y + 145, 24, 560, 4);
        }
        return;
    }
    if (settings.page == Page::QuickMenu) {
        settings_header(r, y, "Game menu", 300);
        // The power mode, in sight while playing: it decides how the game runs. Tap it to change it.
        if (hardware.power) {
            const std::string mode = power_name(system_preferences.power);
            const int width = std::min(200, label_width(mode, 18));
            ui_icon(r, SettingsIcon::Power, 612 - width - 18, y + 38, 24, "accent");
            label(r, mode, 612 - width, y + 29, 18, "muted", width);
        }
        bool busy = menu_status["state"] == "busy";
        if (world_visible()) {
            return world_quick_panel(r, y, true);
        }
        const auto [names, symbols] = quick_labels();
        // One rule for the page: wide tiles on the top and bottom rows, a 3x3 grid between them,
        // 16 px between tiles. Cheats stays muted outside DSCore or without a database entry.
        // The top row is Resume, Rewind (tile 13) and Screenshot (tile 12), over the grid's three columns.
        const bool three_top = rewind_tile_shown(); // else Resume and Screenshot, as wide as the bottom row's
        // A DS game with a companion (tile 15) or a manual (14): they share the bottom row with Game switcher and Cheats.
        const auto bottom = quick_bottom_row();
        const int bottom_pitch = 600 / int(bottom.size());
        // A game that keeps no checkpoints: no Save or Load tile, a quiet note in their place (the first row's two
        // left columns), so the menu never offers what can't be done.
        const bool saves = save_tiles_shown();
        if (!saves) {
            const int row = y + quick_grid_top, width = 384;
            sunken_track(r, 28, row, width, quick_tile_height, 16);
            ui_icon(r, SettingsIcon::Save, 28 + 34, row + quick_tile_height / 2, 26, "muted");
            label(r, "No mid-game saves", 28 + 64, row + 9, 18, "ink", width - 80);
            label(r, save_slots_note(), 28 + 64, row + 33, 15, "muted", width - 80);
        }
        for (int i = 0; i < 16; i++) {
            const auto in_bottom = std::find(bottom.begin(), bottom.end(), i);
            if ((i == 13 && !three_top) || (i >= 14 && in_bottom == bottom.end()) || ((i == 1 || i == 2) && !saves)) {
                continue;
            }
            const bool wide = i == 0 || i >= 10;
            const bool narrow_bottom = bottom.size() > 2 && in_bottom != bottom.end();
            int x = i == 0          ? 28
                    : narrow_bottom ? 28 + int(in_bottom - bottom.begin()) * bottom_pitch
                    : i == 13       ? 228
                    : i == 12       ? (three_top ? 428 : 328)
                    : i >= 10       ? (i == 10 ? 28 : 328)
                                    : 28 + ((i - 1) % 3) * 200,
                row = y + (i == 0 || i == 12 || i == 13 ? quick_top
                           : i >= 10                    ? quick_bottom_top
                                                        : quick_grid_top + ((i - 1) / 3) * quick_grid_pitch);
            const int width = (i == 0 || i == 12) && !three_top ? 284
                              : narrow_bottom                   ? bottom_pitch - 16
                              : i == 0 || i == 12 || i == 13    ? 184
                              : wide                            ? 284
                                                                : 184,
                      height = wide ? quick_wide_height : quick_tile_height;
            bool enabled = !busy && (i != 11 || cheats_available()) && (i != 13 || rewind_available()) &&
                           (!port_game() || port_tile(i)),
                 focused = settings.focus == i;
            move_element(uint32_t(i), x, row, width, height, focused);
            settings_card(r, x, row, width, height, focused);
            // Tiles with their own button wear it in the corner: B resumes, X opens the emulator, Y returns home.
            const std::string hotkey = i == 0 ? "B" : i == 4 ? "X" : i == 8 ? "Y" : "";
            if (!hotkey.empty()) {
                key_badge(r, x + width - 10 - key_badge_width(hotkey), wide ? row + 26 : row + 17, hotkey, enabled);
            }
            if (narrow_bottom) { // no room for the icon's well or Cheats' count: the icon and the name
                const int lead = width < 160 ? 34 : 44; // four in the row: a smaller icon, closer
                ui_icon(r, symbols[i], x + lead - 18, row + 26, width < 160 ? 18 : 24, enabled ? "accent" : "muted");
                label(r, i == 10 && width < 160 ? "Switch" : names[i], x + lead, row + 17, 16,
                      enabled ? "ink" : "muted", width - lead - 6);
            } else if (wide) {
                round_rect(r, x + 14, row + 8, 36, 36, 11, "panel");
                ui_icon(r, symbols[i], x + 32, row + 26, 28, enabled ? "accent" : "muted");
                const std::string note = i == 11 ? cheats_note() : std::string();
                const int note_width = note.empty() ? 0 : std::min(124, label_width(note, 15)) + 16;
                label(r, names[i], x + 62, row + 14, 20, enabled ? "ink" : "muted", width - 76 - note_width);
                if (!note.empty()) {
                    label(r, note, x + width - note_width, row + 17, 15, enabled ? "accent" : "muted", note_width - 16);
                }
            } else {
                ui_icon(r, symbols[i], x + width / 2, row + 19, 28, enabled ? "accent" : "muted");
                int measured = std::min(width - 24, label_width(names[i], 16));
                const std::string& name = names[i];
                measured = std::min(width - 24, label_width(name, 16));
                label(r, name, x + (width - measured) / 2, row + 37, 16, enabled ? "ink" : "muted", width - 24);
            }
        }
        return;
    }
    if (settings.page == Page::ApplyShader) {
        settings_header(r, y, "Shader saved");
        label(r, shader_name(game_preferences.filter), 30, y + 106, 24, "accent", 560);
        const std::array<std::string, 2> names = {"Save & restart", "Keep playing"};
        for (int i = 0; i < 2; i++) {
            int row = y + 174 + i * 86;
            settings_card(r, 28, row, 584, 66, settings.focus == i);
            ui_icon(r, i == 0 ? SettingsIcon::Refresh : SettingsIcon::Play, 62, row + 33, 25, "accent");
            label(r, names[i], 94, row + 21, 24, "ink", 490);
        }
        return;
    }
    if (settings.page == Page::LeaveGame) {
        settings_header(r, y, "Return home");
        wrapped(r, "The checkpoint did not finish saving.", 30, y + 105, 28, 580, 2);
        const std::array<const char*, 3> names = {"Try saving again", "Resume game", "Return without saving"};
        const std::array<SettingsIcon, 3> symbols = {SettingsIcon::Save, SettingsIcon::Play, SettingsIcon::Home};
        for (int i = 0; i < 3; i++) {
            int row = y + 210 + i * 70;
            settings_card(r, 28, row, 584, 58, settings.focus == i);
            ui_icon(r, symbols[i], 60, row + 29, 24, "accent");
            label(r, names[i], 94, row + 17, 20, "ink", 490);
        }
        return;
    }
    if (settings.page == Page::Keyboard) {
        keyboard_screen(r, y);
        return;
    }
    if (settings.page == Page::Colours) {
        colours_screen(r, y);
        return;
    }
    if (settings.page == Page::Profiles) {
        profiles_screen(r, y);
        return;
    }
    if (settings.page == Page::PinPad) {
        pin_screen(r, y);
        return;
    }
    if (settings.page == Page::ProfileChoose) {
        profile_choose_screen(r, y);
        return;
    }
    if (settings.page == Page::Motion) {
        settings_header(r, y, "Animations");
        const auto& names = motion_titles;
        const std::array<std::string, 2> hints = {"Small touches, scrolling and startup motion",
                                                  "Animate pages with the selected style"};
        for (int i = 0; i < 2; i++) {
            int row = y + motion_row(i), dx = 28;
            move_element(uint32_t(i), dx, row, 584, 72, settings.focus == i);
            dx -= 28;
            settings_card(r, 28 + dx, row, 584, 72, settings.focus == i);
            ui_icon(r, SettingsIcon::Spark, 56 + dx, row + 22, 22, "accent");
            label(r, names[i], 83 + dx, row + 10, 22, "ink", 410);
            label(r, hints[i], 48 + dx, row + 44, 16, "muted", 480);
            draw_toggle(r, 552 + dx, row + 8, names[i], i == 0 ? preferences.animations : preferences.view_animations);
        }
        auto segments = [&](int index, const char* title, const auto& options, int selected, const char* hint) {
            int row = y + motion_row(index), dx = 28;
            move_element(uint32_t(index), dx, row, 584, 72, settings.focus == index);
            dx -= 28;
            settings_card(r, 28 + dx, row, 584, 72, settings.focus == index);
            const int left = motion_segment_x(index, 0) + dx, width = motion_width(index);
            const int pitch = motion_stride(index), font = index == 2 ? 16 : 17;
            label(r, title, 48 + dx, row + 12, index == 2 ? 18 : 22, "ink", left - dx - 56);
            sunken_track(r, left - 4, row + 4, pitch * int(options.size()), 42, 13);
            const float slide = segment_position(index, selected);
            raised_pill(r, left + int(std::lround(slide * pitch)), row + 8, width, 34, 10, theme.at("accent"), 0,
                        false);
            for (int i = 0; i < int(options.size()); ++i) {
                const int x = motion_segment_x(index, i) + dx;
                label(r, options[i], x + (width - std::min(width, label_width(options[i], font))) / 2,
                      centred_label_y(locale.text(options[i]), font, row + 25), font,
                      std::abs(slide - i) < .5f ? "on_accent" : "ink", width);
            }
            label(r, hint, 48 + dx, row + 47, 15, "muted", index == 2 ? 365 : 540);
            if (index == 2) {
                label(r, "Browse motions", 441 + dx, row + 47, 15, "accent", 150);
            }
        };
        const std::array<const char*, 6> hints_by_style = {active_signature().title,
                                                           "Controls bounce gently into place",
                                                           "Slide sideways with a soft shadow",
                                                           "Pages grow and fade into focus",
                                                           "Lift a page from below and drop it back",
                                                           "Reveal the next page with a rolling wave"};
        const int style = int(preferences.view_style);
        segments(2, "Style", view_style_titles, style, hints_by_style.at(size_t(style)));
        static constexpr std::array<const char*, 3> speeds = {"Snappy", "Normal", "Relaxed"};
        segments(3, motion_titles[3], speeds, preferences.view_speed,
                 preferences.view_speed == 0   ? "Quick, crisp transitions"
                 : preferences.view_speed == 2 ? "Slow, unhurried, very smooth transitions"
                                               : "Balanced for everyday use");
        return;
    }
    if (settings.page == Page::Microphone) {
        microphone_screen(r, y);
        return;
    }
    if (settings.page == Page::Display) {
        const bool available = hardware.brightness;
        const int value = system_preferences.brightness;
        settings_header(r, y, "Screen brightness");
        const auto band = slider_band();
        const int card_top = band.first, card_height = band.second - band.first, track = card_top + 52;
        // Title and value inside the card, the slider below them.
        settings_card(r, 28, y + card_top, 584, card_height, false);
        ui_icon(r, SettingsIcon::Sun, 58, y + card_top + 22, 22, "accent");
        label(r, "Both screens", 82, y + card_top + 8, 22, "ink", 300);
        {
            const std::string shown = available ? std::to_string(value) + "%" : locale.text("Unavailable");
            raw_label(r, shown, 584 - label_width(shown, available ? 26 : 18, false),
                      y + card_top + (available ? 5 : 10), available ? 26 : 18, "accent", 200);
        }
        int position = 56 + (value - 5) * 528 / 95;
        if (world_visible()) {
            world_level(r, 56, y + track + 5, 528, position, brightness_drag, available);
            label(r, "5%", 56, y + track + 27, 14, "muted", 100);
            label(r, "100%", 545, y + track + 27, 14, "muted", 60);
            return;
        }
        sunken_track(r, 54, y + track - 2, 532, 14, 7);
        if (position - 56 > 8) {
            glossy_pill(r, 56, y + track, std::max(10, position - 56), 10, 5, theme.at("accent"));
        }
        raised_pill(r, std::clamp(position - 17, 39, 567), y + track - 13, 34, 36, 12,
                    theme.at(available ? "accent" : "muted"), brightness_drag ? .6 : 0);
        ui_icon(r, SettingsIcon::Sliders, std::clamp(position, 56, 584), y + track + 5 + (brightness_drag ? 1 : 0), 16,
                "on_accent");
        label(r, "5%", 56, y + track + 22, 14, "muted", 100);
        label(r, "100%", 545, y + track + 22, 14, "muted", 60);
        return;
    }
    if (settings.page == Page::Confirm) {
        settings_header(r, y, "Confirm");
        std::string prompt =
            confirmation == "startup-rgds"   ? "Start RG DS automatically on future boots?"
            : confirmation == "reboot"       ? "Restart the device?"
            : confirmation == "return-stock" ? (o.independent ? "Restart the RGDS menu?" : "Return to the stock menu?")
            : confirmation == "wifi-off"     ? "Turn Wi-Fi off?"
            : confirmation == "bt-off"       ? "Turn Bluetooth off?"
            : confirmation == "bt-forget"    ? "Forget this device?"
            : confirmation == "remove-game" && game_is_app() ? "Remove this app? What it saved stays."
            : confirmation == "remove-game"                  ? "Remove this game from the card? Its saves stay."
            : confirmation == "profile-remove"
                ? "Remove this profile? Its saves are kept until you erase removed profiles."
            : confirmation == "profile-allow-shelf"
                ? "Show every game listed on this shelf? Games rated above the age stay hidden."
            : confirmation == "profile-erase"  ? "Erase the saves of removed profiles for good? This cannot be undone."
            : confirmation == "poweroff"       ? "Power off your handheld?"
            : confirmation == "update-apply"   ? "Restart and install the update?"
            : confirmation == "update-discard" ? "Cancel the update? Anything already downloaded is removed."
            : confirmation == "rollback"       ? "Use the previous RGDS build?"
                                               : "Clear temporary game files?";
        settings_card(r, 28, y + 105, 584, 209);
        ui_icon(r, SettingsIcon::Info, 58, y + 136, 24, "accent");
        label(r, "REVIEW YOUR CHOICE", 88, y + 125, 13, "muted", 495);
        if (confirmation == "profile-remove") {
            // A backup of this profile's saves is optional: the folder is only set aside, and erased only when asked.
            wrapped(r, prompt, 52, y + 162, 24, 536, 3);
            round_rect(r, 52, y + 254, 536, 1, 0, "line");
            const int middle = y + 284, badge = key_badge(r, 52, middle, "X");
            label(r, "Back up its saves first", 52 + badge + 12,
                  centred_label_y(locale.text("Back up its saves first"), 20, middle), 20, "ink", 400);
            draw_toggle(r, 588 - 44, middle - 14, "profile-remove-backup", profile_remove_backup);
        } else {
            wrapped(r, prompt, 52, y + 170, 28, 536, 3);
        }
        choice(r, 28, y + 365, "Cancel", settings.focus == 0, true);
        choice(r, 332, y + 365, "Continue", settings.focus == 1, true);
        return;
    }
    // An empty list keeps its own page's name, never the Settings section it was opened from.
    const auto page = settings.page;
    settings_header(r, y,
                    page == Page::MenuSounds       ? std::string("Sounds & music")
                    : page == Page::Haptics        ? std::string("Vibration")
                    : page == Page::Journal        ? std::string("Journal")
                    : page == Page::Album          ? std::string("Album")
                    : page == Page::SaveGallery    ? gallery_title()
                    : page == Page::Achievements   ? std::string("RetroAchievements")
                    : page == Page::Nearby         ? std::string("Nearby")
                    : page == Page::PlayTogether   ? std::string("Play together")
                    : page == Page::StartingGames  ? std::string("Starting games")
                    : page == Page::GameAddons     ? std::string("Updates & mods")
                    : page == Page::SystemDefaults ? std::string("System defaults")
                                                   : std::string(sections[settings.section].title));
}

std::string App::settings_tip(Page page) {
    if (page == Page::GameAddons) {
        return addons_tip();
    }
    if (page == Page::Graphics) {
        return settings.focus == 0 ? "Automatic picks the sharpest picture the game can keep up with." : "";
    }
    if (page == Page::PlayGraphics) {
        return play_graphics_row(settings.focus) == 6 && engine_3ds_has("auto-scale")
                   ? "Automatic picks the sharpest picture the game can keep up with."
                   : "";
    }
    if (page == Page::Achievements) {
        return settings.focus == 0
                   ? "Unlock achievements in your games while you play. Each game's list is in Game info."
                   : "A free account from retroachievements.org.";
    }
    if (page == Page::System) {
        // Updates & recovery left this page in the 2026-11-11 regroup: Updates is a root row of its own.
        static const std::array<const char*, 8> tips = {
            "The language for menus and messages.",
            "Set the clock to where you are.",
            "Summer time follows your timezone. Force it on or off if the clock is an hour out.",
            "How dates appear at the top of the screen.",
            "A 24-hour or 12-hour clock.",
            "Versions, free space and the network address of your handheld.",
            "Leave RG DS Core and go back to the stock menu.",
            "Show a start screen when the handheld turns on. Tap it or press A to continue."};
        if (settings.focus == 6 && o.rgds_os) {
            return tips[7];
        }
        if (settings.focus == 6 && o.independent) {
            return "Restart the RGDS menu.";
        }
        if (settings.focus == (o.rgds_os ? 7 : 8)) {
            return ""; // Run setup again says it all
        }
        return tips[size_t(std::clamp(settings.focus, 0, 7))];
    }
    return "";
}
