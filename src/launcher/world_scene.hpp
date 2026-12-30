#pragma once

bool App::world_stage() const {
    return world_visible() && !o.game_menu && preferences.background && !chat_open && !music_open && !vt.open &&
           !launching &&
           ((settings.page == Page::Library && home_menu && preferences.home_layout == 1) || world_board());
}

void App::world_characters(SDL_Renderer* r, int y, int opacity) {
    using H = World::HomeView;
    const double t = preferences.animations ? world_frame * .001 : 0.;
    const auto touch = world_stage() ? world_response() : WorldResponse{};
    const double energy = touch.energy;
    if (world().home_view == H::Friends) {
        for (int cx : {124, 511}) {
            const double phase = std::fmod(t + (cx == 124 ? 0. : 1.4), 3.2);
            const double open = ViewMotion::ease(std::abs(phase - 3.06) / .13);
            for (int sign : {-1, 1}) {
                const int x = cx + sign * 33 + int(energy * (touch.x - cx) / 60);
                const int h = 4 + int(std::lround(20 * open * (1 - .76 * energy)));
                alpha_round(r, x - 9, y + 192 - h / 2, 18, h, h / 2 > 9 ? 9 : h / 2, {83, 43, 61}, opacity);
                if (open > .78 && h > 18) {
                    alpha_round(r, x - 6, y + 184, 7, 7, 3, {255, 255, 255}, opacity);
                    alpha_round(r, x + 2, y + 195, 4, 4, 2, {255, 232, 221}, opacity);
                }
            }
        }
    } else if (world().home_view == H::Palace) {
        for (auto [x, top] : {std::pair{224, 78}, {416, 78}, {320, 35}, {320, 94}}) {
            const int d = 6 + int(5 * std::sin(4 * t + x + top) + 11 * energy);
            blend_rect(r, x - d, y + top - 1, d * 2, 3, {255, 252, 214}, opacity);
            blend_rect(r, x - 1, y + top - d, 3, d * 2, {255, 252, 214}, opacity);
        }
    } else if (world().home_view == H::Pool) {
        // Droplets fly out from both sides of the swim ring.
        for (int sign : {-1, 1}) {
            for (int i = 0; i < 5; ++i) {
                const double u = std::fmod(t * .85 + .2 * i, 1.);
                const int x = 195 + sign * (137 + int(50 * u));
                const int top = y + 233 - int((54 + 11 * (i % 3) + 52 * energy) * 4 * u * (1 - u));
                const int w = 6 + i;
                alpha_round(r, x, top, w, w + 4, w / 2, {255, 255, 242}, opacity);
                alpha_round(r, x + 2, top + 3, w - 4, w - 2, 3, {61, 199, 223}, opacity);
            }
        }
    }
}

// Upper artwork coordinates are relative to the 640 x 432 scene, below the status strip.
void App::world_motion(SDL_Renderer* r, int y, double t) {
    s.SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    using H = World::HomeView;
    const auto view = world().home_view;
    const auto touch = world_response();
    const double pulse = std::max(world_pop(), touch.energy);
    const Color gold{255, 215, 131}, ice{149, 255, 244}, white{255, 255, 247};
    auto stroke = [&](int x, int a, int u, int b, Color c, int alpha) {
        s.SetRenderDrawColor(r, c.r, c.g, c.b, alpha);
        s.RenderDrawLine(r, x, y + a, u, y + b);
    };
    auto glint = [&](int x, int top, int radius, Color c) {
        alpha_round(r, x - radius, y + top - radius, 2 * radius, 2 * radius, radius, c, 43);
        blend_rect(r, x - radius, y + top, radius * 2, 2, c, 207);
        blend_rect(r, x, y + top - radius, 2, radius * 2, c, 222);
    };
    if (view == H::Trail) {
        // Translucent curtains follow the ridge. Two travelling waves fold the hem.
        for (int i = 0; i < 76; ++i) {
            double a = i * .097 + t * .75;
            int x = 115 + 7 * i, base = 95 + int(35 * std::sin(a) + 14 * std::sin(2.4 * a - t));
            int h = 38 + int(19 * std::cos(a + t) + pulse * 17);
            for (int j = 0; j < 4; ++j) {
                blend_rect(r, x + 4 * j, y + std::max(0, base - h - 12 * j), 8, std::min(base, h + 12 * j),
                           j > 1 ? Color{104, 142, 255} : Color{61, 255, 193}, 8 + int(11 * (1 + std::sin(a * 3))));
            }
            blend_rect(r, x, y + base, 8, 3, ice, 49);
        }
    } else if (view == H::Sky || view == H::Records) {
        const bool vinyl = view == H::Records;
        for (int i = 0; i < 3; ++i) {
            const double angle = (vinyl ? 3.49 : .48 + .23 * i) * t + 2.094 * i + pulse * (vinyl ? 1.24 : .64);
            const int radius = vinyl ? 108 + 33 * i : 129 + 54 * i;
            for (int j = 0; j < 24; ++j) {
                double a = angle - j * .023;
                const int x = 320 + int(radius * std::cos(a)), top = (vinyl ? 172 : 149) + int(radius * std::sin(a));
                if (top < 9 || top > 418) {
                    continue;
                }
                if (vinyl) {
                    stroke(x, top, x + int(19 * std::cos(a)), top + int(19 * std::sin(a)), gold, 80 - 3 * j);
                } else {
                    blend_rect(r, x - 2, y + top - 2, 4, 4, ice, 198 - j * 8);
                    if (!j) {
                        glint(x, top, 8, i == 1 ? gold : white);
                    }
                }
            }
        }
    } else if (view == H::Directory) {
        for (int i = 0; i < 17; ++i) {
            const double a = t * 1.8 - .026 * i;
            stroke(320, 172, 320 + int(147 * std::cos(a)), 172 + int(147 * std::sin(a)), {62, 255, 94},
                   i ? 52 - i * 3 : 209);
        }
        for (int i = 0; i < 6; ++i) {
            const double a = i * 2.4, radius = 88 + i * 9;
            const double age = std::fmod(t * 1.8 - a + 18.849556, 6.283185);
            if (age < 1.7) {
                glint(320 + int(radius * std::cos(a)), 172 + int(radius * std::sin(a)), 10 - int(age * 5), ice);
            }
        }
    } else if (view == H::GridStart) {
        const double angle = 3.57 + .16 * (home_selected + 2) + .065 * std::sin(t * 14) + pulse * 1.33;
        for (int i = 0; i < 13; ++i) {
            const double a = angle - .014 * i;
            stroke(320 + int(103 * std::cos(a)), 149 + int(103 * std::sin(a)), 320 + int(218 * std::cos(a)),
                   149 + int(142 * std::sin(a)), {255, 82, 32}, 246 - i * 18);
        }
        for (int i = 0; i < 9; ++i) {
            const int x = int(std::fmod(t * 486 + i * 173, 780.)) - 132;
            blend_rect(r, x, y + 304 + i * 3, 54 + i * 9, 2, white, 175);
        }
    } else if (view == H::Stations) {
        // Track sleepers fan outward from the vanishing point.
        for (int i = 0; i < 15; ++i) {
            double u = std::fmod(i / 15. + t * .82 + touch.energy * .12, 1.);
            u *= u;
            int x = 638 - int(654 * u), top = 298 + int(121 * u);
            stroke(x, top, x + int(136 * u), top + int(13 * u), gold, int(190 * u));
        }
        for (int x : {62, 180}) {
            glint(x, 284, 9 + int(pulse * 18 + 2 * std::sin(t * 8)), white);
        }
    } else if (view == H::Negative) {
        for (int i = 0; i < 8; ++i) {
            const double a = i * .785398 + .14 * std::sin(t * 1.6) + pulse * .65;
            const int d = 112 - int(32 * pulse);
            stroke(320 + int(133 * std::cos(a)), 149 + int(133 * std::sin(a)), 320 + int(d * std::cos(a + .82)),
                   149 + int(d * std::sin(a + .82)), {212, 178, 142}, 179);
        }
        const double u = std::fmod(t * .34, 1.);
        if (u < .38) {
            glint(221 + int(420 * u), 95 - int(40 * std::sin(u * 8)), 10, white);
        }
        alpha_round(r, 503, y + 56, 35, 35, 17, {255, 61, 31}, int(67 + 65 * std::sin(5 * t)));
    } else if (view == H::Letters) {
        for (int i = 0; i < 20; ++i) {
            const double u = std::fmod(t * .15 + 1 + touch.energy * .16 - i * .012, 1.);
            const int x = int(710 * u) - 32, top = 261 + int(74 * std::sin(u * 9 - 2) - 122 * u);
            if (i) {
                blend_rect(r, x, top + y, 5, 3, {27, 72, 112}, 200 - i * 9);
            } else {
                for (int j = 0; j < 23; ++j) {
                    stroke(x - j, top + j / 3, x - j, top + j, j < 13 ? white : Color{244, 74, 43}, 246);
                }
            }
        }
    } else if (view == H::Pond || view == H::Pool || world().reef()) {
        for (int i = 0; i < 5; ++i) {
            const double u = std::fmod(t * .53 + i * .31, 1.);
            const int cx = 66 + i * 122 + int((touch.x - 320) * .10 * touch.energy),
                      cy = view == H::Pool ? 313 + i % 3 * 37 : 120 + (i * 71) % 250;
            const int w = 6 + int(51 * u + pulse * 23);
            int x = cx + w, top = cy;
            for (int j = 1; j <= 24; ++j) {
                int nx = cx + int(w * std::cos(j * .261799)), ny = cy + int(w * .24 * std::sin(j * .261799));
                stroke(x, top, nx, ny, white, int(172 * (1 - u)));
                x = nx;
                top = ny;
            }
        }
    } else if (view == H::Desktop) {
        // A pair of counter-rotating brass wheels in the leather corners.
        for (int side : {-1, 1}) {
            int x = 320 + side * 162, top = side < 0 ? 82 : 288;
            for (int i = 0; i < 16; ++i) {
                const double a = i * .392699 + side * (t * .56 + pulse * .96);
                stroke(x + int(14 * std::cos(a)), top + int(14 * std::sin(a)), x + int(25 * std::cos(a)),
                       top + int(25 * std::sin(a)), gold, 202);
            }
            glint(x, top, 6, gold);
        }
    }
    if (view == H::Arcade || view == H::Trail || view == H::Branches) {
        for (int i = 0; i < 42; ++i) {
            double u = std::fmod(i * .618 + t * .51, 1.);
            const int cx = view == H::Arcade ? 320 : view == H::Trail ? 214 : 247;
            const int x = cx + int((24 + 83 * u + 54 * touch.energy) * std::sin(i * 37 + t * 1.9));
            int top = view == H::Arcade ? 327 : view == H::Trail ? 348 : 207;
            blend_rect(r, x, y + top + int(76 * u - 45 * touch.energy), 4 + i % 19, 2,
                       view == H::Arcade ? Color{255, 92, 193}
                       : i % 2           ? gold
                                         : ice,
                       int(190 * std::sin(u * 3.14159)));
        }
    }
    // A short ballistic flourish on selection, with a distinct origin and palette per scene.
    if (selected_at && (view == H::Friends || view == H::Palace || view == H::Branches || view == H::Room)) {
        double age = (s.GetTicks() - selected_at) * .001;
        if (age < .92) {
            for (int i = 0; i < 16; ++i) {
                const double u = age - i % 4 * .04;
                if (u < 0) {
                    continue;
                }
                const int x = world().icon_x + (i % 2 ? -1 : 1) * int(53 + (86 + i * 14) * u);
                const int top = world().icon_y - 48 + int(395 * u * u - (200 + i % 5 * 40) * u);
                if (top < 14 || top > 403) {
                    continue;
                }
                if (view == H::Palace || view == H::Room) {
                    glint(x, top, 8, gold);
                } else if (view == H::Friends) {
                    ui_icon(r, SettingsIcon::Heart, x, top + y, 15, "accent");
                } else {
                    alpha_round(r, x, y + top, 13, 7, 3, i % 3 ? gold : Color{245, 91, 65}, 220);
                }
            }
        }
    }
}

void App::world_background(SDL_Renderer* r, int y, int height, bool lower) {
    const auto& pack = world();
    const bool stage = world_stage();
    const bool hero = stage && !lower;
    const bool library = !vt.open && !chat_open && !music_open && settings.page == Page::Library && !home_menu &&
                         !systems_menu && !model.games.empty();
    const bool full = (chat_open && chat.view == pictochat::View::Lobby && lower) ||
                      (!lower && (settings.page == Page::Album || settings.page == Page::Profiles ||
                                  settings.page == Page::ProfilePicker || vt.open || (music_open && music.loaded())));
    // Blend straight onto the cleared panel. Folding the background veil into the bitmap alpha
    // saves a second full-panel blend on both screens.
    const int opacity = stage || full || (pack.breeze && !lower) ? 255
                        : library ? (lower ? (pack.library_view == World::MenuView::Grid ? 204 : 46) : 196)
                                  : (world_view().opacity * (lower ? 118 : 197) + 127) / 255;
    if (!opacity || !media.draw(r, lower ? pack.base : pack.scene, {0, y, 640, height}, false, opacity, true)) {
        return;
    }
    if (!lower) {
        world_characters(r, y, opacity);
    }
    if (lower && settings.page != Page::Library && !world_board()) {
        return;
    }
    if (!stage) {
        if (library && !lower) {
            // Keep the controls readable across full-colour artwork without veiling the collection.
            alpha_round(r, 0, y + 382, 640, 50, 0, theme.at("background"), 244);
        }
        return;
    }
    if (pack.breeze && !world_board()) {
        return; // Home draws its own floating icon and caption.
    }
    const auto touch = hero ? world_response() : WorldResponse{};
    const double reaction = std::max(world_pop(), touch.energy);
    if (pack.finish == World::Finish::LCD && !world_board()) {
        if (touch.energy > 0) {
            // The pixel banks light up outwards from the touched column.
            for (int i = 0; i < 32; ++i) {
                int x = 8 + 20 * i;
                int bars = int(touch.energy * std::max(0., 6. - std::abs(x - touch.x) / 44.));
                for (int j = 0; j < bars; ++j) {
                    blend_rect(r, x, y + 390 - 9 * j, 12, 6, theme.at("accent"), 220 - 18 * j);
                }
            }
        }
        if (hero && preferences.animations && pearl_at) {
            const double u = (s.GetTicks() - pearl_at) / 230.;
            if (u < 1) {
                for (int i = 0; i < 10; ++i) {
                    const int x = int(680 * (pearl_shift > 0 ? u : 1 - u)) - 20 - i * (pearl_shift > 0 ? 9 : -9);
                    blend_rect(r, x, y + 36 + (i % 3) * 7, 7, 7, theme.at("accent"), 219 - i * 19);
                }
            }
        }
        return;
    }
    s.SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    const double t = preferences.animations ? world_frame * .001 : 0;
    if (hero && !pack.breeze) {
        const int night = int(78 * day_light_applied.night + 24 * day_light_applied.evening);
        blend_rect(r, 0, y, 640, height, {18, 12, 59}, night + (preferences.dark ? 50 : 0));
    }
    world_layers(r, lower ? y : y - 48, lower, false, 1);
    if (hero && preferences.animations) {
        world_motion(r, y, t);
    }
    using F = World::Finish;
    if (hero && pack.finish == F::LCD && !pack.breeze) {
        // Twin banks of LCD pixels swell outwards from the selected cartridge.
        const double pulse = world_pop();
        for (int side : {-1, 1}) {
            for (int i = 0; i < 10; ++i) {
                const int x = pack.icon_x + side * (94 + 19 * i) - 6;
                const int cy = y + pack.icon_y - 48;
                const int h = 1 + int((1 + std::cos(t * 2.5 - i * .72)) * (1.2 + pulse));
                for (int j = -h; j <= h; ++j) {
                    blend_rect(r, x, cy + 15 * j - 6, 12, 12, theme.at(i % 3 ? "accent" : "muted"),
                               136 - 13 * std::abs(j) - 6 * i);
                }
            }
        }
    } else if (hero && pack.finish == F::Terminal) {
        const int scan = y + 14 + int((1 - touch.energy) * std::fmod(t * 85, 390.) + touch.energy * touch.y * .8);
        blend_rect(r, 0, scan - 10, 640, 11, pack.grade.strength ? theme.at("accent") : Color{22, 255, 93}, 22);
        blend_rect(r, 0, scan, 640, 1, pack.grade.strength ? theme.at("accent") : Color{97, 255, 112}, 168);
        const double level = 12 + 26 * reaction;
        for (int i = 0; i < 20; ++i) {
            const int h = 4 + int(level * (1 + std::sin(t * 5 + i * 1.92)));
            blend_rect(r, 478 + 7 * i, y + 395 - h, 4, h, theme.at("accent"), 188);
        }
    } else if (hero && pack.finish == F::Neon) {
        for (int i = 0; i < 4; ++i) {
            const int x = int(std::fmod(t * (32 + 14 * i) + i * 247 + touch.energy * (112 + 28 * i), 720.)) - 40;
            const int lane = y + 66 + i * 54;
            const auto colour = pack.grade.strength ? theme.at(i % 2 ? "accent" : "ink")
                                : i % 2             ? Color{255, 71, 190}
                                                    : Color{79, 246, 255};
            blend_rect(r, x - 31, lane, 34, 2, colour, 128);
            blend_rect(r, x - 6, lane - 2, 12, 5, colour, 182);
            blend_rect(r, x, lane, 5, 2, {255, 255, 255}, 255);
        }
    } else if (hero && pack.finish == F::Leather) {
        // Small brass studs reflect the current selection.
        for (int side : {-1, 1}) {
            const int x = 320 + side * 106;
            alpha_round(r, x - 6, y + 176, 12, 12, 6, {81, 44, 15}, 238);
            alpha_round(r, x - 5, y + 176, 10, 10, 5, {228, 171, 85}, 255);
            alpha_round(r, x - 3, y + 177, 5, 4, 2, {255, 248, 190}, 133 + int(reaction * 121));
        }
    } else if (hero && pack.reef() && home_menu && settings.page == Page::Library) {
        for (int i = 0; i < 3; ++i) {
            const double phase = t * .46 + i * .57;
            const int side = home_selected % 2 ? 1 : -1;
            const int cx = 320 + side * (164 + i * 46 + int(17 * std::sin(phase)) - int((105 - i * 18) * touch.energy));
            world_fish(r, cx, y + 208 + i * 31 + int(7 * std::cos(phase * 3)) - int(reaction * 21), 44 - i * 5, i,
                       side < 0);
        }
    }
    if (hero && pack.finish == F::Standard && !pack.reef() && home_menu && settings.page == Page::Library &&
        preferences.animations) {
        // A drowsy companion. Choosing a cartridge interrupts its sleep.
        const double p = reaction;
        if (p > .05) {
            ui_icon(r, SettingsIcon::Heart, 322, y + 218 - int(30 * p), 16 + int(10 * p), "accent");
        } else {
            for (int i = 0; i < 3; ++i) {
                const double age = std::fmod(t * .36 + i / 3., 1.);
                const int x = 314 + int(43 * age), top = y + 229 - int(52 * age);
                if (age < .87) {
                    raw_label_colour(r, "z", x, top, 13 + int(6 * age), {255, 243, 191}, 25);
                }
            }
        }
    }
    if (hero && ((settings.page == Page::Library && home_bar_focus < 0) || world_board())) {
        // Keep pixel art at native scale. Glass expands and leather settles into its mount.
        const double pulse = world_pop();
        const int size = std::max(16, pack.icon_size + touch.grow +
                                          2 * int(pulse * (pack.finish == F::Leather ? -4
                                                           : pack.glass              ? 5
                                                                                     : 0)));
        const int cx = pack.icon_x + touch.dx;
        const int lift = pack.finish == F::Leather || pack.finish == F::Terminal ? 0 : int(std::lround(5 * pulse));
        const int cy = y - 48 + pack.icon_y + touch.dy + int(std::lround(pack.drift * std::sin(t * 1.7))) - lift;
        if (preferences.animations && selected_at && !view_motion.running && pack.finish != F::LCD) {
            const double age = (s.GetTicks() - selected_at) / 440.;
            // Stagger the glints around the icon, keeping the centre clear.
            for (int i = 0; i < 8 && age < 1; ++i) {
                const double u = (age - (i % 3) * .07) / .86;
                if (u <= 0 || u >= 1) {
                    continue;
                }
                const double a = i * .785398 + .36 * u;
                const double radius = size * .58 + 10 + (20 + 4 * (i % 3)) * ViewMotion::ease_back(u);
                const int px = cx + int(std::lround(radius * std::cos(a)));
                const int py = cy + int(std::lround(radius * std::sin(a) + 12 * u * u));
                const double shine = std::sin(3.14159265 * u);
                const int d = 1 + int(4 * shine), alpha = int(225 * shine);
                const Color hue = i % 2 ? theme.at("accent") : theme.at("ink");
                if (pack.finish == F::Terminal || pack.finish == F::Neon) {
                    blend_rect(r, px - d, py, 2 * d, 3, hue, alpha);
                } else if (pack.glass) {
                    alpha_round(r, px - d, py - d, d * 2, d * 2, d, {219, 254, 255}, alpha);
                } else {
                    blend_rect(r, px - d, py - 1, 2 * d, 2, hue, alpha);
                    blend_rect(r, px - 1, py - d, 2, 2 * d, hue, alpha);
                }
            }
        }
        const int x = cx - size / 2, top = cy - size / 2;
        if (pack.finish != F::Standard) {
            const bool floating =
                pack.breeze || pack.finish == F::Leather || pack.finish == F::Orchard || pack.finish == F::Frost;
            if (!floating || !preferences.rich_icons || pack.icons.empty()) {
                world_case(r, {x - 10, top - 10, size + 20, size + 20}, true, false);
            }
        } else if (pack.glass && !pack.icons.empty() && preferences.rich_icons) {
            alpha_round(r, x - 6, top - 6, size + 12, size + 12, size / 2 + 6, {255, 255, 255}, 100);
            alpha_round(r, x - 2, top - 2, size + 4, size + 4, size / 2 + 2, {255, 255, 255}, 170);
        } else if (pack.glass) {
            world_orb(r, x - 12, top - 12, size + 24, true);
        } else {
            alpha_round(r, x - 9, top - 6, size + 18, size + 12, pack.radius, theme.at("panel"), 245);
        }
        if (settings.page == Page::Appearance) {
            const auto item = board_item(board_slot());

            if (!world_icon(r, appearance_symbols.at(size_t(settings.focus)), x, top, size)) {
                ui_icon(r, settings_icon_for(item.first), cx, cy, size, "accent");
            }
        } else if (settings.page == Page::Settings) {
            const char* special = world_section(settings.section);
            if (!special || !world_icon(r, special, x, top, size)) {
                ui_icon(r, settings_icon_for(sections[size_t(settings.section)].title), cx, cy, size, "accent");
            }
        } else if (home_selected == last_played_tile && summary_ready && summary.groups[0].last_game) {
            game_icon(r, *summary.groups[0].last_game, x, top, size);
        } else {
            category_icon(r, home_selected, x, top, size);
        }
        s.SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
        if (!pack.glass && !pack.breeze && pack.finish != F::Leather && pack.finish != F::Frost) {
            for (int scan = 0; scan < size; scan += 3) {
                blend_rect(r, x - 4, top + scan, size + 8, 1, theme.at("ink"), 32);
            }
            blend_rect(r, x - 5, top + int(world_pop() * size), size + 10, 3, {255, 255, 255}, int(190 * world_pop()));
        }
    }
    // A wake traces the focused bubble up from its actual touch target, across the hinge.
    if ((pack.tide || pack.finish == F::Terminal) && preferences.animations && settings.page == Page::Library &&
        home_bar_focus < 0 && selected_at) {
        const auto age = s.GetTicks() - selected_at;
        if (age < 350) {
            for (const auto& tile : home_column_tiles()) {
                if (tile.index != home_selected) {
                    continue;
                }
                const double origin = tile.box.x + tile.box.w / 2.0;
                for (int i = 0; i < 6; ++i) {
                    const double u = std::clamp((double(age) - i * 16) / 270., 0., 1.);
                    const double arc = std::sin(u * 3.14159);
                    if (arc < .02) {
                        continue;
                    }
                    const int x = int(origin + (pack.icon_x - origin) * u + (i % 2 ? -24 : 24) * arc);
                    const int start = 480 + tile.box.y + tile.box.h / 2;
                    const int cy = int(start + (pack.icon_y - start) * u) - (lower ? 480 : 48);
                    const int d = int(arc * (21 - 2 * i)) + 3;
                    if (cy < d / 2 || cy + d / 2 >= height) {
                        continue;
                    }
                    if (pack.finish == F::Neon || pack.finish == F::Terminal) {
                        const bool neon = pack.finish == F::Neon;
                        const int px = int(origin + (pack.icon_x - origin) * u);
                        const auto hue = neon && i % 2 ? Color{74, 247, 255} : theme.at("accent");
                        const int w = neon ? d : 7;
                        blend_rect(r, px - w / 2, y + cy - 3, w, 6, hue, int(230 * arc));
                        if (neon) {
                            blend_rect(r, px - w, y + cy - 1, 2 * w, 2, hue, int(145 * arc));
                        }
                        continue;
                    }
                    alpha_round(r, x - d / 2, y + cy - d / 2, d, d, d / 2, {204, 255, 255}, int(134 * arc));
                    alpha_round(r, x - d / 4, y + cy - d / 4, 4, 4, 2, {255, 255, 255}, int(235 * arc));
                }
            }
        }
    }
    // One coordinate space and clock across the hinge. Depth controls drift, rise and brightness.
    for (int i = 0; i < pack.particles; ++i) {
        const double depth = .65 + (i * 17 % 11) * .055;
        const double phase = t * depth + i * 2.4;
        const double path = std::fmod(i * .618034 + t * depth / pack.period, 1.0);
        const int row = int(912 * (pack.finish == F::Frost ? path : 1 - path)) - (lower ? 432 : 0);
        if (row < 7 || row >= height - 7) {
            continue;
        }
        const int x = 30 + i * 233 % 580 + int(19 * std::sin(phase));
        const int a = int(125 + 115 * std::sin(2 * phase));
        if (pack.finish == F::Frost) {
            const int wind = int(std::fmod(x + 640 - 280 * path, 640.));
            const int d = 2 + i % 3;
            blend_rect(r, wind, y + row, d, d, {220, 250, 255}, 121 + a / 2);
            blend_rect(r, wind + d, y + row - 2, d, 2, {203, 244, 255}, 76);
        } else if (pack.finish == F::Orchard) {
            const int wing = 2 + int(6 * std::abs(std::sin(phase * 7)));
            const Color petal = i % 2 ? Color{255, 222, 74} : Color{255, 117, 91};
            alpha_round(r, x - wing, y + row - 4, wing, 7, 2, petal, 212);
            alpha_round(r, x + 1, y + row - 4, wing, 7, 2, petal, 212);
            blend_rect(r, x, y + row - 2, 2, 6, {96, 48, 12}, 210);
        } else if (pack.sparkles && i % 3 == 0 && row > 16 && row < height - 16) {
            const int d = 8 + i % 11;
            alpha_round(r, x - d / 2, y + row - d / 2, d, d, d / 2, {217, 255, 255}, 40 + a / 4);
            alpha_round(r, x - d / 2 + 1, y + row - d / 2 + 1, d - 2, d - 2, d / 2 - 1, {0, 141, 231}, 88);
            alpha_round(r, x - d / 4, y + row - d / 4, 3, 2, 1, {255, 255, 255}, 128 + a / 2);
        } else if (pack.sparkles) {
            blend_rect(r, x - 3, y + row, 7, 1, {255, 255, 255}, a);
            blend_rect(r, x, y + row - 4, 1, 9, {255, 255, 255}, a);
            blend_rect(r, x - 1, y + row - 1, 3, 3, {255, 255, 255}, a / 2);
        } else {
            blend_rect(r, x - 2, y + row - 2, 6, 6, {255, 179, 59}, a / 4);
            blend_rect(r, x, y + row, 2, 2, {255, 248, 171}, a);
        }
    }
}

// Prefer the control's own artwork on both displays. Themes with smaller
// icon sets fall through to their page artwork or the built-in symbol.
const char* App::world_control_icon(int row) const {
    const char* key = nullptr;
    switch (settings.page) {
    case Page::Controls:
        if (row >= 0 && row < list_count()) {
            switch (controls_row_at(row)) {
            case 0:
                key = "profile";
                break;
            case 1:
                key = "grid";
                break;
            case 2:
                key = "key";
                break;
            case 3:
                key = "play";
                break;
            case 16:
                key = "update";
                break;
            case 17:
            case 18:
                key = "motion";
                break;
            default:
                key = "controls";
                break;
            }
        }
        break;
    case Page::Sound:
        key = row == 2 ? "microphone" : row == 4 ? "vibrate" : row >= 3 ? "music" : "sound";
        break;
    case Page::Haptics:
        key = "vibrate";
        break;
    case Page::MenuSounds:
        key = row == 4 ? "play" : row >= 2 ? "music" : "sound";
        break;
    case Page::DisplayOptions:
        key = row == 0 ? "sun" : "touch";
        break;
    case Page::Motion:
        key = row == 3 ? "clock" : row == 2 ? "grid" : "motion";
        break;
    case Page::Power:
        if (row >= 0 && row < int(power_rows.size())) {
            switch (power_rows[size_t(row)]) {
            case 1:
            case 8:
                key = "clock";
                break;
            case 2:
            case 4:
                key = "sleep";
                break;
            case 3:
            case 9:
                key = "battery";
                break;
            case 5:
                key = "shutdown";
                break;
            case 6:
                key = "restart";
                break;
            case 7:
                key = "sun";
                break;
            }
        }
        break;
    default:
        break;
    }
    return key && world().icons.count(key) ? key : nullptr;
}

// Four compositions for single-subject panels. Text stays stationary as the subject reacts to focus.
void App::world_summary(SDL_Renderer* r, int y, SettingsIcon symbol, const std::string& heading,
                        const std::string& message) {
    const auto& screen = world_screen();
    const bool detail = !message.empty();
    const auto* control = world_control_icon(settings.focus);
    const char* artwork = control ? control : screen.icon.c_str();
    const int lift = int(6 * world_pop());
    auto badge = [&](int cx, int cy, int size) {
        const int d = size * 3 / 4;
        if (world().glass) {
            world_orb(r, cx - size / 2, cy - size / 2, size, true);
        } else {
            world_case(r, {cx - size / 2, cy - size / 2, size, size}, true, true);
        }
        if (!world_icon(r, artwork, cx - d / 2, cy - d / 2, d)) {
            ui_icon(r, symbol, cx, cy, size / 2, "accent");
        }
    };
    auto title = [&](int x, int cy, int width) {
        raw_label(r, heading, x, centred_label_y(heading, 26, cy), 26, "ink", width);
    };
    // Compact settings use the material's own caption rather than a full
    // notebook or ticket with an empty description. Preserve long help text below.
    if (!detail) {
        using F = World::Finish;
        const auto& pack = world();
        const bool pocket = pack.finish == F::Standard && !pack.glass;
        const int cx = pocket ? 94 : pack.icon_x;
        const int cy = y + (pocket ? 258 : pack.icon_y) - (pocket ? 0 : lift);
        const int size = pocket ? 48 : pack.icon_size;
        if (!world_icon(r, artwork, cx - size / 2, cy - size / 2, size)) {
            badge(cx, cy, size);
        }
        if (pocket) {
            const int w = std::min(500, label_width(heading, 24, false));
            world_case(r, {28, y + 348, w + 58, 70}, false, false);
            raw_label(r, heading, 56, centred_label_y(heading, 24, y + 383), 24, "ink", w);
        } else {
            world_caption(r, y, heading);
        }
        return;
    }
    if (world().breeze) {
        const int size = 132;
        const int cy = y + 157 - lift;
        if (!world_icon(r, artwork, 320 - size / 2, cy - size / 2, size)) {
            badge(320, cy, size);
        }
        world_case(r, {24, y + 257, 592, 195}, false, false);
        centered_wrapped(r, heading, y + 277, 26, 540, 1, "ink");
        centered_wrapped(r, locale.text(message), y + 324, 20, 536, 4, "ink");
        return;
    }
    switch (screen.layout) {
    case ScreenLayout::Cove: {
        // Leave a window on the reef above a floating information tray.
        const int top = y + 284;
        detail_surface(r, {24, top, 592, 170}, false, world().detail_view());
        badge(104, top + 26 - lift, 114);
        title(178, top + 38, 414);
        // Beside the badge, under the title: the badge reaches top + 83 and would cut a centred first line.
        wrapped(r, message, 178, top + 70, 19, 414, 4);
        break;
    }
    case ScreenLayout::Island:
        badge(320, y + 179 - lift, 148);
        detail_surface(r, {32, y + 282, 576, 172}, false, world().detail_view());
        centered_wrapped(r, heading, y + 302, 26, 530, 1, "ink");
        centered_wrapped(r, locale.text(message), y + 350, 20, 524, 3, "ink");
        break;
    case ScreenLayout::Ledger: {
        // A clipped notebook with the page subject on the left and a ruled description on the right.
        const int top = y + 256;
        detail_surface(r, {28, top, 584, 194}, false, world().detail_view());
        if (world().finish == World::Finish::Leather || (world().finish == World::Finish::Standard && !world().glass)) {
            for (int i = 0; i < 14; ++i) {
                round_rect(r, 48 + i * 41, top - 6, 8, 17, 4, "muted");
            }
        }
        badge(102, top + 98 - lift, 98);
        title(174, top + 46, 414);
        rect(r, 174, top + 71, 410, 2, "line");
        wrapped(r, message, 174, top + 84, 18, 408, 4);
        break;
    }
    case ScreenLayout::Ticket: {
        const int top = y + 248;
        detail_surface(r, {22, top, 596, 208}, false, world().detail_view());
        for (int i = 0; i < 8; ++i) {
            rect(r, 508, top + 12 + i * 10, 2, 6, "line");
        }
        badge(562, top + 52 - lift, 72);
        title(50, top + 51, 436);
        rect(r, 46, top + 100, 548, 2, "line");
        wrapped(r, message, 50, top + 116, 19, 540, 3);
        break;
    }
    case ScreenLayout::Native:
        break;
    }
}

void App::world_caption(SDL_Renderer* r, int y, const std::string& title) {
    if (world().breeze) {
        const bool night = world().night;
        const int size = 28;
        const int width = std::min(544, label_width(title, size, false));
        const int half = std::max(206, width / 2 + 21);
        // A soft contact shadow stays put as the icon moves above it.
        const int span = 72 - int(8 * world_pop());
        auto shadow = world().icons.find("hover");
        if (shadow != world().icons.end()) {
            media.draw(r, shadow->second,
                       {world().icon_x - span, y + world().icon_y + world().icon_size / 2, 2 * span, 30}, false,
                       night ? 185 : 79, true);
        }
        alpha_round(r, 320 - half, y + 289, half * 2, 88, 16, theme.at("line"), night ? 104 : 90);
        alpha_round(r, 321 - half, y + 290, half * 2 - 2, 86, 15, theme.at("panel"), night ? 219 : 191);
        alpha_round(r, 336 - half, y + 290, half * 2 - 32, 2, 1, {255, 255, 255}, night ? 26 : 140);
        raw_label(r, title, 320 - width / 2, centred_label_y(title, size, y + 333), size, "ink", width);
        return;
    }
    if (world().finish != World::Finish::Standard) {
        const bool terminal = world().finish == World::Finish::Terminal;
        const auto text = terminal ? "> " + title + " _" : title;
        const int width = std::min(520, label_width(text, 26, false));
        const int x = terminal                                 ? 42
                      : world().finish == World::Finish::Frost ? std::min(610 - width, world().icon_x - width / 2)
                                                               : 320 - width / 2;
        world_case(r, {x - 20, y + 316, width + 40, 58}, true, false);
        raw_label(r, text, x, centred_label_y(text, 26, y + 345), 26, "ink", width);
        return;
    }
    if (world().glass) {
        const int w = std::clamp(label_width(title, 28, false) + 78, 178, 580);
        world_gel(r, {320 - w / 2, y + 332, w, 58}, true);
        const int width = std::min(w - 54, label_width(title, 28, false));
        raw_label_colour(r, title, 320 - width / 2, centred_label_y(title, 28, y + 361), 28, world_gel_ink(true),
                         width);
        return;
    }
    const int width = std::clamp(label_width(title, 22, false) + 48, 120, 560);
    const int x = world().centered ? (640 - width) / 2 : 22;
    const int radius = world().radius;
    alpha_round(r, x, y + 394, width, 60, radius, shadow_colour(), 76);
    alpha_round(r, x, y + 390, width, 60, radius, theme.at("panel"), 246);
    raw_label(r, title, x + 24, centred_label_y(title, 22, y + 420), 22, "ink", width - 48);
}

// All rows are emitted in visual order. Touch, D-pad focus and painting share these bounds.
std::vector<App::HomeTile> App::world_tiles(Uint32 frame) const {
    std::vector<HomeTile> tiles;
    const auto& pack = world();
    auto row = [&](const std::vector<size_t>& ids, int y, int height, int inset, int max_width) {
        if (ids.empty()) {
            return;
        }
        int count = int(ids.size());
        int width = std::min(max_width, (640 - 2 * inset - (count - 1) * pack.gap) / count);
        int x = (640 - width * count - (count - 1) * pack.gap) / 2;
        for (auto id : ids) {
            tiles.push_back({{x, y, width, height}, id});
            x += width + pack.gap;
        }
    };
    const auto items = home_page();
    if (pack.home_view != World::HomeView::Rows) {
        return arranged_tiles(items);
    }
    if (pack.finish == World::Finish::LCD) {
        const auto at = std::find(items.begin(), items.end(), home_selected);
        const int active = at == items.end() ? 0 : int(at - items.begin());
        if (pack.breeze) {
            const int slide = preferences.animations ? breeze_motion.offset(frame ? frame : s.GetTicks()) : 0;
            const int count = int(items.size()), first = breeze_motion.window(active, count);
            constexpr int size = BreezeMotion::tile;
            for (int i = 0; i < count; ++i) {
                const int x = BreezeMotion::center(i - first, count) + slide;
                tiles.push_back({{x - size / 2, BreezeMotion::row - size / 2, size, size}, items[size_t(i)]});
            }
            return tiles;
        }
        const double u = preferences.animations && pearl_at ? std::min(1., (s.GetTicks() - pearl_at) / 170.) : 1.;
        const int slide = int(std::lround(pearl_shift * (1 - u) * (1 - u) * (1 - .4 * u)));
        // Preserve logical order for the page dots and D-pad, wrapping only the visual distance.
        const int count = int(items.size());
        for (int i = 0; i < count; ++i) {
            const int offset = (i - active + count + count / 2) % count - count / 2;
            tiles.push_back({{260 + offset * 136 + slide, 134, 120, 120}, items[size_t(i)]});
        }
        return tiles;
    }
    // The rows are filled in reading order; the apps row holds four, or as many as the standard tiles have for it.
    size_t next = 0;
    auto fill = [&](size_t places, int y, int height, int max_width) {
        const size_t end = std::min(items.size(), next + places);
        row({items.begin() + long(next), items.begin() + long(end)}, y, height, pack.margin, max_width);
        next = end;
    };
    const size_t apps = preferences.home_tiles.empty() ? home_apps().size() : 4;
    if (!pack.rows.empty()) {
        for (const auto& spec : pack.rows) {
            const bool dock = std::find(spec.slots.begin(), spec.slots.end(), -2) != spec.slots.end();
            fill(dock ? apps : spec.slots.size(), spec.y, spec.height, spec.width);
        }
    } else if (pack.orbit) {
        fill(3, 8, 126, 150);
        fill(2, 140, 124, 150);
        fill(apps, 270, 126, 150);
    } else {
        fill(1, 18, 74, 600);
        fill(4, 126, 134, 150);
        fill(apps, 296, 90, 152);
    }
    return tiles;
}

double App::world_pop() const {
    if (!preferences.animations) {
        return 0;
    }
    const double t = std::min(1.0, (s.GetTicks() - selected_at) / 380.0);
    if (view_motion.running) {
        return 0;
    }
    return t < .3 ? ViewMotion::ease(t / .3) : 1 - ViewMotion::ease((t - .3) / .7);
}

void App::world_orb(SDL_Renderer* r, int x, int y, int size, bool selected) {
    if (world().finish != World::Finish::Standard) {
        world_case(r, {x, y, size, size}, selected, false);
        return;
    }
    const int radius = size / 2;
    if (selected) {
        alpha_round(r, x - 7, y - 7, size + 14, size + 14, radius + 7, theme.at("accent"), 120);
        alpha_round(r, x - 3, y - 3, size + 6, size + 6, radius + 3, {255, 255, 255}, 246);
    }
    alpha_round(r, x, y + 4, size, size, radius, shadow_colour(), 84);
    alpha_round(r, x, y, size, size, radius, theme.at(selected ? "accent" : "line"), 240);
    alpha_round(r, x + 3, y + 3, size - 6, size - 6, radius - 3, theme.at(selected ? "focus" : "panel"), 231);
    alpha_round(r, x + size / 4, y + 6, size / 2, size / 5, radius / 3, {255, 255, 255}, 94);
    alpha_round(r, x + size / 5, y + size * 3 / 4, size * 3 / 5, size / 7, radius / 4, {66, 225, 255}, 59);
    alpha_round(r, x + size / 6, y + size / 5, 7, 7, 3, {255, 255, 255}, 215);
}

// Shared by menu cards, keyboard keys, sliders, quick controls and modal sheets.
// Keep the caller's colour for semantic states such as disabled or destructive actions.
void App::breeze_surface(SDL_Renderer* r, SDL_Rect b, Color face, bool selected, bool pressed) {
    const auto [x, y, w, h] = b;
    const int radius = std::min({world().radius, h / 3, w / 3});
    const bool night = world().night;
    if (w < 10 || h < 10) {
        fill_round(r, x, y, w, h, radius, face);
        return;
    }
    if (!pressed && h >= 32) {
        alpha_round(r, x, y + 3, w, h, radius, shadow_colour(), night ? 95 : 26);
    }
    round_rect(r, x, y, w, h, radius, selected || pressed ? "accent" : "line");
    fill_round(r, x + 2, y + 2, w - 4, h - 4, radius - 2, face);
    alpha_round(r, x + 3, y + 2, w - 6, std::min(h / 2, 38), std::min(radius - 3, h / 4), {255, 255, 255},
                pressed ? 6
                : night ? 16
                        : 80);
    if (selected && w >= 100 && h > 40) {
        const int grow = preferences.animations ? int(std::lround(std::cos(breeze_frame * .0062831853))) : 0;
        const auto cyan = world().night ? Color{50, 239, 232} : Color{0, 186, 239};
        for (int i : {0, 1}) {
            for (int j : {0, 1}) {
                const int cx = i ? x + w - 4 + grow : x - grow;
                const int cy = j ? y + h - 4 + grow : y - grow;
                fill_round(r, cx + (i ? -16 : 0), cy, 20, 5, 2, cyan);
                fill_round(r, cx, cy + (j ? -14 : 0), 5, 19, 2, cyan);
            }
        }
    }
}

void App::world_case(SDL_Renderer* r, SDL_Rect b, bool selected, bool cartridge) {
    const auto [x, y, w, h] = b;
    const int radius = std::min({world().radius, h / 2, w / 2});
    const auto edge = selected ? "accent" : "line";
    const auto face = selected ? "focus" : "panel";
    using F = World::Finish;
    if (world().finish == F::Orchard) {
        const int rad = std::min(22, radius);
        alpha_round(r, x, y + 3, w, h, rad, blend(theme.at("line"), {0, 0, 0}, 55), 155);
        round_rect(r, x, y, w, h, rad, edge);
        round_rect(r, x + 2, y + 2, w - 4, h - 4, rad - 2, face);
        blend_rect(r, x + rad, y + 3, w - 2 * rad, 3, {255, 255, 212}, 161);
        return;
    }
    if (world().finish == F::Frost) {
        alpha_round(r, x, y + 3, w, h, 5, blend(theme.at("background"), {0, 0, 0}, 50), 185);
        round_rect(r, x, y, w, h, 5, edge);
        round_rect(r, x + 1, y + 1, w - 2, h - 2, 4, face);
        blend_rect(r, x + 4, y + 1, w - 8, 3, theme.at("ink"), selected ? 190 : 80);
        if (selected) {
            rect(r, x + 3, y + 6, 4, h - 12, "accent");
        }
        return;
    }
    if (world().breeze) {
        return breeze_surface(r, b, theme.at(face), selected, false);
    }
    if (world().dark_lcd()) {
        round_rect(r, x, y, w, h, radius, edge);
        round_rect(r, x + 2, y + 2, w - 4, h - 4, radius - 2, face);
        return;
    }
    if (world().finish == F::LCD) {
        round_rect(r, x, y + 2, w, h, radius, "line");
        round_rect(r, x, y, w, h, radius, edge);
        round_rect(r, x + 2, y + 2, w - 4, h - 4, radius - 2, face);
        blend_rect(r, x + radius, y + 3, w - 2 * radius, 2, {255, 255, 255}, 136);
        if (selected && w >= 36 && h >= 36) {
            for (int dx : {0, 1}) {
                for (int dy : {0, 1}) {
                    rect(r, x + dx * (w - 15), y + dy * (h - 4), 15, 4, "accent");
                    rect(r, x + dx * (w - 4), y + dy * (h - 15), 4, 15, "accent");
                }
            }
        }
        return;
    }
    if (world().finish == F::Terminal) {
        round_rect(r, x, y, w, h, 2, edge);
        round_rect(r, x + 1, y + 1, w - 2, h - 2, 1, face);
        if (selected) {
            for (int cx : {x, x + w - 12}) {
                for (int cy : {y, y + h - 3}) {
                    rect(r, cx, cy, 12, 3, "accent");
                }
            }
            rect(r, x + 1, y + 1, 3, h - 2, "accent");
        }
        return;
    }
    if (world().finish == F::Neon) {
        alpha_round(r, x, y + 3, w, h, radius, {9, 0, 28}, 210);
        if (selected) {
            alpha_round(r, x - 3, y - 3, w + 6, h + 6, radius + 3, {255, 30, 171}, 132);
        }
        round_rect(r, x, y, w, h, radius, edge);
        alpha_round(r, x + 2, y + 2, w - 4, h - 4, radius - 2, theme.at(face), 249);
        blend_rect(r, x + radius, y, w - 2 * radius, 2, {92, 249, 255}, selected ? 254 : 130);
        return;
    }
    if (world().finish == F::Leather) {
        alpha_round(r, x, y + 3, w, h, radius, {25, 10, 3}, 178);
        alpha_round(r, x, y, w, h, radius, selected ? Color{255, 201, 105} : Color{130, 85, 46}, 255);
        round_rect(r, x + 2, y + 2, w - 4, h - 4, radius - 2, face);
        if (w > 104 && h >= 40 && !world().paper.empty() && !preferences.dark) {
            media.draw(r, world().paper, {x + 5, y + 5, w - 10, h - 10}, false, selected ? 65 : 214, true);
        }
        alpha_round(r, x + 3, y + 2, w - 6, h / 2, radius - 3, {255, 246, 215}, preferences.dark ? 21 : 52);
        blend_rect(r, x + radius, y + 3, w - 2 * radius, 2, {255, 255, 241}, 160);
        blend_rect(r, x + radius, y + h - 5, w - 2 * radius, 3, {122, 62, 24}, 58);
        return;
    }
    if (world().glass) {
        alpha_round(r, x, y + 3, w, h, radius, shadow_colour(), 52);
        alpha_round(r, x, y, w, h, radius, theme.at(edge), 232);
        alpha_round(r, x + 2, y + 2, w - 4, h - 4, radius - 2, theme.at(face), 234);
        alpha_round(r, x + 5, y + 3, w - 10, std::min(h / 2, 32), std::min(h / 4, 16), {255, 255, 255},
                    preferences.dark ? 18 : 85);
        alpha_round(r, x + radius, y + 3, w - 2 * radius, 3, 1, {255, 255, 255}, 162);
        alpha_round(r, x + radius, y + h - 6, w - 2 * radius, 3, 1, {56, 214, 255}, 125);
        return;
    }
    // Stepped bevel, ink outline, inset label and injection-moulded grip.
    const auto ink = preferences.dark ? "background" : "ink";
    round_rect(r, x, y + 4, w, h, radius, ink);
    round_rect(r, x, y, w, h, radius, selected ? "accent" : ink);
    round_rect(r, x + 3, y + 3, w - 6, h - 6, radius - 3, cartridge ? "slot" : face);
    rect(r, x + radius, y + 4, w - 2 * radius, 2, "panel");
    if (cartridge) {
        round_rect(r, x + 10, y + 15, w - 20, h - 40, 4, face);
        for (int i = 0; i < 3; i++) {
            rect(r, x + w / 2 - 20, y + h - 20 + 4 * i, 40, 2, edge);
        }
    } else if (selected) {
        rect(r, x + 5, y + 10, 4, h - 20, "accent");
    }
}

void App::world_tile(SDL_Renderer* r, int y, const HomeTile& tile) {
    auto b = tile.box;
    const auto id = tile.index;
    const bool selected = home_selected == id && home_bar_focus < 0;
    const bool pressed = pointer_down && point_in(b, contact_x, contact_y) && point_in(b, down_x, down_y);
    const bool resume = id == last_played_tile;
    const bool recent = resume && summary_ready && summary.groups[0].last_game;
    auto title = locale.text(category_title(id));
    const double pop = selected ? world_pop() : 0;
    b.y += y;
    move_element(uint32_t(id), b.x, b.y, b.w, b.h, selected);
    const auto response = world_response(&tile, true);
    response.move(b);
    const int cx = b.x + b.w / 2;
    auto icon = [&](int x, int top, int size) {
        x -= response.grow / 2;
        top -= response.grow / 2;
        size = std::max(12, size + response.grow);
        if (recent) {
            game_icon(r, *summary.groups[0].last_game, x, top, size);
        } else {
            category_icon(r, id, x, top, size);
        }
    };
    using F = World::Finish;
    const auto finish = world().finish;
    if (finish == F::LCD) {
        if (b.x > 650 || b.x + b.w < -10) {
            return;
        }
        if (world().breeze) {
            const int cy = b.y + b.h / 2;
            // The transparent shadow margin extends beyond the touch target.
            const int frame = pressed ? 158 : 162;
            if (!world_icon(r, world().night ? "tile-night" : "tile-day", cx - frame / 2, cy - frame / 2, frame)) {
                world_case(r, b, selected, false);
            }
            if (world().night) {
                const int half = pressed ? 67 : 69;
                alpha_round(r, cx - half, cy - half, half * 2, half * 2, 21, {101, 101, 102}, 176);
                alpha_round(r, cx - half + 2, cy - half + 2, half * 2 - 4, half - 3, 19, {255, 255, 255}, 16);
            }
            const int size = pressed ? 96 : 102;
            icon(cx - size / 2, cy - size / 2, size);
            return;
        }
        if (selected) {
            const int pad = 6 + int(3 * pop);
            if (world().dark_lcd()) {
                const Color pink = theme.at("accent");
                for (int i = 9; i > 0; i -= 3) {
                    const int d = pad + i;
                    alpha_round(r, b.x - d, b.y - d, b.w + 2 * d, b.h + 2 * d, 14 + i, pink, 49 - i * 4);
                }
                round_rect(r, b.x - pad, b.y - pad, b.w + 2 * pad, b.h + 2 * pad, 14, "accent");
                alpha_round(r, b.x - pad + 1, b.y - pad + 1, b.w + 2 * pad - 2, b.h + 2 * pad - 2, 13, {255, 181, 220},
                            65);
            } else {
                alpha_round(r, b.x - pad, b.y - pad, 120 + 2 * pad, 120 + 2 * pad, 16, {22, 203, 233}, 255);
            }
        }
        world_case(r, b, false, false);
        const int size = selected ? 94 : 80;
        icon(cx - size / 2, b.y + 60 - size / 2, size);
        return;
    }
    if (finish == F::Frost || finish == F::Orchard) {
        const bool ice = finish == F::Frost;
        const int lift = selected && !pressed ? int(7 * pop) : 0;
        if (ice) {
            b.x += lift;
            world_case(r, b, selected, false);
            if (b.w < 200) {
                const int size = std::min(78, b.h - 36);
                icon(cx - size / 2 + lift, b.y + (b.h - size - 22) / 2, size);
                const int width = std::min(b.w - 20, label_width(title, 17, false));
                raw_label(r, title, cx - width / 2 + lift, centred_label_y(title, 17, b.y + b.h - 19), 17,
                          selected ? "accent" : "ink", width);
                return;
            }
            const int size = std::min(70, b.h - 12);
            const int cy = b.y + b.h / 2;
            icon(b.x + 10, cy - size / 2, size);
            const int font = 21;
            raw_label(r, title, b.x + size + 16, centred_label_y(title, font, cy), font, selected ? "accent" : "ink",
                      b.w - size - 24);
        } else {
            const int size = selected ? 94 : 82;
            const int top = std::max(y + 3, b.y + 48 - size / 2 - lift);
            if (selected) {
                alpha_round(r, cx - 50, top - 3, 100, 100, 50, theme.at("focus"), 218);
            }
            icon(cx - size / 2, top, size);
            const int width = std::min(b.w - 24, label_width(title, 16, false));
            world_case(r, {cx - width / 2 - 10, b.y + 92, width + 20, 31}, selected, false);
            raw_label(r, title, cx - width / 2, centred_label_y(title, 16, b.y + 107), 16, "ink", width);
        }
        return;
    }
    if (finish != F::Standard) {
        const int lift = int(pop * 7);
        const int cy = b.y + b.h / 2;
        if (finish == F::Terminal) {
            world_case(r, b, selected, false);
            const int size = std::min(58, b.h - 38);
            if (b.w >= 210) {
                icon(b.x + 21, cy - size / 2, size);
                raw_label(r, selected ? "> " + title : title, b.x + 96 + lift, centred_label_y(title, 21, cy), 21,
                          "ink", b.w - 118);
            } else {
                icon(cx - size / 2, cy - size / 2 - 12, size);
                const int w = std::min(b.w - 14, label_width(title, 16, false));
                raw_label(r, title, cx - w / 2, b.y + b.h - 30, 16, "ink", w);
            }
            if (selected) {
                rect(r, b.x + 9, b.y + 8, 14 + lift * 3, 3, "accent");
            }
        } else {
            const bool neon = finish == F::Neon;
            const int size = std::min(b.w - 22, b.h - 43) + lift;
            const int top =
                cy - size / 2 - 15 + (neon && preferences.animations ? int(3 * std::sin(world_frame * .002 + id)) : 0);
            if (neon || selected || !preferences.rich_icons) {
                world_case(r, {cx - size / 2 - 5, top - 5, size + 10, size + 10}, selected, false);
            }
            icon(cx - size / 2, top, size);
            const int font = label_width(title, 17, false) > b.w - 14 ? 14 : 17;
            const int width = std::min(b.w - 14, label_width(title, font, false));
            const int baseline = b.y + b.h - 15;
            alpha_round(r, cx - width / 2 - 6, baseline - 13, width + 12, 27, 9,
                        selected ? theme.at("accent") : Color{17, 8, 25}, selected ? 255 : 180);
            raw_label_colour(r, title, cx - width / 2, centred_label_y(title, font, baseline), font,
                             selected ? theme.at("on_accent") : Color{255, 255, 255}, width);
        }
        return;
    }
    if (world().orbit) {
        const int bob = selected ? -int(pop * 4) : 0;
        const int size = std::min(b.w - 8, (selected ? 94 : 78) + int(8 * pop));
        const int cy = b.y + 51 + bob;
        if (preferences.rich_icons && !world().icons.empty() && !recent && !home_game(id)) {
            if (selected) {
                const int halo = size + 8 + int(6 * pop);
                alpha_round(r, cx - halo / 2, cy - halo / 2, halo, halo, halo / 2, {194, 255, 73}, 233);
                alpha_round(r, cx - size / 2 - 1, cy - size / 2 - 1, size + 2, size + 2, size / 2 + 1, {255, 255, 255},
                            255);
            }
            icon(cx - size / 2, cy - size / 2, size);
        } else {
            world_orb(r, cx - size / 2, cy - size / 2, size, selected);
            const int glyph = size * 3 / 5;
            icon(cx - glyph / 2, cy - glyph / 2, glyph);
        }
        const int width = std::min(b.w + 4, label_width(title, 16, false) + 30);
        world_gel(r, {cx - width / 2, b.y + 94, width, 30}, selected);
        raw_label_colour(r, title, cx - (width - 30) / 2, centred_label_y(title, 16, b.y + 109), 16,
                         world_gel_ink(selected), width - 24);
        return;
    }
    // The standard tiles have their own shapes; the player's take the shape of the place they are in.
    const bool own = !preferences.home_tiles.empty();
    const bool wide = own ? b.w >= 220 : resume;
    const bool cart = own ? !wide && b.h >= 120 : !resume && id <= 3;
    b.y -= selected && !pressed ? (cart ? 10 : 4) + int(14 * pop) : 0;
    world_case(r, b, selected, cart);
    if (wide && !resume) {
        icon(b.x + 15, b.y + 13, 48);
        const auto note = home_note(id);
        raw_label(r, title, b.x + 80, note.empty() ? centred_label_y(title, 20, b.y + 37) : b.y + 10, 20, "ink",
                  b.w - 102);
        raw_label(r, note, b.x + 80, b.y + 41, 15, "accent", b.w - 102);
        return;
    }
    if (wide) {
        icon(b.x + 15, b.y + 13, 48);
        raw_label(r, title, b.x + 80, b.y + 10, 15, "accent", b.w - 102);
        raw_label(r, recent ? summary.groups[0].last_title : locale.text("Nothing played yet"), b.x + 80, b.y + 33, 20,
                  "ink", b.w - 102);
        return;
    }
    if (cart) {
        constexpr Color labels[] = {{102, 167, 158}, {85, 155, 177}, {222, 112, 109}, {230, 162, 64}};
        const Color color = labels[id % std::size(labels)];
        for (int i = 0; i < 3; ++i) {
            tint_rect(r, b.x + 13, b.y + 19 + i * 6, b.w - 26, 5,
                      blend(theme.at(selected ? "focus" : "panel"), color, 65 - i * 18));
        }
    }
    const int size = cart ? 46 : 36;
    icon(cx - size / 2, b.y + (cart ? 29 : 10), size);
    const int width = std::min(b.w - 22, label_width(title, 16, false));
    raw_label(r, title, cx - width / 2, centred_label_y(title, 16, b.y + (cart ? 89 : 64)), 16, "ink", b.w - 20);
    if (selected && !resume) {
        triangle(r, cx, b.y - 12, 8, 9, "panel");
    }
}

void App::world_layers(SDL_Renderer* r, int y, bool lower, bool launch, double opacity, bool unlock) {
    if (!preferences.animations) {
        return;
    }
    const Uint32 now = s.GetTicks();
    for (const auto& l : world().layers) {
        using Event = WorldLayer::Event;
        if (unlock != (l.event == Event::Unlock) || launch != (l.event == Event::Launch)) {
            continue;
        }
        double phase;
        if (l.event == Event::Idle) {
            phase = std::fmod(double(world_frame) + l.delay, double(l.duration)) / l.duration;
        } else {
            const auto age = unlock ? reveal_age : now - (launch ? launch_at : selected_at);
            if (age < Uint32(l.delay) || age >= Uint32(l.delay + l.duration)) {
                continue;
            }
            phase = double(age - l.delay) / l.duration;
        }
        const double t =
            l.event == Event::Idle ? (1 - std::cos(6.283185 * phase)) * .5 : phase * phase * (3 - 2 * phase);
        auto mix = [t](int a, int b) {
            return int(std::round(a + t * (b - a)));
        };
        const int x = mix(l.x, l.to_x), row = mix(l.y, l.to_y) - (lower ? 480 : 0);
        const int size = mix(l.size, l.end_size), a = int(opacity * mix(l.alpha, l.end_alpha));
        if (a < 1 || row < (lower || launch || unlock ? 0 : 48) + size / 2 || row + size / 2 >= 480) {
            continue;
        }
        const int cy = row + y, left = x - size / 2, top = cy - size / 2;
        switch (l.shape) {
        case WorldLayer::Shape::Glow:
            for (int d = size; d > 1; d -= std::max(1, size / 4)) {
                alpha_round(r, x - d / 2, cy - d / 2, d, d, d / 2, l.colour, a / 4);
            }
            break;
        case WorldLayer::Shape::Spark:
            blend_rect(r, x, top, 1, size, l.colour, a);
            blend_rect(r, left, cy, size, 1, l.colour, a);
            blend_rect(r, x - 1, cy - 1, 3, 3, l.colour, a / 2);
            break;
        case WorldLayer::Shape::Block:
            blend_rect(r, left, top, size, size, l.colour, a);
            break;
        case WorldLayer::Shape::Bubble:
            alpha_round(r, left, top, size, size, size / 2, l.colour, a / 3);
            alpha_round(r, x - size / 4, cy - size / 4, size / 4 + 1, size / 4 + 1, size / 8, l.colour, a);
            break;
        }
    }
}

const char* App::world_section(int section) const {
    if (section == 5 && world().icons.count("system")) {
        return "system";
    }
    if (section == 6 && world().icons.count("controls")) {
        return "controls";
    }
    static constexpr std::array<const char*, 13> names = {"globe",    "power",   "library", "sound",    "wifi",
                                                          "settings", "games",   "clock",   "shutdown", "update",
                                                          "display",  "profile", "files"};
    return names.at(size_t(section));
}

// The pack's art for a built-in symbol: its own file first, then shared art that still reads correctly.
// nullptr leaves the symbol to the material's glyphs.
const char* App::world_symbol(SettingsIcon symbol) const {
    using I = SettingsIcon;
    auto pick = [&](std::initializer_list<const char*> names) -> const char* {
        for (const char* name : names) {
            if (world().icons.count(name)) {
                return name;
            }
        }
        return nullptr;
    };
    switch (symbol) {
    case I::Key:
        return pick({"key"});
    case I::Spark:
        return pick({"motion"});
    case I::Moon:
        return pick({"daylight"});
    case I::Camera:
        return pick({"camera"});
    case I::Contrast:
        return pick({"contrast"});
    case I::Palette:
        return pick({"palette"});
    case I::Type:
        return pick({"type"});
    case I::Refresh:
        return pick({"update"});
    case I::Book:
        return pick({"book", "library"});
    case I::Library:
        return pick({"library", "games"});
    case I::Controller:
        return pick({"controls", "games"});
    case I::Shutdown:
        return pick({"shutdown", "power"});
    case I::Clock:
        return pick({"clock"});
    case I::Heart:
        return pick({"heart"});
    case I::Music:
        return pick({"music"});
    case I::Volume:
        return pick({"sound"});
    case I::Power:
        return pick({"power"});
    case I::Wifi:
        return pick({"wifi"});
    case I::Sun:
        return pick({"sun"});
    case I::Folder:
        return pick({"files"});
    case I::Chat:
        return pick({"chat"});
    case I::People:
        return pick({"profile"});
    case I::Art:
        return pick({"album"});
    case I::Play:
        return pick({"play"});
    case I::Display:
        return pick({"display"});
    case I::Cartridge:
        return pick({"game", "games"});
    case I::Sliders:
        return pick({"sliders", "settings"});
    case I::System:
        return pick({"system", "settings"});
    case I::Shader:
        return pick({"shader", "palette"});
    case I::Save:
        return pick({"save"});
    case I::Load:
        return pick({"load"});
    case I::Restart:
        return pick({"restart"});
    case I::Home:
        return pick({"home"});
    case I::Battery:
        return pick({"battery", "power"});
    case I::Sleep:
        return pick({"sleep", "daylight"});
    case I::Vibrate:
        return pick({"vibrate"});
    case I::Touch:
        return pick({"touch"});
    case I::Info:
        return pick({"info"});
    case I::Trash:
        return pick({"trash"});
    case I::Fast:
        return pick({"fast"});
    case I::Logout:
        return pick({"logout"});
    case I::Back:
    case I::Check:
    case I::Chevron:
        return nullptr; // Tint navigation marks to match the button state.
    }
    return nullptr;
}

bool App::world_icon(SDL_Renderer* r, const std::string& name, int x, int y, int size, Uint8 opacity) {
    const auto& icons = world().icons;
    auto it = icons.find(name);
    // Animated sizes must not allocate a new CPU-filtered texture for every intermediate pixel.
    return preferences.rich_icons && it != icons.end() &&
           media.draw(r, it->second, {x, y, size, size}, false, opacity, true);
}

// Text on a world_gel capsule.
Color App::world_gel_ink(bool active) const {
    if (world().dark_lcd()) {
        return theme.at(active ? "on_accent" : "ink");
    }
    if (world().finish == World::Finish::Orchard || world().finish == World::Finish::Frost) {
        return theme.at(active ? "on_accent" : "ink");
    }
    return active ? Color{255, 255, 255} : Color{9, 51, 100};
}

// The highlight and the darker equator share the silhouette of the capsule.
void App::world_gel(SDL_Renderer* r, SDL_Rect b, bool active) {
    const auto [x, y, w, h] = b;
    if (world().finish == World::Finish::Orchard || world().finish == World::Finish::Frost) {
        // Palette driven, like the footer's primary button: active is accent, resting is panel.
        const int rad = std::min(world().radius, h / 2);
        alpha_round(r, x, y, w, h, rad, theme.at(active ? "panel" : "accent"), 255);
        alpha_round(r, x + 2, y + 2, w - 4, h - 4, rad - 2, theme.at(active ? "accent" : "panel"), 255);
        return;
    }
    if (world().dark_lcd()) {
        round_rect(r, x, y, w, h, world().radius, active ? "accent" : "line");
        round_rect(r, x + 2, y + 2, w - 4, h - 4, world().radius - 2, active ? "accent" : "panel");
        return;
    }
    if (world().finish == World::Finish::LCD) {
        round_rect(r, x, y, w, h, world().radius, "line");
        alpha_round(r, x + 2, y + 2, w - 4, h - 4, world().radius - 2,
                    active ? Color{0, 95, 120} : Color{231, 246, 252}, 255);
        blend_rect(r, x + 9, y + 3, w - 18, 2, {255, 255, 255}, 104);
        return;
    }
    if (world().finish != World::Finish::Standard) {
        const int rad = std::min(world().radius, h / 2);
        alpha_round(r, x, y + 3, w, h, rad, {14, 5, 22}, 145);
        round_rect(r, x, y, w, h, rad, "accent");
        alpha_round(r, x + 2, y + 2, w - 4, h - 4, rad - 2,
                    active ? (world().finish == World::Finish::Neon ? Color{113, 27, 154} : Color{107, 55, 23})
                           : (world().finish == World::Finish::Neon ? Color{232, 207, 255} : Color{255, 232, 192}),
                    255);
        alpha_round(r, x + 3, y + 2, w - 6, h / 2, rad - 2, {255, 255, 255}, 53);
        return;
    }
    const int radius = std::min(w, h) / 2;
    alpha_round(r, x, y + 3, w, h, radius, {0, 43, 99}, 106);
    alpha_round(r, x, y, w, h, radius, {255, 255, 255}, 230);
    const Color blue{0, 52, 127}, ice{90, 191, 235}, white{255, 255, 255};
    const Color base = active ? blue : ice;
    alpha_round(r, x + 1, y + 1, w - 2, h - 2, radius - 1, base, 239);
    alpha_round(r, x + 2, y + 2, w - 4, h - 4, radius - 2, active ? Color{0, 79, 156} : Color{204, 244, 255}, 230);
    alpha_round(r, x + 4, y + 2, w - 8, h / 2, h / 4, white, active ? 36 : 105);
    alpha_round(r, x + radius / 2, y + 3, w - radius, 2, 1, white, 190);
    alpha_round(r, x + radius / 2, y + h - 6, w - radius, 3, 1, active ? Color{27, 231, 255} : white, 144);
}
