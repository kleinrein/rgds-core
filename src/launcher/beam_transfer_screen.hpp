#pragma once

// Browser Beam. The upper panel keeps the camera target still. Everything interactive lives below.
SDL_Rect App::beam_transfer_button(int index) const {
    if (index >= 2) {
        return {index == 3 ? 24 : 328, 92, 288, 152};
    }
    return {24, index ? 260 : 350, 592, index ? 76 : 58};
}

void App::beam_transfer_action(int code) {
    auto& focus = settings.focus;
    const auto state = port_files_status["state"];
    const bool arrived = !port_files_status["received"].empty();
    dirty = true;
    if (code == 0 || code == 1 || code == 8 || code == 9) {
        if (code <= 1 && focus >= 2) {
            focus = code ? 2 : 3;
        } else if (code == 8 && focus < 2) {
            focus = focus == 0 ? 1 : beam_hotspot ? 2 : 3;
        } else if (code == 9) {
            focus = focus >= 2 ? 1 : 0;
        }
        sound_intent(MenuCue::Navigate);
        return;
    }
    if (code != 2 && code != 3 && code != 4) {
        return;
    }
    if (code == 3 || focus == 0) {
        if (state == "receiving") {
            show_picker("Stop receiving files?", {"Keep receiving", "Stop and close"}, 0, [this](int n) {
                if (n == 1) {
                    port_files_close();
                    back_to(Page::Library);
                }
            });
            return;
        }
        const auto system = port_files_status["game_system"];
        port_files_close();
        back_to(Page::Library);
        if (code != 3 && arrived) {
            home_menu = systems_menu = false;
            home_selected = 1;
            search_query.clear();
            discovery_filter = 0;
            discovery_facets = {};
            browse_system.clear();
            if (!system.empty() && preferences.show_systems) {
                shown_system = system;
            }
            library_view(0);
        }
        return;
    }
    if (focus == 1) {
        if (port_files_child > 0 && !port_files_qr.empty()) {
            kill(port_files_child, SIGUSR1);
        } else {
            notify("Join Wi-Fi or create a hotspot first");
        }
        return;
    }
    if (focus == 3 && !beam_hotspot && device_status["wifi_connected"] != "1") {
        cc_open(false);
        return cc_open_sheet(cc::Sheet::Wifi);
    }
    if (focus == 2 && !beam_hotspot && device_status["wifi_connected"] == "1") {
        return show_picker("Leave Wi-Fi until Beam closes?", {"Cancel", "Create hotspot"}, 0, [this](int n) {
            if (n == 1) {
                beam_hotspot_switch();
            }
        });
    }
    if ((focus == 2) != beam_hotspot) {
        return beam_hotspot_switch();
    }
    if (state == "receiving") {
        return notify("Finish the transfer first");
    }
    if (beam_hotspot) {
        beam_join = !beam_join;
        beam_show_code = !beam_join;
        port_files_token.clear();
        port_files_qr.clear();
    } else if (state == "connected" || state == "received") {
        beam_show_code = !beam_show_code;
    } else {
        cc_open(false);
        cc_open_sheet(cc::Sheet::Wifi);
    }
}

void App::beam_transfer_bottom(SDL_Renderer* r, int y) {
    settings_header(r, y, "Beam");
    const Color accent = theme.at("accent"), panel = theme.at("panel");
    const bool online = device_status["wifi_connected"] == "1";
    const auto state = port_files_status["state"];
    const bool arrived = !port_files_status["received"].empty();
    const bool sending = state == "receiving";
    const bool paired = state == "connected" || state == "received";
    auto status = locale.text(sending        ? "Receiving"
                              : paired       ? "Connected"
                              : beam_hotspot ? "Hotspot"
                              : online       ? "Wi-Fi"
                                             : "Offline");
    const int sw = std::min(205, label_width(status, 16, false));
    round_rect(r, 572 - sw, y + 25, sw + 44, 36, 18, "panel");
    fill_round(r, 585 - sw, y + 38, 11, 11, 5,
               paired || sending ? Color{29, 181, 132} : theme.at(online || beam_hotspot ? "accent" : "muted"));
    raw_label(r, status, 602 - sw, centred_label_y(status, 16, y + 43), 16, "ink", sw + 2);
    for (int i = 3; i >= 0; --i) {
        auto b = beam_transfer_button(i);
        const bool pressed = pointer_down && point_in(b, contact_x, contact_y) && !picker_open;
        if (world_visible()) {
            world_button(b);
        }
        b.y += y + (pressed && !world_visible() ? 2 : 0);
        const int cx = b.x + b.w / 2, cy = b.y + b.h / 2;
        const bool focus = settings.focus == i;
        const int radius = world_visible() ? (world().glass ? world().radius : 6) : preferences.pixel ? 3 : 20;
        const bool active = i >= 2 && (i == 2 ? beam_hotspot : online && !beam_hotspot);
        const bool primary = i == 0 ? arrived && !sending : i >= 2 && (active || (!online && !beam_hotspot && i == 2));
        const Color face = primary ? accent : panel;
        const Color text = theme.at(primary ? "on_accent" : "accent");
        const int lift = pressed ? 1 : 4;
        fill_round(r, b.x, b.y + lift, b.w, b.h, radius,
                   primary ? blend(accent, theme.at("ink"), 36) : theme.at("line"));
        if (focus) {
            fill_round(r, b.x - 4, b.y - 4, b.w + 8, b.h + 8, radius + 4, accent);
            fill_round(r, b.x - 1, b.y - 1, b.w + 2, b.h + 2, radius + 1, theme.at("background"));
        }
        const Color surface = pressed ? blend(face, text, 10) : face;
        if (world_visible()) {
            world_controls(r, b, surface, pressed ? 1 : 0);
        } else {
            fill_round(r, b.x, b.y, b.w, b.h, radius, surface);
        }
        auto center = [&](const std::string& text, int mid, int size, const char* colour) {
            const int w = std::min(b.w - 22, label_width(text, size, false));
            raw_label(r, text, cx - w / 2, centred_label_y(text, size, mid), size, colour, w + 2);
        };
        if (i >= 2) {
            // Raised enamel badge, with the same radio marks as the connection scene.
            const int iy = b.y + 43, rad = preferences.pixel ? 5 : 29;
            fill_round(r, cx - 29, iy - 27, 58, 58, rad, blend(face, text, 24));
            fill_round(r, cx - 29, iy - 29, 58, 58, rad, primary ? text : blend(panel, accent, 11));
            const Color mark = accent;
            if (i == 3) {
                for (int n = 0; n < 3; ++n) {
                    feedback_arc(r, cx, iy + 12, 8 + n * 7, .875, .25, mark, 255, 4);
                }
                fill_round(r, cx - 3, iy + 9, 6, 6, 3, mark);
            } else {
                for (int n : {9, 17}) {
                    feedback_arc(r, cx, iy, n, .14, .22, mark, 255, 4);
                    feedback_arc(r, cx, iy, n, .64, .22, mark, 255, 4);
                }
                fill_round(r, cx - 4, iy - 4, 8, 8, 4, mark);
            }
            if (active) {
                check_mark(r, b.x + b.w - 26, b.y + 25, text);
            }
            std::string title, sub;
            if (i == 3) {
                title = locale.text(beam_hotspot ? "Stop hotspot" : "Use Wi-Fi");
                sub = beam_hotspot ? locale.text("Restore Wi-Fi")
                      : !online    ? locale.text("Choose a network")
                      : paired     ? locale.text(beam_show_code ? "Hide code" : "Show pairing code")
                                   : device_status["connection"];
            } else {
                title = locale.text(beam_hotspot ? (beam_join ? "Already joined?" : "Join another device")
                                                 : "Create hotspot");
                sub = locale.text(beam_hotspot ? (beam_join ? "Show link" : "Show Wi-Fi code") : "No router needed");
            }
            center(title, b.y + 96, 22, primary ? "on_accent" : "ink");
            center(sub, b.y + 125, 16, primary ? "on_accent" : "muted");
        } else if (i == 1) {
            fill_round(r, 39, cy - 21, 42, 42, preferences.pixel ? 4 : 13, blend(panel, accent, 11));
            tint_rect(r, 58, cy - 11, 4, 15, accent);
            for (int j = 0; j < 7; ++j) {
                tint_rect(r, 52 + j, cy - 4 + j, 16 - 2 * j, 2, accent);
            }
            fill_round(r, 50, cy + 8, 20, 3, 1, accent);
            label(r, "Allow downloads", 92, cy - 26, 20, "ink", 425);
            label(r, "Screenshots and exported saves", 92, cy + 3, 15, "muted", 425);
            draw_toggle(r, 541, cy - 13, "beam-downloads", port_files_status["downloads"] == "1",
                        !port_files_qr.empty());
        } else {
            center(locale.text(sending                         ? "Stop transfer"
                               : !arrived                      ? "Close Beam"
                               : !port_files_game.path.empty() ? "Done" // back to its Updates & mods
                                                               : "Open library"),
                   cy, 21, primary ? "on_accent" : "ink");
            if (primary) {
                cc_symbol(r, SettingsIcon::Chevron, 577, cy, 18, text);
            }
        }
    }
}

void App::beam_transfer_top(SDL_Renderer* r, int y) {
    auto& info = port_files_status;
    const auto state = info["state"];
    const bool receiving = state == "receiving", finished = state == "received";
    const bool offline = !beam_hotspot && device_status["wifi_connected"] != "1";
    const bool animate = preferences.animations && !picker_open;
    const Uint32 now = s.GetTicks();
    const double phase = animate ? (now % 2000) / 2000.0 : .5;
    const int bob = int(4 * std::sin(phase * 6.283185));
    const Color accent = theme.at("accent"), panel = theme.at("panel"), ink = theme.at("ink"),
                pale = blend(panel, accent, 14), light = blend(accent, Color{255, 255, 255}, 74);
    const int round = preferences.pixel ? 2 : 18;
    const bool pairing = !port_files_qr.empty() && (beam_join || beam_show_code || state == "waiting");
    const bool scene = !pairing && state != "error";
    if (scene) {
        // A layered landscape echoes the tiny scene on the illustrated handheld. Draw it in screen
        // coordinates so it can run edge to edge without touching the system bar.
        rect(r, 0, y + 48, 640, 432, "panel");
        const int horizon = receiving ? 263 : 296;
        for (int i = 0; i < 24; ++i) {
            const int top = 48 + (horizon - 48) * i / 24;
            tint_rect(r, 0, y + top, 640, 48 + (horizon - 48) * (i + 1) / 24 - top,
                      blend(panel, accent, 22 - i * 17 / 23));
        }
        const Color mist = blend(panel, accent, 3);
        for (int x : {36, 261, 544}) {
            const int top = y + (x == 261 ? 83 : x == 36 ? 114 : 151);
            fill_round(r, x, top, 68, 11, 5, mist);
            fill_round(r, x + 11, top - 8, 39, 14, 7, mist);
            fill_round(r, x + 24, top - 15, 19, 19, 9, mist);
        }
        for (int i = 0; i < 80; ++i) {
            const int high = std::max(0, 13 - std::abs(i - 3));
            const int far = std::max(high, std::max(0, 16 - std::abs(i - 77)));
            const int near = std::max(0, 10 - std::min(i, 79 - i));
            if (far) {
                tint_rect(r, i * 8, y + horizon - far * 6, 8, far * 6, blend(panel, accent, 17));
            }
            if (near) {
                tint_rect(r, i * 8, y + horizon - near * 6, 8, near * 6, blend(panel, accent, 29));
            }
            const int snow = 4 + int(4 * std::cos(i * .19));
            tint_rect(r, i * 8, y + horizon - snow, 8, snow + 1, panel);
        }
        for (int i = 0; i < 8; ++i) {
            const int x = 56 + (i * 141) % 540, top = y + 78 + (i * 53) % 127;
            if (x >= 260 && x <= 380 && top > y + 135) {
                continue;
            }
            const int d = 4 + (i % 3) * 2;
            const Color star = i % 3 ? blend(panel, accent, 51) : Color{244, 172, 47};
            tint_rect(r, x - d, top - 1, d * 2 + 1, 3, star);
            tint_rect(r, x - 1, top - d, 3, d * 2 + 1, star);
        }
    } else {
        settings_card(r, 24, y + top_card_y, 592, top_card_h);
    }
    auto center = [&](const std::string& text, int mid, int size, const char* colour) {
        const int w = std::min(540, label_width(text, size, false));
        raw_label(r, text, 320 - w / 2, centred_label_y(text, size, y + mid), size, colour, w + 2);
    };
    auto wave = [&](int x, int cy, int direction) {
        for (int i = 0; i < 3; ++i) {
            const int opacity = 60 + int(185 * (.5 + .5 * std::cos(phase * 6.283185 - i * 1.25)));
            feedback_arc(r, x, y + cy, 18 + i * 13, direction > 0 ? .15 : .65, .2, accent, opacity, 5);
        }
    };
    const bool waiting = beam_restoring > 0 || port_files_qr.empty();
    if (!waiting && (beam_join || beam_show_code || state == "waiting")) {
        if (animate) {
            micro_until = std::max(micro_until, now + 50);
        }
        const int bx = 57, by = y + 123, size = 258;
        fill_round(r, bx - 12, by - 12, size + 24, size + 24, round + 6, pale);
        fill_round(r, bx - 5, by - 5, size + 10, size + 10, round, Color{255, 255, 255});
        draw_qr(r, port_files_qr, bx, by, size);
        for (int dx : {0, 1}) {
            for (int dy : {0, 1}) {
                const int left = bx - 8 + dx * (size + 12), top = by - 8 + dy * (size + 12);
                fill_round(r, left, top + (dy ? -22 : 0), 4, 26, 2, accent);
                fill_round(r, left + (dx ? -22 : 0), top, 26, 4, 2, accent);
            }
        }
        // Keep the full four-module quiet zone clear.
        const int pulse = int(90 + 65 * std::cos(phase * 6.283185));
        alpha_round(r, 358, y + 100, 54, 5, 2, accent, pulse);
        const int x = 358, w = 238;
        raw_label(r, beam_join ? "1   Wi-Fi" : beam_hotspot ? "2   Beam" : "Beam", x, y + 115, 16, "accent", w);
        label(r,
              beam_join      ? "Scan to join"
              : beam_hotspot ? "Scan again"
                             : "Scan to connect",
              x, y + 147, 26, "ink", w);
        label(r, beam_join ? "Or join this network" : "Or open in a browser", x, y + 207, 16, "muted", w);
        raw_label(r, beam_join ? info["ssid"] : info["address"], x, y + 231, 18, "ink", w);
        if (!beam_join && !info["named"].empty()) {
            raw_label(r, info["named"], x, y + 257, 15, "muted", w);
        }
        label(r, beam_join ? "Password" : "Pairing code", x, y + 298, 16, "muted", w);
        raw_label(r, beam_join ? info["password"] : info["code"], x, y + 322, beam_join ? 22 : 36, "accent", w);
        center(locale.text(beam_join      ? "Stay connected even if your device says “No internet”."
                           : beam_hotspot ? "Keep this hotspot connected while sending files."
                                          : "Connect both devices to the same Wi-Fi."),
               426, 16, "muted");
        return;
    }
    if (animate && (!finished || now - beam_arrival_at < 1900)) {
        micro_until = std::max(micro_until, now + 40);
    }
    // The same two little devices and pixel landscape appear in the browser.
    auto box = [&](int x, int top, int w, int h, int radius, Color c) {
        fill_round(r, x, y + top, w, h, preferences.pixel ? std::min(radius, 2) : radius, c);
    };
    auto landscape = [&](int x, int top) {
        box(x, top, 108, 57, 5, light);
        box(x + 76, top + 8, 16, 16, 8, Color{255, 183, 68});
        for (int i = 0; i < 18; ++i) {
            const int hill = std::max(1, std::max(7 - std::abs(i - 5), 5 - std::abs(i - 14)));
            box(x + i * 6, top + 57 - 6 * hill, 6, 6 * hill, 0, accent);
            const int h = std::max(1, 4 - std::abs(i - 11));
            box(x + i * 6, top + 57 - h * 5, 6, h * 5, 0, Color{40, 180, 150});
        }
    };
    if (state == "error") {
        ui_icon(r, SettingsIcon::Info, 320, y + 185, 58, "accent");
        center(locale.text("Beam needs attention"), 266, 26, "ink");
        raw_wrapped(r, info["error"], 75, y + 305, 18, 490, 4);
        return;
    }
    if (receiving || finished) {
        const auto target = info["target"];
        const int cy = 182 + (finished ? 0 : bob);
        box(241, cy - 68, 158, 142, round, pale);
        box(251, cy - 76, 138, 140, round, accent);
        bool drawn = false;
        if (!info["art"].empty()) {
            const fs::path art = info["art"];
            if (!media.ready(r, art)) {
                media.request(r, art, false, false);
            }
            drawn = media.draw(r, art, {260, y + cy - 67, 120, 119}, false, 255, true, control_radius);
        }
        if (!drawn) {
            box(260, cy - 66, 120, 100, 9, panel);
            if (target == "music" || target == "videos" || target == "books" || target == "inbox" || target == "bios") {
                ui_icon(r,
                        target == "music"    ? SettingsIcon::Music
                        : target == "books"  ? SettingsIcon::Book
                        : target == "videos" ? SettingsIcon::Play
                                             : SettingsIcon::Folder,
                        320, y + cy - 16, 52, "accent");
            } else if (!target.empty()) {
                welcome_system_icon(r, target, 277, y + cy - 59, 86);
            }
            for (int i = 0; i < 7; i++) {
                box(276 + i * 13, cy + 42, 9, 15, 2, light);
            }
        }
        if (finished) {
            const double t = animate ? std::min(1., (now - beam_arrival_at) / 1800.) : 1.;
            const Color colours[] = {accent, Color{240, 168, 46}, Color{38, 182, 142}, Color{228, 109, 144}};
            for (int i = 0; i < 30; ++i) {
                const int x = 320 + (i % 2 ? 1 : -1) * (95 + (i * 47) % 150);
                const int top = 108 + (i * 67) % 138 + int((1. - t) * (32 - 190 * t));
                if (top >= 80) {
                    box(x, top, 5 + i % 5, 5 + (i * 3) % 7, i % 3, colours[i % 4]);
                }
            }
            box(360, cy + 23, 58, 58, 29, panel);
            box(365, cy + 28, 48, 48, 24, accent);
            ui_icon(r, SettingsIcon::Check, 389, y + cy + 52, 26, "on_accent");
            center(locale.text("Transfer complete"), 305, 29, "ink");
            center(info["file"], 350, 20, "ink");
            center(locale.text("Files") + "  " + info["received"] +
                       "   ·   " + beam::size_text(std::strtoull(info["bytes"].c_str(), nullptr, 10)),
                   397, 17, "accent");
        } else {
            wave(197, 176, 1);
            wave(443, 176, -1);
            center(info["file"], 289, 21, "ink");
            const auto done = std::strtoull(info["done"].c_str(), nullptr, 10),
                       total = std::strtoull(info["total"].c_str(), nullptr, 10),
                       rate = std::strtoull(info["rate"].c_str(), nullptr, 10);
            const double fraction = total ? std::min(1., double(done) / total) : 0;
            box(78, 323, 484, 16, 8, theme.at("slot"));
            if (done) {
                const int length = std::max(16, int(484 * fraction));
                box(78, 323, length, 16, 8, accent);
                box(83, 326, length - 10, 3, 1, blend(accent, panel, 37));
            }
            center(std::to_string(int(fraction * 100)) + "%   ·   " + beam::size_text(done) + " / " +
                       beam::size_text(total),
                   368, 18, "ink");
            center(rate ? beam::rate_text(rate) + "   ·   " + locale.text(beam::eta_text(int((total - done) / rate)))
                        : locale.text("Receiving files"),
                   409, 17, "accent");
        }
        return;
    }
    const bool connected = state == "connected";
    const int a = 156 + bob, b = 108 - bob;
    box(105, 278, 99, 10, 5, pale);
    box(356, 278, 196, 10, 5, pale);
    box(105, a - 22, 98, 141, 18, blend(ink, accent, 44));
    box(108, a - 22, 92, 137, 16, ink);
    box(115, a - 14, 78, 119, 10, light);
    box(138, a - 10, 32, 6, 3, ink);
    box(127, a + 19, 54, 54, 14, accent);
    beam_glyph(r, 154, y + a + 46, 31, theme.at("on_accent"));
    box(138, a + 94, 32, 4, 2, ink);
    wave(276, 201, -1);
    wave(298, 201, 1);
    box(281, 196, 10, 10, 5, accent);
    box(372, b - 3, 162, 83, 15, blend(ink, accent, 44));
    box(375, b, 156, 77, 13, ink);
    landscape(399, b + 10);
    box(351, b + 75, 204, 93, 17, blend(ink, accent, 44));
    box(354, b + 76, 198, 87, 15, ink);
    box(376, b + 74, 154, 5, 2, blend(ink, light, 34));
    for (int offset : {385, 511}) {
        for (int k = 0; k < 3; ++k) {
            box(offset, b + 30 + k * 6, 10, 2, 1, blend(ink, light, 46));
        }
    }
    box(400, b + 87, 106, 64, 5, light);
    box(365, b + 113, 27, 9, 2, panel);
    box(374, b + 104, 9, 27, 2, panel);
    for (int i = 0; i < 4; ++i) {
        box(524 + (i == 1   ? 11
                   : i == 3 ? -11
                            : 0),
            b + 113 +
                (i == 0   ? -11
                 : i == 2 ? 11
                          : 0),
            9, 9, 4, i % 2 ? accent : light);
    }
    if (connected) {
        box(433, b + 99, 40, 40, 20, Color{12, 148, 115});
        check_mark(r, 453, y + b + 119, Color{255, 255, 255});
    } else {
        beam_glyph(r, 453, y + b + 119, 34, accent);
    }
    center(locale.text(connected            ? "Connected"
                       : beam_restoring > 0 ? "Restoring Wi-Fi…"
                       : offline            ? "Ready to Beam?"
                                            : "Starting Beam…"),
           349, 32, "ink");
    center(locale.text(connected ? "Choose files on your phone or computer."
                       : offline ? "Create a hotspot below. No router needed."
                                 : "Keep this screen open."),
           397, 19, "muted");
}
