#pragma once

// A move changes the selected square and its orthogonal neighbours.
static int lamp_mask(int i) {
    int mask = 1 << i;
    if (i >= 3) {
        mask |= 1 << (i - 3);
    }
    if (i < 6) {
        mask |= 1 << (i + 3);
    }
    if (i % 3) {
        mask |= 1 << (i - 1);
    }
    if (i % 3 < 2) {
        mask |= 1 << (i + 1);
    }
    return mask;
}

int App::puzzle_count() const {
    using A = World::Activity;
    switch (world().activity) {
    case A::Wire:
        return 16;
    case A::Glide:
    case A::Merge:
        return 4;
    case A::Rings:
    case A::Rush:
        return 3;
    case A::Match:
        return 8;
    case A::Crown:
        return 4;
    case A::Yuzu:
        return 2;
    case A::Post:
        return 3;
    case A::Pit:
        return 4;
    case A::Jump:
        return 7;
    default:
        return 9;
    }
}

SDL_Rect App::puzzle_box(int i) const {
    using A = World::Activity;
    switch (world().activity) {
    case A::Wire:
        return {134 + i % 4 * 94, 69 + i / 4 * 86, 94, 86};
    case A::Rush:
        return {74 + i * 164, 70, 164, 340};
    case A::Rings:
        return {19 + i * 202, 91, 198, 294};
    case A::Glide:
    case A::Merge:
        return {i == 0 ? 21 : 522, i < 2 ? 184 : i == 2 ? 81 : 287, 96, 90};
    case A::Match:
        return {26 + i % 4 * 150, 76 + i / 4 * 171, 138, 156};
    case A::Crown:
        return {34 + i * 145, 170 + (i == 0 || i == 3 ? 38 : 0), 134, 136};
    case A::Yuzu:
        return {69 + i * 260, 196, 243, 114};
    case A::Post:
        return {29 + i * 196, 149, 188, 146};
    case A::Pit:
        return {88 + i % 2 * 315, 95 + i / 2 * 151, 148, 133};
    case A::Jump:
        return {13 + i * 88, 168, 84, 106};
    default:
        return {130 + i % 3 * 128, 76 + i / 3 * 108, 122, 101};
    }
}

void App::puzzle_setup() {
    using A = World::Activity;
    const auto game = world().activity;
    toy.progress = toy.cursor = toy.switches = 0;
    toy.phase = -1;
    toy.missed = toy.won = false;
    toy.study = false;
    arcade = {};
    arcade.seed = toy.seed;
    if (game == A::Wire) {
        arcade.wire();
    } else if (game == A::Slide) {
        arcade.shuffle();
    } else if (game == A::Glide) {
        arcade.glacier();
    } else if (game == A::Merge) {
        arcade.plant();
        arcade.plant();
    } else if (game == A::Rush) {
        toy.phase = 0;
        toy.cursor = 1;
    } else if (game == A::Lights) {
        // Apply legal moves in reverse to guarantee a solution.
        for (int i = 0; i < 5; ++i) {
            toy.switches ^= lamp_mask((toy.sequence[i] + i) % 9);
        }
    } else if (game == A::Jump) {
        toy.sequence = {1, 1, 1, 0, -1, -1, -1, 0};
    } else if (game == A::Pit) {
        toy.sequence = {0, 3, 1, 2, 0, 0, 0, 0};
    } else if (game == A::Match) {
        toy.sequence = {0, 1, 2, 3, 0, 1, 2, 3};
        for (int i = 7; i > 0; --i) {
            toy.seed = toy.seed * 1664525u + 1013904223u;
            std::swap(toy.sequence[i], toy.sequence[(toy.seed >> 8) % (i + 1)]);
        }
    } else if (game == A::Yuzu) {
        toy.phase = 34;
    }
}

void App::puzzle_key(int code) {
    using A = World::Activity;
    const auto game = world().activity;
    if (code == 11 || ((toy.won || arcade.stuck) && code == 2)) {
        return toy_start();
    }
    if (toy.won || arcade.stuck) {
        return;
    }
    const int dir = code < 2 ? code : code == 8 || code == 9 ? code - 6 : -1;
    if (game == A::Rush) {
        if (code == 0 || code == 1) {
            toy.cursor = std::clamp(toy.cursor + (code ? 1 : -1), 0, 2);
        } else if (code != 2) {
            return;
        }
        if (!toy.playing) {
            toy.last_tick = s.GetTicks();
        }
        toy.playing = true;
        return;
    }
    if ((game == A::Merge || game == A::Glide) && dir >= 0) {
        toy.cursor = dir;
        code = 2;
    }
    const int count = puzzle_count(), cols = game == A::Match || game == A::Wire ? 4
                                             : game == A::Pit                    ? 2
                                             : count == 9                        ? 3
                                                                                 : count;
    if (code == 0 || code == 1 || code == 8 || code == 9) {
        if (code < 2) {
            toy.cursor += (toy.cursor % cols + (code ? 1 : cols - 1)) % cols - toy.cursor % cols;
        } else {
            toy.cursor = (toy.cursor + count + (code == 9 ? cols : -cols)) % count;
        }
        sound_intent(MenuCue::Navigate);
        return;
    }
    if (code != 2) {
        return;
    }
    const int i = toy.cursor;
    if (game == A::Match && toy.missed) {
        toy.phase = -1;
    }
    toy.missed = false;
    if (game == A::Wire) {
        arcade.rotate(i);
        arcade.connect();
        ++toy.progress;
        toy.won = arcade.powered == 65535;
    } else if (game == A::Slide) {
        toy.missed = !arcade.slide(i);
        toy.progress += !toy.missed;
        toy.won = arcade.ordered() == 8;
    } else if (game == A::Rings) {
        const bool moving = arcade.held >= 0 && arcade.cells[arcade.held] != i;
        toy.missed = !arcade.transfer(i);
        toy.progress += moving && !toy.missed;
        toy.won = arcade.held < 0 &&
                  std::all_of(arcade.cells.begin(), arcade.cells.begin() + 4, [](int v) { return v == 2; });
    } else if (game == A::Glide) {
        toy.missed = !arcade.glide(i, toy.progress);
        toy.won = toy.progress == 7;
    } else if (game == A::Merge) {
        toy.missed = !arcade.merge(i);
        toy.progress += !toy.missed;
        toy.won = *std::max_element(arcade.cells.begin(), arcade.cells.end()) >= 6;
    } else if (game == A::Match) {
        if (toy.switches & (1 << i) || i == toy.phase) {
            return;
        }
        if (toy.phase < 0) {
            toy.phase = i;
        } else if (toy.sequence[i] == toy.sequence[toy.phase]) {
            toy.switches |= (1 << i) | (1 << toy.phase);
            toy.phase = -1;
            toy.won = ++toy.progress == 4;
        } else {
            toy.step = i;
            toy.missed = true;
        }
    } else if (game == A::Crown) {
        const int target = toy.sequence[toy.progress] % 4;
        toy.phase = target - i;
        if (!toy.phase) {
            toy.won = ++toy.progress == 5;
        } else {
            toy.missed = true;
        }
    } else if (game == A::Yuzu) {
        toy.phase = std::clamp(toy.phase + (i ? 5 : -3), 0, 60);
        ++toy.progress;
        toy.won = toy.phase == 40;
    } else if (game == A::Lights) {
        toy.switches ^= lamp_mask(i);
        ++toy.progress;
        toy.won = !toy.switches;
    } else if (game == A::Post) {
        if (i == toy.sequence[toy.progress] % 3) {
            toy.won = ++toy.progress == 8;
        } else {
            toy.missed = true;
        }
    } else if (game == A::Pit) {
        if (i == toy.sequence[toy.progress]) {
            if (!toy.progress) {
                toy.last_tick = s.GetTicks();
            }
            toy.switches |= 1 << i;
            toy.won = ++toy.progress == 4;
            if (toy.won) {
                toy.phase = int(s.GetTicks() - toy.last_tick);
            }
        } else {
            toy.progress = toy.switches = 0;
            toy.missed = true;
        }
    } else if (game == A::Jump) {
        const int dir = toy.sequence[i];
        int dest = i + dir;
        if (dir && dest >= 0 && dest < 7 && toy.sequence[dest] == -dir) {
            dest += dir;
        }
        if (dir && dest >= 0 && dest < 7 && !toy.sequence[dest]) {
            std::swap(toy.sequence[i], toy.sequence[dest]);
            ++toy.progress;
            toy.won = toy.sequence == std::array<int, 8>{-1, -1, -1, 0, 1, 1, 1, 0};
        } else {
            toy.missed = true;
        }
    } else {
        const bool adjacent = toy.phase < 0 || std::abs(i % 3 - toy.phase % 3) + std::abs(i / 3 - toy.phase / 3) == 1;
        if (!adjacent || (toy.switches & (1 << i))) {
            toy.missed = true;
        } else {
            toy.switches |= 1 << i;
            toy.phase = i;
            toy.won = ++toy.progress == 9;
        }
    }
    sound_intent(toy.missed ? MenuCue::Back : toy.won ? MenuCue::Favourite : MenuCue::Confirm);
}

void App::puzzle_panel(SDL_Renderer* r, int y, bool lower) {
    using A = World::Activity;
    const auto game = world().activity;
    auto text = [&](const std::string& msg, int x, int cy, int size, const char* ink = "ink") {
        raw_label(r, msg, x - label_width(msg, size, false) / 2, centred_label_y(msg, size, y + cy), size, ink, 610);
    };
    rect(r, 0, y, 640, 480, "background");
    if (!lower) {
        if (preferences.background) {
            media.draw(r, world().scene, {0, y + 48, 640, 432}, false, 255, true);
        }
        if (preferences.background) {
            world_characters(r, y + 48, 255);
            if (preferences.animations) {
                world_motion(r, y + 48, world_frame * .001);
            }
        }
        status_bar(r, y);
        detail_surface(r, {25, y + 300, 590, 149}, false, world().detail_view());
        text(world().activity_name(), 320, 337, 26, "accent");
        const auto status =
            game == A::Wire ? "Online  " + std::to_string(__builtin_popcount(unsigned(arcade.powered))) + " / 16"
            : game == A::Rush
                ? "Passed  " + std::to_string(toy.progress) + " / 15     Hull  " + std::to_string(arcade.lives)
            : game == A::Glide ? "Flags  " + std::to_string(toy.progress) + " / 7"
            : game == A::Slide ? "In place  " + std::to_string(arcade.ordered()) + " / 8"
            : game == A::Rings ? "Moves  " + std::to_string(toy.progress) + "     Par  15"
            : game == A::Merge
                ? "Largest fruit  " + std::to_string(1 << *std::max_element(arcade.cells.begin(), arcade.cells.end())) +
                      " / 64"
            : game == A::Lights ? "Moves  " + std::to_string(toy.progress)
            : game == A::Match  ? "Pairs  " + std::to_string(toy.progress) + " / 4"
            : game == A::Crown  ? "Gems  " + std::to_string(toy.progress) + " / 5"
            : game == A::Yuzu   ? "Pours  " + std::to_string(toy.progress)
            : game == A::Post   ? "Delivered  " + std::to_string(toy.progress) + " / 8"
            : game == A::Jump   ? "Moves  " + std::to_string(toy.progress)
            : game == A::Trace  ? "Stars  " + std::to_string(toy.progress) + " / 9"
            : toy.won           ? std::to_string(toy.phase) + " ms"
                                : "Wheels  " + std::to_string(toy.progress) + " / 4";
        text(status, 320, 395, 23);
        if (!toy.won && game == A::Post) {
            detail_surface(r, {168, y + 130, 304, 119}, true, World::MenuView::Postal);
            text(std::to_string(100 * (1 + toy.sequence[toy.progress] % 3) + int((toy.seed + toy.progress * 37) % 100)),
                 320, 188, 45);
        }
        return;
    }
    const std::string prompt =
        game == A::Wire    ? "Rotate the wires. Power every node from the top left."
        : game == A::Slide ? "Slide tiles into order, 1 to 8. Leave the last slot empty."
        : game == A::Glide ? "Slide until you hit a rock. Collect seven flags."
        : game == A::Merge ? "Push matching fruit together to grow a 64."
        : game == A::Rush ? (toy.playing ? "Dodge traffic with Left, Right or a tap" : "Tap a lane or press A to start")
        : game == A::Rings  ? (arcade.held < 0 ? "Stack all rings on the right. Pick a peg."
                                               : "Place on a larger ring or an empty peg.")
        : game == A::Lights ? "Turn off all lights. Each press flips a cross."
        : game == A::Match  ? "Find the matching pairs"
        : game == A::Crown  ? "Guess each of the five gems"
        : game == A::Yuzu   ? "Fill the pool to the 40 cm mark"
        : game == A::Post   ? "Match the postcode to a range"
        : game == A::Pit    ? "Fit the lit tyres in order. A miss resets."
        : game == A::Jump   ? "Swap sides. Step or jump over an opposite fish."
                            : "Visit all stars once. Move along the lines.";
    text(arcade.stuck && !toy.won         ? "Game over. Press A to try again."
         : toy.won                        ? "Complete!"
         : toy.missed && game == A::Crown ? (toy.phase > 0 ? "Try a higher number" : "Try a lower number")
         : toy.missed && game != A::Rush  ? "Try another move"
                                          : prompt,
         320, 35, 21);
    const double t = preferences.animations ? world_frame * .001 : 0;
    if (game == A::Glide || game == A::Merge) {
        const bool ice = game == A::Glide;
        const int n = ice ? 5 : 4, pitch = ice ? 68 : 85;
        round_rect(r, 145, y + 63, 350, 350, 14, "line");
        for (int j = 0; j < n * n; ++j) {
            const int x = 150 + j % n * pitch, top = 68 + j / n * pitch, v = arcade.cells[j];
            const int cx = x + pitch / 2, cy = top + pitch / 2;
            round_rect(r, x + 2, y + top + 2, pitch - 4, pitch - 4, 9, "slot");
            if (ice) {
                if (v < 0) {
                    round_rect(r, x + 6, y + top + 9, 56, 52, 15, "background");
                    round_rect(r, x + 9, y + top + 7, 50, 15, 7, "muted");
                } else if (v) {
                    rect(r, cx - 11, y + cy - 18, 3, 37, "ink");
                    for (int k = 0; k < 6; ++k) {
                        rect(r, cx - 8 + k * 5, y + cy - 18 + int(2 * std::sin(t * 5 - k)), 5, 16 - k, "accent");
                    }
                } else if (j == arcade.position) {
                    round_rect(r, cx - 21, y + cy - 21, 42, 42, 21, "accent");
                    round_rect(r, cx - 14, y + cy - 6, 28, 11, 5, "background");
                }
            } else if (v) {
                static const Color fruit[] = {{202, 49, 53}, {205, 90, 12}, {117, 128, 10},
                                              {15, 125, 88}, {87, 62, 167}, {163, 35, 114}};
                alpha_round(r, cx - 32, y + cy - 27, 64, 60, 28, fruit[v - 1], 255);
                alpha_round(r, cx - 2, y + cy - 35, 21, 11, 5, {34, 120, 50}, 255);
                alpha_round(r, cx - 21, y + cy - 18, 12, 8, 4, {255, 255, 222}, 170);
                text(std::to_string(1 << v), cx, cy + 5, 23, "on_accent");
            }
        }
    }
    if (game == A::Yuzu) {
        text(std::to_string(toy.phase) + " cm", 320, 103, 42, "accent");
        round_rect(r, 80, y + 151, 480, 18, 9, "panel");
        if (toy.phase) {
            round_rect(r, 80, y + 151, toy.phase * 8, 18, 9, "line");
        }
        rect(r, 399, y + 144, 3, 32, "accent");
    }
    if (game == A::Crown) {
        for (int i = 0; i < toy.progress; ++i) {
            world_icon(r, "heart", 182 + i * 58, y + 76, 48);
        }
    }
    if (game == A::Trace) {
        for (int i = 0; i < 3; ++i) {
            rect(r, 191, y + 125 + i * 108, 257, 3, "line");
            rect(r, 190 + i * 128, y + 126, 3, 217, "line");
        }
    }
    if (game == A::Pit) {
        round_rect(r, 251, y + 86, 138, 305, 34, "slot");
        round_rect(r, 261, y + 141, 118, 73, 16, "background");
        rect(r, 314, y + 222, 12, 151, "accent");
    }
    for (int i = 0; i < puzzle_count(); ++i) {
        auto b = puzzle_box(i);
        const int cx = b.x + b.w / 2, cy = b.y + b.h / 2;
        b.y += y;
        const bool lit = toy.switches & (1 << i);
        if (game == A::Wire) {
            const bool live = arcade.powered & (1 << i);
            const char* wire = live ? "accent" : "muted";
            round_rect(r, b.x + 2, b.y + 2, b.w - 4, b.h - 4, 9, live ? "slot" : "panel");
            const int c = arcade.cells[i];
            if (c & 1) {
                rect(r, b.x, y + cy - 4, 47, 8, wire);
            }
            if (c & 2) {
                rect(r, cx, y + cy - 4, 47, 8, wire);
            }
            if (c & 4) {
                rect(r, cx - 4, b.y, 8, 43, wire);
            }
            if (c & 8) {
                rect(r, cx - 4, y + cy, 8, 43, wire);
            }
            int rad = live ? 14 + int(3 * std::sin(t * 5 - i)) : 10;
            round_rect(r, cx - rad, y + cy - rad, 2 * rad, 2 * rad, rad, wire);
            if (i) {
                round_rect(r, cx - 6, y + cy - 6, 12, 12, 6, "background");
            }
        } else if (game == A::Slide) {
            const int v = arcade.cells[i];
            round_rect(r, b.x, b.y, b.w, b.h, 12, "line");
            if (v) {
                round_rect(r, b.x, b.y, b.w, b.h - 7, 12, v == i + 1 ? "accent" : "panel");
                text(std::to_string(v), cx, cy - 4, 40, v == i + 1 ? "on_accent" : "ink");
            }
        } else if (game == A::Glide || game == A::Merge) {
            const bool active = i == toy.cursor;
            round_rect(r, b.x, b.y, b.w, b.h, 20, active ? "accent" : "panel");
            for (int k = -16; k <= 16; ++k) {
                const int a = (i % 2 ? 1 : -1) * (9 - std::abs(k));
                rect(r, cx + (i < 2 ? a : k) - 3, y + cy + (i < 2 ? k : a) - 3, 7, 7, active ? "on_accent" : "ink");
            }
        } else if (game == A::Rings) {
            round_rect(r, cx - 9, y + 142, 18, 211, 9, "line");
            round_rect(r, cx - 94, y + 348, 188, 24, 10, "accent");
            int level = 0;
            for (int j = 3; j >= 0; --j) {
                if (arcade.cells[j] == i) {
                    const int top = y + (arcade.held == j ? 97 + int(5 * std::sin(t * 4)) : 305 - 44 * level++);
                    const int w = 39 + 17 * j;
                    alpha_round(r, cx - w, top, 2 * w, 41, 17, {97, 52, 19}, 255);
                    alpha_round(r, cx - w, top, 2 * w, 33, 16, {202, 135, 49}, 255);
                    alpha_round(r, cx - w + 7, top + 4, 2 * w - 14, 8, 4, {255, 235, 151}, 245);
                }
            }
        } else if (game == A::Rush) {
            rect(r, b.x, b.y, b.w, b.h, "slot");
            s.SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
            for (int j = 0; j < 6; ++j) {
                rect(r, b.x, b.y + (j * 56 + toy.phase * 336 / 1000) % 336, 4, 23, "muted");
            }
            for (int j = 0; j < 7; ++j) {
                const int h = (j * 47 + toy.phase * 329 / 1000) % 329;
                blend_rect(r, b.x + 13, b.y + h, 136, 2, {169, 73, 249}, 60);
                if (i != 1) {
                    const int x = i == 0 ? 58 : 572;
                    blend_rect(r, x - 5, b.y + h, 11, 20, {255, 60, 196}, 96);
                    blend_rect(r, x - 1, b.y + h, 4, 20, {255, 140, 221}, 224);
                }
            }
            auto car = [&](int top, Color paint) {
                alpha_round(r, cx - 36, top, 72, 70, 17, paint, 65);
                alpha_round(r, cx - 28, top + 3, 56, 64, 13, paint, 255);
                for (int side : {-1, 1}) {
                    for (int ax : {10, 43}) {
                        round_rect(r, cx + side * 28 - 4, top + ax, 8, 16, 3, "background");
                    }
                }
                round_rect(r, cx - 22, top + 18, 44, 21, 5, "background");
                blend_rect(r, cx - 14, top + 21, 5, 15, paint, 120);
                blend_rect(r, cx - 5, top + 21, 2, 15, paint, 120);
                for (int side : {-1, 1}) {
                    rect(r, cx + side * 16 - 6, top + 50, 12, 7, "ink");
                }
            };
            if (i == arcade.lane) {
                car(y + 74 + toy.phase * 254 / 1000, {255, 59, 152});
            }
            if (i == toy.cursor) {
                if (toy.missed && toy.phase < 350) {
                    blend_rect(r, b.x, y + 322, b.w, 87, {255, 44, 66}, 160 - toy.phase / 3);
                }
                car(y + 331, {41, 245, 255});
            }
        } else if (game == A::Match) {
            static const char* faces[] = {"games", "heart", "clock", "music"};
            detail_surface(r, b, lit, World::MenuView::Playhouse);
            if (lit || i == toy.phase || (toy.missed && toy.step == i)) {
                world_icon(r, faces[toy.sequence[i]], cx - 51, y + cy - 51, 102);
            } else {
                text("?", cx, cy, 42, "accent");
            }
        } else if (game == A::Crown) {
            static const char* gems[] = {"games", "heart", "clock", "music"};
            detail_surface(r, b, toy.cursor == i, World::MenuView::Court);
            world_icon(r, gems[i], cx - 39, y + cy - 52, 78);
            text(std::to_string(i + 1), cx, cy + 40, 22);
        } else if (game == A::Yuzu) {
            detail_surface(r, b, toy.cursor == i, World::MenuView::Splash);
            text(i ? "Fill  +5" : "Drain  -3", cx, cy, 25);
        } else if (game == A::Jump) {
            round_rect(r, cx - 38, y + cy - 38, 76, 76, 38, toy.sequence[i] > 0 ? "accent" : "slot");
            text(toy.sequence[i] == 1    ? ">"
                 : toy.sequence[i] == -1 ? "<"
                                         : "",
                 cx, cy, 36, toy.sequence[i] > 0 ? "on_accent" : "ink");
        } else if (game == A::Post) {
            detail_surface(r, b, toy.cursor == i, World::MenuView::Postal);
            rect(r, cx - 60, y + cy - 31, 120, 12, "ink");
            text(std::to_string(100 + i * 100) + " - " + std::to_string(199 + i * 100), cx, cy + 22, 22);
        } else if (game == A::Pit) {
            const bool next = !toy.won && i == toy.sequence[toy.progress];
            round_rect(r, cx - 43, y + cy - 56, 86, 112, 16, next ? "accent" : "slot");
            for (int j = -2; j <= 2; ++j) {
                rect(r, cx + j * 13, y + cy - 53, 4, 106, "background");
            }
            if (lit) {
                round_rect(r, cx - 19, y + cy - 19, 38, 38, 19, "ink");
            }
        } else if (game == A::Lights) {
            detail_surface(r, b, lit, World::MenuView::Contact);
            round_rect(r, cx - 28, y + cy - 28, 56, 56, 28, lit ? "accent" : "background");
        } else {
            round_rect(r, cx - 24, y + cy - 24, 48, 48, 24, lit ? "accent" : "panel");
            if (toy.phase == i) {
                round_rect(r, cx - 9, y + cy - 9, 18, 18, 9, "background");
            }
        }
        if (i == toy.cursor && !toy.won && game != A::Rush) {
            chat_brackets(r, b.x, b.y, b.w, b.h, theme.at("ink"), 4);
        }
    }
    footer_button(r, 12, y + 430, 154, "Back", "B", false, false);
    footer_button(r, 222, y + 430, 180, "Restart", "X", false, false);
    footer_button(r, 464, y + 430, 164,
                  toy.won || arcade.stuck ? "Again"
                  : game == A::Rush       ? (toy.playing ? "Drive" : "Start")
                                          : "Select",
                  "A", true, false);
}
