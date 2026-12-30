#pragma once
// The main loop.
// Members of App in main.cpp; included once, right after the class.

bool App::still_reading() const {
    return !library_ready || !summary_ready || collection_loading || visibility_loading || facet_index.loading() ||
           collection_filter.pending() || search_preview.pending() || addon_reader.pending() || media.loading() ||
           worker > 0;
}

bool App::at_rest() const {
    siginfo_t child{};
    if (waitid(P_ALL, 0, &child, WEXITED | WNOHANG | WNOWAIT) == 0 || errno != ECHILD) {
        return false; // a helper still runs, or its answer has not been read
    }
    return !still_reading() && !launching && toasts.empty() && !volume_toast && !hold.active() &&
           !volume_keys.holding() && !power_key.holding() && !pointer_down && !carousel.dragging && !volume_drag &&
           !brightness_drag && !touch_tail && !volume_unsaved && !brightness_unsaved;
}

int App::run() {
    // Scripted animation tests can replay a 16 ms clock even if the software
    // renderer takes longer than a refresh. Real input and normal previews use SDL.
    static std::atomic<Uint32> replay_ticks{1};
    const bool replay = o.preview && !o.boot_startup && !o.boot_warning && !o.usb_drive_screen &&
                        !o.input_script.empty() && o.seconds && std::getenv("RGDS_REPLAY_CLOCK");
    if (replay) {
        s.GetTicks = []() -> Uint32 {
            return replay_ticks.load();
        };
    }
    open();
    if (game_keyboard()) {
        begin_game_keyboard();
    }
    configure_sounds();
    view_motion.seed = ViewMotion::hash(uint32_t(getpid()) ^ uint32_t(std::time(nullptr)));
    for (auto& panel : surfaces) {
        for (const char* name : {"brand/mark-48.bmp", "brand/mark-120.bmp"}) {
            media.warm(panel.renderer, asset_path(name));
        }
        media.warm(panel.renderer, sharp_asset(preferences.dark ? "brand/status-dark.bmp" : "brand/status-light.bmp"));
        media.warm(panel.renderer,
                   asset_path(preferences.dark ? "brand/wordmark-dark.bmp" : "brand/wordmark-light.bmp"));
    }
    const auto began = s.GetTicks();
    boot_scene_at = began;
    last_activity = began;
    int frames = 0;
    Uint32 rest_since = 0;
    // A script's own time. It moves on with the loop, never by more than one idle wait at once: on a busy computer a
    // press would otherwise come before the page it was meant for, and the run would end before its last frames.
    Uint32 script_ms = 0, script_at = began;
    std::set<int> visited_pages;
    if (!o.boot_startup && !o.game_menu && !o.roots.empty()) {
        start_worker("index");
    }
    if (!o.input_script.empty()) {
        std::ifstream file(o.input_script);
        if (!file) {
            throw std::runtime_error("Cannot read input script");
        }
        std::string line;
        while (std::getline(file, line)) {
            if (line.empty() || line[0] == '#') {
                continue;
            }
            std::istringstream record(line);
            Input input{};
            std::string type, key;
            if (!(record >> input.time >> type)) {
                throw std::runtime_error("Invalid preview input script");
            }
            if (type == "key" || type == "key-up") {
                if (!(record >> key)) {
                    throw std::runtime_error("Input key missing");
                }
                input.event.type = type == "key" ? SDL_KEYDOWN : SDL_KEYUP;
                input.event.key.keysym.sym = s.GetKeyFromName(key.c_str());
                if (!input.event.key.keysym.sym) {
                    throw std::runtime_error("Unknown input key");
                }
            } else if (type == "text") {
                input.event.type = SDL_TEXTINPUT;
                std::string value;
                std::getline(record >> std::ws, value);
                if (value.size() > 31) {
                    throw std::runtime_error("Input text too long");
                }
                std::copy(value.begin(), value.end(), input.event.text.text);
            } else if (type == "tap" || type == "click") {
                input.event.type = SDL_MOUSEBUTTONDOWN;
                input.event.button.button = SDL_BUTTON_LEFT;
                if (!(record >> input.event.button.x >> input.event.button.y)) {
                    throw std::runtime_error("Input coordinates missing");
                }
                input.event.button.y += 480;
                input.event.button.windowID = surfaces[0].id;
            } else if (type == "drag") {
                input.event.type = SDL_MOUSEMOTION;
                input.event.motion.state = SDL_BUTTON_LMASK;
                if (!(record >> input.event.motion.x >> input.event.motion.y)) {
                    throw std::runtime_error("Input coordinates missing");
                }
                input.event.motion.y += 480;
                input.event.motion.windowID = surfaces[0].id;
            } else if (type == "release") {
                input.event.type = SDL_MOUSEBUTTONUP;
                input.event.button.button = SDL_BUTTON_LEFT;
            } else if (type == "finger-down" || type == "finger-move" || type == "finger-up") {
                input.event.type = type == "finger-down"   ? SDL_FINGERDOWN
                                   : type == "finger-move" ? SDL_FINGERMOTION
                                                           : SDL_FINGERUP;
                input.event.tfinger.touchId = 1;
                input.event.tfinger.fingerId = 1;
                input.event.tfinger.windowID = surfaces[0].id;
                if (!(record >> input.event.tfinger.x >> input.event.tfinger.y)) {
                    throw std::runtime_error("Finger coordinates missing");
                }
                record >> input.event.tfinger.fingerId;
            } else if (type == "joy-down" || type == "joy-up") {
                input.event.type = type == "joy-down" ? SDL_JOYBUTTONDOWN : SDL_JOYBUTTONUP;
                int button = 0;
                if (!(record >> button) || button < 0 || button > 255) {
                    throw std::runtime_error("Joystick button missing");
                }
                input.event.jbutton.button = Uint8(button);
                input.event.jbutton.which = 0;
                input.event.jbutton.state = type == "joy-down" ? SDL_PRESSED : SDL_RELEASED;
            } else if (type == "joy-axis") {
                int axis = 0, value = 0;
                if (!(record >> axis >> value) || axis < 0 || axis > 3 || value < -32768 || value > 32767) {
                    throw std::runtime_error("Joystick axis missing");
                }
                input.event.type = SDL_JOYAXISMOTION;
                input.event.jaxis.which = 0;
                input.event.jaxis.axis = Uint8(axis);
                input.event.jaxis.value = Sint16(value);
            } else if (type == "joy-hat") {
                int value = 0;
                if (!(record >> value) || value < 0 || value > 15) {
                    throw std::runtime_error("Joystick direction missing");
                }
                input.event.type = SDL_JOYHATMOTION;
                input.event.jhat.which = 0;
                input.event.jhat.hat = 0;
                input.event.jhat.value = Uint8(value);
            } else if (type == "wheel") {
                input.event.type = SDL_MOUSEWHEEL;
                if (!(record >> input.event.wheel.x >> input.event.wheel.y)) {
                    throw std::runtime_error("Wheel delta missing");
                }
            } else if (type == "focus-lost") {
                input.event.type = SDL_WINDOWEVENT;
                input.event.window.event = SDL_WINDOWEVENT_FOCUS_LOST;
                input.event.window.windowID = surfaces[0].id;
            } else {
                throw std::runtime_error("Unknown preview input type");
            }
            inputs.push_back(input);
            if (type == "click") {
                input.time++;
                input.event.type = SDL_MOUSEBUTTONUP;
                inputs.push_back(input);
            }
        }
        std::stable_sort(inputs.begin(), inputs.end(), [](const Input& a, const Input& b) { return a.time < b.time; });
        // A key the script never releases is a tap, as a real keyboard would send; a key-up later on holds it (and repeats) until then.
        std::vector<Input> taps;
        for (size_t i = 0; i < inputs.size(); i++) {
            if (inputs[i].event.type == SDL_KEYDOWN) {
                bool released = false;
                for (size_t j = i + 1; j < inputs.size() && !released; j++) {
                    released = inputs[j].event.type == SDL_KEYUP &&
                               inputs[j].event.key.keysym.sym == inputs[i].event.key.keysym.sym;
                }
                if (!released) {
                    Input up = inputs[i];
                    up.time++;
                    up.event.type = SDL_KEYUP;
                    taps.push_back(up);
                }
            }
        }
        inputs.insert(inputs.end(), taps.begin(), taps.end());
        std::stable_sort(inputs.begin(), inputs.end(), [](const Input& a, const Input& b) { return a.time < b.time; });
    }
    while (!quit && !stopping && (!o.keyboard_parent || getppid() == o.keyboard_parent)) {
        if (frame_log.file) {
            frame_log.loop_top = FrameLog::clock();
        }
        update_health();
        keep_keyboard_draft();
        const bool menu_sleeps = o.game_menu && !o.preview && !game_keyboard(); // those files are the menu's own
        if (menu_sleeps && !sleep_audio_parked && fs::exists(o.data / "session/game-menu.audio-sleep")) {
            sounds.close();
            sleep_audio_parked = true;
            std::ofstream(o.data / "session/game-menu.audio-sleep.ready").put('1');
        }
        if (sleep_audio_parked && !fs::exists(o.data / "session/game-menu.audio-sleep")) {
            sleep_audio_parked = false;
            restore_sleep_audio();
        }
        if (menu_sleeps && fs::exists(o.data / "session/game-menu.wake")) {
            fs::remove(o.data / "session/game-menu.wake");
            reset_after_sleep();
            sleep_audio_parked = false;
            restore_sleep_audio();
        }
        // The emulator owns the displays during play; keep only its lifecycle alive.
        if (launch_phase == LaunchPhase::Playing) {
            haptics.close(); // the game's own rumble needs the pad's effect slots
            ui_trace.mark(UiTrace::Playing, rendered_frames, uint32_t(settings.page));
            poll_launch(0);
            nearby_sync(s.GetTicks()); // friends still see what we play; waves wait for the return
            if (launch_phase == LaunchPhase::Playing) {
                wait_child_exit(launch_child, 1000);
            }
            continue;
        }
        // Apply releases/back actions before held-button repeat or drawing.
        // A slow screenshot/frame must not repeat a key already released.
        ui_trace.mark(UiTrace::Events, rendered_frames, uint32_t(settings.page));
        SDL_Event queued{};
        while (s.PollEvent(&queued)) {
            event(queued);
        }
        // sdl2-compat cannot forward synthetic SDL_TEXTINPUT through SDL_PushEvent.
        // Dispatch the whole script in order, including keys interleaved with text.
        const Uint32 script_now = s.GetTicks();
        script_ms += std::min<Uint32>(script_now - script_at, 60);
        script_at = script_now;
        while (next_input < inputs.size() && script_ms >= inputs[next_input].time) {
            event(inputs[next_input++].event);
        }
        ui_trace.mark(UiTrace::Loop, rendered_frames, uint32_t(settings.page));
        if (!o.cache_report.empty()) {
            visited_pages.insert(int(settings.page));
        }
        if (quit || stopping) {
            break;
        }
        auto now = s.GetTicks();
        const bool muted = hardware.volume && hardware.volume_percent == 0;
        sounds.mute_music(muted);
        sounds.set_master(hardware.volume ? hardware.volume_percent : 100);
        if (muted && sounds.active()) {
            sounds.stop();
        }
        sounds.poll(now);
        haptics.poll();
        // A long press on a game is felt the moment it counts, finger still down.
        if (options_hold() && !hold_felt && now - pointer_at >= 600) {
            hold_felt = true;
            haptics.play(Haptic::Hold);
        }
        // Plugging in a charger, as on a phone: the charger coming online, not the battery's status, which flips
        // between Charging and Discharging every few seconds when a weak port (a computer's 500 mA) can't keep up
        // with the handheld (the RG DS Plus on a Mac buzzed on a clock, 2026-11-24).
        if (charge_seen && hardware.external_power && !was_plugged && !probe) {
            haptics.play(Haptic::Notify);
        }
        charge_seen = true;
        was_plugged = hardware.external_power;
        if (!departure_action.empty() && int32_t(now - departure_at) >= 0) {
            auto request = std::move(departure_action);
            departure_action.clear();
            departure_dispatch = true;
            menu_request(request);
            departure_dispatch = false;
            if (quit) {
                break;
            }
        }
        if (settings.page == Page::Controls && control_capture) {
            if (now - capture_started >= 10000) {
                control_capture = false;
                capture_logical = -1;
                controls_notice = "No button detected. Try again when you're ready.";
                dirty = true;
            } else if (now - capture_clock >= 1000) {
                capture_clock = now;
                dirty = true;
            }
        }
        int volume_delta = volume_keys.poll();
        if (session_initialized && !launching && volume_delta) {
            change_volume(hardware.volume_percent + volume_delta);
        }
        if (volume_toast && now >= volume_toast) {
            volume_toast = 0;
            dirty = true;
        }
        if (o.port_menu) {
            port_poll(now);
        } else {
            port_files_poll(now);
        }
        for (auto point : touchscreen.poll(now - began)) {
            frame_log.touches++;
            if (!(o.port_menu && port_idle)) {
                raw_touch(point, now);
            } else if (port_info_shown()) {
                port_touch(point, now);
            }
        }
        for (auto point : top_touch.poll()) {
            if (++frame_log.top_touches && session_initialized && !(o.port_menu && port_idle)) {
                zoom_top_touch(point.kind, point.x, point.y, now);
            }
        }
        if (o.port_menu && port_idle) {
            port_info_tick(now);
        }
        if (!session_initialized) {
            if (o.seconds && now - began >= Uint32(o.seconds) * 1000) {
                break;
            }
            const bool motion = boot_animating(now);
            if (motion && now - feedback_frame_at >= 33) {
                feedback_frame_at = now;
                dirty = true;
            }
            if (dirty || o.frames) {
                draw(!o.screenshot.empty());
                frames++;
                // RG DS OS: the first frame is on the panels. The session commits a slot on trial only once this is
                // there (usr/libexec/rgds/session): a launcher that is alive but never drew is not a good update.
                if (frames == 1) {
                    if (const char* ready = std::getenv("RGDS_READY_FILE")) {
                        std::ofstream(ready) << "1\n";
                    }
                }
            }
            if (o.frames && frames >= o.frames) {
                break;
            }
            if (o.boot_startup && !o.boot_warning) {
                start_boot_session();
                continue;
            }
            // Behind "Touch to continue": Home is ready by the time the tap comes.
            if (boot_displayed && !o.usb_drive_screen) {
                begin_boot_work();
                poll_library_scan();
                poll_collection();
                poll_visibility();
                poll_system_status(now);
            }
            SDL_Event wait{};
            if (wait_event(&wait, motion ? 16 : input_wake.available() ? 250 : touchscreen.available() ? 8 : 50)) {
                event(wait);
                while (s.PollEvent(&wait)) {
                    event(wait);
                }
            }
            continue;
        }
        poll_library_scan();
        poll_collection();
        poll_visibility();
        poll_search_preview(now);
        if (facet_index.poll()) {
            dirty = true;
        }
        if (auto result = library_summary.poll()) {
            summary = std::move(*result);
            summary_ready = true;
            if (settings.page == Page::Journal) {
                journal_refresh();
            }
            if (settings.page == Page::BatteryHealth) {
                battery_refresh();
            }
            dirty = true;
        }
        day_light_tick(now);
        stick_tick();
        // Battery health follows the gauge while it is open (battery-watch writes a row every 5 minutes).
        if (settings.page == Page::BatteryHealth && now - battery_read_at >= 30000) {
            battery_refresh();
        }
        // Power's Battery health row shows the maximum capacity: read when the page opens, then now and then.
        if (settings.page == Page::Power && (!battery_read_at || now - battery_read_at >= 300000)) {
            battery_refresh();
        }
        if (!o.game_menu && o.boot_startup && library_ready && boot_hardware_ready && !return_writes_pending() &&
            !system.volume_pending() && !system.brightness_pending() && !resume_checked &&
            settings.page != Page::BootWarning && settings.page != Page::Welcome &&
            settings.page != Page::ProfilePicker) {
            resume_checked = true;
            auto ticket = o.data / "session/resume-launch.ini";
            auto saved = fields(ticket);
            std::error_code ec;
            fs::remove(ticket, ec);
            if (!saved["rom"].empty()) {
                search_query.clear();
                discovery_filter = 0;
                discovery_facets = {};
                library_view(0);
                for (size_t i = 0; i < model.games.size(); i++) {
                    if (model.games[i].path.string() == saved["rom"]) {
                        select_game(i, false);
                        home_menu = false;
                        for (int core = 0; core < core_count; core++) {
                            if (saved["core"] == core_ids[core]) {
                                resume_core = core;
                            }
                        }
                        resume_launch = resume_core >= 0;
                        launch();
                        break;
                    }
                }
            }
        }
        poll_return_controls();
        if (!launching) {
            int direction = hold.poll(now);
            // A held button's repeats are button presses too (a held finger is a drag, felt as detents).
            haptics.from_button = direction && !motion_touch;
            if (direction == -2 || direction == 2) {
                action(direction < 0 ? 8 : 9);
                last_activity = now;
            } else if (direction && !picker_open && horizontal_hold_page()) {
                if (settings.page == Page::Library && !music_open && !home_editing()) {
                    hold_navigate(direction, hold.held_for(now));
                } else {
                    action(direction < 0 ? 0 : 1);
                }
                last_activity = now;
            }
            haptics.from_button = false;
        }
        poll_brightness();
        poll_volume();
        poll_control();
        poll_system_status(now);
        if (!launching || launch_preview) {
            poll_service(now);
        }
        home_bar_settle();
        if (!o.preview && !o.game_menu && !launching && worker <= 0 && now - automatic_update_at > 60000) {
            automatic_update_at = now;
            start_worker("device.update-auto");
        }
        store_tick(now); // the Store: its list requests, finished installs, the update badge (store_screen.hpp)
        poll_microphone(now);
        watch_menu(now);
        watch_games(now);
        if (settings.page == Page::Scraper && !service_loaded && worker <= 0) {
            start_worker("status");
            service_loaded = true;
        }
        // every 15 s, every 2 s while Wi-Fi joins or looks for a saved network by itself (the status card follows it)
        const Uint32 poll =
            !device_status["wifi_joining"].empty() || device_status["wifi_looking"] == "1" ? 2000 : 15000;
        if (!o.game_menu && !launching && worker <= 0 && int32_t(now - network_after) >= 0 &&
            (!device_loaded || now - connection_poll >= poll)) {
            refresh_network(now);
        }
        poll_launch(now);
        poll_chat();
        const bool toy_moving = voice_tick(now), music_moving = music_tick(now) || toy_moving;
        if (media.adopt()) {
            dirty = true;
        }
        if (launch_phase == LaunchPhase::Playing) {
            continue;
        }
        for (auto& bloom : blooms) {
            if (bloom.pack && (bloom.pack != world_index || !preferences.animations ||
                               int32_t(now - bloom.at) >= int32_t(TouchBloom::lifetime) || chat_open || launching)) {
                bloom = {};
                dirty = true;
            }
        }
        if (touch_tail && now - release_at >= 140) {
            touch_tail = false;
            dirty = true;
        }
        bool launch_transition = launching && preferences.animations &&
                                 (now - launch_at < (world_visible() ? 700u : 110u) ||
                                  launch_phase == LaunchPhase::Exiting || film_launching());
        if (preferences.animations && homebrew_loading()) {
            dirty = true; // the loader turns
        }
        if (launching && preferences.animations) {
            int head = int((now - launch_at) / 75) % 8;
            if (head != launch_drawn_head) {
                launch_drawn_head = head;
                dirty = true;
            }
        }
        sync_view_motion(now);
        if (!signature_picker()) {
            if (preview_night) {
                s.DestroyTexture(preview_night);
                preview_night = nullptr;
            }
            signature_preview.stop();
            preview_choice = -1;
        } else if (preview_choice != picker_focus) {
            replay_signature();
        }
        if (signature_preview.update(s.GetTicks()) && !signature_preview.running) {
            dirty = true;
        }
        bool view_active = view_motion.active();
        if (view_motion.update(now) && !view_motion.active()) {
            dirty = true;
        }
        bool rail_animating = update_rail_feedback(now);
        const bool kinetic = kinetics_update(now) || filter_sheet_animating(now);
        bool feedback_active =
            revealing || view_active || signature_preview.running || rail_animating || kinetic ||
            (!embedded_menu && world_visible() && preferences.animations && !revealing && now - selected_at < 350u) ||
            (preferences.animations && (shutting_down() || profile_removing || profile_erasing)) ||
            (o.game_menu && menu_status["state"] == "busy" && preferences.animations) ||
            (preferences.animations &&
             (network_busy() || (device_status["wifi_connected"] != "1" &&
                                 (!device_status["wifi_joining"].empty() || device_status["wifi_looking"] == "1"))) &&
             (settings.page == Page::Network || settings.page == Page::Wifi || settings.page == Page::Bluetooth ||
              settings.page == Page::Homebrew)) ||
            boot_animating(now) || launch_transition || touch_animating(now) ||
            (preferences.animations &&
             (now < micro_until || (picker_open && float(now - picker_at) < sheet_in_ms() + 10) || picker_closing()));
        if (settings.page == Page::Welcome && welcome_step == WelcomeTime && now - feedback_frame_at >= 1000) {
            feedback_active = true; // the clock being checked
        }
        // Stop refreshing a stationary held contact after its cue completes.
        if (feedback_active && now - feedback_frame_at >= 16) {
            feedback_frame_at = now;
            dirty = true;
        }
        if (home_page_at && now - home_page_at < 260) {
            dirty = true;
        }
        if (home_hold() && now - pointer_at >= 480) {
            home_editor_grab();
        }
        home_editor_tick(now);
        bool ready = options_hold() && now - pointer_at >= 600;
        if (ready != options_ready) {
            options_ready = ready;
            dirty = true;
        }
        ease_update(now);
        const bool glitter = glitter_active();
        if (glitter && now - glitter_frame_at >= 33) {
            glitter_frame_at = now;
            dirty = true;
        }
        if (banner_shown() && banner_frame(now) != drawn_banner_frame) {
            dirty = true;
        }
        bool list_animated = browser_list.update(now);
        // A wall gliding or settling is an animation: the loop keeps drawing instead of sleeping until the next
        // input, which held a flick to a few frames a second on the handheld.
        const bool grid_moving = systems_grid_update(now), zoom_moving = zoom_update(now) || grid_moving;
        if (zoom_moving) {
            dirty = true;
        }
        const bool shader_moving = settings.page == Page::ShaderPicker && shader_carousel.update(now);
        bool animated = zoom_moving ||
                        (preferences.animations &&
                         (carousel.update(now) || shader_moving || list_animated ||
                          (!embedded_menu && !world_visible() && !revealing && now - selected_at < 190u) ||
                          (!embedded_menu && !world_visible() && !revealing && !view_active && now - page_at < 150))) ||
                        (settings.page == Page::ShaderPicker && shader_thumbs_pending);
        watch_notices();
        if (toasts_animating(now) || (!toasts.empty() && toasts.wait_ms(now) <= 1)) {
            animated = true;
        }
        if (cc_update(now)) {
            animated = true; // the Control Center's shade and sheets
        }
        cc_page_watch(animated || feedback_active);
        if (animated) {
            dirty = true;
        }
        if (hardware.charging && !drawn_status_stamp.empty() && int((now / 420) % 4) != drawn_charge_phase) {
            dirty = true;
        }
        if (artwork_busy() && !drawn_status_stamp.empty() && loader_phase(now) != drawn_loader_phase) {
            dirty = true;
        }
        watch_theme(now);
        if (!launching) {
            watch_system(now);
        }
        if (!launching && !animated && !carousel.dragging) {
            watch_library_assets(now);
        }
        const Uint32 limit = static_cast<Uint32>(o.seconds) * 1000;
        // Something it asked for is still being read: a few times the limit before giving up on it
        const bool slow_read = o.until_idle && still_reading() && s.GetTicks() - began < limit * 4;
        if (o.seconds && (inputs.empty() ? s.GetTicks() - began : script_ms) >= limit && !slow_read) {
            break;
        }
        if (world_visible() && world().lite) {
            lite_tick(now);
        }
        if (now - clock_poll >= 250) {
            clock_poll = now;
            if (!drawn_status_stamp.empty() && status_stamp() != drawn_status_stamp) {
                dirty = true;
            }
            if (((world_visible() && world().lite && settings.page != Page::Library) || lite_home() ||
                 (home_menu && preferences.home_layout == 1 && settings.page == Page::Library)) && !chat_open &&
                !launching && std::time(nullptr) != drawn_second) {
                drawn_second = std::time(nullptr);
                dirty = true;
            }
        }
        if (toy.open) {
            toy_tick(now);
        }
        const bool ambient =
            preferences.animations && !cc.shade.visible() && !sleep_audio_parked &&
            ((world_gallery() && gallery_world(picker_focus)) ||
             (world_visible() && world().current && !o.game_menu && settings.page == Page::Library && !home_menu &&
              !systems_menu && !picker_open && !launching && !music_open && !chat_open && !vt.open &&
              !model.games.empty() && preferences.layout == 0) ||
             (world_stage() &&
              (world().finish != World::Finish::LCD || world().breeze || world_board() ||
               (pearl_at && now - pearl_at < 230)) &&
              (world().particles || world().drift || world().orbit || !world().layers.empty()) && !picker_open));
        // Rotating models and the toolbar can move several pixels per frame.
        const bool breeze_active = home_menu && settings.page == Page::Library && world_visible() && world().breeze;
        const int world_interval =
            breeze_active || (selected_at && now - selected_at < 460) || (pearl_at && now - pearl_at < 230) ||
                    (breeze_motion.began && now - breeze_motion.began < BreezeMotion::travel + 430)
                ? 16
                : 33;
        if (ambient && !view_motion.running && now - world_frame >= Uint32(world_interval)) {
            world_frame = now;
            dirty = true;
        }
        enforce_lock(now);
        crash::context.page = int(settings.page);
        crash::context.home = home_menu;
        crash::context.games = model.games.size();
        crash::context.all_games = all_games.size();
        crash::context.library_ready = library_ready;
        crash::context.collection_loading = collection_loading;
        // Both panels redraw for it: presenting only the upper one let the handheld's lower panel show an old
        // frame in the middle of view transitions (2026-11-11).
        if (const int badge = music_badge_phase(now); badge != drawn_badge_phase) {
            drawn_badge_phase = badge;
            dirty = true;
        }
        if (dirty || o.frames) {
            ui_trace.mark(UiTrace::Assets, rendered_frames, uint32_t(settings.page));
            if (!rendered_frames) {
                launch_profile.mark("assets-start");
            }
            const double prepare_at = FrameLog::clock();
            if (frame_log.file) {
                frame_log.add(FrameLog::Work, prepare_at - frame_log.loop_top);
                frame_log.add(FrameLog::Wait, frame_log.waited);
                frame_log.waited = 0;
            }
            prepare_render_assets();
            if (!rendered_frames) {
                launch_profile.mark("assets-ready");
            }
            if (frame_log.file) {
                frame_log.add(FrameLog::Prepare, FrameLog::clock() - prepare_at);
            }
            draw(!o.screenshot.empty());
            frames++;
            if (frame_log.file) {
                const double at = FrameLog::clock();
                if (frame_log.last) {
                    const double gap = at - frame_log.last;
                    frame_log.add(FrameLog::Interval, gap);
                    frame_log.gaps[gap <= 18 ? 0 : gap <= 34 ? 1 : gap <= 50 ? 2 : gap <= 100 ? 3 : 4]++;
                }
                frame_log.last = at;
                frame_log.frames++;
                {
                    namespace dc = rgds::draw_count;
                    frame_log.copies += dc::copies, frame_log.fills += dc::fills, frame_log.lines += dc::lines;
                    frame_log.peak_draws = std::max(frame_log.peak_draws, dc::copies + dc::fills + dc::lines);
                    frame_log.uploads += dc::uploads, frame_log.upload_px += dc::upload_px,
                        frame_log.targets += dc::targets;
                    dc::copies = dc::fills = dc::lines = dc::uploads = dc::upload_px = dc::targets = 0;
                }
                if (!frame_log.began) {
                    frame_log.began = at;
                }
                if (at - frame_log.began >= 1000) {
                    static const char* names[] = {"interval", "prepare",        "top",  "top_present",
                                                  "bottom",   "bottom_present", "work", "wait"};
                    std::fprintf(frame_log.file, "t=%u frames=%d top_frames=%d page=%d zoom=%.2f tiles_built=%d",
                                 s.GetTicks(), frame_log.frames, frame_log.top_frames, int(settings.page), zoom.level,
                                 zoom_sprite_builds);
                    std::fprintf(frame_log.file, " touches=%d/%d gaps=%d,%d,%d,%d,%d", frame_log.touches,
                                 frame_log.top_touches, frame_log.gaps[0], frame_log.gaps[1], frame_log.gaps[2],
                                 frame_log.gaps[3], frame_log.gaps[4]);
                    std::fprintf(frame_log.file, " uploads=%ld upload_px=%ld targets=%ld", frame_log.uploads,
                                 frame_log.upload_px, frame_log.targets);
                    std::fprintf(frame_log.file, " copies=%ld fills=%ld lines=%ld peak_draws=%ld",
                                 frame_log.copies / std::max(1, frame_log.frames),
                                 frame_log.fills / std::max(1, frame_log.frames),
                                 frame_log.lines / std::max(1, frame_log.frames), frame_log.peak_draws);
                    zoom_sprite_builds = 0;
                    for (int i = 0; i < FrameLog::Count; i++) {
                        const int n = i == FrameLog::TopDraw || i == FrameLog::TopPresent ? frame_log.top_frames
                                                                                          : frame_log.frames;
                        std::fprintf(frame_log.file, " %s=%.1f/%.1f", names[i], n ? frame_log.sum[i] / n : 0.0,
                                     frame_log.peak[i]);
                    }
                    std::fputc('\n', frame_log.file);
                    std::fflush(frame_log.file);
                    const std::FILE* keep = frame_log.file;
                    frame_log = FrameLog{};
                    frame_log.file = const_cast<std::FILE*>(keep);
                }
            }
            if (frames == 1 && o.game_menu && !o.preview) {
                system.request_status();
                system_poll = now;
            }
        }
        album_poll();
        files_poll(now);
        beam_poll(now);
        nearby_sync(now);
        if (nearby_animating(now)) {
            dirty = true; // a friend's row fading in on Home
        }
        album_share_poll(now);
        service_launcher_screenshot();
        if (shutter_active()) {
            dirty = true; // the flash fades over the next frames
        }
        if (settings.page == Page::Photo) {
            photo_tick();
        }
        if (!o.preview && fs::exists(o.data / "session/capture-request")) {
            auto previous = o.screenshot;
            o.screenshot = o.data / "session/ui-snapshot";
            prepare_render_assets();
            draw(true);
            o.screenshot = previous;
            // Acknowledge only after both captures have been saved.
            fs::remove(o.data / "session/capture-request");
        }
        if (o.frames && frames >= o.frames) {
            break;
        }
        prepare_next_cover();
        SDL_Event e{};
        // Motion that began inside the draw, after this frame's checks above: a list's focus glide (sync_list), a
        // switch or segment sliding (micro_until), a sheet that just closed. Without this the idle wait held them
        // still for up to 250 ms on the handheld, so they lagged and then jumped to the end.
        const bool motion_started = list_motion.active() || picker_motion.active() || filter_motion.active() ||
                                    browser_motion.active() || (page_drag.active() && !page_drag.holding()) ||
                                    (preferences.animations && int32_t(micro_until - s.GetTicks()) > 0) ||
                                    sheet_leaving();
        // Nothing moves: the shade's canvases may be drawn ahead in a frame no one watches (cc_rest_due).
        if (!animated && !feedback_active && !motion_started && !dirty && cc_rest_due(s.GetTicks())) {
            cc_rest_armed = dirty = true;
        }
        // An animation frame is due 16 ms after the last one began, not 16 ms after it was presented: a fixed 16
        // here woke the loop just past a vblank, so every frame of a view transition took two refreshes (~30 fps
        // on the RG DS Plus, RGDS_FRAME_LOG 2026-11-25: 6 ms of drawing, 50 ms of waiting a second per 18 frames).
        const int frame_left = std::clamp(16 - int(s.GetTicks() - feedback_frame_at), 1, 16);
        if (o.until_idle && o.preview) {
            // Half a second of it: longer than the loop's own slowest look at things (250 ms)
            const Uint32 at = s.GetTicks();
            if (next_input < inputs.size() || animated || dirty || feedback_active || motion_started || ambient ||
                !at_rest()) {
                rest_since = at;
            } else if (at - rest_since >= 500) {
                break;
            }
        }
        int wait_ms = animated || dirty                     ? 1
                      : feedback_active || motion_started   ? frame_left
                      : launching && preferences.animations ? int(std::min(50u, 75u - (now - launch_at) % 75))
                                                            : idle_wait_ms(now);
        if (embedded_menu) {
            wait_ms = std::min(wait_ms, 12);
        }
        if (o.game_menu && (!menu_pending_token.empty() || menu_status["state"] == "busy")) {
            wait_ms = std::min(wait_ms, 20);
        }
        if (playing_world() && toy.playing && !cc.shade.visible() && !sleep_audio_parked) {
            wait_ms = std::min(wait_ms, std::max(1, int(toy.next - now)));
        }
        if (ambient && !view_motion.running) {
            wait_ms = std::min(wait_ms, std::max(1, world_interval - int(now - world_frame)));
        }
        if (chat_open) {
            wait_ms = std::min(wait_ms, 40);
        }
        if (const int toast_wait = toasts.wait_ms(s.GetTicks()); toast_wait > 0) {
            wait_ms = std::min(wait_ms, toast_wait);
        }
        if (music_moving) {
            wait_ms = std::min(wait_ms, 16);
        } else if (music_badge_phase(now) > 0) {
            wait_ms = std::min(wait_ms, 100); // the status bar's dancing bars
        } else if (music_ready && music.alive) {
            wait_ms = std::min(wait_ms, 250); // a song's seconds, the Home tile
        }
        if (options_hold() && !hold_felt) {
            wait_ms = std::min(wait_ms, std::max(1, int(600 - (now - pointer_at))));
        }
        if (glitter) {
            wait_ms = std::min(wait_ms, 33);
        }
        if (banner_shown() && preferences.animations) {
            wait_ms = std::min(wait_ms, int(banner_wait(now)));
        }
        const double wait_from = frame_log.file ? FrameLog::clock() : 0;
        if (replay) {
            const auto elapsed = now - began;
            const auto step = next_input < inputs.size() && inputs[next_input].time > elapsed
                                  ? std::min<Uint32>(16, inputs[next_input].time - elapsed)
                                  : 16u;
            replay_ticks += step;
            continue;
        }
        if (wait_event(&e, wait_ms)) {
            event(e);
            while (s.PollEvent(&e)) {
                event(e);
            }
        }
        if (frame_log.file) {
            frame_log.waited += FrameLog::clock() - wait_from;
        }
    }
    flush_brightness();
    flush_volume();
    save_state();
    if (!o.cache_report.empty()) {
        std::ofstream report(o.cache_report);
        if (!report) {
            throw std::runtime_error("Cannot write cache report");
        }
        report << "{\"unlock_frames\":" << reveal_frames << ",\"unlock_active\":" << revealing
               << ",\"world_id\":" << std::quoted(world().id)
               << ",\"world_variation\":" << std::quoted(world().variation_id)
               << ",\"world_screen\":" << std::quoted(std::string(screen_names[world_screen_index()]))
               << ",\"world_pitch\":" << row_pitch() << ",\"world_play\":" << playing_world()
               << ",\"world_cursor\":" << toy.cursor << ",\"world_study\":" << toy.study
               << ",\"world_progress\":" << toy.progress << ",\"world_won\":" << toy.won
               << ",\"world_switches\":" << toy.switches << ",\"world_steps\":" << toy.notes[0]
               << ",\"world_playing\":" << toy.playing << ",";
        report << "\"picker_detail\":" << picker_detail << ",\"detail_lines\":" << detail_lines.size()
               << ",\"detail_scroll\":" << detail_scroll << ",\"picker_open\":" << picker_open
               << ",\"picker_focus\":" << picker_focus << ",\"picker_scroll\":" << picker_scroll
               << ",\"wall_scroll\":" << zoom_scroll[size_t(std::max(0, zoom.target))]
               << ",\"systems_scroll\":" << systems_grid_scroll << ",\"info_scroll\":" << info_scroll
               << ",\"sheet_scroll\":" << cc.sheet_scroll << ",\"media_scroll\":" << media_shelf().scroll
               << ",\"list_scroll\":" << list_scroll << ",\"status_stamp\":" << std::quoted(drawn_status_stamp) << ',';
        report << "\"shown_games\":" << model.games.size() << ",\"menu_music\":" << preferences.menu_music
               << ",\"music_volume\":" << preferences.music_volume << ",\"music_reads\":" << sounds.music_reads
               << ",\"menu_music_playing\":" << sounds.music_playing()
               << ",\"music_samples\":" << sounds.music_samples() << ",\"menu_sounds\":" << preferences.menu_sounds
               << ",\"sound_volume\":" << preferences.sound_volume << ",\"sound_master\":" << sounds.master()
               << ",\"lite_home\":" << lite.home << ",\"lite_group\":" << lite.group << ",\"lite_sub\":" << lite.sub
               << ",\"lite_alarm\":" << int(lite.mode) << ",\"lite_editor\":" << int(lite.editor)
               << ",\"lite_cursor\":" << lite.cursor
               << ",\"home_bar_focus\":" << home_bar_focus << ",\"sound_plays\":" << sounds.plays
               << ",\"sound_opens\":" << sounds.opens << ",\"sound_releases\":" << sounds.releases
               << ",\"sound_open_now\":" << sounds.open_now() << ",\"sound_reads\":" << sounds.reads
               << ",\"sound_bytes\":" << sounds.bytes() << ",\"sound_active\":" << sounds.active()
               << ",\"sound_counts\":[";
        for (size_t i = 0; i < sounds.counts.size(); i++) {
            if (i) {
                report << ',';
            }
            report << sounds.counts[i];
        }
        report << "],";
        report << "\"menu_haptics\":" << preferences.menu_haptics
               << ",\"button_haptics\":" << preferences.button_haptics
               << ",\"haptic_strength\":" << preferences.haptic_strength
               << ",\"game_rumble\":" << preferences.game_rumble
               << ",\"rumble_strength\":" << preferences.rumble_strength << ",\"haptic_plays\":" << haptics.plays
               << ",\"haptic_rumbles\":" << haptics.rumbles << ",\"haptic_counts\":[";
        for (size_t i = 0; i < haptics.counts.size(); i++) {
            report << (i ? "," : "") << haptics.counts[i];
        }
        report << "],";
        report << "\"element_moves\":" << element_moves << ",\"back_transitions\":" << back_transitions
               << ",\"view_energy\":" << view_motion.energy << ",\"view_variant\":" << view_motion.variant << ',';
        report << "\"view_transition_style\":" << std::quoted(view_style_name(preferences.view_style))
               << ",\"theme_motion\":" << std::quoted(active_signature().title)
               << ",\"motion_preview_back\":" << (signature_preview.travel == ViewTravel::Back)
               << ",\"motion_preview_frames\":" << preview_frames
               << ",\"motion_preview_active\":" << signature_preview.running
               << ",\"push_animation_frames\":" << push_animation_frames << ',';
        report << "\"view_animations\":" << preferences.view_animations << ",\"view_transitions\":" << view_transitions
               << ",\"view_animation_frames\":" << view_animation_frames
               << ",\"top_animation_frames\":" << top_animation_frames
               << ",\"top_fade_reversals\":" << top_fade_reversals << ",\"kinetic_frames\":" << kinetic_frames
               << ",\"gesture_frames\":" << gesture_frames << ",\"sheet_frames\":" << sheet_frames
               << ",\"kinetics_active\":"
               << (list_motion.active() || picker_motion.active() || filter_motion.active() ||
                   browser_motion.active() || page_drag.active())
               << ",\"home_origin\":" << (home_origin == SIZE_MAX ? -1 : int(home_origin))
               << ",\"view_animation_active\":" << view_motion.active()
               << ",\"view_canvas_failed\":" << view_canvas_failed << ',';
        report << "\"font_atlases\":" << rounded.loaded_atlases() << ",\"font_bytes\":" << rounded.loaded_bytes()
               << ",\"shader_catalog_loaded\":" << !shaders.empty() << ',';
        report << "\"shader_preview_scene\":" << shader_preview_scene
               << ",\"shader_preview_mode\":" << int(shader_preview_mode)
               << ",\"shader_preview_split\":" << shader_preview_split
               << ",\"shader_preview_entries\":" << shader_preview.count()
               << ",\"shader_preview_bytes\":" << shader_preview.bytes()
               << ",\"shader_preview_reads\":" << shader_preview.counters.file_reads
               << ",\"shader_preview_stamp_checks\":" << shader_preview.counters.stamp_checks << ',';
        report << "\"controls_game\":" << controls_per_game << ",\"controls_inherited\":" << controls_inherit
               << ",\"controls_capturing\":" << control_capture
               << ",\"controls_preset\":" << std::quoted(edited_controls.preset) << ',';
        report << "\"system_configuration_loaded\":" << system_configuration_loaded
               << ",\"timezone\":" << std::quoted(system_preferences.timezone) << ',';
        report << "\"systems_menu\":" << systems_menu << ",\"systems_selected\":" << systems_selected
               << ",\"systems_grid\":" << (systems_grid() ? preferences.systems_grid : 0) << ',';
        report << "\"show_systems\":" << preferences.show_systems << ",\"shown_system\":" << std::quoted(shown_system)
               << ",\"listed_systems\":" << listed_systems.size() << ",\"launching_core\":" << launching_core
               << ",\"library_count\":" << model.games.size() << ",\"games_card\":" << games_card.has_value()
               << ",\"play_fit\":" << play_fit << ",\"play_second\":" << play_second
               << ",\"play_frame\":" << std::quoted(play_frame) << ',';
        for (const char* shelf : {"ports", "apps"}) { // port_titles, app_titles (docs/APPS.md)
            report << '"' << (std::string(shelf) == "ports" ? "port" : "app") << "_titles\":[";
            bool first = true;
            for (const auto& game : all_games) {
                if (game.system == shelf) {
                    report << (std::exchange(first, false) ? "" : ",") << std::quoted(game.title);
                }
            }
            report << "],";
        }
        report << "\"shader_choices\":[";
        for (size_t i = 0; i < shader_choices.size(); ++i) {
            report << (i ? "," : "") << shader_choices[i];
        }
        report << "],";
        report << "\"default_core\":" << preferences.core << ",\"game_core_override\":" << game_preferences.core
               << ",\"game_threaded\":" << game_preferences.threaded << ",\"game_hires\":" << game_preferences.hires
               << ",\"game_frameskip\":" << game_preferences.frameskip
               << ",\"game_scale\":" << game_preferences.rgds_scale << ",\"game_filter2d\":" << game_preferences.rgds_2d
               << ",\"menu_fast_forward\":" << (menu_status["fast_forward"] == "1")
               << ",\"cheat_rows\":" << cheat_rows.size() << ",\"cheats_on\":" << cheats_on()
               << ",\"cheat_view\":" << int(cheat_view) << ",\"cheat_group\":" << cheat_group
               << ",\"cheats_available\":" << cheats_available() << ",\"settings_notice\":" << std::quoted(status)
               << ",\"picker_title\":" << std::quoted(picker_title) << ",\"picker_note\":" << std::quoted(picker_note)
               << ",\"picker_rows\":" << picker_options.size() << ',';
        report << "\"toasts\":["; // the cards still up, newest first (toast_screen.hpp)
        for (size_t i = 0; i < toasts.cards.size(); ++i) {
            report << (i ? "," : "") << "{\"text\":" << std::quoted(toasts.cards[i].text)
                   << ",\"severity\":" << int(toasts.cards[i].severity)
                   << ",\"leaving\":" << (toasts.cards[i].left != 0) << '}';
        }
        report << "],";
        // The Control Center (control_center_screen.hpp): how far down, which sheet, the D-pad's item, the requests waiting.
        report << "\"control_center\":{\"shown\":" << cc.shade.position() << ",\"down\":" << cc.shade.down()
               << ",\"visible\":" << cc.shade.visible() << ",\"sheet\":" << int(cc.sheet)
               << ",\"focus\":" << cc.focus.item << ",\"dark\":" << preferences.dark
               << ",\"brightness\":" << system_preferences.brightness << ",\"volume\":" << hardware.volume_percent
               << ",\"power\":" << system_preferences.power << ",\"haptics\":" << preferences.menu_haptics
               << ",\"queued\":" << cc.ops.size() << ",\"page\":" << int(settings.page)
               << ",\"page_draws\":" << cc_page_draws << ",\"layer_draws\":" << cc_layer_draws
               << ",\"late_draws\":" << cc_late_draws << ",\"frames\":" << rendered_frames << "},";
        // Beam (beam_screen.hpp): the sheet's view, its focus, who is nearby, what is picked and the helper's job.
        report << "\"beam\":{\"view\":" << int(beam.shown) << ",\"focus\":" << cc.sheet_focus
               << ",\"peers\":" << beam.status.peers.size() << ",\"visible\":" << beam.status.visible
               << ",\"picked\":" << beam.picked.size() << ",\"games\":" << beam.order.size()
               << ",\"job\":" << std::quoted(beam.status.job) << ",\"outcome\":" << std::quoted(beam.status.outcome)
               << ",\"tile\":" << std::quoted(beam_tile_state()) << "},";
        // Nearby (nearby_screen.hpp): the helper, who is here, friends kept, befriending (found: key initials and
        // states, e.g. "ab:-,cd:i"), whether the sheet is open and looking.
        std::string found_text;
        for (const auto& f : nearby.status.found) {
            found_text += (found_text.empty() ? "" : ",") + f.key.substr(0, 2) + ":" + std::string(1, f.state);
        }
        report << "\"nearby\":{\"running\":" << nearby.status.running << ",\"visibility\":" << nearby_visibility()
               << ",\"here\":" << nearby.status.here.size() << ",\"others\":" << nearby.status.others
               << ",\"friends\":" << nearby.friends.size() << ",\"found\":" << std::quoted(found_text)
               << ",\"sheet\":" << (cc.sheet == cc::Sheet::Nearby) << ",\"looking\":" << nearby.looking
               << ",\"album\":" << !nearby.stamp_key.empty() << ",\"cards\":" << nearby.album.size()
               << ",\"pocket\":" << nearby.pocket.active << ",\"met\":" << nearby.pocket.met.size()
               << ",\"doing\":" << std::quoted(nearby.status.here.empty() ? std::string() : nearby.status.here[0].doing)
               << "},";
        // The Store (store_screen.hpp): its tile, section, rows and what A does on each row.
        report << "\"store\":{\"open\":" << (settings.page == Page::Store) << ",\"available\":" << store_available()
               << ",\"tile\":" << (store_available() ? int(store_tile()) : -1) << ",\"groups\":" << store_groups()
               << ",\"rows\":" << store_rows() << ",\"focus\":" << settings.focus
               << ",\"updates\":" << store_update_count << ",\"feed\":" << std::quoted(store_value("st_feed"))
               << ",\"max_age\":" << store_max_age() << ",\"flights\":" << (store_flight.at ? 1 : 0)
               << ",\"actions\":[";
        for (int row = 0; row < store_rows(); row++) {
            const int entry = store_entry(row);
            report << (row ? "," : "")
                   << std::quoted(entry < 0 ? std::string("update-all") : store_field(entry, "action"));
        }
        report << "]},";
        report << "\"visited_pages\":[";
        bool first_page = true;
        for (int page : visited_pages) {
            if (!first_page) {
                report << ',';
            }
            report << page;
            first_page = false;
        }
        report << "],";
        report << "\"filter_sheet\":" << filter_sheet_active() << ",\"filter_focus\":" << filter_focus
               << ",\"filter_scroll\":" << filter_scroll << ",\"library_view\":" << preferences.view
               << ",\"library_layout\":" << preferences.layout << ",\"discovery_active\":" << discovery_active()
               << ",\"discovery_description\":" << std::quoted(discovery_description())
               << ",\"search_preview_games\":" << search_matches.size()
               << ",\"search_preview_loading\":" << search_preview_loading << ",\"keyboard_row\":" << key_row
               << ",\"keyboard_col\":" << key_col << ",\"keyboard_layer\":" << key_layer
               << ",\"keyboard_caps\":" << key_caps << ",\"edit_cursor\":" << (edit_field == 4 ? edit_cursor : 0)
               << ',';
        report << "\"home_menu\":" << home_menu << ",\"filtered_games\":" << model.games.size()
               << ",\"search_query\":" << std::quoted(search_query) << ",\"discovery_filter\":" << discovery_filter
               << ',';
        report << "\"profile\":" << std::quoted(profiles.active())
               << ",\"profile_count\":" << profiles.profiles().size() << ",\"profile_focus\":" << settings.focus
               << ",\"kid_focus\":" << kid_focus << ",\"kid_page\":" << kid_page_shown
               << ",\"kid_games\":" << kid_games.size() << ",\"profile_unclear\":" << profiles.active_unclear()
               << ",\"all_games\":" << all_games.size() << ",\"catalog_games\":" << catalog_games.size()
               << ",\"listed_systems\":" << listed_systems.size() << ",\"visibility_loading\":" << visibility_loading
               << ",\"games_rows\":" << games_rows.size() << ",\"games_tab\":" << games_tab
               << ",\"recent_games\":" << summary.recent_games.size()
               << ",\"games_system\":" << std::quoted(games_system) << ",\"home_selected\":" << home_selected
               << ",\"home_position\":" << home_position() << ",\"home_editing\":" << home_editing()
               << ",\"home_undo\":" << he.undo.size() << ",\"home_tray\":" << he.tab
               << ",\"home_held\":" << bool(he.held) << ",\"home_pages\":" << home_page_count()
               << ",\"home_list\":" << std::quoted([&] {
                      std::string names;
                      for (size_t tile : home_list()) {
                          names += (names.empty() ? "" : ",") + home_target(tile);
                      }
                      return names;
                  }())
               << ",\"home_tiles\":" << home_tiles() << ",\"music_badge\":" << music_badge_phase(s.GetTicks())
               << ",\"music_playing\":" << (music_ready && music.playing())
               << ",\"first_game\":" << std::quoted(model.games.empty() ? std::string() : model.games.front().title)
               << ",\"discovery_filter\":" << discovery_filter << ",\"launching\":" << launching
               << ",\"status\":" << std::quoted(status) << ",\"pin_digits\":" << pin_digits.size()
               << ",\"pin_purpose\":" << int(pin_purpose) << ",\"settings_unlocked\":" << settings_unlocked
               << ",\"chat_open\":" << chat_open << ",\"music_open\":" << music_open
               << ",\"music_view\":" << int(mu.view) << ",\"music_tab\":" << mu.tab
               << ",\"media_section\":" << mu.section << ",\"media_entries\":" << mu.entries.size()
               << ",\"media_shelf_items\":" << (mu.section ? media_shelf().items.size() : size_t(0))
               << ",\"media_folder_depth\":" << (mu.section ? media_shelf().path.size() : size_t(0)) << ',';
        report << "\"page\":" << int(settings.page) << ",\"boot_pending\":" << (settings.page == Page::BootWarning)
               << ",\"library_scan_started\":" << library_scan_started << ",\"library_ready\":" << library_ready
               << ",\"frames\":" << rendered_frames << ",\"metadata_reads\":" << library_cache.counters.file_reads
               << ",\"metadata_lookups\":" << library_cache.counters.lookups
               << ",\"metadata_hits\":" << library_cache.counters.hits
               << ",\"metadata_stamp_checks\":" << library_cache.counters.stamp_checks
               << ",\"image_reads\":" << media.image_reads << ",\"async_loads\":" << media.async_loads
               << ",\"top_skips\":" << top_skips << ",\"banner_reads\":" << media.banner_reads
               << ",\"media_lookups\":" << media.counters.lookups << ",\"media_hits\":" << media.counters.hits
               << ",\"media_stamp_checks\":" << media.counters.stamp_checks
               << ",\"render_file_reads\":" << render_file_reads << ",\"render_stamp_checks\":" << render_stamp_checks
               << ",\"metadata_entries\":" << library_cache.size() << ",\"image_entries\":" << media.image_count()
               << ",\"banner_entries\":" << media.banner_count() << ",\"texture_bytes\":" << media.bytes()
               << ",\"evictions\":" << library_cache.counters.evictions + media.counters.evictions << "}\n";
    }
    // The managed session dispatches a terminal request only with this
    // acknowledgement; ordinary exit or failed cleanup cannot trigger it.
    return system_exit_ack ? 76 : 0;
}
