#pragma once
// Input: buttons and keys (action), touch and mouse pointers, raw touch
// points and the SDL event loop that routes them (event, handle_input).
// Members of App in main.cpp; included once, right after the class.

void App::action(int code) {
    end_reveal();
    if (shutting_down() || mu.lid_dark) {
        return; // under a closed lid nothing is pressed on purpose
    }
    SoundAction sound_action(*this, code);
    if (code == 0 || code == 1 || code == 8 || code == 9 || code == 3) {
        sound_code = code;
    }
    motion_input(code);
    if (launching) {
        if (code == 3) {
            cancel_launch();
        }
        return;
    }
    if (cc_key(code)) {
        return; // the Control Center, while it is down, over whatever is under it
    }
    if (playing_world()) {
        return toy_key(code);
    }
    if (chat_open) {
        chat_action(code);
        return;
    }
    // The music player's own keys, except while one of its option sheets is up (the picker's, below).
    if (music_open && !picker_open) {
        music_action(code);
        return;
    }
    if (vt.open && !picker_open) {
        voice_action(code);
        return;
    }
    if (home_editing() && !picker_open) {
        home_editor_action(code);
        return;
    }
    brightness_drag = false;
    volume_drag = false;
    last_activity = s.GetTicks();
    if (picker_open && picker_title == "Jump to letter" && (code == 15 || code == 16)) {
        picker_action(3);
        if (code == 16) {
            quick_search();
        }
        return;
    }
    if (picker_open) {
        picker_action(code);
        return;
    }
    if (filter_sheet_active()) {
        filter_sheet_key(code);
        return;
    }
    if (settings.page == Page::Welcome) {
        welcome_action(code);
        return;
    }
    if (settings.page == Page::ProfilePicker) {
        profile_picker_action(code);
        return;
    }
    if (settings.page == Page::KidHome) {
        kid_home_action(code);
        return;
    }
    if (settings.page == Page::KidMenu) {
        kid_menu_action(code);
        return;
    }
    if (settings.page == Page::PinPad) {
        pin_action(code);
        return;
    }
    if (welcome_active && code == 7) {
        return; // setup's own pages have no way out but back into it
    }
    if (welcome_detour && code == 3 && (settings.page == Page::Timezone || settings.page == Page::Wifi)) {
        welcome_detour_end();
        return;
    }
    if (settings.page == Page::Keyboard && edit_field == 4 && (code == 15 || code == 16)) {
        finish_edit(false);
        if (code == 15) {
            jump_to_letter();
        }
        return;
    }
    if (settings.page == Page::GameSwitcher && home_switcher) {
        // From the launcher: A plays the game, B goes back to where the button was pressed.
        if (code == 3) {
            close_home_switcher();
        } else if (code == 8 || code == 9 || code == 0 || code == 1) {
            settings.focus = std::clamp(settings.focus + (code == 8 || code == 0 ? -1 : 1), 0, list_count() - 1);
        } else if ((code == 2 || code == 4) && settings.focus < int(switch_games.size())) {
            play_game(switch_games[size_t(settings.focus)]);
        }
        dirty = true;
        return;
    }
    if (settings.page == Page::GameSwitcher) {
        if (menu_status["state"] == "busy" || !menu_pending_token.empty()) {
            return;
        }
        if (code == 7) {
            menu_request("resume");
        } else if (code == 3) {
            settings.page = Page::QuickMenu;
            settings.focus = 0;
        } else if (code == 8 || code == 9 || code == 0 || code == 1) {
            settings.focus = std::clamp(settings.focus + (code == 8 || code == 0 ? -1 : 1), 0, list_count() - 1);
        } else if (code == 11 || ((code == 2 || code == 4) && settings.focus == int(switch_games.size()))) {
            settings.page = Page::QuickMenu;
            settings.focus = 0;
        } else if (code == 2 || code == 4) {
            menu_request(settings.focus == 0 ? "resume" : "switch:" + std::to_string(settings.focus));
        }
        dirty = true;
        return;
    }
    if (world_visible() && world().lite && lite_key(code)) {
        return;
    }
    if (world_board() && board_move(code)) {
        return;
    }
    if ((code == 0 || code == 1 || code == 2 || code == 4) && step_choice(code)) {
        return;
    }
    if ((code == 0 || code == 1 || code == 2 || code == 4) && open_setting_picker()) {
        return;
    }
    if (settings.page == Page::ShaderPicker) {
        if (code == 3) {
            close_shader_picker();
        } else if (code == 0 || code == 1) {
            focus_shader(settings.focus + (code == 0 ? -1 : 1));
        } else if (code == 8 || code == 9 || code == 13 || code == 14) {
            shader_family_step(code == 8 || code == 13 ? -1 : 1);
        } else if (code == 2 || code == 4) {
            choose_shader();
        } else if (code == 11 || code == 12) {
            change_shader_preview(code);
        }
        dirty = true;
        return;
    }
    if (settings.page == Page::MenuSounds) {
        menu_sounds_action(code);
        return;
    }
    if (settings.page == Page::Haptics) {
        haptics_action(code);
        return;
    }
    if (settings.page == Page::Colours) {
        colours_action(code);
        return;
    }
    if (settings.page == Page::Profiles) {
        profiles_action(code);
        return;
    }
    if (settings.page == Page::ProfileEdit) {
        profile_edit_action(code);
        return;
    }
    if (settings.page == Page::ProfileChoose) {
        profile_choose_action(code);
        return;
    }
    if (settings.page == Page::ProfileGames) {
        profile_games_action(code);
        return;
    }
    if (settings.page == Page::ProfileGameRules) {
        profile_game_rules_action(code);
        return;
    }
    if (settings.page == Page::Motion) {
        if (code == 3) {
            settings.back();
            if (world_index) {
                settings.focus = 1;
            }
        } else if (code == 8 || code == 9) {
            settings.focus = std::clamp(settings.focus + (code == 8 ? -1 : 1), 0, 3);
        } else if (code == 0 || code == 1 || code == 2) {
            // Left/right step through the choices. A is not a stepper: a
            // pill that slid on A read as a confirm, so it leaves the choice alone.
            if (code == 2 && settings.focus == 2) {
                show_signatures();
                return;
            }
            if (code == 2 && settings.focus == 3) {
                return;
            }
            auto step = [&](int value) {
                return code == 0 ? std::max(0, value - 1) : std::min(2, value + 1);
            };
            if (settings.focus == 2) {
                const int next = int(preferences.view_style) + (code == 0 ? -1 : 1);
                preferences.view_style = ViewStyle(std::clamp(next, 0, int(view_style_titles.size()) - 1));
                remember_appearance();
                dirty = true;
                return;
            }
            if (settings.focus == 3) {
                preferences.view_speed = step(preferences.view_speed);
                remember_appearance();
                dirty = true;
                return;
            }
            bool& value = settings.focus == 0 ? preferences.animations : preferences.view_animations;
            value = code == 2 ? !value : code == 1;
            if (settings.focus == 1 && value) {
                preferences.animations = true;
            }
            if (settings.focus == 0 && !value) {
                preferences.view_animations = false;
            }
            remember_appearance();
            if (preferences.view_animations) {
                start_view_motion(s.GetTicks());
            }
        }
        dirty = true;
        return;
    }
    if (settings.page == Page::Microphone) {
        if (code == 3) {
            stop_microphone();
            settings.page = Page::Sound;
            settings.focus = 2;
            configure_sounds();
            dirty = true;
        }
        return;
    }
    if (settings.page == Page::Controls) {
        controls_action(code);
        return;
    }
    if (settings.page == Page::PortFiles) {
        port_files_action(code);
        return;
    }
    if (settings.page == Page::StartingGames) {
        starting_games_action(code);
        return;
    }
    if (settings.page == Page::GameAddons) {
        addons_action(code);
        return;
    }
    if (settings.page == Page::SystemDefaults) {
        if (code == 3) {
            back_to(Page::LibraryOptions);
        } else if (code == 8 || code == 9) {
            settings.focus = std::clamp(settings.focus + (code == 8 ? -1 : 1), 0, list_count() - 1);
        } else if (code == 2 || code == 4 || (settings.focus == 0 && (code == 0 || code == 1))) {
            system_defaults_action(code);
        }
        dirty = true;
        return;
    }
    if (settings.page == Page::Album) {
        album_action(code);
        return;
    }
    if (settings.page == Page::Store && code != 5 && code != 6 && code != 7) {
        store_action(code);
        return;
    }
    if (settings.page == Page::Statistics && code == 11) {
        open_passport();
        return;
    }
    if (settings.page == Page::Passport && code != 5 && code != 6 && code != 7) {
        passport_action(code);
        return;
    }
    if (settings.page == Page::Journal) {
        journal_action(code);
        return;
    }
    if (settings.page == Page::BatteryHealth && code != 3 && code != 5 && code != 6) {
        return; // read-only: B goes back
    }
    if (settings.page == Page::StickCalibration && code != 5 && code != 6 && code != 7) { // Menu still goes Home
        stick_action(code);
        return;
    }
    if (settings.page == Page::Statistics && code == 2) {
        open_journal(); // Playtime's footer button
        return;
    }
    if (settings.page == Page::Files) {
        files_action(code);
        return;
    }
    if (settings.page == Page::Photo) {
        photo_action(code);
        return;
    }
    if (settings.page == Page::Rewind) {
        rewind_action(code);
        return;
    }
    if (settings.page == Page::Nearby) {
        if (code == 3) {
            back_to(Page::Network);
            settings.focus = 9;
        } else if (code == 8 || code == 9) {
            settings.focus = std::clamp(settings.focus + (code == 8 ? -1 : 1), 0, std::max(0, list_count() - 1));
        } else if (code == 2 || code == 4) {
            nearby_action();
        }
        dirty = true;
        return;
    }
    if (settings.page == Page::SaveGallery || settings.page == Page::DSControls ||
        settings.page == Page::PlayTogether) {
        auto page = settings.page;
        if (code == 3) {
            back_to(page == Page::SaveGallery    ? gallery_return
                    : page == Page::DSControls   ? ds_return
                    : page == Page::PlayTogether ? play_together_return
                                                 : Page::LibraryOptions);
        } else if (code == 8 || code == 9) {
            settings.focus = std::clamp(settings.focus + (code == 8 ? -1 : 1), 0, list_count() - 1);
        } else if (code == 2 || code == 4) {
            if (page == Page::SaveGallery) {
                slot_primary();
            } else if (page == Page::PlayTogether) {
                play_together_action();
            } else {
                ds_controls_action();
            }
        } else if (page == Page::SaveGallery && code == 11) {
            slot_delete();
        } else if (page == Page::SaveGallery && code == 12) {
            slot_more();
        }
        dirty = true;
        return;
    }
    if (o.game_menu && !game_keyboard()) {
        if (settings.page == Page::Display && code == 2) {
            settings.page = Page::QuickMenu;
            settings.focus = 6;
            dirty = true;
            return;
        }
        if (settings.page == Page::ApplyShader) {
            if (code == 3 || code == 7) {
                settings.page = Page::QuickMenu;
                settings.focus = 3;
            } else if (code == 8 || code == 9) {
                settings.focus = code == 8 ? 0 : 1;
            } else if (code == 2 || code == 4) {
                if (settings.focus == 0) {
                    menu_request("restart");
                } else {
                    settings.page = Page::QuickMenu;
                    settings.focus = 3;
                }
            }
            dirty = true;
            return;
        }
        if (settings.page == Page::QuickMenu && port_manager()) {
            port_manager_action(code);
            return;
        }
        if (settings.page == Page::QuickMenu) {
            if (world_visible() && world_quick_move(code)) {
                return;
            }
            if (code == 3 || code == 7) {
                menu_request("resume");
            } else if (code == 11) {
                open_emulator_options();
            } else if (code == 12) {
                return_home_key();
            } else if (code == 8 || code == 9) {
                // The top row: Resume, Rewind (13), Screenshot (12) over the grid's columns.
                std::array<int, 16> up = {0, 0, 13, 12, 1, 2, 3, 4, 5, 6, 7, 9, 12, 13, 9, 9},
                                    down = {1, 4, 5, 6, 7, 8, 9, 10, 11, 11, 10, 11, 3, 2, 14, 15};
                if (!rewind_tile_shown()) {
                    up[2] = 12; // no Rewind: Resume over the left column, Screenshot the rest
                }
                if (!save_tiles_shown()) { // no Save or Load: the second row's left columns go up to the top row
                    up[4] = 0, up[5] = 12, down[0] = 4, down[12] = 3, down[13] = 5;
                }
                if (const auto row = quick_bottom_row(); row.size() > 2) { // three or four share the bottom row
                    up[11] = 8;
                    down[9] = row.back();
                    if (row.size() > 3) {
                        up[15] = 8;
                        down[8] = 15;
                    }
                }
                settings.focus = (code == 8 ? up : down).at(settings.focus);
            } else if (code == 0 || code == 1) {
                if (settings.focus == 0 || settings.focus == 12 || settings.focus == 13) {
                    const std::vector<int> row =
                        rewind_tile_shown() ? std::vector<int>{0, 13, 12} : std::vector<int>{0, 12};
                    const int at = int(std::find(row.begin(), row.end(), settings.focus) - row.begin());
                    settings.focus = row[size_t(std::clamp(at + (code == 0 ? -1 : 1), 0, int(row.size()) - 1))];
                } else if (settings.focus >= 10) {
                    const auto row = quick_bottom_row();
                    const int at = int(std::find(row.begin(), row.end(), settings.focus) - row.begin());
                    settings.focus = row[size_t(std::clamp(at + (code == 0 ? -1 : 1), 0, int(row.size()) - 1))];
                } else if (settings.focus != 0) {
                    int column = (settings.focus - 1) % 3;
                    const bool past_note = !save_tiles_shown() && settings.focus == 3 && code == 0; // Load is gone
                    if (!past_note && ((code == 0 && column > 0) || (code == 1 && column < 2))) {
                        settings.focus += code == 0 ? -1 : 1;
                    }
                }
            } else if (code == 2 || code == 4) {
                quick_action();
            }
            dirty = true;
            return;
        }
        if (settings.page == Page::LeaveGame) {
            if (code == 3) {
                settings.page = Page::QuickMenu;
                settings.focus = 0;
            } else if (code == 8 || code == 9) {
                settings.focus = std::clamp(settings.focus + (code == 8 ? -1 : 1), 0, 2);
            } else if (code == 2) {
                if (settings.focus == 0) {
                    settings.page = Page::QuickMenu;
                    menu_request("quit");
                } else {
                    menu_request(settings.focus == 1 ? "resume" : "force-quit");
                }
            }
            dirty = true;
            return;
        }
        if (settings.page == Page::Cheats) {
            if (code == 7) {
                settings.page = Page::QuickMenu;
                settings.focus = 11;
            } else if (code == 3) {
                cheat_back();
            } else if (code == 8 || code == 9) {
                cheat_move(code == 8 ? -1 : 1);
            } else if (code == 13 || code == 14) {
                cheat_tab_step(code == 13 ? -1 : 1);
            } else if (code == 11) {
                begin_edit(6);
            } else if (code == 0 || code == 1 || code == 2 || code == 4) {
                cheat_action(code);
            }
            dirty = true;
            return;
        }
        if (settings.page == Page::PlayGraphics) {
            if (code == 3 || code == 7) {
                settings.page = Page::QuickMenu;
                settings.focus = 3;
            } else if (code == 8 || code == 9) {
                settings.focus = std::clamp(settings.focus + (code == 8 ? -1 : 1), 0, list_count() - 1);
                status.clear();
            } else if (code == 2 || code == 4 || code == 0 || code == 1) {
                play_graphics_action();
            }
            dirty = true;
            return;
        }
        if (settings.page == Page::Graphics) {
            if (code == 3 || code == 7) {
                settings.page = Page::QuickMenu;
                settings.focus = 3;
            } else if (code == 8 || code == 9) {
                settings.focus = std::clamp(settings.focus + (code == 8 ? -1 : 1), 0, list_count() - 1);
                status.clear();
            } else if (code == 2 || code == 4 || code == 0 || code == 1) {
                graphics_action();
            }
            dirty = true;
            return;
        }
        if (settings.page == Page::EmulatorOptions) {
            if (code == 3 || code == 7) {
                settings.page = Page::QuickMenu;
                settings.focus = 4;
            } else if (code == 8 || code == 9) {
                settings.focus = std::clamp(settings.focus + (code == 8 ? -1 : 1), 0, list_count() - 1);
            } else if (code == 0 || code == 1 || code == 2) {
                change_emulator_option(code == 0 ? -1 : 1);
            }
            dirty = true;
            return;
        }
        if (code == 3 || code == 7) {
            settings.page = Page::QuickMenu;
            settings.focus = 0;
            dirty = true;
            return;
        }
    }
    if (settings.page == Page::GameInfo) {
        game_info_key(code);
        return;
    }
    if (settings.page == Page::GameArtwork) {
        if (code == 3) {
            back_to(artwork_return);
            if (artwork_return == Page::GameOptions) {
                settings.focus = 3;
            }
        } else if (code == 8 || code == 9) {
            settings.focus = std::clamp(settings.focus + (code == 8 ? -1 : 1), 0, 2);
        } else if (code == 2) {
            game_artwork_action();
        }
        dirty = true;
        return;
    }
    if (settings.page == Page::Keyboard) {
        if (code == 3 || code == 7) {
            finish_edit(false);
        } else if (code == 4) {
            finish_edit(true);
        } else if (code == 2) {
            key_focus_visible = true;
            keyboard_choose();
        } else if (code == 11) {
            erase_character();
        } else if (code == 12) {
            key_layer = key_layer == 0 ? 1 : 0;
        } else if (code == 13 && secret_field()) {
            secret_shown = !secret_shown;
        } else {
            keyboard_move(code);
        }
        dirty = true;
        return;
    }
    if (settings.page == Page::Confirm) {
        if (code == 3) {
            back_to(confirm_return);
        } else if (code == 0 || code == 1) {
            settings.focus = code == 0 ? 0 : 1;
        } else if (code == 11 && confirmation == "profile-remove") {
            profile_remove_backup = !profile_remove_backup;
            emit_sound(profile_remove_backup ? MenuCue::Enable : MenuCue::Disable);
        } else if (code == 2 || code == 4) {
            bool accepted = settings.focus == 1;
            settings.page = confirm_return;
            settings.focus = 0;
            if (accepted) {
                if (confirmation == "return-stock") {
                    quit = true;
                } else if (confirmation == "startup-rgds") {
                    save_startup();
                } else if (confirmation == "bt-forget") {
                    bluetooth_forget();
                } else if (confirmation == "remove-game") {
                    remove_game();
                } else if (confirmation == "profile-remove") {
                    remove_profile();
                } else if (confirmation == "profile-erase") {
                    erase_removed_profiles();
                } else if (confirmation == "profile-allow-shelf") {
                    allow_shelf();
                } else if (confirmation == "poweroff" || confirmation == "reboot") {
                    request_shutdown(confirmation);
                } else {
                    start_worker("device." + confirmation);
                }
            }
        }
        dirty = true;
        return;
    }
    if ((code == 8 || code == 9) &&
        (settings.page == Page::Network || settings.page == Page::Wifi || settings.page == Page::Bluetooth ||
         settings.page == Page::Homebrew || settings.page == Page::System || settings.page == Page::Maintenance ||
         settings.page == Page::GameOptions)) {
        int maximum =
            settings.page == Page::System ? list_count() - 1
            : (settings.page == Page::GameOptions || settings.page == Page::Maintenance ||
               settings.page == Page::Network || settings.page == Page::Bluetooth || settings.page == Page::Homebrew)
                ? list_count() - 1
                : std::max(0, std::atoi(device_status["network_count"].c_str()) - 1);
        settings.focus = std::clamp(settings.focus + (code == 8 ? -1 : 1), 0, maximum);
        dirty = true;
        return;
    }
    if (code == 7 && !probe) {
        if (settings.page == Page::Library) {
            settings.open();
        } else {
            settings.page = Page::Library;
        }
        dirty = true;
        return;
    }
    if (!probe && settings.page != Page::Library && code != 5 && code != 6) {
        if (code == 3 && settings.page == Page::Maintenance && updates_return != Page::System) {
            if (updates_return == Page::Library) {
                settings.page = Page::Library;
            } else {
                settings.page = Page::Settings;
                settings.section = 9;
            }
            updates_return = Page::Settings;
            view_route = ViewTravel::Back;
        } else if (code == 3) {
            bool game = settings.page == Page::GameOptions, shelf = settings.page == Page::Homebrew;
            settings.back();
            if (settings.page == Page::System) {
                settings.focus = std::min(settings.focus, list_count() - 1);
            }
            if (shelf) {
                // back on the Homebrew tile; what was downloaded is in its system already
                rescan_games(false);
                refresh_other_systems();
                open_systems();
                const auto at = std::find(listed_systems.begin(), listed_systems.end(), "homebrew");
                if (at != listed_systems.end()) {
                    systems_selected = size_t(at - listed_systems.begin());
                    carousel.reset(systems_selected);
                }
            } else if (game) {
                library_view(preferences.view);
            }
        } else if (code == 8 || code == 9) {
            settings.library_rows = library_row_count();
            settings.sound_rows = sound_row_count();
            settings.move(code == 8 ? -1 : 1);
            if (settings.page == Page::Scraper || settings.page == Page::Appearance) {
                settings.focus = std::min(settings.focus, list_count() - 1);
            }
        } else if (settings.page == Page::Appearance || settings.page == Page::DisplayOptions) {
            if (code == 0 || code == 1 || code == 2) {
                choose_appearance(code);
            }
        } else if (settings.page == Page::Power) {
            const int id = power_rows[size_t(std::clamp(settings.focus, 0, int(power_rows.size()) - 1))];
            if ((id < 4 || id == 7 || id == 8) && (code == 0 || code == 1 || code == 2)) {
                change_system(id, code == 0 ? -1 : 1, code == 2);
            } else if (id == 9 && code == 2 && hardware.battery >= 0) {
                open_battery_health();
            } else if (id == 4 && code == 2) {
                sleep_now();
            } else if (id == 5 && code == 2 && hardware.poweroff) {
                confirm("poweroff", Page::Power);
            } else if (id == 6 && code == 2 && hardware.poweroff) {
                confirm("reboot", Page::Power);
            }
        } else if (settings.page == Page::Display) {
            if (code == 0 || code == 1) {
                change_system(4, code == 0 ? -1 : 1);
            } else if (code == 2) {
                flush_brightness();
                settings.back();
            }
        } else if (settings.page == Page::Sound) {
            // Left and Right only move the slider while the volume row is the selected one.
            if (!o.game_menu && !probe && settings.focus == sound_toy_row()) {
                if (code == 0 || code == 1 || code == 2) {
                    preferences.sound_toy = code == 2 ? !preferences.sound_toy : code == 1;
                    sound_intent(preferences.sound_toy ? MenuCue::Enable : MenuCue::Disable);
                    remember_appearance();
                    home_selected = home_fit(home_selected);
                }
            } else if (settings.focus >= 5 && (code == 0 || code == 1 || code == 2)) {
                // Whether music plays on under a closed lid.
                bool& value = preferences.music_lid;
                value = code == 2 ? !value : code == 1;
                sound_intent(value ? MenuCue::Enable : MenuCue::Disable);
                remember_appearance();
                music_switched();
            } else if (code == 0 || code == 1) {
                if (settings.focus == 0) {
                    change_volume(hardware.volume_percent + (code == 0 ? -5 : 5));
                }
            } else if (code == 2) {
                if (settings.focus == 3 || settings.focus == 4) {
                    settings.page = settings.focus == 4 ? Page::Haptics : Page::MenuSounds;
                    settings.focus = 0;
                } else if (settings.focus == 2) {
                    open_microphone();
                } else {
                    toggle_mute();
                }
            }
        } else if (settings.page == Page::LibraryOptions) {
            const int row = library_row(settings.focus);
            if (row == 10) {
                if (code == 2 && library_ready) {
                    rescan_games(true);
                }
            } else if (row == 1 && code == 2) {
                open_scraper();
            } else if (row == 13 && code == 2) {
                open_achievements();
            } else if (row == 2 && code == 2) {
                open_starting_games();
            } else if (row == 4 && (code == 0 || code == 1 || code == 2)) {
                open_shader_picker(false);
            } else if (row == 9 && (code == 0 || code == 1 || code == 2)) {
                preferences.show_systems = code == 2 ? !preferences.show_systems : code == 1;
                remember_appearance();
                refresh_other_systems();
                summary_ready = false;
                library_summary.request(o.data, all_games);
                library_view(0);
            } else if (row == 16 && (code == 0 || code == 1 || code == 2)) {
                preferences.rewind = code == 2 ? !preferences.rewind : code == 1; // the next game started
                remember_appearance();
            } else if (row == 12 && (code == 0 || code == 1 || code == 2)) {
                preferences.all_games = code == 2 ? !preferences.all_games : code == 1;
                browse_system.clear();
                remember_appearance();
                library_view(0);
            } else if (row == 11 && code == 2) {
                open_system_defaults();
            } else if (row == 8 && code == 2) {
                if (worker <= 0) {
                    backup_requested = true;
                    start_worker("device.library", "{\"action\":\"backup\"}");
                }
            } else if (row == 5 && (code == 0 || code == 1 || code == 2)) {
                preferences.layout = (preferences.layout + (code == 0 ? 2 : 1)) % 3;
                remember_appearance();
            }
        } else if (settings.page == Page::GameOptions) {
            const int base = game_options_base();
            if (settings.focus == game_visibility_row()) {
                if (code == 2) {
                    open_game_visibility();
                }
            } else if (settings.focus == game_home_row()) {
                if (code == 0 || code == 1 || code == 2) {
                    if (code == 2 || game_on_home() != (code == 1)) {
                        toggle_game_on_home();
                    }
                }
            } else if (settings.focus == game_play_row()) {
                if (code == 0 || code == 1 || code == 2) {
                    ds_settings = fields(player_item_folder(model.selected) / "ds-input.ini");
                    show_online_picker();
                }
            } else if (settings.focus == game_remove_row()) {
                if (code == 2 && game_removable()) {
                    confirm("remove-game", Page::GameOptions);
                }
            } else if (settings.focus == addons_row) {
                if (code == 0 || code == 1 || code == 2) {
                    open_addons();
                }
            } else if (other_system_selected() && settings.focus == base - 1) {
                if (engine_3ds_row() && (code == 0 || code == 1 || code == 2)) {
                    show_engine_3ds_picker();
                }
            } else if (code == 0 || code == 1 || code == 2) {
                if (settings.focus == base - 3) {
                    open_game_info(Page::GameOptions);
                } else if (settings.focus == base - 2) {
                    open_gallery();
                } else if (settings.focus == base - 1) {
                    open_ds_controls();
                } else if (settings.focus == 4) {
                    show_experimental_resolution_picker();
                } else if (settings.focus == 3) {
                    open_game_artwork();
                } else if (settings.focus == 2 && model.games[model.selected].system == "3ds") {
                    ctr_options(false);
                } else if (settings.focus == 2) {
                    open_controls(true, Page::GameOptions);
                } else if (settings.focus == 1) {
                    open_shader_picker(true);
                } else {
                    change_game_option(code == 0 ? -1 : 1, code == 2);
                }
            }
        } else if (settings.page == Page::System) {
            if (code == 2) {
                if (settings.focus == 1) {
                    settings.page = Page::Timezone;
                    auto found = std::find(timezones.begin(), timezones.end(), system_preferences.timezone);
                    settings.focus = int(found - timezones.begin());
                } else if (settings.focus == 5) {
                    settings.page = Page::DeviceInfo;
                    settings.focus = 0;
                    start_worker("device.info");
                } else if (settings.focus == 6 && !o.rgds_os) {
                    confirm("return-stock", Page::System);
                } else if (settings.focus == (o.rgds_os ? 6 : 7)) {
                    change_startup(0, true);
                } else if (settings.focus == (o.rgds_os ? 7 : 8)) {
                    open_welcome();
                }
            }
        } else if (settings.page == Page::Network) {
            if (code == 2) {
                if (settings.focus == 0) {
                    if (device_status["wifi"] == "1") {
                        confirm("wifi-off", Page::Network);
                    } else {
                        start_worker("device.wifi-on");
                    }
                } else if (settings.focus == 1) {
                    settings.page = Page::Wifi;
                    settings.focus = 0;
                    start_worker("device.scan");
                } else if (settings.focus == 2) {
                    if (device_status["bt_supported"] == "0") {
                        notify("Bluetooth is not available on this handheld.");
                    } else if (device_status["bt"] == "1") {
                        confirm("bt-off", Page::Network);
                    } else {
                        start_worker("device.bt-on");
                    }
                } else if (settings.focus == 3) {
                    if (device_status["bt_supported"] == "0") {
                        notify("Bluetooth is not available on this handheld.");
                    } else {
                        settings.page = Page::Bluetooth;
                        settings.focus = 0;
                        start_worker("device.bt-scan");
                    }
                } else if (settings.focus == 4) {
                    start_worker("device.info");
                } else if (settings.focus == 5) {
                    show_sharing_picker();
                } else if (settings.focus == 6 && device_status["sharing"] == "1") {
                    auto login = fields(device_status["sharing_login"]);
                    if (device_status["sharing_mode"] == "open") {
                        show_detail(
                            "Sharing details",
                            "Mac: Finder > Network > " +
                                (device_status["sharing_name"].empty() ? std::string("RG DS")
                                                                       : device_status["sharing_name"]) +
                                "\nOr connect to " + device_status["sharing_address"] + "\nWindows: \\\\" +
                                device_status["ip"] +
                                "\nNo password needed: connect as Guest.\nFolders: " + login["shares"] +
                                "\nAnyone on this Wi-Fi can open these folders. Use Password protected on shared networks.");
                    } else {
                        show_detail("Sharing details", device_status["sharing_address"] + "\nWindows: \\\\" +
                                                           device_status["ip"] + "\nUsername: " + login["username"] +
                                                           "\nPassword: " + login["password"] +
                                                           "\nFolders: " + login["shares"] +
                                                           "\nLogin changes each time sharing is turned on.");
                    }
                } else if (settings.focus == 7) {
                    if (device_status["usb_supported"] == "0") {
                        notify("USB data transfer is not available on this handheld.");
                    } else {
                        start_worker(device_status["usb"] == "1" ? "device.usb-off" : "device.usb-on");
                    }
                } else if (settings.focus == 8 && device_status["usb"] == "1") {
                    start_worker("device.usb-drive");
                } else if (settings.focus == 9) {
                    settings.page = Page::Nearby;
                    settings.focus = 0;
                }
            }
        } else if (settings.page == Page::Wifi) {
            if (code == 2) {
                wifi_choose();
            } else if (code == 11) {
                start_worker("device.scan");
            }
        } else if (settings.page == Page::Homebrew) {
            if (code == 2) {
                homebrew_choose();
            } else if (code == 13 || code == 14) {
                homebrew_step(code == 13 ? -1 : 1);
            }
        } else if (settings.page == Page::Bluetooth) {
            if (code == 2) {
                bluetooth_choose();
            } else if (code == 11) {
                start_worker("device.bt-scan");
            } else if (code == 12 && list_count() > 0 && worker <= 0) {
                bluetooth_address = device_status["bt_" + std::to_string(settings.focus) + "_address"];
                if (device_status["bt_" + std::to_string(settings.focus) + "_paired"] == "1") {
                    confirm("bt-forget", Page::Bluetooth);
                }
            }
        } else if (settings.page == Page::Maintenance) {
            if (code == 12) {
                update_now();
            } else if (code == 2) {
                bool busy = worker > 0 && worker_action.rfind("device.update-", 0) == 0;
                if (busy) {
                    if (settings.focus == 2 &&
                        (worker_action == "device.update-download" ||
                         (worker_action == "device.update-auto" && update_status["state"] == "downloading"))) {
                        stop_worker();
                    }
                } else if (settings.focus == 0) {
                    start_worker("device.update-check");
                } else if (settings.focus == 1) {
                    if (update_status["prepared"] == "1") {
                        confirm("update-apply", Page::Maintenance);
                    } else if (update_status["state"] == "available" || update_status["state"] == "cancelled" ||
                               update_status["state"] == "error") {
                        start_worker("device.update-download");
                    }
                } else if (settings.focus == 2) {
                    show_detail("Release notes", update_status["notes"].empty() ? locale.text("No release notes yet.")
                                                                                : update_status["notes"]);
                } else if (settings.focus == 3) {
                    if (device_status["previous"].empty()) {
                        notify("No previous build available.");
                    } else {
                        confirm("rollback", Page::Maintenance);
                    }
                } else if (settings.focus == 6) {
                    show_picker("Automatic updates", {"Off", "Check automatically", "Download automatically"},
                                std::clamp(std::atoi(experience["auto_update"].c_str()), 0, 2),
                                [this](int n) { save_experience("auto_update", n); });
                } else if (settings.focus == 4) {
                    confirm("clear-cache", Page::Maintenance);
                } else if (settings.focus == 7) {
                    if (update_stage() != UpdateStage::None) {
                        confirm("update-discard", Page::Maintenance);
                    }
                } else {
                    start_worker("device.diagnostics");
                }
            }
        } else if (settings.page == Page::Timezone) {
            if (code == 2) {
                save_timezone();
                if (welcome_detour) {
                    welcome_detour_end();
                }
            } else if (code == 0 || code == 1) {
                settings.focus = timezone_region_jump(settings.focus, code == 0 ? -1 : 1);
            }
        } else if (settings.page == Page::Scraper) {
            if (code == 2) {
                scraper_action();
            }
        } else if (settings.page == Page::Achievements) {
            achievements_action(code);
        } else if (code == 2) {
            if (settings.page == Page::Settings && settings.section == 8) {
                if (hardware.poweroff) {
                    confirm("poweroff", Page::Settings);
                }
            } else if (settings.page == Page::Settings && settings.section == 11) {
                open_profiles();
            } else if (settings.page == Page::Settings && settings.section == 12) {
                open_files(); // a Kid profile meets the owner's PIN there, like any locked page (enforce_lock)
            } else if (settings.page == Page::Settings && settings.section == 6) {
                open_controls(false);
            } else if (settings.page == Page::Settings && settings.section == 9) {
                open_updates(Page::Settings);
            } else if (settings.page == Page::DeviceInfo) {
                open_device_detail();
            } else {
                settings.enter();
                if (settings.page == Page::System) {
                    start_worker("device.startup-info");
                }
            }
        }
        dirty = true;
        return;
    }
    if (zoom_action(code)) {
        return; // a zoomed-out wall of games (library_zoom_screen.hpp)
    }
    if (systems_grid_action(code)) {
        return; // the Systems step as a grid (systems_grid.hpp)
    }
    if (systems_menu && (code == 15 || code == 16)) {
        return; // the systems carousel has nothing to jump to or search
    }
    if (!home_menu && (code == 15 || code == 16)) {
        if (code == 15) {
            jump_to_letter();
        } else {
            quick_search();
        }
        return;
    }
    if (home_menu && preferences.home_layout == 1 && (code == 0 || code == 1 || code == 8 || code == 9)) {
        home_column_move(code);
        return;
    }
    if (home_menu && preferences.home_layout == 1 && home_bar_focus >= 0 && (code == 2 || code == 4)) {
        home_bar_activate(home_bar_focus);
        return;
    }
    if (!home_menu && (code == 13 || code == 14)) {
        navigate(code == 13 ? -1 : 1);
        return;
    }
    if (!home_menu && browse_layout() == 2 && (code == 8 || code == 9)) {
        navigate(code == 8 ? -1 : 1);
        return;
    }
    if (code == 0) {
        navigate(-1);
    } else if (code == 1) {
        navigate(1);
    } else if (code == 2) {
        launch();
    } else if (code == 3) {
        if (probe) {
            quit = true;
        } else if (systems_menu) {
            systems_menu = false;
            return_home();
        } else if (!home_menu && preferences.show_systems &&
                   (systems_origin || (home_origin == SIZE_MAX && preferences.view == 0 && !games_all_view()))) {
            open_systems();
        } else if (!home_menu) {
            return_home();
        }
    } else if (code == 4) {
        launch();
    } else if (code == 5) {
        probe = !probe;
    } else if (code == 6) {
        try {
            reload_themes();
            configure_sounds();
            status = "THEME RELOADED";
            std::cout << "Theme reloaded: " << o.theme << std::endl;
        } catch (const std::exception& e) {
            status = "THEME ERROR - RETAINED CURRENT";
            std::cerr << e.what() << std::endl;
        }
    } else if (code == 11 && !home_menu) {
        open_game_options();
    } else if (code == 11) {
        home_editor_open();
    } else if (code == 12 && !home_menu && !systems_menu) {
        choose_library_view();
    } else if (code == 12 && home_menu) {
        update_now();
    }
    dirty = true;
}

void App::touch(int x, int y) {
    if (shutting_down()) {
        return;
    }
    motion_input(2);
    last_activity = s.GetTicks();
    brightness_drag = false;
    volume_drag = false;
    touch_x = x;
    touch_y = y;
    last_input = "TOUCH " + std::to_string(x) + ", " + std::to_string(y);
    dirty = true;
    if (probe) {
        return;
    }
    if (picker_open) {
        picker_touch(x, y);
        return;
    }
    if (filter_sheet_active()) {
        filter_sheet_touch(x, y);
        return;
    }
    if (world_visible() && world().lite && lite_touch(x, y)) {
        return;
    }
    if (settings.page == Page::KidHome) {
        kid_home_tap(x, y);
        return;
    }
    if (settings.page == Page::KidMenu) {
        kid_menu_tap(x, y);
        return;
    }
    if (settings.page == Page::GameSwitcher && !home_switcher && y >= 424 && x >= 200 && x < 440) {
        action(11);
        return;
    }
    if (settings.page != Page::Library && x >= 24 && x <= 76 && y >= 8 && y <= 72) {
        action(3);
        return;
    }
    if (settings.page == Page::Store && store_touch(x, y)) {
        return;
    }
    if (settings.page == Page::Files && files_touch(x, y)) {
        return;
    }
    if (settings.page == Page::ShaderPicker) {
        if (y >= 24 && y <= 66) {
            if (x >= 368 && x <= 488) {
                change_shader_preview(11);
            } else if (x >= 496 && x <= 624) {
                change_shader_preview(12);
            }
            return;
        }
        const auto shown = shader_families_shown();
        for (size_t place = 0; place < shown.size(); place++) {
            if (point_in(shader_chip(int(place)), x, y)) {
                shader_family_jump(shown[place]);
                return;
            }
        }
        return;
    }
    if ((settings.page == Page::Statistics || settings.page == Page::Passport) && y >= 424 && x >= 200 && x < 440) {
        action(11);
        return;
    }
    if (settings.page == Page::Passport && y < 424) {
        passport_touch(x, y);
        return;
    }
    if (settings.page == Page::SaveGallery && y >= 424 && x >= 200 && x < 440) {
        action(x < 320 ? 11 : 12);
        return;
    }
    if (settings.page == Page::Maintenance && y >= 424 && x >= 200 && x < 440) {
        action(12);
        return;
    }
    if (settings.page == Page::GameInfo && y >= 78 && y < 424) {
        game_info_touch(x, y);
        return;
    }
    if (settings.page != Page::Library && y >= 424) {
        if (x < 200) {
            action(3);
        } else if (x >= 440) {
            action(settings.page == Page::Keyboard ? 4 : 2);
        }
        return;
    }
    if (settings.page == Page::PortFiles && beam_files) {
        for (int i = 0; i < 4; ++i) {
            if (point_in(beam_transfer_button(i), x, y)) {
                settings.focus = i;
                action(2);
                break;
            }
        }
        return;
    }
    if (world_board()) {
        if (paged_board() && x >= 574 && y >= 82 && y < 414) {
            board_focus(board_slot() % 6 + (y < 248 ? 0 : 6));
            return;
        }
        for (int slot = 0; slot < board_count(); ++slot) {
            if (point_in(board_box(slot), x, y)) {
                board_focus(slot);
                action(2);
                break;
            }
        }
        return;
    }
    if (settings.page == Page::Controls && control_capture) {
        controls_action(3);
        return;
    }
    if (list_count() > 0 || settings.page == Page::Wifi || settings.page == Page::Bluetooth ||
        settings.page == Page::Homebrew || settings.page == Page::Cheats || settings.page == Page::ProfileGames) {
        sync_list();
        if (settings.page == Page::ProfileGames && profile_games_header_hit(x, y)) {
            profile_games_header_tap(x);
            return;
        }
        if ((settings.page == Page::Wifi || settings.page == Page::Bluetooth) && x >= 476 && y >= 24 && y <= 66) {
            start_worker(settings.page == Page::Wifi ? "device.scan" : "device.bt-scan");
            return;
        }
        if (settings.page == Page::Cheats && cheat_header_hit(x, y)) {
            cheat_header_tap(x);
            return;
        }
        if (settings.page == Page::Homebrew && homebrew_header_hit(x, y)) {
            const auto shelves = homebrew_shelves();
            const auto at = std::find(shelves.begin(), shelves.end(), homebrew_system);
            const int from = at == shelves.end() ? 0 : int(at - shelves.begin());
            const int to = (x - homebrew_tabs_left()) / 72;
            if (to != from) {
                homebrew_open(shelves[size_t(to)]);
                view_route = to < from ? ViewTravel::Back : ViewTravel::Forward;
            }
            return;
        }
        if (x >= 596 && y >= list_top && y < list_top + list_height) {
            int thumb = std::max(54, list_height * list_height / std::max(1, list_content()));
            int top = list_top + (list_max_scroll() ? list_scroll * (list_height - thumb) / list_max_scroll() : 0);
            scroll_grab = y >= top && y < top + thumb ? y - top : thumb / 2;
            scroll_drag = true;
            scroll_cue_at = s.GetTicks();
            micro_until = scroll_cue_at + 90;
            scroll_to(y);
            return;
        }
        if (x >= 24 && x < 590 && y >= list_top && y < list_top + list_height) {
            int local = y - list_top + list_scroll, index = row_at(local);
            if (index >= 0) {
                if (settings.page == Page::Settings) {
                    settings.section = section_order[size_t(index)];
                } else {
                    settings.focus = index;
                }
                if (settings.page == Page::Sound && index == 0) {
                    volume_drag = true;
                    change_volume(
                        std::clamp(int(std::round((x - sound_track_x) * 20.0 / sound_track_width)) * 5, 0, 100));
                } else if (settings.page == Page::EmulatorOptions) {
                    if (!open_setting_picker()) {
                        change_emulator_option(x < 420 ? -1 : 1);
                    }
                } else if (settings.page == Page::Appearance &&
                           (appearance_row_id(settings.page, index, world_index != 0) == 0 ||
                            appearance_row_id(settings.page, index, world_index != 0) == 3) &&
                           x >= segment_bounds(index, 0).x - 4) {
                    choose_appearance(x >= segment_bounds(index, 1).x ? 1 : 0);
                } else if (auto spec = choice_spec(settings.page, index);
                           spec && x >= choice_bounds(index, spec->names, 0).x - 4) {
                    // A tap on a choice selects it directly; a tap on the title steps to the next one.
                    int hit = -1;
                    for (int option = 0; option < int(spec->names.size()); option++) {
                        if (x >= choice_bounds(index, spec->names, option).x) {
                            hit = option;
                        }
                    }
                    if (hit >= 0 && hit != spec->value) {
                        choose_choice(settings.page, index, hit);
                    }
                    dirty = true;
                } else {
                    action(2);
                }
            }
        }
        return;
    }
    if (settings.page == Page::Colours) {
        colours_touch(x, y);
        return;
    }
    if (settings.page == Page::ProfilePicker) {
        profile_picker_touch(x, y);
        return;
    }
    if (settings.page == Page::PinPad) {
        pin_touch(x, y);
        return;
    }
    if (settings.page == Page::Profiles) {
        profiles_touch(x, y);
        return;
    }
    if (settings.page == Page::ProfileChoose) {
        profile_choose_touch(x, y);
        return;
    }
    if (settings.page == Page::Motion) {
        if (x < 28 || x > 612 || y < motion_row(0) || y >= motion_row(4) ||
            (y - motion_row(0)) % motion_pitch() >= 72) {
            return;
        }
        settings.focus = (y - motion_row(0)) / motion_pitch();
        if (settings.focus < 2) {
            action(2);
            return;
        }
        const int row = settings.focus;
        if (row == 2 && (y >= motion_row(row) + 44 || x < motion_segment_x(row, 0) ||
                         (preferences.view_style == ViewStyle::Theme && x < motion_segment_x(row, 1)))) {
            show_signatures();
            return;
        }
        for (int i = 0; i < (row == 2 ? int(view_style_titles.size()) : 3); i++) {
            if (x >= motion_segment_x(row, i) && x < motion_segment_x(row, i) + motion_width(row)) {
                if (row == 2) {
                    preferences.view_style = ViewStyle(i);
                } else {
                    preferences.view_speed = i;
                }
                remember_appearance();
                dirty = true;
            }
        }
        return;
    }
    if (settings.page == Page::ApplyShader) {
        if (x >= 28 && x <= 612 && y >= 174 && y < 326) {
            int index = (y - 174) / 86;
            if ((y - 174) % 86 < 66) {
                settings.focus = index;
                action(2);
            }
        }
        return;
    }
    if (settings.page == Page::QuickMenu && port_manager()) {
        port_manager_touch(x, y);
        return;
    }
    if (settings.page == Page::QuickMenu) {
        if (hardware.power && x >= 400 && y < 78) { // the power mode in the header
            show_power_picker();
            return;
        }
        if (world_visible()) {
            const auto items = world_quick_items();
            for (size_t i = 0; i < items.size(); ++i) {
                if (point_in(world_quick_box(int(i), int(items.size())), x, y)) {
                    settings.focus = items[i];
                    quick_action();
                    break;
                }
            }
            return;
        }
        if (x >= 28 && x <= 612) {
            if (y >= quick_top && y < quick_top + quick_wide_height) {
                if (!rewind_tile_shown()) { // two wide tiles, as the bottom row
                    if (x > 312 && x < 328) {
                        return;
                    }
                    settings.focus = x >= 328 ? 12 : 0;
                } else {
                    if ((x - 28) % 200 >= 184) {
                        return; // between the tiles
                    }
                    settings.focus = x >= 428 ? 12 : x >= 228 ? 13 : 0;
                }
            } else if (y >= quick_grid_top && y < quick_grid_top + 3 * quick_grid_pitch &&
                       (y - quick_grid_top) % quick_grid_pitch < quick_tile_height && (x - 28) % 200 < 184) {
                const int tile = 1 + ((y - quick_grid_top) / quick_grid_pitch) * 3 + (x - 28) / 200;
                if ((tile == 1 || tile == 2) && !save_tiles_shown()) {
                    return; // the note where Save and Load were
                }
                settings.focus = tile;
            } else if (y >= quick_bottom_top && y < quick_bottom_top + quick_wide_height) {
                const auto row = quick_bottom_row();
                const int pitch = 600 / int(row.size());
                if (x < 28 || (x - 28) % pitch >= pitch - 16) {
                    return; // between the tiles
                }
                settings.focus = row[size_t(std::min((x - 28) / pitch, int(row.size()) - 1))];
            } else {
                return;
            }
            quick_action();
        }
        return;
    }
    if (settings.page == Page::LeaveGame) {
        if (x >= 28 && x <= 612 && y >= 210 && y < 408) {
            int index = (y - 210) / 70;
            if ((y - 210) % 70 < 58) {
                settings.focus = index;
                action(2);
            }
        }
        return;
    }
    if (settings.page != Page::Library) {
        if (settings.page == Page::Keyboard) {
            if (!edit_buffer.empty() && point_in({568, 103, 40, 38}, x, y)) {
                edit_buffer.clear();
                edit_cursor = 0;
                search_changed();
                return;
            }
            if (secret_field() && point_in({460, 103, 104, 38}, x, y)) {
                secret_shown = !secret_shown;
                dirty = true;
                return;
            }
            auto rows = keyboard_rows();
            for (size_t row = 0; row < rows.size(); row++) {
                for (size_t col = 0; col < rows[row].size(); col++) {
                    if (point_in(rows[row][col].bounds, x, y)) {
                        key_row = int(row);
                        key_col = int(col);
                        key_focus_visible = false;
                        keyboard_choose();
                        return;
                    }
                }
            }
        } else if (settings.page == Page::Display && x >= 44 && x <= 596 && y >= slider_band().first &&
                   y <= slider_band().second) {
            brightness_drag = true;
            int value = std::clamp(5 + int(std::round((x - 56) * 19.0 / 528)) * 5, 5, 100);
            change_system(4, value / 5 - system_preferences.brightness / 5);
        } else if (settings.page == Page::Confirm && confirmation == "profile-remove" && y >= 254 && y <= 314 &&
                   x >= 28 && x <= 612) {
            action(11); // the Back up first row
        } else if (settings.page == Page::Confirm && y >= 365 && y <= 413 && x >= 28 && x <= 612) {
            settings.focus = x >= 332 ? 1 : 0;
            action(2);
        }
        dirty = true;
        return;
    }
    if (home_menu && preferences.home_layout == 1) {
        home_column_touch(x, y);
        return;
    }
    if (!home_menu) {
        auto header = library_header_layout();
        auto inside = [&](SDL_Rect bounds) {
            return x >= bounds.x && x < bounds.x + bounds.w && y >= bounds.y && y < bounds.y + bounds.h;
        };
        if (inside(header.back)) {
            action(3);
        } else if (systems_menu && inside(header.zoom)) {
            systems_grid_set((preferences.systems_grid + 1) % (LibraryZoom::deepest + 1));
        } else if (inside(header.zoom)) {
            zoom_go((zoom.target + 1) % (LibraryZoom::deepest + 1), s.GetTicks());
        } else if (inside(header.view)) {
            action(12);
        } else if (inside(header.options)) {
            action(11);
        } else if (discovery_active() && inside(header.clear)) {
            clear_discovery();
        } else if (inside(header.search)) {
            quick_search();
        } else if (discovery_active() && model.games.empty() && point_in({80, 326, 232, 48}, x, y)) {
            quick_search();
        } else if (discovery_active() && model.games.empty() && point_in({328, 326, 232, 48}, x, y)) {
            clear_discovery();
        } else if (favourites_empty() && point_in({160, 326, 320, 48}, x, y)) {
            browse_from_favourites();
        }
    }
}

int App::cover_hit(int x, int y) {
    int play_width = std::max(92, label_width("Play", 16) + 48);
    if (y >= 386 && y < 414 && x >= 320 - play_width / 2 && x < 320 + play_width / 2) {
        return int(model.selected);
    }
    int found = -1;
    double nearest = 10;
    for (int index = std::max(0, int(std::floor(carousel.position)) - 3);
         index < std::min(int(navigation_count()), int(std::floor(carousel.position)) + 4); index++) {
        double distance = index - carousel.position, depth = std::min(2.0, std::abs(distance));
        int size = int(std::lround(224 - depth * 34)),
            left = int(std::lround(320 + distance * carousel.item_spacing)) - size / 2, top = 151 + int(depth * 18);
        auto bounds =
            media.fitted_box(surfaces.back().renderer, item_folder(size_t(index)) / "box.bmp", {left, top, size, size});
        if (x >= bounds.x - 3 && x < bounds.x + bounds.w + 3 && y >= bounds.y - 3 && y < bounds.y + bounds.h + 3 &&
            std::abs(distance) < nearest) {
            found = index;
            nearest = std::abs(distance);
        }
    }
    return found;
}

void App::pointer_begin(int x, int y) {
    end_reveal();
    if (mu.lid_dark) {
        return; // a closed lid can rest on the lower screen
    }
    // Keep screen coordinates separate from the moving page's hit-test coordinates.
    finger_start_x = finger_x = x;
    finger_start_y = finger_y = y;
    finger_dragged = false;
    if (settings.page == Page::KidHome || settings.page == Page::KidMenu) {
        // Before the toasts: a note on a Little kid's screen never takes the touch meant for a game.
        contact_x = down_x = x;
        contact_y = down_y = y;
        pointer_down = true;
        pointer_at = s.GetTicks();
        last_activity = pointer_at;
        if (settings.page == Page::KidHome) {
            kid_home_press(x, y);
        } else {
            kid_hold_fired = false;
        }
        dirty = true;
        return;
    }
    toast_held = toast_touch(x, y);
    if (toast_held) {
        return;
    }
    if (cc_pointer(0, x, y)) {
        contact_x = down_x = x;
        contact_y = down_y = y;
        pointer_down = true; // the mouse's moves come only while a press is down
        pointer_at = s.GetTicks();
        dirty = true;
        return;
    }
    if (playing_world()) {
        pointer_down = true;
        pointer_at = last_activity = s.GetTicks();
        down_x = contact_x = x;
        down_y = contact_y = y;
        dirty = true;
        return;
    }
    if (zoom_pointer(0, x, y) || systems_grid_pointer(0, x, y)) {
        return;
    }
    if (settings.page == Page::Photo && !picker_open) {
        contact_x = down_x = x;
        contact_y = down_y = y;
        pointer_down = true;
        pointer_at = s.GetTicks();
        photo_pointer(x, y, 0);
        return;
    }
    if (settings.page == Page::Rewind && !picker_open) {
        contact_x = down_x = x;
        contact_y = down_y = y;
        pointer_down = true;
        pointer_at = s.GetTicks();
        rewind_pointer(x, y, 0);
        return;
    }

    if (home_editing() && !picker_open) { // no edge gestures: a tile may be dragged anywhere
        view_motion.stop();
        view_touch_dx = view_touch_dy = 0;
        contact_x = down_x = x;
        contact_y = down_y = y;
        pointer_down = true;
        touch_tail = false;
        pointer_at = s.GetTicks();
        edge_gesture = EdgeGesture::None;
        home_editor_press(x, y);
        return;
    }
    if (vt.open && !picker_open) {
        view_touch_dx = view_touch_dy = 0;
        contact_x = down_x = x;
        contact_y = down_y = y;
        pointer_down = true;
        touch_tail = false;
        pointer_at = s.GetTicks();
        // An edge touch waits, as everywhere: a swipe goes Home or Back, a release where it began is a plain tap.
        edge_gesture = gestures_available() ? (y >= 470   ? EdgeGesture::Bottom
                                               : x <= 10  ? EdgeGesture::Left
                                               : x >= 630 ? EdgeGesture::Right
                                                          : EdgeGesture::None)
                                            : EdgeGesture::None;
        if (!page_drag.departing()) {
            page_drag.reset();
        }
        if (edge_gesture == EdgeGesture::None) {
            voice_press(x, y);
        }
        return;
    }
    if (chat_open) {
        view_touch_dx = view_touch_dy = 0;
        contact_x = down_x = x;
        contact_y = down_y = y;
        pointer_down = true;
        touch_tail = false;
        pointer_at = s.GetTicks();
        // As elsewhere, an edge touch waits: a swipe goes Home or Back, a release where it began is a plain tap.
        edge_gesture = gestures_available() ? (y >= 470   ? EdgeGesture::Bottom
                                               : x <= 10  ? EdgeGesture::Left
                                               : x >= 630 ? EdgeGesture::Right
                                                          : EdgeGesture::None)
                                            : EdgeGesture::None;
        if (!page_drag.departing()) {
            page_drag.reset();
        }
        if (edge_gesture == EdgeGesture::None) {
            chat_press(x, y);
        }
        return;
    }
    if (music_open && !picker_open) {
        view_touch_dx = view_touch_dy = 0;
        contact_x = down_x = x;
        contact_y = down_y = y;
        pointer_down = true;
        touch_tail = false;
        pointer_at = s.GetTicks();
        // An edge touch waits, as everywhere: a swipe goes Home or Back, a release where it began is a plain tap.
        edge_gesture = gestures_available() ? (y >= 470   ? EdgeGesture::Bottom
                                               : x <= 10  ? EdgeGesture::Left
                                               : x >= 630 ? EdgeGesture::Right
                                                          : EdgeGesture::None)
                                            : EdgeGesture::None;
        if (!page_drag.departing()) {
            page_drag.reset();
        }
        if (edge_gesture == EdgeGesture::None) {
            music_press(x, y);
        }
        return;
    }
    hold.release(4000);
    if (launching) {
        pointer_source = PointerSource::None;
        return;
    }
    // Hit-test the view actually under the finger, then settle it so a
    // held gesture is never chasing moving controls. Preserve its offset.
    motion_touch = true;
    auto point = view_motion.unproject(x, y, view_drawn_at);
    // Pixels belonging to the departing page cannot activate the new page.
    if (view_previous_ready && !view_motion.destination_visible(x, y, view_drawn_at)) {
        motion_touch = false;
        pointer_source = PointerSource::None;
        return;
    }
    if (preferences.view_style == ViewStyle::Push && view_motion.running && view_previous_ready) {
        auto layers = view_motion.push(view_drawn_at);
        if (point.first < 0 || point.first >= 640 || (!layers.incoming_above && x >= layers.outgoing)) {
            motion_touch = false;
            pointer_source = PointerSource::None;
            return;
        }
    }
    point = motion_hits.unproject(point.first, point.second);
    view_touch_dx = point.first - x;
    view_touch_dy = point.second - y;
    x = point.first;
    y = point.second;
    if (view_motion.running && world_destination_ready) {
        std::swap(view_canvas, view_previous);
        world_destination_ready = false;
    }
    view_motion.stop();
    // A finger stops whatever was still coasting or settling; the page under a departing gesture keeps leaving.
    list_motion.stop();
    if (picker_open && gallery_sheet() && picker_motion.settling) {
        scroll_picker(gallery_offset());
    }
    picker_motion.stop();
    filter_motion.stop();
    browser_motion.stop();
    if (!page_drag.departing()) {
        page_drag.reset();
    }
    contact_x = x;
    contact_y = y;
    touch_tail = false;
    options_ready = false;
    dirty = true;
    edge_gesture = gestures_available() ? (y >= 470   ? EdgeGesture::Bottom
                                           : x <= 10  ? EdgeGesture::Left
                                           : x >= 630 ? EdgeGesture::Right
                                                      : EdgeGesture::None)
                                        : EdgeGesture::None;
    pointer_down = true;
    scroll_drag = false;
    picker_rail = picker_swipe = false;
    detail_drag = detail_rail = info_rail = false;
    list_touch = list_swipe = tap_pending = false;
    down_x = x;
    down_y = y;
    home_swipe = false;
    home_loop();
    pressed_game = navigation_selected();
    pointer_at = s.GetTicks();
    hold_felt = false;
    // A touch that begins on a gesture edge belongs to the gesture until it
    // is released: a plain release there still counts as a tap.
    if (edge_gesture != EdgeGesture::None) {
        tap_pending = true;
        return;
    }
    mark_library_press(x, y);
    if (settings.page == Page::BootWarning) {
        boot_touch_candidate = boot_displayed && !boot_touch_wait_release && x >= 0 && x < 640 && y >= 0 && y < 480;
        return;
    }
    if (o.boot_startup && (!session_initialized || boot_touch_wait_release)) {
        boot_touch_wait_release = true;
        return;
    }
    if (settings.page == Page::Welcome && !picker_open) {
        return;
    }
    browser_list_touch = browser_rail = false;
    carousel.item_spacing = !home_menu && browse_layout() == 1 ? 158 : Carousel::spacing;
    if (picker_open && !picker_detail) {
        tap_pending = true;
        if (picker_scrollable() && y >= picker_top() + 64 && y < picker_top() + 64 + picker_height()) {
            picker_scroll_start = picker_scroll;
            picker_motion.begin(pointer_at, picker_scroll);
            if (picker_max_scroll() > 0 && picker_on_rail(x)) {
                tap_pending = false;
                picker_rail = true;
                picker_motion.stop(); // the thumb places the list; nothing to release
                int local = y - picker_top() - 64, offset = picker_thumb_offset();
                picker_grab = local >= offset && local < offset + picker_thumb() ? local - offset : picker_thumb() / 2;
                scroll_cue_at = s.GetTicks();
                micro_until = scroll_cue_at + 90;
                seek_picker(y);
            } else if (gallery_sheet() || (x >= 40 && x < 560)) {
                picker_swipe = true;
            }
        }
        return;
    }
    if (!probe && filter_sheet_active()) {
        // A slider follows the finger from the press; elsewhere a tap toggles on release and a drag scrolls.
        filter_touch = true;
        filter_drag = -1;
        filter_armed = false;
        filter_scroll_start = filter_scroll;
        filter_motion.begin(pointer_at, filter_scroll);
        filter_rail = false;
        if (filter_rail_press(x, y)) {
            return;
        }
        if (filter_slider_press(x, y)) {
            return;
        }
        tap_pending = true;
        list_touch = false;
        return;
    }
    if (!probe && !home_menu && settings.page == Page::Library && browse_layout() == 2 && y >= LibraryViewport::top &&
        y < LibraryViewport::top + LibraryViewport::height) {
        browser_list.moving = false;
        if (x >= 592 && x < 628 && navigation_count()) {
            scroll_cue_at = s.GetTicks();
            browser_rail = true;
            browser_grab =
                y >= browser_list.thumb_top(navigation_count()) &&
                        y < browser_list.thumb_top(navigation_count()) + browser_list.thumb(navigation_count())
                    ? y - browser_list.thumb_top(navigation_count())
                    : browser_list.thumb(navigation_count()) / 2;
            browser_list.seek(y, browser_grab, navigation_count());
            model.selected = size_t(browser_list.first());
            carousel.reset(model.selected);
            return;
        }
        browser_list_touch = true;
        browser_scroll_start = browser_list.scroll;
        browser_motion.begin(pointer_at, browser_list.scroll);
        tap_pending = true;
        return;
    }
    if (!probe && (lite_home() || lite_settings())) {
        tap_pending = true;
        return;
    }
    if (!probe && home_menu && settings.page == Page::Library && preferences.home_layout == 1) {
        tap_pending = home_swipe = true;
        return;
    }
    constexpr int arrow_width = RailGeometry::left, right_arrow_x = RailGeometry::left + RailGeometry::width;
    if (!probe && settings.page == Page::Library && (home_menu || browse_layout() != 2) && navigation_count() &&
        y >= 409 && y < 480) {
        if (x < arrow_width) {
            carousel.sync_input(pointer_at);
            hold.press(4000, -1, pointer_at);
            navigate(-1);
            return;
        }
        if (x >= right_arrow_x) {
            carousel.sync_input(pointer_at);
            hold.press(4000, 1, pointer_at);
            navigate(1);
            return;
        }
    }
    bool horizontal_seek = x >= arrow_width && x < right_arrow_x;
    if (!probe && settings.page == Page::Library && navigation_count() &&
        ((y >= LibraryViewport::top && y < LibraryViewport::top + LibraryViewport::height) ||
         (horizontal_seek && y >= 409 && y < 480))) {
        if (y >= 409) {
            carousel.seek_down(x, y, navigation_count(), pointer_at);
        } else {
            carousel.down(x, y, false, pointer_at);
        }
        if (carousel.range) {
            auto selected = carousel.drag(x, navigation_count());
            if (home_menu) {
                home_selected = home_list()[selected];
            } else if (systems_menu) {
                systems_selected = selected;
            } else {
                model.selected = selected;
                browser_list.reveal(selected, navigation_count());
            }
            selected_at = s.GetTicks();
            dirty = true;
        }
        return;
    }
    if (picker_open && picker_detail && !picker_storage && y >= 164 && y < 398) {
        detail_drag = true;
        detail_rail = x >= 578 && detail_max_scroll() > 0;
        gesture_scroll = detail_scroll;
        if (detail_rail) {
            detail_grab = detail_bar().grab(y, detail_scroll);
            scroll_detail_rail(y);
        }
        return;
    }
    if (!probe && settings.page == Page::GameInfo && !picker_open && x >= 580 && info_bar.hit(y)) {
        info_rail = true;
        info_grab = info_bar.grab(y, info_scroll);
        info_scroll = info_bar.seek(y, info_grab);
        return;
    }
    if (!probe && settings.page == Page::ShaderPicker && shader_pointer_down(x, y)) {
        return;
    }
    if (!probe && settings.page != Page::Library) {
        if (!picker_open && world_board()) {
            tap_pending = true;
            return;
        }
        if (!picker_open && settings.page == Page::PortFiles && beam_files) {
            tap_pending = true;
            return;
        }
        bool slider = !picker_open && slider_hit(x, y);
        bool rail = !picker_open && list_count() > 0 && x >= 596 && y >= list_top && y < list_top + list_height;
        if (!slider && !rail) {
            tap_pending = true;
            list_touch = !picker_open && list_count() > 0 && y >= list_top && y < list_top + list_height;
            sync_list();
            gesture_scroll = list_scroll;
            list_motion.begin(pointer_at, list_scroll);
            return;
        }
    }
    if (!probe && !home_menu && settings.page == Page::Library && y < LibraryViewport::top) {
        tap_pending = true;
        return;
    }
    touch(x, y);
}

void App::pointer_move(int x, int y) {
    finger_x = x;
    finger_y = y;
    finger_dragged |= std::abs(x - finger_start_x) >= 18 || std::abs(y - finger_start_y) >= 18;
    if (pointer_down && world_visible() && preferences.touch_indicator && !chat_open) {
        dirty = true;
    }
    if (toast_held) {
        return;
    }
    if (playing_world() && !cc.shade.visible()) {
        contact_x = x;
        contact_y = y;
        return;
    }
    if (cc_pointer(1, x, y)) {
        contact_x = x;
        contact_y = y;
        return;
    }
    if (settings.page == Page::KidHome || settings.page == Page::KidMenu) {
        if (pointer_down) {
            contact_x = x;
            contact_y = y;
            if (settings.page == Page::KidHome) {
                kid_home_drag(x, y);
            }
            dirty = true;
        }
        return;
    }
    if (zoom_pointer(1, x, y) || systems_grid_pointer(1, x, y)) {
        return;
    }
    if (settings.page == Page::Photo && !picker_open) {
        if (pointer_down) {
            contact_x = x;
            contact_y = y;
            photo_pointer(x, y, 1);
        }
        return;
    }
    if (settings.page == Page::Rewind && !picker_open) {
        if (pointer_down) {
            contact_x = x;
            contact_y = y;
            rewind_pointer(x, y, 1);
        }
        return;
    }
    if (home_editing() && !picker_open) {
        if (pointer_down) {
            contact_x = x;
            contact_y = y;
            home_editor_drag(x, y);
        }
        return;
    }
    if (vt.open && !picker_open) {
        if (pointer_down) {
            contact_x = x;
            contact_y = y;
            page_drag_follow(x, y); // the page follows an edge pull, as on every other page
            if (edge_gesture != EdgeGesture::None) {
                edge_gesture_move(x, y);
            } else {
                voice_drag(x, y);
            }
            dirty = true;
        }
        return;
    }
    if (chat_open) {
        if (pointer_down) {
            contact_x = x;
            contact_y = y;
            page_drag_follow(x, y); // the page follows an edge pull, as on every other page
            if (edge_gesture != EdgeGesture::None) {
                edge_gesture_move(x, y);
            } else {
                chat_drag(x, y);
            }
            dirty = true;
        }
        return;
    }
    if (music_open && !picker_open) {
        if (pointer_down) {
            contact_x = x;
            contact_y = y;
            page_drag_follow(x, y); // the page follows an edge pull, as on every other page
            if (edge_gesture != EdgeGesture::None) {
                edge_gesture_move(x, y);
            } else {
                music_drag(x, y);
            }
            dirty = true;
        }
        return;
    }
    x += view_touch_dx;
    y += view_touch_dy;
    if (!pointer_down) {
        return;
    }
    if (contact_x != x || contact_y != y) {
        contact_x = x;
        contact_y = y;
        dirty = true;
    }
    page_drag_follow(x, y);
    if (edge_gesture_move(x, y)) {
        return;
    }
    if (!library_control_active(LibraryPress::LeftArrow, rail_left_bounds()) &&
        !library_control_active(LibraryPress::RightArrow, rail_right_bounds())) {
        hold.release(4000);
    }
    if (settings.page == Page::BootWarning) {
        return;
    }
    if (shader_drag) {
        if (std::abs(y - down_y) > 12) {
            shader_carousel.moved = true;
        }
        int index = int(shader_carousel.drag(x, shader_choices.size()));
        if (index != settings.focus) {
            settings.focus = index;
            selected_at = s.GetTicks();
            haptic_detent();
        }
        dirty = true;
        return;
    }
    if (info_rail) {
        info_scroll = info_bar.seek(y, info_grab);
        dirty = true;
        return;
    }
    if (picker_open && picker_rail) {
        seek_picker(y);
        return;
    }
    if (picker_open && picker_swipe) {
        if (std::abs(y - down_y) > 8) {
            tap_pending = false;
            const int row = picker_scroll / picker_stride();
            scroll_picker(picker_motion.drag(s.GetTicks(), picker_scroll_start + down_y - y, 0, picker_max_scroll()));
            if (picker_scroll / picker_stride() != row) {
                haptic_detent();
            }
        }
        return;
    }
    if (detail_drag) {
        if (detail_rail) {
            scroll_detail_rail(y);
        } else {
            detail_scroll = std::clamp(gesture_scroll + (down_y - y) / 28, 0, detail_max_scroll());
        }
        dirty = true;
        return;
    }
    if (filter_touch && filter_sheet_active()) {
        if (filter_rail) {
            filter_seek(y);
        } else if (filter_drag >= 0 && filter_armed) {
            const int dx = std::abs(x - down_x), dy = std::abs(y - down_y);
            if (dy > 10 && dy > dx) {
                // a vertical swipe that began on a slider scrolls the sheet instead
                filter_drag = -1;
                filter_armed = false;
                tap_pending = false;
                filter_drag_scroll(y);
            } else if (dx >= 6) {
                filter_armed = false;
                filter_slider_drag(x);
            }
        } else if (filter_drag >= 0) {
            filter_slider_drag(x);
        } else if (std::abs(y - down_y) > 8) {
            tap_pending = false;
            filter_drag_scroll(y);
        }
        return;
    }
    if (browser_rail) {
        browser_list.seek(y, browser_grab, navigation_count());
        model.selected = size_t(browser_list.first());
        carousel.reset(model.selected);
        dirty = true;
        return;
    }
    if (browser_list_touch) {
        if (std::abs(y - down_y) > 12) {
            tap_pending = false;
            browser_list.scroll = browser_motion.drag(s.GetTicks(), browser_scroll_start + down_y - y, 0,
                                                      browser_list.maximum(navigation_count()));
            if (navigation_count()) {
                if (size_t(browser_list.first()) != model.selected) {
                    haptic_detent();
                }
                model.selected = size_t(browser_list.first());
                carousel.reset(model.selected);
            }
            dirty = true;
        }
        return;
    }
    if (list_touch) {
        if (std::abs(y - down_y) > 8) {
            list_swipe = true;
        }
        if (list_swipe) {
            tap_pending = false;
            const int row = list_scroll / row_pitch();
            list_scroll = list_motion.drag(s.GetTicks(), gesture_scroll + down_y - y, 0, list_max_scroll());
            if (list_scroll / row_pitch() != row) {
                haptic_detent();
            }
            dirty = true;
        }
        return;
    }
    if (tap_pending && (std::abs(x - down_x) > 12 || std::abs(y - down_y) > 12)) {
        tap_pending = false;
    }
    if (scroll_drag) {
        scroll_to(y);
        return;
    }
    if (carousel.dragging) {
        if (std::abs(y - down_y) > 12) {
            carousel.moved = true;
        }
        auto selected = carousel.drag(x, navigation_count());
        carousel.sample(s.GetTicks());
        if (selected != navigation_selected()) {
            if (home_menu) {
                home_selected = home_list()[selected];
            } else if (systems_menu) {
                systems_selected = selected;
            } else {
                model.selected = selected;
                browser_list.reveal(selected, navigation_count());
            }
            selected_at = s.GetTicks();
            haptic_detent();
        }
        dirty = true;
    } else if (brightness_drag || volume_drag) {
        const int before = volume_drag ? hardware.volume_percent : system_preferences.brightness;
        if (volume_drag) {
            change_volume(std::clamp(int(std::round((x - sound_track_x) * 20.0 / sound_track_width)) * 5, 0, 100));
        } else {
            touch(std::clamp(x, 44, 596), std::clamp(y, slider_band().first, slider_band().second));
        }
        if ((volume_drag ? hardware.volume_percent : system_preferences.brightness) != before) {
            haptic_detent();
        }
    } else if (probe) {
        touch_x = x;
        touch_y = y;
        last_input = "Touch " + std::to_string(x) + ", " + std::to_string(y);
        dirty = true;
    }
}

void App::pointer_end(int x, int y) {
    // Activities, sheets and page changes can consume the release or reset navigation.
    if (pointer_down && world_visible() && preferences.animations && !chat_open && !launching && !mu.lid_dark &&
        !kid_swallow_release && !finger_dragged && std::abs(x - finger_start_x) < 18 &&
        std::abs(y - finger_start_y) < 18) {
        blooms[next_bloom] = {world_index, x, y, s.GetTicks(), settings.page, home_menu, playing_world()};
        next_bloom = (next_bloom + 1) % blooms.size();
        dirty = true;
    }
    if (std::exchange(kid_swallow_release, false)) {
        pointer_down = false;
        pointer_source = PointerSource::None;
        dirty = true;
        return;
    }
    if ((settings.page == Page::KidHome || settings.page == Page::KidMenu) && pointer_down) {
        // A Little kid's screens own their touches whole: no toast, no Home swipe.
        toast_held = false;
        if (settings.page == Page::KidHome) {
            kid_home_release(x, y);
        } else if (!kid_hold_fired && std::abs(x - down_x) < 28 && std::abs(y - down_y) < 28) {
            touch(down_x, down_y);
        }
        pointer_down = false;
        pointer_source = PointerSource::None;
        release_at = s.GetTicks();
        dirty = true;
        return;
    }
    if (std::exchange(toast_held, false)) {
        return;
    }
    if (cc_pointer(2, x, y)) {
        pointer_down = false;
        pointer_source = PointerSource::None;
        release_at = s.GetTicks();
        dirty = true;
        return;
    }
    if (playing_world()) {
        const bool tap = pointer_down && std::abs(x - down_x) < 18 && std::abs(y - down_y) < 18;
        pointer_down = false;
        pointer_source = PointerSource::None;
        dirty = true;
        const auto activity = world().activity;
        if (tap) {
            toy_touch(x, y);
        } else if ((activity == World::Activity::Glide || activity == World::Activity::Merge) && down_y >= 64 &&
                   down_y < 420 && std::max(std::abs(x - down_x), std::abs(y - down_y)) >= 32) {
            toy_key(std::abs(x - down_x) > std::abs(y - down_y) ? (x > down_x ? 1 : 0) : (y > down_y ? 9 : 8));
        }
        return;
    }
    // A Home swipe goes (or springs back) as the finger lifts. When it goes, the app it closed no longer owns the
    // release and the rest falls through to the plain page's release.
    home_gesture_release(y);
    if (settings.page == Page::KidHome) {
        if (pointer_down) {
            kid_home_release(x, y);
        }
        pointer_down = false;
        pointer_source = PointerSource::None;
        release_at = s.GetTicks();
        dirty = true;
        return;
    }
    if (zoom_pointer(2, x, y) || systems_grid_pointer(2, x, y)) {
        return;
    }
    if (settings.page == Page::Rewind && !picker_open) {
        if (pointer_down) {
            rewind_pointer(x, y, 2);
        }
        pointer_down = false;
        pointer_source = PointerSource::None;
        dirty = true;
        return;
    }
    if (settings.page == Page::Photo && !picker_open) {
        if (pointer_down) {
            photo_pointer(x, y, 2);
        }
        pointer_down = false;
        pointer_source = PointerSource::None;
        dirty = true;
        return;
    }
    if (home_editing() && !picker_open) {
        if (pointer_down) {
            home_editor_release(x, y);
            pointer_down = false;
            pointer_source = PointerSource::None;
            release_at = s.GetTicks();
            dirty = true;
        }
        return;
    }
    if (vt.open && !picker_open) {
        if (pointer_down) {
            if (edge_gesture != EdgeGesture::None) {
                edge_gesture = EdgeGesture::None;
                voice_press(down_x, down_y);
            }
            if (page_drag.holding()) {
                page_drag.settle(s.GetTicks()); // lifted short of the gesture: springs back
            }
            voice_release(x, y);
            pointer_down = false;
            pointer_source = PointerSource::None;
            release_at = s.GetTicks();
            dirty = true;
        }
        return;
    }
    if (chat_open) {
        if (pointer_down) {
            if (edge_gesture != EdgeGesture::None) {
                edge_gesture = EdgeGesture::None;
                chat_press(down_x, down_y);
            }
            if (page_drag.holding()) {
                page_drag.settle(s.GetTicks()); // lifted short of the gesture: springs back
            }
            chat_release();
            pointer_down = false;
            pointer_source = PointerSource::None;
            dirty = true;
        }
        return;
    }
    if (music_open && !picker_open) {
        if (pointer_down) {
            if (edge_gesture != EdgeGesture::None) {
                edge_gesture = EdgeGesture::None;
                music_press(down_x, down_y);
            }
            if (page_drag.holding()) {
                page_drag.settle(s.GetTicks()); // lifted short of the gesture: springs back
            }
            music_release(x, y);
            pointer_down = false;
            pointer_source = PointerSource::None;
            release_at = s.GetTicks();
            touch_tail = preferences.touch_indicator && preferences.animations;
            dirty = true;
        }
        return;
    }
    hold.release(4000);
    x += view_touch_dx;
    y += view_touch_dy;
    if (!pointer_down) {
        return;
    }
    edge_gesture = EdgeGesture::None;
    release_at = s.GetTicks();
    if (page_drag.holding()) {
        page_drag.settle(release_at); // lifted short of the gesture: the page springs back
    }
    if (picker_open && picker_swipe) {
        picker_motion.release(release_at, 0, picker_max_scroll());
    }
    if (filter_touch && filter_sheet_active() && !filter_rail && filter_drag < 0) {
        filter_motion.release(release_at, 0, filter_max_scroll());
    }
    if (browser_list_touch && !tap_pending) {
        browser_motion.release(release_at, 0, browser_list.maximum(navigation_count()));
    }
    if (list_touch && list_swipe) {
        list_motion.release(release_at, 0, list_max_scroll());
    }
    // A press that never became a swipe (a tap, a slider, a rail, a touch that changed the page) still began a finger
    // drag. Left held, it kept the rows at the press's position and refused every key's glide until the next touch:
    // the arrows "did not scroll the first time".
    for (auto* motion : {&list_motion, &picker_motion, &filter_motion, &browser_motion}) {
        if (motion->dragging) {
            motion->stop();
        }
    }
    touch_tail = preferences.touch_indicator && preferences.animations;
    dirty = true;
    pointer_down = false;
    pointer_source = PointerSource::None;
    scroll_drag = false;
    picker_rail = picker_swipe = false;
    detail_drag = detail_rail = info_rail = false;
    brightness_drag = false;
    volume_drag = false;
    filter_touch = false;
    filter_rail = false;
    if (filter_drag >= 0 && filter_armed) {
        filter_slider_drag(x); // a tap: the handle jumps to the stop touched
    }
    filter_drag = -1;
    filter_armed = false;
    if (o.boot_startup && boot_touch_wait_release) {
        boot_touch_wait_release = false;
        boot_touch_candidate = false;
        return;
    }
    if (settings.page == Page::Welcome && !picker_open) {
        welcome_touch(x, y);
        return;
    }
    if (settings.page == Page::BootWarning) {
        // leaving the USB drive takes the A key: a stray touch must not pull it from the computer
        bool accept = boot_touch_candidate && !boot_touch_wait_release && !o.usb_drive_screen;
        boot_touch_candidate = false;
        boot_touch_wait_release = false;
        if (accept) {
            continue_boot();
        }
        return;
    }
    if (shader_drag) {
        shader_drag = false;
        shader_carousel.dragging = false;
        if (shader_carousel.moved || shader_carousel.range) {
            focus_shader(settings.focus);
            return;
        }
        const int index = int(shader_carousel.tapped(x, shader_choices.size()));
        const bool apply =
            index == settings.focus && std::abs(shader_carousel.position - index) < .08 && y >= 128 && y < 330;
        focus_shader(index);
        if (apply) {
            choose_shader();
        }
        return;
    }
    if (browser_rail) {
        browser_rail = false;
        return;
    }
    if (browser_list_touch) {
        browser_list_touch = false;
        bool tap = tap_pending && std::abs(x - down_x) <= 12 && std::abs(y - down_y) <= 12;
        tap_pending = false;
        int hit = browser_list.row_at(y, model.games.size());
        if (tap && x >= 24 && x < 592 && hit >= 0) {
            size_t index = size_t(hit);
            select_game(index, false);
            if (index == pressed_game) {
                if (s.GetTicks() - pointer_at >= 600) {
                    open_game_options();
                } else {
                    launch();
                }
            }
        }
        return;
    }
    bool tapped = tap_pending && std::abs(x - down_x) <= 12 && std::abs(y - down_y) <= 12;
    tap_pending = list_touch = list_swipe = false;
    if (tapped) {
        touch(x, y);
        brightness_drag = volume_drag = scroll_drag = false;
        return;
    }
    if (std::exchange(home_swipe, false) && home_menu && preferences.home_layout == 1 &&
        settings.page == Page::Library && std::abs(x - down_x) >= 60 &&
        std::abs(x - down_x) > 2 * std::abs(y - down_y)) {
        // A swipe across the tiles: the next page, or one step along an endless row.
        const int code = x < down_x ? 1 : 0;
        if (!home_paged()) {
            action(code);
        } else {
            home_turn(code ? 1 : -1, {0, down_y, 0, 0});
        }
        return;
    }
    if (carousel.dragging) {
        carousel.dragging = false;
        if (carousel.moved || carousel.range) {
            // Settles on the nearest item; only a hard flick coasts on past it.
            select_navigation(carousel.flick_target(release_at, navigation_count()));
            return;
        }
        long raw = !home_menu && browse_layout() == 1
                       ? cover_hit(x, y)
                       : long(std::llround(carousel.position + (x - 320) / carousel.item_spacing));
        if (carousel.loop) {
            raw = long(carousel.item(raw));
        }
        if (raw < 0 || raw >= long(navigation_count())) {
            carousel.select(navigation_selected(), s.GetTicks());
            dirty = true;
            return;
        }
        size_t index = size_t(raw);
        bool launch_selected = index == pressed_game && std::abs(carousel.distance(double(index))) < 0.08 &&
                               y >= LibraryViewport::top && y < LibraryViewport::top + LibraryViewport::height;
        select_navigation(index);
        if (launch_selected) {
            if (!home_menu && !systems_menu && s.GetTicks() - pointer_at >= 600) {
                open_game_options();
            } else {
                launch();
            }
        }
    }
}

bool App::mouse_position(Uint32 window, int& x, int& y) {
    (void)x;
    if (o.preview) {
        if (y < 480 && !pointer_down) {
            return false;
        }
        y -= 480;
        return true;
    }
    return surfaces.size() > 1 && window == surfaces[1].id;
}

void App::raw_touch(const TouchPoint& point, Uint32 now) {
    SoundAction sound_action(*this, 2);
    if (!departure_action.empty()) {
        return;
    }
    if (o.boot_startup && boot_touch_wait_release && (point.kind == 2 || point.kind == 3)) {
        boot_touch_wait_release = false;
        boot_touch_candidate = false;
        cancel_navigation();
        return;
    }
    if (o.game_menu && point.kind != 1) {
        menu_input = "touch " +
                     std::string(point.kind == 0   ? "down"
                                 : point.kind == 2 ? "up"
                                                   : "cancel") +
                     " at " + std::to_string(point.x) + "," + std::to_string(point.y);
    }
    if (zoom_bottom_touch(point.kind, point.x, point.y, now)) { // half of a pinch across both screens
        raw_touch_seen = true;
        raw_touch_at = now;
        dirty = true;
        return;
    }
    if (point.kind == 0) {
        if (pointer_down && pointer_source != PointerSource::Raw) {
            return;
        }
        pointer_source = PointerSource::Raw;
    } else if (pointer_source != PointerSource::Raw) {
        return;
    }
    raw_touch_seen = true;
    raw_touch_at = now;
    last_activity = now;
    auto before = settings.page;
    if (point.kind == 0) {
        pointer_begin(point.x, point.y);
    } else if (point.kind == 1) {
        pointer_move(point.x, point.y);
    } else if (point.kind == 2) {
        pointer_end(point.x, point.y);
    } else {
        cc_pointer(3, point.x, point.y);
        cancel_navigation();
        brightness_drag = volume_drag = false;
        carousel.select(navigation_selected(), now);
    }
    if (before != settings.page) {
        page_at = now;
        hold.clear();
    }
    dirty = true;
}

void App::event(SDL_Event e) {
    if (o.port_menu && port_idle && e.type != SDL_QUIT) {
        return; // the port is playing
    }
    if (o.mainline && (e.type == SDL_JOYBUTTONDOWN || e.type == SDL_JOYBUTTONUP) &&
        (o.preview || mainline_pads.count(e.jbutton.which)) && !mainline_controls.normalize(e)) {
        return;
    }
    // Where the built-in sticks are, always: the calibration page opens on the truth. Other pads are not measured.
    if (e.type == SDL_JOYAXISMOTION &&
        (mainline_controls.joypads.empty() || mainline_controls.joypads.count(e.jaxis.which))) {
        sticks.move(e.jaxis.axis, e.jaxis.value);
        if (settings.page == Page::StickCalibration) {
            dirty = true;
            if (std::abs(int(e.jaxis.value)) > 8000) {
                last_activity = s.GetTicks(); // turning the sticks is using the screen: it does not dim or sleep
            }
        }
    }
    capture_view_for_input(e);
    if (o.game_menu) {
        note_menu_input(e);
    }
    auto before = settings.page;
    const int before_focus = settings.focus;
    handle_input(e);
    if (before != settings.page) {
        settings.remember(before, before_focus);
        if (before == Page::LibraryOptions) {
            backup_requested = false;
        }
        page_at = s.GetTicks();
        hold.clear();
        dirty = true;
    }
}

void App::handle_input(const SDL_Event& e) {
    // Declared before the sound action, so the cue it plays on leaving still knows a button asked for it.
    struct ButtonFeel {
        Haptics& h;

        ~ButtonFeel() { h.from_button = false; }
    } button_feel{haptics};

    haptics.from_button = e.type == SDL_KEYDOWN || e.type == SDL_KEYUP || e.type == SDL_JOYBUTTONDOWN ||
                          e.type == SDL_JOYBUTTONUP || e.type == SDL_JOYHATMOTION || e.type == SDL_JOYAXISMOTION ||
                          e.type == SDL_CONTROLLERBUTTONDOWN || e.type == SDL_CONTROLLERBUTTONUP ||
                          e.type == SDL_CONTROLLERAXISMOTION;
    SoundAction sound_action(*this, 2);
    if (!departure_action.empty()) {
        return;
    }
    if (e.type == SDL_KEYDOWN || e.type == SDL_JOYBUTTONDOWN || e.type == SDL_JOYHATMOTION ||
        e.type == SDL_JOYAXISMOTION || e.type == SDL_MOUSEWHEEL) {
        motion_touch = false;
    }
    if (launching) {
        if (e.type == SDL_QUIT) {
            quit = true;
        }
        const char* mapped = std::getenv("RGDS_BUTTON_B");
        if ((e.type == SDL_KEYDOWN && (e.key.keysym.sym == SDLK_ESCAPE || e.key.keysym.sym == SDLK_b)) ||
            (e.type == SDL_JOYBUTTONDOWN && e.jbutton.button == (mapped ? std::atoi(mapped) : 1))) {
            action(3);
        }
        return;
    }
    if (!touchscreen.available() && o.boot_startup && boot_touch_wait_release &&
        (e.type == SDL_FINGERUP || e.type == SDL_MOUSEBUTTONUP)) {
        boot_touch_wait_release = false;
        boot_touch_candidate = false;
        cancel_navigation();
        return;
    }
    if (e.type == SDL_KEYUP && boot_blocked_keys.erase(e.key.keysym.sym)) {
        return;
    }
    if (e.type == SDL_JOYBUTTONUP && boot_blocked_buttons.erase({e.jbutton.which, e.jbutton.button})) {
        return;
    }
    if (e.type == SDL_KEYDOWN && boot_blocked_keys.count(e.key.keysym.sym)) {
        return;
    }
    if (e.type == SDL_JOYBUTTONDOWN && boot_blocked_buttons.count({e.jbutton.which, e.jbutton.button})) {
        return;
    }
    if (e.type == SDL_JOYHATMOTION && menu_held_hats.count(e.jhat.which)) {
        if (e.jhat.value == SDL_HAT_CENTERED) {
            menu_held_hats.erase(e.jhat.which);
        }
        return;
    }
    bool anbernic_key = e.type == SDL_KEYDOWN && (e.key.keysym.sym == SDLK_HOME || e.key.keysym.sym == SDLK_AC_HOME ||
                                                  e.key.keysym.sym == SDLK_AC_BACK || e.key.keysym.sym == SDLK_MENU);
    bool anbernic_button = e.type == SDL_JOYBUTTONDOWN && joystick_source(e.jbutton.button) == control_menu;
    if (!o.game_menu && session_initialized && cc_input(e, anbernic_key || anbernic_button)) {
        return;
    }
    if (chat_open && !cc.shade.visible()) {
        if (anbernic_key || anbernic_button) {
            chat_action(3);
            return;
        }
        if (chat_event(e)) {
            return;
        }
    }
    if (music_open && (anbernic_key || anbernic_button)) {
        music_action(7);
        return;
    }
    if (home_editing() && !picker_open && (anbernic_key || anbernic_button)) {
        home_editor_close();
        return;
    }
    if (vt.open && (anbernic_key || anbernic_button)) {
        voice_action(7);
        return;
    }
    // Menu + R (or Print Screen on a keyboard) takes a screenshot; a lone Menu opens the switcher on release.
    if (album_chord(e, anbernic_button)) {
        return;
    }
    if (!o.game_menu && settings.page == Page::KidHome && (anbernic_key || anbernic_button)) {
        return; // no switcher, no search and no PIN pad from a button on a Little kid's screen
    }
    if (!o.game_menu && session_initialized && settings.page != Page::BootWarning &&
        (anbernic_key || anbernic_button)) {
        // The Anbernic button opens the game switcher; the Home key the game search.
        if (anbernic_button) {
            launcher_switcher_shortcut();
        } else if (!e.key.repeat) {
            launcher_search_shortcut();
        }
        return;
    }
    if (settings.page == Page::Controls && control_capture) {
        if (e.type == SDL_WINDOWEVENT && e.window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
            controls_action(3);
            return;
        }
        if (e.type == SDL_KEYDOWN && !e.key.repeat && e.key.keysym.sym != SDLK_VOLUMEUP &&
            e.key.keysym.sym != SDLK_VOLUMEDOWN) {
            if (e.key.keysym.sym == SDLK_ESCAPE || e.key.keysym.sym == SDLK_HOME || e.key.keysym.sym == SDLK_AC_HOME ||
                e.key.keysym.sym == SDLK_MENU) {
                controls_action(3);
                return;
            }
            const std::map<SDL_Keycode, int> keys = {
                {SDLK_a, 0},      {SDLK_b, 1},   {SDLK_x, 2},  {SDLK_y, 3},    {SDLK_l, 4},         {SDLK_r, 5},
                {SDLK_RETURN, 6}, {SDLK_TAB, 7}, {SDLK_UP, 8}, {SDLK_DOWN, 9}, {SDLK_LEFT, 10},     {SDLK_RIGHT, 11},
                {SDLK_q, 12},     {SDLK_e, 13},  {SDLK_z, 14}, {SDLK_c, 15},   {SDLK_BACKSPACE, 16}};
            auto found = keys.find(e.key.keysym.sym);
            if (found != keys.end()) {
                capture_control(found->second);
                boot_blocked_keys.insert(e.key.keysym.sym);
            }
            return;
        }
        if (e.type == SDL_JOYBUTTONDOWN) {
            int source = joystick_source(e.jbutton.button);
            if (source == control_menu) {
                controls_action(3);
            } else if (source >= 0) {
                capture_control(source);
                boot_blocked_buttons.insert({e.jbutton.which, e.jbutton.button});
            }
            return;
        }
        if (e.type == SDL_JOYHATMOTION) {
            int source = hat_source(e.jhat.value);
            if (source >= 0) {
                capture_control(source);
            }
            return;
        }
    }
    if (o.boot_startup && !o.boot_warning && !session_initialized) {
        if (e.type == SDL_KEYDOWN) {
            boot_blocked_keys.insert(e.key.keysym.sym);
            return;
        }
        if (e.type == SDL_JOYBUTTONDOWN) {
            boot_blocked_buttons.insert({e.jbutton.which, e.jbutton.button});
            return;
        }
    }
    if (settings.page == Page::BootWarning) {
        bool fresh = boot_displayed && (!e.common.timestamp || int32_t(e.common.timestamp - boot_displayed_at) >= 0);
        if (e.type == SDL_KEYDOWN) {
            if (e.key.keysym.sym == SDLK_ESCAPE || e.key.keysym.sym == SDLK_b) {
                return;
            }
            if (e.key.keysym.sym == SDLK_a || e.key.keysym.sym == SDLK_RETURN) {
                boot_blocked_keys.insert(e.key.keysym.sym);
                if (fresh && !e.key.repeat) {
                    continue_boot();
                }
            }
            return;
        }
        if (e.type == SDL_JOYBUTTONDOWN) {
            const char* a = std::getenv("RGDS_BUTTON_A");
            if (e.jbutton.button == (a ? std::atoi(a) : 0) || e.jbutton.button == 7) {
                boot_blocked_buttons.insert({e.jbutton.which, e.jbutton.button});
                if (fresh) {
                    continue_boot();
                }
            }
            return;
        }
    }
    if (s.GetTicks() < input_guard_until &&
        (e.type == SDL_KEYDOWN || e.type == SDL_JOYBUTTONDOWN || e.type == SDL_JOYHATMOTION ||
         e.type == SDL_JOYAXISMOTION || e.type == SDL_FINGERDOWN || e.type == SDL_MOUSEBUTTONDOWN)) {
        return;
    }
    const char* menu_external = std::getenv("RGDS_MENU_EXTERNAL");
    bool owned_menu_keys = embedded_menu && menu_external && std::string(menu_external) == "1";
    if (owned_menu_keys && e.type == SDL_KEYDOWN &&
        (e.key.keysym.sym == SDLK_HOME || e.key.keysym.sym == SDLK_AC_HOME || e.key.keysym.sym == SDLK_AC_BACK ||
         e.key.keysym.sym == SDLK_MENU)) {
        return;
    }
    if (owned_menu_keys && (e.type == SDL_JOYBUTTONDOWN || e.type == SDL_JOYBUTTONUP) && e.jbutton.button == 8) {
        return;
    }
    if (o.game_menu && !owned_menu_keys && anbernic_key) {
        if (!e.key.repeat && menu_status["state"] != "busy" && menu_pending_token.empty()) {
            picker_open = false;
            cancel_navigation();
            settings.page = Page::QuickMenu;
            settings.focus = 0;
            dirty = true;
        }
        return;
    }
    if (e.type == SDL_KEYDOWN && (e.key.keysym.sym == SDLK_VOLUMEUP || e.key.keysym.sym == SDLK_VOLUMEDOWN)) {
        if (!volume_keys.available() && !std::getenv("RGDS_VOLUME_EXTERNAL")) {
            change_volume(hardware.volume_percent + (e.key.keysym.sym == SDLK_VOLUMEUP ? 5 : -5));
        }
        return;
    }
    if (e.type == SDL_KEYDOWN || e.type == SDL_TEXTINPUT || e.type == SDL_JOYBUTTONDOWN || e.type == SDL_JOYHATMOTION ||
        e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_FINGERDOWN || e.type == SDL_FINGERMOTION) {
        last_activity = s.GetTicks();
    }
    if (e.type == SDL_QUIT) {
        quit = true;
        return;
    }
    if (e.type == SDL_RENDER_DEVICE_RESET) {
        throw std::runtime_error("Graphics device reset; restarting RGDS before using stale textures");
    }
    if (e.type == SDL_RENDER_TARGETS_RESET) {
        rounded.clear();
        media.clear();
        shader_preview.clear();
        top_seen.clear();
        dirty = true;
        return;
    }
    if (e.type == SDL_KEYUP) {
        hold.release(e.key.keysym.sym);
        return;
    }
    if (e.type == SDL_JOYBUTTONUP) {
        hold.release(1000 + e.jbutton.button);
        return;
    }
    if (e.type == SDL_WINDOWEVENT) {
        if (e.window.event == SDL_WINDOWEVENT_LEAVE) {
            scroll_hover = browser_hover = false;
        }
        if (e.window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
            hold.clear();
            bool pointer_window = o.preview || embedded_menu || !e.window.windowID ||
                                  (surfaces.size() > 1 && e.window.windowID == surfaces[1].id);
            if (pointer_source != PointerSource::Raw && pointer_window) {
                cancel_navigation();
                brightness_drag = volume_drag = false;
                carousel.select(navigation_selected(), s.GetTicks());
            }
        }
        dirty = true;
        return;
    }
    if (settings.page == Page::Keyboard && e.type == SDL_TEXTINPUT) {
        std::string value = e.text.text;
        insert_text(value);
        dirty = true;
        return;
    }
    if (e.type == SDL_KEYDOWN && settings.page == Page::Keyboard) {
        switch (e.key.keysym.sym) {
        case SDLK_ESCAPE:
            finish_edit(false);
            break;
        case SDLK_RETURN:
            finish_edit(true);
            break;
        case SDLK_BACKSPACE:
            erase_character();
            break;
        case SDLK_DELETE:
            delete_character();
            break;
        case SDLK_HOME:
            edit_cursor = 0;
            dirty = true;
            break;
        case SDLK_END:
            edit_cursor = edit_buffer.size();
            dirty = true;
            break;
        case SDLK_TAB: {
            auto at = keyboard_submit(keyboard_rows());
            key_row = at.first;
            key_col = at.second;
            dirty = true;
            break;
        }
        case SDLK_LEFT:
            action(0);
            break;
        case SDLK_RIGHT:
            action(1);
            break;
        case SDLK_UP:
            action(8);
            break;
        case SDLK_DOWN:
            action(9);
            break;
        default:
            break;
        }
        return;
    }
    const bool gallery = picker_open && gallery_sheet();
    const bool y_shortcut =
        (world_visible() && world().lite && settings.page == Page::Settings) ||
        gallery || signature_picker() || settings.page == Page::QuickMenu || settings.page == Page::Library ||
        settings.page == Page::ShaderPicker || settings.page == Page::SaveGallery ||
        settings.page == Page::Maintenance || settings.page == Page::ProfileGames || settings.page == Page::Album ||
        settings.page == Page::Photo || settings.page == Page::Files || settings.page == Page::Store;
    if (e.type == SDL_KEYDOWN && !e.key.repeat) {
        if (!picker_open && horizontal_hold_page() &&
            (e.key.keysym.sym == SDLK_LEFT || e.key.keysym.sym == SDLK_RIGHT)) {
            hold.press(e.key.keysym.sym, e.key.keysym.sym == SDLK_LEFT ? -1 : 1, s.GetTicks());
        }
        if (!picker_open && settings.page == Page::Library && !home_menu &&
            (e.key.keysym.sym == SDLK_LEFTBRACKET || e.key.keysym.sym == SDLK_RIGHTBRACKET)) {
            hold.press(e.key.keysym.sym, e.key.keysym.sym == SDLK_LEFTBRACKET ? -1 : 1, s.GetTicks());
        }
        // Up/down repeat in every list and picker; +-2 tells the poll it is vertical.
        if (e.key.keysym.sym == SDLK_UP || e.key.keysym.sym == SDLK_DOWN) {
            hold.press(e.key.keysym.sym, e.key.keysym.sym == SDLK_UP ? -2 : 2, s.GetTicks());
        }
        last_input = "Key " + std::to_string(e.key.keysym.sym);
        dirty = true;
        switch (e.key.keysym.sym) {
        case SDLK_LEFT:
            action(0);
            break;
        case SDLK_RIGHT:
            action(1);
            break;
        case SDLK_UP:
            action(8);
            break;
        case SDLK_DOWN:
            action(9);
            break;
        case SDLK_RETURN:
        case SDLK_a:
            action(2);
            break;
        case SDLK_ESCAPE:
        case SDLK_b:
            action(3);
            break;
        case SDLK_TAB:
        case SDLK_c:
            if (!o.game_menu && !picker_open && !music_open && settings.page != Page::ProfilePicker) {
                settings.section = 2;
                settings.page = Page::LibraryOptions;
                settings.focus = 0;
            }
            break;
        case SDLK_F1:
            if (!o.game_menu) {
                action(5);
            }
            break;
        case SDLK_AC_HOME:
        case SDLK_HOME:
        case SDLK_AC_BACK:
        case SDLK_MENU:
            action(7);
            break;
        case SDLK_SLASH:
            if (settings.page == Page::Library && !home_menu && !picker_open) {
                quick_search();
            }
            break;
        case SDLK_r:
            action(6);
            break;
        case SDLK_s:
            action(7);
            break;
        case SDLK_x:
            action(11);
            break;
        case SDLK_y:
            if (y_shortcut) {
                action(12);
            }
            break;
        case SDLK_LEFTBRACKET:
            if (gallery || settings.page == Page::ShaderPicker || settings.page == Page::Cheats || music_open ||
                settings.page == Page::Homebrew || settings.page == Page::Store || settings.page == Page::Passport ||
                settings.page == Page::ProfileGames || settings.page == Page::Photo || settings.page == Page::Files ||
                settings.page == Page::Rewind || (settings.page == Page::Library && !home_menu)) {
                action(13);
            }
            break;
        case SDLK_RIGHTBRACKET:
            if (gallery || settings.page == Page::ShaderPicker || settings.page == Page::Cheats ||
                settings.page == Page::Homebrew || settings.page == Page::Store || settings.page == Page::Passport ||
                settings.page == Page::ProfileGames || music_open || settings.page == Page::Photo ||
                settings.page == Page::Files || settings.page == Page::Rewind ||
                (settings.page == Page::Library && !home_menu)) {
                action(14);
            }
            break;
        case SDLK_q:
            if ((settings.page == Page::Library && !home_menu) || music_open ||
                (settings.page == Page::Keyboard && edit_field == 4)) {
                action(15);
            }
            break;
        case SDLK_e:
            if ((settings.page == Page::Library && !home_menu) || music_open ||
                (settings.page == Page::Keyboard && edit_field == 4)) {
                action(16);
            }
            break;
        default:
            break;
        }
    } else if (e.type == SDL_JOYBUTTONDOWN) {
        // The sound toy's L and R step through its six sounds, the Home editor's through its tray.
        if ((vt.open || home_editing()) && !picker_open && (e.jbutton.button == 4 || e.jbutton.button == 5)) {
            action(e.jbutton.button == 4 ? 13 : 14);
            return;
        }
        // The music player has its own use for all four shoulders: tabs or skipping, shuffle and repeat.
        if (music_open && !picker_open) {
            const int source = joystick_source(e.jbutton.button);
            if (source == 12 || source == 13) {
                action(source == 12 ? 15 : 16);
                return;
            }
            if (e.jbutton.button == 4 || e.jbutton.button == 5) {
                action(e.jbutton.button == 4 ? 13 : 14);
                return;
            }
        }
        if (((settings.page == Page::Library && !home_menu) || (settings.page == Page::Keyboard && edit_field == 4)) &&
            (joystick_source(e.jbutton.button) == 12 || joystick_source(e.jbutton.button) == 13)) {
            action(joystick_source(e.jbutton.button) == 12 ? 15 : 16);
            return;
        }

        // The shoulders step shader families and the cheats tabs; elsewhere they stand in for Left/Right.
        if ((gallery || settings.page == Page::ShaderPicker || settings.page == Page::Cheats ||
             settings.page == Page::Homebrew || settings.page == Page::Store || settings.page == Page::Passport ||
             settings.page == Page::ProfileGames || settings.page == Page::Photo || settings.page == Page::Files ||
             settings.page == Page::Rewind ||
             (settings.page == Page::Keyboard && secret_field())) && // L: show the password
            (e.jbutton.button == 4 || e.jbutton.button == 5)) {
            action(e.jbutton.button == 4 ? 13 : 14);
            return;
        }
        if (!picker_open && horizontal_hold_page() && (e.jbutton.button == 4 || e.jbutton.button == 5)) {
            hold.press(1000 + e.jbutton.button, e.jbutton.button == 4 ? -1 : 1, s.GetTicks());
        }
        const char* a = std::getenv("RGDS_BUTTON_A");
        const char* b = std::getenv("RGDS_BUTTON_B");
        const char* select = std::getenv("RGDS_BUTTON_SETTINGS");
        if (e.jbutton.button == (a ? std::atoi(a) : 0)) {
            action(2);
        } else if (e.jbutton.button == (b ? std::atoi(b) : 1)) {
            action(3);
        } else if (e.jbutton.button == 4) {
            action(0);
        } else if (e.jbutton.button == 5) {
            action(1);
        } else if (e.jbutton.button == (select ? std::atoi(select) : 6)) {
            if (!cc_select()) {
                action(7); // Select brings the Control Center down (the photo keeps its own Select)
            }
        } else if (e.jbutton.button == 7) {
            action(4);
        } else if (e.jbutton.button == 8) {
            action(7);
        } else if (e.jbutton.button == 3) {
            action(11);
        } else if (e.jbutton.button == 2 && (y_shortcut || settings.page == Page::Keyboard ||
                                             settings.page == Page::Bluetooth || settings.page == Page::Homebrew)) {
            action(12);
        }
    } else if (e.type == SDL_JOYHATMOTION) {
        hold.release(2000);
        hold.release(2001);
        if (horizontal_hold_page() && (e.jhat.value & (SDL_HAT_LEFT | SDL_HAT_RIGHT))) {
            hold.press(2000, e.jhat.value & SDL_HAT_LEFT ? -1 : 1, s.GetTicks());
        } else if (!(e.jhat.value & (SDL_HAT_LEFT | SDL_HAT_RIGHT)) && (e.jhat.value & (SDL_HAT_UP | SDL_HAT_DOWN))) {
            hold.press(2001, e.jhat.value & SDL_HAT_UP ? -2 : 2, s.GetTicks());
        }
        if (e.jhat.value & SDL_HAT_LEFT) {
            action(0);
        } else if (e.jhat.value & SDL_HAT_RIGHT) {
            action(1);
        } else if (e.jhat.value & SDL_HAT_UP) {
            action(8);
        } else if (e.jhat.value & SDL_HAT_DOWN) {
            action(9);
        }
    } else if (e.type == SDL_JOYAXISMOTION) {
        if (settings.page == Page::StickCalibration) {
            return; // the sticks are what is being looked at; the D-pad moves here
        }
        if (e.jaxis.axis == 0) {
            if (std::abs(int(e.jaxis.value)) < 10000) {
                hold.release(3000);
            } else if (horizontal_hold_page()) {
                hold.press(3000, e.jaxis.value < 0 ? -1 : 1, s.GetTicks());
            }
        }
        if (e.jaxis.axis == 1) {
            if (std::abs(int(e.jaxis.value)) < 10000) {
                hold.release(3001);
            } else {
                hold.press(3001, e.jaxis.value < 0 ? -2 : 2, s.GetTicks());
            }
        }
        auto now = s.GetTicks();
        if (std::abs(static_cast<int>(e.jaxis.value)) > 16000 && now - last_axis > 180) {
            if (e.jaxis.axis == 0) {
                action(e.jaxis.value < 0 ? 0 : 1);
            } else if (e.jaxis.axis == 1) {
                action(e.jaxis.value < 0 ? 8 : 9);
            }
            last_axis = now;
        }
    } else if (e.type == SDL_MOUSEMOTION && !pointer_down) {
        int x = e.motion.x, y = e.motion.y;
        bool in_bottom = mouse_position(e.motion.windowID, x, y);
        bool hover =
            in_bottom && (picker_open ? (picker_scrollable() && picker_max_scroll() > 0 && picker_on_rail(x) &&
                                         y >= picker_top() + 64 && y < picker_top() + 64 + picker_height())
                                      : settings.page != Page::Library && list_max_scroll() > 0 && x >= 596 &&
                                            y >= list_top && y < list_top + list_height);
        bool browser = in_bottom && !picker_open && settings.page == Page::Library && !home_menu &&
                       browse_layout() == 2 && browser_list.maximum(navigation_count()) > 0 && x >= 596 && x < 628 &&
                       y >= LibraryViewport::top && y < LibraryViewport::top + LibraryViewport::height;
        if (hover != scroll_hover || browser != browser_hover) {
            scroll_hover = hover;
            browser_hover = browser;
            dirty = true;
        }
    } else if (e.type == SDL_MOUSEBUTTONDOWN && e.button.which != SDL_TOUCH_MOUSEID &&
               e.button.button == SDL_BUTTON_LEFT) {
        auto now = s.GetTicks();
        if (touchscreen.available() || (raw_touch_seen && now - raw_touch_at < 250) ||
            (sdl_touch_seen && now - sdl_touch_at < 250)) {
            return;
        }
        int x = e.button.x, y = e.button.y;
        if ((pointer_source == PointerSource::None || pointer_source == PointerSource::Mouse) &&
            mouse_position(e.button.windowID, x, y)) {
            if (settings.page == Page::BootWarning && e.common.timestamp &&
                int32_t(e.common.timestamp - boot_displayed_at) < 0) {
                boot_touch_wait_release = true;
            }
            pointer_source = PointerSource::Mouse;
            pointer_begin(x, y);
        }
    } else if (e.type == SDL_MOUSEMOTION && e.motion.which != SDL_TOUCH_MOUSEID && pointer_down &&
               pointer_source == PointerSource::Mouse && (e.motion.state & SDL_BUTTON_LMASK)) {
        int x = e.motion.x, y = e.motion.y;
        if (mouse_position(e.motion.windowID, x, y)) {
            pointer_move(x, y);
        }
    } else if (e.type == SDL_MOUSEBUTTONUP && e.button.which != SDL_TOUCH_MOUSEID) {
        if (pointer_source != PointerSource::Mouse) {
            return;
        }
        int x = e.button.x, y = e.button.y;
        if (e.button.windowID == 0) {
            x = contact_x;
            y = contact_y;
        } else if (!mouse_position(e.button.windowID, x, y)) {
            return;
        }
        pointer_end(x, y);
    } else if (e.type == SDL_MOUSEWHEEL && !probe) {
        if (picker_open) {
            if (picker_scrollable()) {
                if (gallery_sheet()) {
                    picker_motion.stop();
                }
                scroll_picker(picker_scroll - e.wheel.y * 40);
            } else if (e.wheel.y) {
                picker_action(e.wheel.y > 0 ? 8 : 9);
            }
            return;
        }
        if (settings.page == Page::Library) {
            navigate(std::clamp(e.wheel.x ? e.wheel.x : -e.wheel.y, -3, 3));
        } else if (list_count() > 0) {
            sync_list();
            list_scroll = std::clamp(list_scroll - e.wheel.y * 40, 0, list_max_scroll());
            dirty = true;
        }
    } else if (e.type == SDL_FINGERDOWN || e.type == SDL_FINGERMOTION || e.type == SDL_FINGERUP) {
        // Compositor coordinates may span both displays. The calibrated evdev
        // source owns physical touch for its entire lifetime, including idle
        // gaps; SDL must not win a race before the next raw poll.
        auto now = s.GetTicks();
        if (touchscreen.available() || pointer_source == PointerSource::Raw ||
            (pointer_source == PointerSource::None && raw_touch_seen && now - raw_touch_at < 80)) {
            return;
        }
        int x = std::clamp(static_cast<int>(e.tfinger.x * 640), 0, 639),
            y = static_cast<int>(e.tfinger.y * (o.preview ? 960 : 480));
        const int kind = e.type == SDL_FINGERDOWN ? 0 : e.type == SDL_FINGERMOTION ? 1 : 2;
        if (o.preview) {
            // The preview's upper half stands in for the top panel's own touch screen: a second finger there is half
            // of a library pinch. The lower finger dragged up past the hinge stays the lower finger.
            const bool lower_finger =
                pointer_down && pointer_source == PointerSource::SDL && e.tfinger.fingerId == active_finger;
            if (y < 480 && !lower_finger) {
                zoom_top_touch(kind, x, y, now);
                return;
            }
            y -= 480;
        }
        // KMS associates touch with the focused window, which can be the top
        // panel. Physical touch always belongs to the lower DS screen.
        else if (!embedded_menu && surfaces.size() < 2) {
            return;
        }
        y = std::clamp(y, 0, 479);
        if ((kind == 0 && !pointer_down) || zoom_owned ||
            (pointer_source == PointerSource::SDL && e.tfinger.fingerId == active_finger)) {
            if (zoom_bottom_touch(kind, x, y, now)) {
                return;
            }
        }
        if (e.type == SDL_FINGERDOWN) {
            if (pointer_down) {
                return;
            }
            if (settings.page == Page::BootWarning && e.common.timestamp &&
                int32_t(e.common.timestamp - boot_displayed_at) < 0) {
                boot_touch_wait_release = true;
            }
            active_finger = e.tfinger.fingerId;
            pointer_source = PointerSource::SDL;
            sdl_touch_seen = true;
            sdl_touch_at = now;
            pointer_begin(x, y);
        } else if (pointer_source == PointerSource::SDL && e.tfinger.fingerId == active_finger) {
            sdl_touch_at = now;
            if (e.type == SDL_FINGERUP) {
                pointer_end(x, y);
            } else {
                pointer_move(x, y);
            }
        }
    }
    if (dirty && probe) {
        std::cout << last_input << std::endl;
    }
}
