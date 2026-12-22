#pragma once
// System settings: volume, brightness, date, time, timezone and controls.
// Members of App in main.cpp; included once, right after the class.

void App::refresh_system() {
    hardware = system.status();
    dirty = true;
    if (o.preview) {
        std::ifstream file(o.data / "volume.ini");
        std::string line;
        while (std::getline(file, line)) {
            if (line.rfind("volume=", 0) == 0) {
                hardware.volume_percent = std::clamp(std::atoi(line.c_str() + 7), 0, 100);
            }
        }
    }
    if (hardware.volume_percent > 0) {
        unmuted_volume = hardware.volume_percent;
    }
    volume_applied = hardware.volume_percent;
}

void App::save_preview_volume(int value) {
    if (!o.preview) {
        return;
    }
    fs::create_directories(o.data);
    auto path = o.data / "volume.ini", pending = fs::path(path.string() + ".tmp");
    std::ofstream file(pending);
    file << "schema=1\nvolume=" << value << '\n';
    file.close();
    if (!file) {
        throw std::runtime_error("Could not save volume");
    }
    fs::rename(pending, path);
}

int App::confirmed_volume() {
    if (!o.preview) {
        auto fields = rgds::fields(o.data / "volume.ini");
        if (fields.count("volume")) {
            try {
                size_t end = 0;
                int value = std::stoi(fields["volume"], &end);
                if (end == fields["volume"].size() && value >= 0 && value <= 100) {
                    return value;
                }
            } catch (...) {}
        }
    }
    return system.cached().volume_percent;
}

void App::poll_volume() {
    if (auto update = system.poll_volume()) {
        if (update->success) {
            volume_applied = update->value;
            return_audio_failed = false;
        }
        if (update->settled && update->value == hardware.volume_percent) {
            if (!update->success) {
                hardware.volume_percent = volume_applied = confirmed_volume();
                status = "Could not set volume - see log";
            }
            try {
                save_preview_volume(volume_applied);
            } catch (const std::exception& error) {
                status = error.what();
            }
            volume_unsaved = false;
            dirty = true;
        }
    }
}

void App::flush_volume() {
    if (!volume_unsaved && !system.volume_pending()) {
        return;
    }
    bool ok = system.flush_volume();
    volume_applied = ok ? system.cached().volume_percent : confirmed_volume();
    if (!ok) {
        hardware.volume_percent = volume_applied;
        status = "Could not set volume - see log";
    }
    try {
        save_preview_volume(volume_applied);
    } catch (const std::exception& error) {
        status = error.what();
    }
    volume_unsaved = false;
    poll_volume();
}

void App::toggle_mute() {
    hold.clear();
    volume_drag = false;
    change_volume(hardware.volume_percent == 0 ? unmuted_volume : 0);
}

void App::change_volume(int value) {
    if (!hardware.volume) {
        status = "Volume control unavailable";
        dirty = true;
        return;
    }
    value = std::clamp(value, 0, 100);
    if (value == hardware.volume_percent && !return_audio_failed) {
        volume_toast = s.GetTicks() + 1800;
        last_activity = s.GetTicks();
        dirty = true;
        return;
    }
    if (return_writes_pending()) {
        return_volume = value;
    } else {
        system.request_volume(value);
    }
    volume_unsaved = true;
    hardware.volume_percent = value;
    if (value > 0) {
        unmuted_volume = value;
    }
    volume_toast = s.GetTicks() + 1800;
    last_activity = s.GetTicks();
    dirty = true;
}

// The TZ value for a zone. Daylight saving "Automatic" is the zone name itself (tzdata knows the rules); forcing it
// on or off pins the zone's standard offset (+1 h for on) as a fixed rule, since tzdata has no such switch.
std::string App::timezone_value(const std::string& zone, int dst) {
    if (dst == 0 || zone == "UTC") {
        return zone;
    }
    const auto now = std::time(nullptr);
    std::tm local{};
    setenv("TZ", zone.c_str(), 1);
    tzset();
    const bool known = localtime_r(&now, &local) != nullptr;
    long standard = known ? local.tm_gmtoff - (local.tm_isdst > 0 ? 3600 : 0) : 0;
    return fixed_timezone(standard + (dst == 1 ? 3600 : 0));
}

void App::apply_timezone() {
    zone_offsets.clear();
    setenv("TZ", timezone_value(system_preferences.timezone, system_preferences.dst).c_str(), 1);
    tzset();
    dirty = true;
}

long App::zone_offset(const std::string& zone) {
    auto now = std::time(nullptr);
    if (now / 900 != zone_offsets_bucket) {
        zone_offsets.clear();
        zone_offsets_bucket = now / 900;
    }
    auto found = zone_offsets.find(zone);
    if (found != zone_offsets.end()) {
        return found->second;
    }
    std::tm local{};
    long offset = 0;
    if (zone != "UTC") {
        const bool chosen = zone == system_preferences.timezone;
        setenv("TZ", timezone_value(zone, chosen ? system_preferences.dst : 0).c_str(), 1);
        tzset();
        if (localtime_r(&now, &local)) {
            offset = local.tm_gmtoff;
        }
        setenv("TZ", timezone_value(system_preferences.timezone, system_preferences.dst).c_str(), 1);
        tzset();
    }
    return zone_offsets[zone] = offset;
}

std::string App::zone_time(const std::string& zone) {
    auto shifted = std::time(nullptr) + zone_offset(zone);
    std::tm t{};
    gmtime_r(&shifted, &t);
    return time_text(t);
}

std::string App::timezone_summary() {
    const auto& zone = system_preferences.timezone;
    return zone == "UTC" ? zone : timezone_place(zone) + " · " + offset_text(zone_offset(zone));
}

std::string App::timezone_title() {
    auto region = timezone_region(timezones.at(size_t(std::clamp(settings.focus, 0, int(timezones.size()) - 1))));
    return region == "UTC" ? locale.text("Timezone")
                           : locale.text("Timezone") + " · " + locale.text(timezone_region_name(region));
}

std::pair<std::string, std::string> App::timezone_neighbours() {
    const int count = int(timezones.size()), focus = std::clamp(settings.focus, 0, count - 1);
    auto region = [&](int i) {
        return timezone_region(timezones[size_t(i)]);
    };
    int start = focus;
    while (start > 0 && region(start - 1) == region(focus)) {
        start--;
    }
    const int next = timezone_region_jump(focus, 1);
    return {start > 0 ? locale.text(timezone_region_name(region(start - 1))) : std::string(),
            region(next) != region(focus) ? locale.text(timezone_region_name(region(next))) : std::string()};
}

void App::load_system_configuration() {
    if (system_configuration_loaded) {
        return;
    }
    system_configuration_loaded = true;
    try {
        if (fs::exists(o.system_preferences)) {
            system_preferences = load_system_preferences(o.system_preferences);
            if (!probe && !o.game_menu) {
                if (hardware.power && system_preferences.power > 0 && !system.set("power", system_preferences.power)) {
                    status = "Could not apply saved power mode";
                }
                if (hardware.brightness) {
                    if (system.set("brightness", system_preferences.brightness)) {
                        brightness_applied = system_preferences.brightness;
                        hardware.brightness_percent = brightness_applied;
                    } else {
                        system_preferences.brightness = brightness_applied;
                        status = "Could not apply saved brightness";
                    }
                }
            }
        }
    } catch (const std::exception& e) {
        std::cerr << "System preferences fallback: " << e.what() << std::endl;
    }
    // Once per handheld: a Never saved before the idle sleep had a default (2026-11-26) was the old default, not a
    // choice, so it becomes 10 min. Never set again after this stays Never (the marker says it was done). A fresh
    // handheld (no system.ini yet) starts at the new default, so it only gets the marker: without it, a Never picked
    // on the first day would be turned into 10 min on the next start.
    if (o.rgds_os && !probe && !o.game_menu && !o.preview) {
        std::error_code ec;
        const fs::path marker = o.data / "idle-sleep-default";
        if (!fs::exists(marker, ec)) {
            try {
                if (fs::exists(o.system_preferences, ec) && system_preferences.idle == 0) {
                    system_preferences.idle = SystemPreferences{}.idle;
                    save_system_preferences(o.system_preferences, system_preferences);
                }
                std::ofstream(marker) << "2026-11-26\n";
            } catch (const std::exception& e) {
                std::cerr << "Idle sleep default: " << e.what() << std::endl;
            }
        }
    }
    if (!probe && !o.game_menu && hardware.lid && system_preferences.lid && !system.set("lid", 1)) {
        status = "Could not enable lid wake";
    }
    apply_timezone();
}

void App::save_date_format(int value) {
    auto previous = system_preferences.date_format;
    system_preferences.date_format = value;
    try {
        save_system_preferences(o.system_preferences, system_preferences);
        dirty = true;
    } catch (const std::exception& e) {
        system_preferences.date_format = previous;
        status = "Could not save date format";
        std::cerr << e.what() << std::endl;
        dirty = true;
    }
}

void App::save_time_format(int value) {
    auto previous = system_preferences.time_format;
    system_preferences.time_format = value;
    try {
        save_system_preferences(o.system_preferences, system_preferences);
        dirty = true;
    } catch (const std::exception& e) {
        system_preferences.time_format = previous;
        status = "Could not save time format";
        std::cerr << e.what() << std::endl;
        dirty = true;
    }
}

void App::save_dst(int value) {
    auto previous = system_preferences.dst;
    system_preferences.dst = value;
    try {
        save_system_preferences(o.system_preferences, system_preferences);
        apply_timezone();
    } catch (const std::exception& e) {
        system_preferences.dst = previous;
        status = "Could not save daylight saving";
        std::cerr << e.what() << std::endl;
        dirty = true;
    }
}

void App::save_timezone() {
    auto previous = system_preferences.timezone;
    system_preferences.timezone = timezones.at(settings.focus);
    try {
        save_system_preferences(o.system_preferences, system_preferences);
        apply_timezone();
    } catch (const std::exception& e) {
        system_preferences.timezone = previous;
        status = "Could not save timezone";
        std::cerr << e.what() << std::endl;
        dirty = true;
    }
}

bool App::apply_control(int focus, const SystemPreferences& value) {
    if (return_writes_pending()) {
        if (focus == 0) {
            return_power = value.power;
        } else if (focus == 2) {
            return_lid = value.lid;
        } else if (focus == 4) {
            return_brightness = value.brightness;
        }
        return true;
    }
    if (focus == 0) {
        system.request_control("power", value.power);
    } else if (focus == 2) {
        system.request_control("lid", value.lid);
    } else if (focus == 4) {
        system.request_brightness(value.brightness);
    }
    return true;
}

// A row's helper failed after the menu moved on: back to the last value that applied, unless a newer one is on its way.
void App::poll_control() {
    auto update = system.poll_control();
    if (!update) {
        return;
    }
    const bool power = update->command == "power";
    if (update->success) {
        (power ? confirmed_power : confirmed_lid) = update->value;
        return;
    }
    if ((power ? system_preferences.power : int(system_preferences.lid)) != update->value) {
        return;
    }
    if (power) {
        system_preferences.power = confirmed_power;
    } else {
        system_preferences.lid = confirmed_lid;
    }
    status = "Could not apply setting - see log";
    dirty = true;
    try {
        save_system_preferences(o.system_preferences, system_preferences);
    } catch (const std::exception& e) {
        std::cerr << e.what() << std::endl;
    }
}

void App::poll_system_status(Uint32 now) {
    auto refreshed = system.poll_status();
    if (!refreshed) {
        return;
    }
    const bool starting = o.boot_startup && !boot_hardware_ready;
    if (!refreshed->success) {
        if (!starting) {
            return;
        }
        if (boot_start_tries++ < 2) {
            system.request_session_start(system_preferences.brightness, system_preferences.power,
                                         system_preferences.lid);
            return;
        }
        // Nothing more to wait for: games may start, and the menu says the saved settings are not on.
        boot_hardware_ready = true;
        status = "Could not apply setting - see log";
        dirty = true;
        return;
    }
    const auto previous = hardware;
    auto brightness = hardware.brightness_percent, volume = hardware.volume_percent;
    hardware = refreshed->value;
    if (brightness_unsaved || brightness_drag || system.brightness_pending()) {
        hardware.brightness_percent = brightness;
    }
    if (o.preview || return_writes_pending() || volume_unsaved || volume_drag || system.volume_pending() ||
        volume_toast > now) {
        hardware.volume_percent = volume;
    }
    if (!volume_unsaved && !system.volume_pending()) {
        volume_applied = hardware.volume_percent;
        if (volume_applied > 0) {
            unmuted_volume = volume_applied;
        }
    }
    if (starting) {
        boot_hardware_ready = true; // session-start has applied the saved controls
        system_poll = now;
        const auto& result = refreshed->value;
        if (!brightness_unsaved && !system.brightness_pending()) {
            brightness_applied = result.brightness_percent;
        }
        if (result.brightness && result.brightness_failed) {
            system_preferences.brightness = result.brightness_percent;
            status = "Could not apply saved brightness";
        } else if (result.volume && result.volume_failed) {
            status = "Could not apply volume";
        } else if (result.power && result.power_failed) {
            status = "Could not apply saved power mode";
        } else if (result.lid && result.lid_failed) {
            status = "Could not enable lid wake";
        }
        dirty = true;
    }
    if (!same_hardware(previous, hardware)) {
        dirty = true;
    }
}

void App::poll_brightness() {
    if (auto result = system.poll_brightness()) {
        if (result->success) {
            brightness_applied = result->value;
            hardware.brightness_percent = result->value;
        } else if (result->settled && result->value == system_preferences.brightness) {
            system_preferences.brightness = brightness_applied;
            status = "Could not apply brightness";
            dirty = true;
        }
    }
    if (brightness_unsaved && !return_writes_pending() && !system.brightness_pending() && !brightness_drag &&
        s.GetTicks() - brightness_changed >= 180) {
        try {
            save_system_preferences(o.system_preferences, system_preferences);
            brightness_unsaved = false;
        } catch (const std::exception& e) {
            status = "Could not save brightness";
            brightness_unsaved = false;
            std::cerr << e.what() << std::endl;
            dirty = true;
        }
    }
}

void App::flush_brightness() {
    bool success = system.flush_brightness();
    if (auto result = system.poll_brightness()) {
        if (result->success) {
            brightness_applied = result->value;
        }
    }
    if (!success) {
        system_preferences.brightness = brightness_applied;
        status = "Could not apply brightness";
    }
    if (brightness_unsaved) {
        try {
            save_system_preferences(o.system_preferences, system_preferences);
            brightness_unsaved = false;
        } catch (const std::exception& e) {
            std::cerr << e.what() << std::endl;
        }
    }
}

void App::change_system(int focus, int delta, bool cycle) {
    auto previous = system_preferences, next = previous;
    bool available = focus == 0   ? hardware.power
                     : focus == 1 ? hardware.sleep
                     : focus == 2 ? hardware.lid
                     : focus == 3 ? hardware.battery >= 0
                     : focus == 8 ? hardware.sleep
                                  : hardware.brightness;
    if (!available) {
        status = "Control unavailable on this device";
        dirty = true;
        return;
    }
    if (focus == 0) {
        next.power = cycle ? next.power % 3 + 1 : std::clamp(next.power + delta, 1, 3);
    } else if (focus == 1) {
        next.idle = cycle ? (next.idle + 1) % 5 : std::clamp(next.idle + delta, 0, 4);
    } else if (focus == 2) {
        next.lid = cycle ? !next.lid : delta > 0;
    } else if (focus == 3) {
        next.battery_percent = cycle ? !next.battery_percent : delta > 0;
    } else if (focus == 7) {
        const int last = int(dim_seconds.size()) - 1;
        next.dim = cycle ? (next.dim + 1) % (last + 1) : std::clamp(next.dim + delta, 0, last);
    } else if (focus == 8) {
        const int last = int(game_sleep_minutes.size()) - 1;
        next.game_sleep = cycle ? (next.game_sleep + 1) % (last + 1) : std::clamp(next.game_sleep + delta, 0, last);
    } else if (focus == 4) {
        next.brightness = cycle ? (next.brightness >= 100 ? 5 : std::min(100, (next.brightness / 5 + 1) * 5))
                                : std::clamp((next.brightness / 5 + delta) * 5, 5, 100);
    }
    if (next.power == previous.power && next.idle == previous.idle && next.lid == previous.lid &&
        next.brightness == previous.brightness && next.battery_percent == previous.battery_percent &&
        next.dim == previous.dim && next.game_sleep == previous.game_sleep) {
        return;
    }
    if (!system.control_pending()) {
        confirmed_power = previous.power;
        confirmed_lid = previous.lid;
    }
    if (focus == 4) {
        system_preferences.brightness = next.brightness;
        if (return_writes_pending()) {
            return_brightness = next.brightness;
        } else {
            system.request_brightness(next.brightness);
        }
        brightness_changed = s.GetTicks();
        brightness_unsaved = true;
        dirty = true;
        return;
    }
    if (!apply_control(focus, next)) {
        status = "Could not apply setting - see log";
        dirty = true;
        return;
    }
    try {
        save_system_preferences(o.system_preferences, next);
        system_preferences = next;
        // Saved quietly: the row shows the new value (no "Settings saved" toast, owner 2026-11-25).
    } catch (const std::exception& e) {
        apply_control(focus, previous);
        status = "Could not save settings";
        std::cerr << e.what() << std::endl;
    }
    dirty = true;
}

void App::reset_after_sleep() {
    top_seen.clear();
    // Discard pre-suspend SDL/raw presses, including a held browser gesture.
    SDL_Event pending{};
    while (s.PollEvent(&pending)) {
        if (pending.type == SDL_QUIT) {
            quit = true;
        }
    }
    touchscreen.discard_until_release();
    power_key.after_sleep(s.GetTicks());
    cancel_navigation();
    brightness_drag = volume_drag = false;
    carousel.reset(navigation_selected());
    last_activity = s.GetTicks();
    dirty = true;
}

void App::sleep_now(bool lid) {
    direct_stop();
    pocket_stop();
    if (!hardware.sleep) {
        status = "Sleep unavailable on this device";
        dirty = true;
        return;
    }
    if (beam_hotspot) {
        port_files_close();
        back_to(Page::Library);
    }
    while (direct_helper.running()) {
        direct_tick();
        s.Delay(10);
    }
    // Power takes wlan0 down for suspend. Finish restoring its previous state first.
    if (beam_restoring > 0) {
        while (waitpid(beam_restoring, nullptr, 0) < 0 && errno == EINTR) {}
        beam_restoring = -1;
    }
    flush_return_controls();
    flush_volume();
    flush_brightness();
    save_state();
    status = o.preview ? "Sleep simulated - press any control" : "Sleeping - use Power to wake";
    dirty = true;
    music_pause(); // asleep is silent, and the engine lets go of the sound device before the kernel freezes it
    voice_pause();
    mu.lid_dark = false; // sleep puts the panels' levels back itself (system.sleep)
    mu.lid_quiet_at = 0;
    draw();
    sounds.stop();
    // The private shared PCM can survive suspend just like an engine's
    // PCM. Keep it warm: reopening the codec can swallow a short cue and
    // delays the wake sound. Exclusive/custom configurations still release it.
    const char* shared_audio = std::getenv("RGDS_SHARED_AUDIO");
    bool warm_audio = !o.preview && shared_audio && std::string(shared_audio) == "1" && sounds.available();
    bool close_played = false;
    if (warm_audio || o.preview) {
        close_played = emit_sound(MenuCue::LidClose);
    }
    if (o.preview && close_played) {
        auto began = s.GetTicks();
        while (sounds.active() && s.GetTicks() - began < 400) {
            s.Delay(5);
        }
    }
    if (!warm_audio) {
        sounds.close();
    }
    bool ok = system.sleep(lid, close_played);
    status = ok ? (o.preview ? "Sleep simulated - settings retained" : "Welcome back") : "Could not sleep - see log";
    reset_after_sleep();
    // Stock resume hooks may reset the mixer even with the sink retained.
    if (warm_audio && !system.sync_volume()) {
        sounds.close();
    }
    restore_sleep_audio();
    if (ok) {
        emit_sound(MenuCue::Unlock);
    }
}

void App::watch_display(Uint32 now) {
    if (!o.rgds_os || o.preview || o.game_menu || launching || now - display_poll < 2000) {
        return;
    }
    std::ifstream in("/proc/interrupts");
    std::string line;
    unsigned long long count = 0;
    bool found = false;
    while (std::getline(in, line)) {
        if (line.find(".vop") == std::string::npos) {
            continue;
        }
        std::istringstream fields(line);
        std::string field;
        fields >> field; // "30:"
        while (fields >> field && std::isdigit(static_cast<unsigned char>(field[0]))) {
            count += std::stoull(field);
        }
        found = true;
        break;
    }
    const Uint32 elapsed = now - display_poll;
    const bool sampled = display_poll != 0 && display_irqs != 0;
    display_poll = now;
    if (!found) {
        return;
    }
    const double rate = sampled ? double(count - display_irqs) * 1000.0 / elapsed : 0;
    display_irqs = count;
    display_storms = rate > 5000 ? display_storms + 1 : 0;
    if (display_storms < 2) {
        return;
    }
    display_storms = 0;
    std::cerr << "display: " << static_cast<long long>(rate)
              << " VOP interrupts a second: closing the windows to reset the panels" << std::endl;
    fs::path runner = o.app / "bin/rgds-run";
    close();
    const pid_t child = fork();
    if (child == 0) {
        execl(runner.c_str(), runner.c_str(), "display-recover", static_cast<char*>(nullptr));
        _exit(127);
    }
    if (child > 0) {
        int status = 0;
        while (waitpid(child, &status, 0) < 0 && errno == EINTR) {}
    }
    open();
    configure_sounds();
    last_activity = s.GetTicks();
    display_poll = s.GetTicks();
    display_irqs = 0;
    dirty = true;
}

void App::watch_system(Uint32 now) {
    if (!return_writes_pending() && now - system_poll >= 10000 && now - system_retry >= 500) {
        system_retry = now;
        if (system.request_status()) {
            system_poll = now;
        }
    }
    homebrew_kick();
    if (now - bluetooth_poll >= 1000) {
        bluetooth_poll = now;
        std::error_code ec;
        const bool on =
            o.preview ? std::getenv("RGDS_PREVIEW_BLUETOOTH") != nullptr : fs::exists("/sys/class/bluetooth/hci0", ec);
        if (on != bluetooth_on) {
            bluetooth_on = on;
            // The Connectivity row (and what A does on it) follows the radio too, not just the last device.info:
            // Bluetooth turned on or off outside the menu otherwise left the row saying the opposite.
            if (!o.preview && device_status["bt_supported"] != "0" && worker <= 0) {
                device_status["bt"] = on ? "1" : "0";
            }
            dirty = true;
        }
    }
    // The game runner owns lid sleep while playing, including its overlay.
    if (o.preview || probe || o.game_menu) {
        return;
    }
    watch_display(now);
    // RG DS OS woke from a long sleep (or with an empty battery) only to power off (usr/libexec/rgds/power); a game
    // that was asleep has saved and quit by now (runtime/game_menu.py)
    if (hardware.poweroff && shutdown_at == 0 && worker_stops_for_shutdown() && now - bt_sink_poll >= 1000) {
        std::error_code ec;
        if (fs::remove("/run/rgds/poweroff-requested", ec)) {
            request_shutdown("poweroff");
            return;
        }
    }
    if (now - bt_sink_poll >= 1000) {
        bt_sink_poll = now;
        std::error_code ec;
        std::string sink = fs::exists("/run/rgds/bt-sink", ec) ? read_text_file("/run/rgds/bt-sink", 64) : "";
        // the RG DS Plus's jack changes card (/usr/libexec/rgds/audio says "headphones"; the RG DS stays "speaker")
        if (fs::exists("/run/rgds/audio-route", ec) &&
            read_text_file("/run/rgds/audio-route", 32).rfind("headphones", 0) == 0) {
            sink += "|headphones";
        }
        while (!sink.empty() && std::isspace(static_cast<unsigned char>(sink.back()))) {
            sink.pop_back();
        }
        if (sink != bt_sink) {
            bt_sink = sink;
            // ALSA reads where playback goes at every open: a fresh sink lands on the headset, the jack (or the
            // speaker)
            sounds.close();
            configure_sounds();
        }
    }
    // `now` is read once at the top of the loop, and input handled after it (a held direction's repeat, a touch)
    // stamps last_activity with a fresh s.GetTicks(), a millisecond or two later. Unsigned, now - last_activity then
    // wrapped to ~49 days: the panels dimmed for one frame and lit again on the next, a black blink while navigating
    // (RG DS Plus, 2026-11-27: backlight 1033 -> 258 -> 1033 in 31 ms), and the idle sleep could fire the same way.
    const auto since = [now](Uint32 at) {
        return int32_t(now - at) > 0 ? now - at : Uint32(0);
    };
    const Uint32 since_input = since(last_activity);
    const Uint32 dim_after = Uint32(dim_seconds[size_t(std::clamp(system_preferences.dim, 0, 4))]) * 1000;
    const bool idle = dim_after > 0 && hardware.brightness && !pointer_down && since_input >= dim_after;
    if (mu.lid_dark) {
        // Music under a closed lid: the panels are dark on purpose (music_lid_hold below).
    } else if (idle && !system.panels_dimmed() && !system.brightness_pending()) {
        system.dim_panels(25, 2000);
    } else if (!idle && system.panels_dimmed()) {
        system.undim_panels();
    }
    const bool settled = shutdown_at == 0 && departure_action.empty();
    const PowerPress press =
        power_key.poll(hardware.sleep && settled, hardware.poweroff && settled && worker_stops_for_shutdown(), now);
    if (press == PowerPress::Sleep) {
        sleep_now();
        return;
    }
    if (press == PowerPress::Off) {
        request_shutdown("poweroff");
        return;
    }
    if (now - lid_poll >= 50) {
        lid_poll = now;
        auto closed = system.lid_closed();
        if (music_lid_hold(closed, now)) {
            // A song is playing under the closed lid: dark panels, no sleep.
        } else if (lid_sleep.poll(closed, system_preferences.lid && hardware.lid, system.lid_generation())) {
            sleep_now(true);
            return;
        }
    }
    // Not while something is under way that a sleep would cut off: music playing, a helper (an update download, a
    // scrape, an import), a Files copy, a network folder task or the transfer queue, a page waiting for a phone
    // (a port's file upload, Send to phone), or Beam moving games. The minutes count from when it ended.
    if (nearby.pocket.active || worker > 0 || files_child > 0 || files_queue_child > 0 || files_net_child > 0 ||
        port_files_child > 0 || album_share_child > 0 || (music_available() && music_ready && music.playing()) ||
        !beam.status.job.empty()) { // Beam: a request waiting for its answer, or games on their way
        idle_busy_at = now;
    }
    const Uint32 quiet_for = idle_busy_at ? std::min(since(idle_busy_at), since_input) : since_input;
    if (!pointer_down && system_preferences.idle > 0 && hardware.sleep &&
        quiet_for >= static_cast<Uint32>(idle_minutes[system_preferences.idle]) * 60000) {
        sleep_now();
    }
}

void App::watch_theme(Uint32 now) {
    if (!o.watch_assets || o.theme.empty() || now - theme_poll < 100) {
        return;
    }
    theme_poll = now;
    auto source = read_theme_source();
    if (source != theme_source) {
        theme_source = std::move(source);
        theme_changed = now;
        theme_pending = true;
    }
    // Editors may truncate then write, or replace the file via rename.
    if (theme_pending && now - theme_changed >= 200) {
        theme_pending = false;
        action(6);
    }
}
