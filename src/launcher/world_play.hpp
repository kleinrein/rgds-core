#pragma once

// Home activities share input, cue banks, mute settings and sleep handling.
static constexpr Color pearl_colours[] = {{4, 141, 203},  {231, 79, 56}, {129, 78, 209},
                                          {19, 157, 100}, {219, 132, 0}, {204, 63, 145}};
static constexpr MenuCue pad_cues[] = {MenuCue::Open,   MenuCue::Back,    MenuCue::Navigate,
                                       MenuCue::Enable, MenuCue::Confirm, MenuCue::Favourite};

void App::world_fish(SDL_Renderer* r, int cx, int cy, int size, int tint, bool right) {
    const int span = size * 3 / 2;
    if (world_icon(r, std::string(right ? "fish" : "left") + std::to_string(tint % 4), cx - span / 2, cy - span / 2,
                   span)) {
        return;
    }
    const Color c = pearl_colours[tint % 6];
    const int sign = right ? 1 : -1, h = size * 3 / 5;
    for (int j = 0; j < 4; ++j) {
        int x = cx - sign * (size / 2 + j * size / 16);
        alpha_round(r, x - size / 18, cy - h * (j + 1) / 10, size / 8 + 1, h * (j + 1) / 5, 1, c, 235);
    }
    alpha_round(r, cx - size / 2 - 1, cy - h / 2 - 1, size + 2, h + 2, h / 2 + 1, {255, 255, 255}, 226);
    alpha_round(r, cx - size / 2, cy - h / 2, size, h, h / 2, c, 255);
    alpha_round(r, cx - size / 4, cy - h / 2 + 2, size / 5, h - 4, 2, {255, 255, 255}, 210);
    alpha_round(r, cx + sign * size / 4 - 3, cy - 4, 6, 6, 3, {6, 33, 76}, 255);
}

void App::toy_round() {
    toy.study = true;
    toy.progress = 0;
    toy.cursor = 0;
    for (auto& note : toy.sequence) {
        toy.seed = toy.seed * 1664525u + 1013904223u;
        note = int((toy.seed >> 12) % 6);
    }
}

void App::toy_start() {
    toy.open = true;
    toy.playing = false;
    toy.length = 3;
    toy.won = toy.missed = false;
    toy.seed = s.GetTicks();
    toy_round();
    toy.step = 0;
    toy.switches = toy.phase = 0;
    toy.last_tick = toy.next = s.GetTicks();
    toy.playing = world().activity == World::Activity::Needle;
    if (world().puzzle()) {
        puzzle_setup();
    }
    if (toy.playing) {
        toy.sequence[0] = 2; // Same practice drop on each new side.
    }
    dirty = true;
    configure_sounds();
    sound_intent(MenuCue::Open);
}

void App::toy_tick(Uint32 now) {
    if (!playing_world()) {
        sounds.stop_beats();
        toy.open = toy.playing = false;
        configure_sounds();
        return;
    }
    if (world().activity == World::Activity::Rush) {
        const auto dt = std::min<Uint32>(now - toy.last_tick, 50);
        toy.last_tick = now;
        if (!toy.playing || sleep_audio_parked || cc.shade.visible() || mu.lid_dark) {
            return;
        }
        toy.phase += int(dt) * (820 + 55 * toy.progress) / 1000;
        if (toy.phase >= 1000) {
            toy.phase -= 1000;
            toy.missed = toy.cursor == arcade.lane;
            if (toy.missed) {
                arcade.stuck = --arcade.lives == 0;
            } else {
                toy.won = ++toy.progress == 15;
            }
            arcade.lane = arcade.random(3);
            toy.playing = !toy.won && !arcade.stuck;
            sound_intent(toy.missed ? MenuCue::Error : toy.won ? MenuCue::Favourite : MenuCue::Navigate);
        }
        toy.next = now + 16;
        dirty = true;
        return;
    }
    if (world().activity == World::Activity::Needle) {
        const auto dt = std::min<Uint32>(now - toy.last_tick, 50);
        toy.last_tick = now;
        if (toy.playing && !sleep_audio_parked && !cc.shade.visible() && !mu.lid_dark) {
            toy.phase = (toy.phase + int(dt) * (240 + 32 * toy.progress)) % 960000;
            toy.next = now + 16;
            dirty = true;
        }
        return;
    }
    if (!toy.playing || sleep_audio_parked || cc.shade.visible() || mu.lid_dark) {
        sounds.stop_beats();
        return;
    }
    int step = -1;
    if (!bench_off("sound") && (!hardware.volume || hardware.volume_percent > 0)) {
        step = sounds.sync_beats(toy.notes, toy.tempo);
    } else {
        sounds.stop_beats();
    }
    if (step >= 0) {
        if (step != toy.step) {
            toy.step = step;
            dirty = true;
        }
        toy.next = now + 32;
    } else if (int32_t(now - toy.next) >= 0) {
        // A muted sequencer still displays its pattern.
        toy.next = now + Uint32(30000 / toy.tempo);
        toy.step = (toy.step + 1) % 8;
        dirty = true;
    }
}

void App::toy_key(int code) {
    dirty = true;
    if (code == 3 || code == 7) {
        sounds.stop_beats();
        toy.open = toy.playing = false;
        configure_sounds();
        sound_intent(MenuCue::Back);
        return;
    }
    const bool reef = world().reef();
    if (world().puzzle()) {
        return puzzle_key(code);
    }
    if (world().challenge()) {
        return challenge_key(code);
    }
    const int cols = reef ? 3 : 8, rows = reef ? 2 : 4;
    int col = toy.cursor % cols, row = toy.cursor / cols;
    if (code == 0 || code == 1 || code == 8 || code == 9) {
        if (code < 2) {
            col = (col + cols + (code ? 1 : -1)) % cols;
        } else {
            row = (row + rows + (code == 9 ? 1 : -1)) % rows;
        }
        toy.cursor = col + cols * row;
        if (!toy.playing) {
            sound_intent(MenuCue::Navigate);
        }
        return;
    }
    if (!reef) {
        if (code == 11) {
            toy.playing = !toy.playing;
            if (toy.playing) {
                toy.step = 7;
                toy.next = s.GetTicks();
            }
        } else if (code == 12) {
            toy.tempo = toy.tempo == 150 ? 75 : toy.tempo + 15;
        } else if (code == 2 || code == 4) {
            toy.notes[row] ^= 1u << col;
            sound_intent(toy.notes[row] & (1u << col) ? pad_cues[row] : MenuCue::Disable);
        }
        return;
    }
    if (code != 2 && code != 4) {
        return;
    }
    if (toy.won) {
        toy.won = false;
        toy.length = 3;
        toy_round();
        return;
    }
    if (toy.study) {
        toy.study = toy.missed = false;
        sound_intent(MenuCue::Confirm);
        return;
    }
    if (toy.cursor != toy.sequence[toy.progress]) {
        toy.progress = 0;
        toy.study = toy.missed = true;
        sound_intent(MenuCue::Error);
        return;
    }
    sound_intent(pad_cues[toy.cursor]);
    if (++toy.progress == toy.length) {
        if (toy.length == 8) {
            toy.won = true;
        } else {
            ++toy.length;
            toy_round();
        }
        sound_intent(MenuCue::Favourite);
    }
}

SDL_Rect App::toy_pad(int i) const {
    if (world().reef()) {
        return {44 + 190 * (i % 3), 92 + 158 * (i / 3), 172, 148};
    }
    return {102 + 64 * (i % 8), 104 + 74 * (i / 8), 56, 64};
}

void App::toy_touch(int x, int y) {
    if (world().challenge()) {
        if (y >= 424) {
            if (x < 180) {
                toy_key(3);
            } else if (world().puzzle() && x >= 222 && x < 402) {
                toy_key(11);
            } else if (x >= 456) {
                toy_key(2);
            }
        } else if (world().puzzle() && !toy.won) {
            for (int i = 0; i < puzzle_count(); ++i) {
                if (!point_in(puzzle_box(i), x, y)) {
                    continue;
                }
                toy.cursor = i;
                toy_key(2);
                break;
            }
        } else if (world().activity == World::Activity::Needle || toy.won) {
            toy_key(2);
        } else if (x >= 80 && x < 560 && y >= 82 && y < 404) {
            toy.cursor = (x - 80) / 120;
            toy_key(2);
        }
        return;
    }
    if (y >= 424) {
        if (x < 180) {
            toy_key(3);
        } else if (x >= 456) {
            toy_key(world().reef() ? 2 : 11);
        } else if (!world().reef()) {
            toy_key(12);
        }
        return;
    }
    for (int i = 0; i < (world().reef() ? 6 : 32); ++i) {
        if (point_in(toy_pad(i), x, y)) {
            toy.cursor = i;
            toy_key(2);
            return;
        }
    }
}

void App::toy_pearl(SDL_Renderer* r, int x, int y, int size, int n, bool focus) {
    if (world().finish == World::Finish::Terminal) {
        world_case(r, {x - size / 2, y - size / 2, size, size}, focus, false);
        const std::string hex(1, char('A' + n));
        const int font = size > 70 ? 36 : 24;
        raw_label(r, hex, x - label_width(hex, font, false) / 2, centred_label_y(hex, font, y), font, "accent", size);
        return;
    }
    if (focus) {
        alpha_round(r, x - size / 2 - 6, y - size / 2 - 6, size + 12, size + 12, size / 2 + 6, {203, 255, 68}, 255);
    }
    alpha_round(r, x - size / 2, y - size / 2, size, size, size / 2, {255, 255, 255}, 245);
    alpha_round(r, x - size / 2 + 3, y - size / 2 + 3, size - 6, size - 6, size / 2 - 3, pearl_colours[n], 255);
    alpha_round(r, x - size / 3, y - size / 2 + 6, 2 * size / 3, size / 3, size / 6, {255, 255, 255}, 80);
    const auto digit = std::to_string(n + 1);
    const int font = size > 70 ? 32 : 22;
    raw_label_colour(r, digit, x - label_width(digit, font, false) / 2, centred_label_y(digit, font, y), font,
                     {255, 255, 255}, size);
}

void App::toy_panel(SDL_Renderer* r, int y, bool lower) {
    if (world().puzzle()) {
        return puzzle_panel(r, y, lower);
    }
    if (world().challenge()) {
        return challenge_panel(r, y, lower);
    }
    const bool reef = world().reef();
    const bool hex = reef && world().finish == World::Finish::Terminal;
    rect(r, 0, y, 640, 480, "background");
    const int offset = lower ? 0 : 48;
    if (preferences.background) {
        media.draw(r, lower || (reef && !hex) ? world().base : world().scene, {0, y + offset, 640, 480 - offset}, false,
                   255, true);
    }
    if (preferences.background) {
        world_layers(r, y, lower, false, 1);
    }
    const double t = preferences.animations ? world_frame * .001 : 0;
    if (!lower) {
        status_bar(r, y);
        if (reef) {
            if (!hex) {
                for (int i = 0; i < 4; i++) {
                    double a = t * .65 + i * 1.5708;
                    world_fish(r, 320 + int(208 * std::sin(a)), y + 197 + int(48 * std::cos(a)), 45 + i * 3, i,
                               std::cos(a) > 0);
                }
            }
            if (hex) {
                world_case(r, {195, y + 77, 250, 50}, true, false);
            } else {
                world_gel(r, {195, y + 77, 250, 50}, true);
            }
            const std::string title =
                toy.won ? (hex ? "Decoded!" : "Reef complete!")
                        : std::string(world().activity_name()) + "   " + std::to_string(toy.length - 2) + " / 6";
            raw_label_colour(r, title, 320 - label_width(title, 22, false) / 2, y + 88, 22,
                             hex ? Color{255, 255, 255} : world_gel_ink(true), 246);
            for (int i = 0; i < toy.length; ++i) {
                const int x = 320 + (2 * i - toy.length + 1) * 36;
                if (toy.study || i < toy.progress) {
                    toy_pearl(r, x, y + 302, 56, toy.sequence[i], false);
                } else if (hex) {
                    world_case(r, {x - 25, y + 277, 50, 50}, i == toy.progress, false);
                    rect(r, x - 9, y + 312, 18, 3, "accent");
                } else {
                    world_orb(r, x - 25, y + 277, 50, i == toy.progress);
                }
            }
            world_case(r, {40, y + 370, 560, 70}, false, false);
            centered_wrapped(r,
                             toy.won      ? "All six rounds complete!"
                             : toy.missed ? (hex ? "Retry the same code" : "Try again with the same pearls")
                             : toy.study
                                 ? (hex ? "Remember the code, then press A" : "Remember the pearls, then press A")
                                 : "Repeat the pattern from left to right",
                             y + 391, 20, 524, 1, "ink");
        } else {
            world_case(r, {26, y + 323, 588, 128}, false, false);
            for (int i = 0; i < 8; i++) {
                const int x = 48 + i * 69;
                int value = 0;
                for (int row = 0; row < 4; row++) {
                    if (toy.notes[row] & (1u << i)) {
                        value += row + 1;
                    }
                }
                const bool live = toy.playing && toy.step == i;
                const int h = 6 + value * 5 + (live ? 20 : 0);
                if (world().finish == World::Finish::Neon) {
                    for (int k = 0; k < h; k += 8) {
                        rect(r, x, y + 406 - k, 53, 6, live || k > 32 ? "accent" : "line");
                    }
                } else if (world().finish == World::Finish::Leather) {
                    rect(r, x + 24, y + 331, 5, 80, "line");
                    world_case(r, {x + 4, y + 401 - h, 44, 20}, live, false);
                } else {
                    round_rect(r, x, y + 411 - h, 53, h, 3, live ? "accent" : "line");
                }
                const auto number = std::to_string(i + 1);
                raw_label(r, number, x + 20, y + 416, 15, "ink", 30);
            }
            const int cx = world().icon_x, cy = y + world().icon_y;
            round_rect(r, cx - 26, cy - 28, 52, 56, 6, "panel");
            for (int i = 0; i < 4; i++) {
                int h = (toy.notes[i] & (1u << (toy.playing ? toy.step : toy.cursor % 8))) ? 32 : 7;
                rect(r, cx - 20 + i * 11, cy + 17 - h, 7, h, "accent");
            }
        }
        return;
    }
    world_case(r, {20, y + 14, 600, 62}, false, false);
    raw_label(r, world().activity_name(), 42, y + 29, 24, "ink", 220);
    const std::string state = reef ? (toy.won     ? "Complete"
                                      : toy.study ? "Memorize"
                                                  : "Play")
                                   : (!preferences.menu_sounds ? "Menu sounds off"
                                      : toy.playing            ? "Playing"
                                                               : "Edit your loop");
    raw_label(r, state, 594 - label_width(state, 18, false), y + 33, 18, "accent", 310);
    for (int i = 0; i < (reef ? 6 : 32); ++i) {
        auto b = toy_pad(i);
        b.y += y;
        const bool focus = i == toy.cursor;
        if (reef) {
            toy_pearl(r, b.x + b.w / 2, b.y + b.h / 2 + int(4 * std::sin(t * 2 + i)), focus ? 120 : 100, i, focus);
        } else {
            const int row = i / 8, col = i % 8;
            if (col == 0) {
                world_case(r, {20, b.y, 70, b.h}, false, false);
                static const char* names[] = {"Kick", "Snare", "Hat", "Keys"};
                const std::string name = names[row];
                raw_label(r, name, 55 - label_width(name, 16, false) / 2, centred_label_y(name, 16, b.y + 32), 16,
                          "ink", 58);
            }
            const bool set = toy.notes[row] & (1u << col);
            world_case(r, b, focus, false);
            if (world().finish == World::Finish::Leather) {
                const int cx = b.x + b.w / 2, cy = b.y + b.h / 2;
                round_rect(r, cx - 15, cy - 15, 30, 30, 15, set ? "accent" : "slot");
                alpha_round(r, cx - 10, cy - 12, 20, 10, 5, {255, 239, 177}, set ? 162 : 65);
            } else if (set) {
                round_rect(r, b.x + 11, b.y + 12, b.w - 22, b.h - 24, 5, "accent");
            }
            if (toy.playing && col == toy.step) {
                rect(r, b.x + 8, b.y + 4, b.w - 16, 5, "ink");
            }
        }
    }
    footer_button(r, 12, y + 430, 154, "Back", "B", false, false);
    if (!reef) {
        footer_button(r, 194, y + 430, 245, std::to_string(toy.tempo) + " BPM", "Y", false, false);
    }
    footer_button(r, 464, y + 430, 164,
                  reef          ? (toy.won     ? "Again"
                                   : toy.study ? "Ready"
                                               : "Pick")
                  : toy.playing ? "Stop"
                                : "Play",
                  reef ? "A" : "X", true, false);
}

// Each bit crosses one pair of adjacent tracks. Generate destinations with
// the same operation used for play so every timetable is reachable.
static std::array<int, 3> train_order(int switches, int count = 4) {
    std::array<int, 3> order{1, 2, 3};
    for (int i = 0; i < count; ++i) {
        if (switches & (1 << i)) {
            std::swap(order[i % 2], order[i % 2 + 1]);
        }
    }
    return order;
}

static constexpr int timetables[] = {1, 2, 3, 6, 7};

void App::challenge_key(int code) {
    const bool signal = world().activity == World::Activity::Signal;
    if (signal && !toy.won && (code == 0 || code == 1)) {
        toy.cursor = (toy.cursor + (code ? 1 : 3)) % 4;
        sound_intent(MenuCue::Navigate);
        return;
    }
    if (code != 2) {
        return;
    }
    if (toy.won) {
        return toy_start();
    }
    if (signal) {
        toy.switches ^= 1 << toy.cursor;
        if (train_order(toy.switches) != train_order(timetables[toy.progress])) {
            sound_intent(MenuCue::Adjust);
            return;
        }
        toy.switches = 0;
    } else {
        toy.missed = std::abs(toy.needle() - toy.target()) > toy.band();
        if (toy.missed) {
            sound_intent(MenuCue::Back);
            return;
        }
        toy.phase = 0;
    }
    toy.won = ++toy.progress == (signal ? 5 : 6);
    if (toy.won) {
        toy.playing = false;
    }
    sound_intent(toy.won ? MenuCue::Favourite : MenuCue::Confirm);
}

void App::challenge_panel(SDL_Renderer* r, int y, bool lower) {
    const bool signal = world().activity == World::Activity::Signal;
    const int rounds = signal ? 5 : 6;
    auto text = [&](const std::string& msg, int x, int cy, int size, const char* colour = "ink") {
        raw_label(r, msg, x - label_width(msg, size, false) / 2, centred_label_y(msg, size, y + cy), size, colour, 600);
    };
    rect(r, 0, y, 640, 480, "background");
    if (!lower) {
        if (preferences.background) {
            media.draw(r, world().scene, {0, y + 48, 640, 432}, false, 255, true);
        }
        if (signal) {
            text(std::to_string(std::min(rounds, toy.progress + 1)), world().icon_x, world().icon_y, 58, "panel");
        } else {
            round_rect(r, 266, y + 166, 108, 108, 54, "accent");
            text(std::to_string(std::min(rounds, toy.progress + 1)), 320, 220, 45, "on_accent");
        }
        world_case(r, {40, y + 316, 560, 126}, false, false);
        text(toy.won ? (signal ? "All trains arrived!" : "Perfect side!") : world().activity_name(), 320, 352, 28);
        for (int i = 0; i < rounds; ++i) {
            round_rect(r, 320 - rounds * 36 + i * 72, y + 394, 64, 12, 6, i < toy.progress ? "accent" : "line");
        }
        return;
    }
    if (toy.won) {
        text(signal ? "5 routes complete" : "6 grooves complete", 320, 214, 32);
        text("Press A to play again", 320, 268, 22, "accent");
    } else if (signal) {
        text("Match each train to its platform", 320, 44, 26);
        const auto goal = train_order(timetables[toy.progress]);
        const Color rails[] = {theme.at("accent"), theme.at("ink"), {18, 120, 115}};
        for (int i = 0; i < 4; ++i) {
            const int x = 80 + i * 120;
            const auto order = train_order(toy.switches, i);
            const auto next = train_order(toy.switches, i + 1);
            world_case(r, {x + 2, y + 84, 116, 298}, i == toy.cursor, false);
            for (int j = 0; j < 3; ++j) {
                const auto c = rails[order[j] - 1];
                s.SetRenderDrawColor(r, c.r, c.g, c.b, 255);
                const int dest = int(std::find(next.begin(), next.end(), order[j]) - next.begin());
                for (int k = -4; k <= 4; ++k) {
                    s.RenderDrawLine(r, x, y + 138 + j * 84 + k, x + 119, y + 138 + dest * 84 + k);
                }
            }
            text(i % 2 ? "2 / 3" : "1 / 2", x + 60, 352, 18);
        }
        for (int j = 0; j < 3; ++j) {
            alpha_round(r, 12, y + 115 + j * 84, 56, 46, 12, rails[j], 255);
            text(std::to_string(j + 1), 40, 138 + j * 84, 24, "panel");
            text(std::to_string(goal[j]), 600, 138 + j * 84, 28);
        }
        text("Left / Right", 318, 451, 18);
    } else {
        text("Drop the needle in the marked band", 320, 58, 26);
        world_case(r, {40, y + 130, 560, 184}, false, false);
        for (int x = 80; x <= 560; x += 8) {
            rect(r, x, y + 160, 2, 124, "line");
        }
        rect(r, toy.target() - toy.band(), y + 154, toy.band() * 2, 136, "accent");
        rect(r, toy.needle() - 6, y + 112, 12, 202, "background");
        rect(r, toy.needle() - 3, y + 112, 6, 202, "ink");
        text(toy.missed ? "Missed it. Try the next pass." : "Tap or press A to drop", 320, 366, 22);
    }
    footer_button(r, 12, y + 430, 154, "Back", "B", false, false);
    footer_button(r, 464, y + 430, 164, toy.won ? "Again" : signal ? "Switch" : "Drop", "A", true, false);
}
