#pragma once
// Settings > Controls > Stick calibration (Page::StickCalibration): live input above, and below the two-step
// calibration, the deadzones and reset. The logic is stick_calibration.hpp's. Members of App in main.cpp; included
// once, after the class.

fs::path App::stick_file() const {
    return o.data / "sticks.cal";
}

// Where the built-in sticks are now. Events only come from a stick that moves, so one resting off centre since before
// the menu opened would read 0 otherwise.
void App::read_sticks() {
    auto axis = reinterpret_cast<decltype(&SDL_JoystickGetAxis)>(dlsym(s.handle, "SDL_JoystickGetAxis"));
    auto axes = reinterpret_cast<decltype(&SDL_JoystickNumAxes)>(dlsym(s.handle, "SDL_JoystickNumAxes"));
    auto instance = reinterpret_cast<decltype(&SDL_JoystickInstanceID)>(dlsym(s.handle, "SDL_JoystickInstanceID"));
    if (!axis || !axes || !instance) {
        return;
    }
    for (auto* joystick : joysticks) {
        if (!mainline_controls.joypads.empty() && !mainline_controls.joypads.count(instance(joystick))) {
            continue;
        }
        for (int i = 0; i < std::min(axes(joystick), sticks.axis_count); i++) {
            sticks.move(i, axis(joystick, i));
        }
    }
}

void App::open_stick_calibration() {
    settings.remember(Page::Controls, settings.focus);
    settings.page = Page::StickCalibration;
    settings.focus = 0;
    sticks.load(stick_file());
    sticks.step = StickCalibration::Idle;
    sticks.notice = StickCalibration::supported(o.preview) ? "" : "Needs the latest system update";
    hold.clear(); // a stick that was moving the list no longer does
    read_sticks();
    dirty = true;
}

// At start: the kernel and the pad program forget it at every boot.
void App::apply_stick_calibration() {
    std::error_code error;
    if (fs::exists(stick_file(), error)) {
        sticks.load(stick_file());
        StickCalibration::apply(sticks.saved, o.preview);
    }
}

// Left the page any other way than B (Home, a gesture): the saved calibration goes back.
void App::stick_tick() {
    if (sticks.step != StickCalibration::Idle && settings.page != Page::StickCalibration) {
        sticks.cancel(o.preview);
    }
}

void App::store_sticks(const rgds_stick_cal& next, int chosen, const char* done) {
    if (sticks.store(stick_file(), next, chosen)) {
        sticks.notice = StickCalibration::supported(o.preview) ? done : "Needs the latest system update";
    } else {
        sticks.notice = "Could not save calibration";
    }
    StickCalibration::apply(sticks.saved, o.preview);
}

void App::stick_action(int code) {
    dirty = true;
    const bool back = code == 3, confirm = code == 2 || code == 4;
    if (code == 8 || code == 9) {
        settings.focus = std::clamp(settings.focus + (code == 8 ? -1 : 1), 0, list_count() - 1);
        return;
    }
    if (sticks.step != StickCalibration::Idle) {
        // Two rows: the step's own (Next, Save) and Cancel.
        if (back || (confirm && settings.focus == 1)) {
            sticks.cancel(o.preview);
            sticks.notice.clear();
            settings.focus = 0;
        } else if (confirm && sticks.step == StickCalibration::Centre) {
            if (s.GetTicks() - sticks.began_at < StickCalibration::settle_ms) {
                return;
            }
            read_sticks();
            sticks.notice.clear();
            if (!sticks.take_centre()) {
                sticks.notice = sticks.single() ? "Let go of the stick first" : "Let go of both sticks first";
            }
        } else if (confirm) {
            rgds_stick_cal next;
            if (sticks.measured(next)) {
                sticks.step = StickCalibration::Idle;
                store_sticks(next, sticks.chosen, "Calibration saved");
            } else {
                sticks.notice = sticks.single() ? "Move the stick further in every direction"
                                                : "Move each stick further in every direction";
            }
        }
        return;
    }
    if (back) {
        settings.back();
        return;
    }
    if (settings.focus == 0 && confirm) {
        sticks.begin(o.preview, s.GetTicks());
        return;
    }
    if ((settings.focus == 1 || settings.focus == 2) && (confirm || code == 0 || code == 1)) {
        rgds_stick_cal next = sticks.saved;
        int& value = settings.focus == 1 ? next.inner : next.outer;
        // Left and Right stop at the ends; A wraps round.
        value = confirm ? (value >= RGDS_STICK_DEADZONE_MAX ? 0 : std::min(value + 2, RGDS_STICK_DEADZONE_MAX))
                        : std::clamp(value + (code == 0 ? -2 : 2), 0, RGDS_STICK_DEADZONE_MAX);
        store_sticks(next, settings.focus == 1 ? next.inner : sticks.chosen, "");
        return;
    }
    if (settings.focus == 3 && confirm) {
        rgds_stick_cal plain;
        rgds_stick_cal_reset(&plain);
        store_sticks(plain, 0, "Defaults restored");
    }
}

SettingsIcon App::stick_row_icon(int i) const {
    if (sticks.step != StickCalibration::Idle) {
        return i == 1                                    ? SettingsIcon::Back
               : sticks.step == StickCalibration::Centre ? SettingsIcon::Check
                                                         : SettingsIcon::Save;
    }
    return i == 0 ? SettingsIcon::Controller : i == 3 ? SettingsIcon::Refresh : SettingsIcon::Sliders;
}

void App::stick_row(SDL_Renderer* r, int y, int i) {
    if (sticks.step != StickCalibration::Idle) {
        list_row(r, y, i, i == 1 ? "Cancel" : sticks.step == StickCalibration::Centre ? "Next" : "Save");
        return;
    }
    static const std::array<const char*, 4> names = {"Calibrate sticks", "Inner deadzone", "Outer deadzone",
                                                     "Reset to defaults"};
    list_row(r, y, i, i == 0 && sticks.single() ? "Calibrate stick" : names[size_t(i)],
             i == 1   ? std::to_string(sticks.saved.inner) + "%"
             : i == 2 ? std::to_string(sticks.saved.outer) + "%"
                      : "");
}

void App::stick_top(SDL_Renderer* r, int y) {
    settings_card(r, 24, y + top_card_y, 592, top_card_h);
    const bool single = sticks.single();
    std::string line = sticks.notice;
    if (sticks.step == StickCalibration::Sweep && sticks.swept()) {
        line = "A  ·  " + locale.text(settings.focus == 0 ? "Save" : "Cancel");
    } else if (!line.empty()) {
        line = locale.text(line);
    } else if (sticks.step == StickCalibration::Centre) {
        line = locale.text(single ? "Let go of the stick, then press A" : "Let go of both sticks, then press A");
    } else if (sticks.step == StickCalibration::Sweep) {
        line = locale.text(single ? "Move the stick all the way round, then press A"
                                  : "Move both sticks all the way round, then press A");
    } else {
        line = locale.text(single ? "Move the stick to see what games get" : "Move the sticks to see what games get");
    }
    centered_wrapped(r, line, y + 82, 18, 552, 2, "ink");

    constexpr int radius = 92, cy = 250;
    const Color ring = theme.at("line"), accent = theme.at("accent");
    for (int stick = 0; stick < sticks.axis_count / 2; stick++) {
        const int cx = single ? 320 : stick ? 468 : 172;
        const size_t ax = size_t(stick) * 2, ay = ax + 1;
        auto px = [&](int v) {
            return v * radius / RGDS_STICK_MAX;
        };
        const auto name = locale.text(stick ? "Right stick" : "Left stick");
        raw_label(r, name, cx - label_width(name, 16, false) / 2, y + 130, 16, "muted", 200);
        const bool scope = world_visible() && !world().glass;
        fill_round(r, cx - radius, y + cy - radius, radius * 2, radius * 2, scope ? 8 : radius, theme.at("slot"));
        if (scope) {
            for (int i = -3; i <= 3; ++i) {
                tint_rect(r, cx + i * 23, y + cy - radius, 1, radius * 2, ring);
                tint_rect(r, cx - radius, y + cy + i * 23, radius * 2, 1, ring);
            }
        } else if (world_visible()) {
            smooth_arc(r, cx, y + cy, radius - 3, 3, 0, 1, ring);
            smooth_arc(r, cx, y + cy, radius / 2, 1, 0, 1, ring);
        }
        tint_rect(r, cx - radius, y + cy, radius * 2, 1, ring);
        tint_rect(r, cx, y + cy - radius, 1, radius * 2, ring);
        if (sticks.step == StickCalibration::Idle && sticks.saved.inner > 0) {
            const int dead = radius * sticks.saved.inner / 100;
            smooth_arc(r, cx, y + cy, dead, 2, 0, 1, ring);
        }
        if (sticks.step == StickCalibration::Sweep) {
            // Mark the four directions as they reach the same threshold used by Save.
            auto mark = [&](int dx, int dy, int travel) {
                const bool reached = travel >= StickCalibration::min_reach;
                const int x = cx + dx * radius, yy = y + cy + dy * radius;
                if (reached) {
                    fill_round(r, x - 6, yy - 6, 12, 12, 6, accent);
                } else {
                    smooth_arc(r, x, yy, 6, 2, 0, 1, theme.at("muted"));
                }
            };
            mark(-1, 0, -sticks.low[ax]);
            mark(1, 0, sticks.high[ax]);
            mark(0, -1, -sticks.low[ay]);
            mark(0, 1, sticks.high[ay]);
        }
        const int vx = sticks.live[ax], vy = sticks.live[ay];
        if (world_visible() && !scope) {
            world_orb(r, cx + px(vx) - 12, y + cy + px(vy) - 12, 24, false);
        } else {
            fill_round(r, cx + px(vx) - 9, y + cy + px(vy) - 9, 18, 18, scope ? 3 : 9, accent);
        }
        char values[48];
        std::snprintf(values, sizeof values, "X %.2f   Y %.2f", vx / double(RGDS_STICK_MAX),
                      vy / double(RGDS_STICK_MAX));
        raw_label(r, values, cx - label_width(values, 18, false) / 2, y + cy + radius + 12, 18, "ink", 220);
    }
}
