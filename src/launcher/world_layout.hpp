#pragma once

// The tiles in the pack's own places: one page of them, or for the covers all.
std::vector<App::HomeTile> App::arranged_tiles(const std::vector<size_t>& ids) const {
    using H = World::HomeView;
    const H view = world().home_view;
    const int count = int(ids.size());
    const int active = int(std::find(ids.begin(), ids.end(), home_selected) - ids.begin());
    std::vector<HomeTile> tiles;
    tiles.reserve(ids.size());
    const double slide = preferences.animations && pearl_at ? std::max(0., 1. - (s.GetTicks() - pearl_at) / 165.) : 0.;
    for (int i = 0; i < count; ++i) {
        SDL_Rect b{};
        if (world().browse_covers()) {
            const int d = (i - active + count + count / 2) % count - count / 2;
            if (view == H::Records && std::abs(d) <= 2) {
                b = !d ? SDL_Rect{193, 38, 254, 312}
                       : SDL_Rect{d < 0 ? 13 + (d + 2) * 89 : 450 + (d - 1) * 89, 91, 87, 218};
            } else if (view == H::Arcade && std::abs(d) <= 1) {
                b = !d ? SDL_Rect{202, 12, 236, 355} : SDL_Rect{d < 0 ? 8 : 444, 67, 188, 282};
            }
            if (b.w) {
                b.x += int(pearl_shift * slide * slide * slide);
            }
        } else if (view == H::Directory) {
            b = {16, 9 + i * 44, 372, 43};
        } else {
            const auto& point = world().positions.at(size_t(i));
            b = {point.x - 70, point.y - 50, 140, 100};
        }
        const bool placed = size_t(i) < world().positions.size();
        tiles.push_back({b, ids[size_t(i)], placed ? world().positions[size_t(i)].angle : 0});
    }
    return tiles;
}

bool App::arranged_move(int code) {
    const auto tiles = world_tiles();
    const auto at = std::find_if(tiles.begin(), tiles.end(), [&](auto& t) { return t.index == home_selected; });
    const int n = int(tiles.size()), current = at == tiles.end() ? 0 : int(at - tiles.begin());
    const bool down = code == 9, horizontal = code < 2;
    int next = current;
    if (world().browse_covers()) {
        if (horizontal) {
            next = (current + (code ? 1 : n - 1)) % n;
        }
    } else if (world().home_view == World::HomeView::Directory) {
        const int step = horizontal ? (code ? 4 : -4) : (down ? 1 : -1);
        next = std::clamp(current + step, 0, n - 1);
    } else {
        next = world().neighbour(current, code, n);
    }
    if (horizontal && next == current && home_turn(code ? 1 : -1, tiles[size_t(current)].box)) {
        return true;
    }
    if (down && next == current) {
        home_bar_focus = 0;
        dirty = true;
    } else {
        if (world().browse_covers() && horizontal) {
            pearl_shift = code ? 70 : -70;
            pearl_at = s.GetTicks();
        }
        select_tile(tiles[size_t(next)].index, false);
    }
    return true;
}

void App::arranged_home(SDL_Renderer* r, int y, const std::vector<HomeTile>& tiles) {
    using H = World::HomeView;
    const auto view = world().home_view;
    const bool records = view == H::Records;
    const int count = int(tiles.size()), all = int(home_list().size());
    const int before = home_paged() ? int(home_position() / home_page_size * home_page_size) : 0;
    auto number = [&](int i) {
        const auto text = std::to_string(before + i + 1);
        return text.size() < 2 ? "0" + text : text;
    };
    if (view == H::Directory) {
        rect(r, 10, y + 5, 385, 401, "background");
        rect(r, 396, y + 7, 2, 393, "line");
        rect(r, 37, y + 26, 2, 44 * (count - 1), "line");
    }
    for (int i = 0; i < count; ++i) {
        auto b = tiles[size_t(i)].box;
        const auto id = tiles[size_t(i)].index;
        if (!b.w) {
            continue;
        }
        const bool current = home_selected == id, focus = current && home_bar_focus < 0;
        const bool pressed =
            pointer_down && tiles[i].contains(contact_x, contact_y) && tiles[i].contains(down_x, down_y);
        const auto response = world_response(&tiles[i], true);
        b.y += y;
        move_element(uint32_t(id), b.x, b.y, b.w, b.h, focus);
        response.move(b);
        // Compose the whole tile, including focus and caption, around one pivot.
        const SDL_Rect dst{b.x - 30, b.y - 20, 200, 140};
        SDL_Texture* previous = nullptr;
        bool rotate = false;
        if (tiles[i].angle) {
            previous = s.GetRenderTarget(r);
            if (!tile_canvas) {
                tile_canvas = s.CreateTexture(r, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_TARGET, dst.w, dst.h);
                if (tile_canvas) {
                    s.SetTextureBlendMode(tile_canvas, SDL_BLENDMODE_BLEND);
                }
            }
            if (tile_canvas && s.SetRenderTarget(r, tile_canvas) == 0) {
                rotate = true;
                s.SetRenderDrawColor(r, 0, 0, 0, 0);
                s.RenderClear(r);
                b.x = 30;
                b.y = 20;
            }
        }
        const int cx = b.x + b.w / 2, cy = b.y + b.h / 2;
        const int lift = pressed ? 0 : focus ? int(8 * world_pop()) : 0;
        const auto title = locale.text(category_title(id));
        auto label_at = [&](int x, int top, int size, int limit, const char* colour) {
            const int width = std::min(limit, label_width(title, size, false));
            raw_label(r, title, x - width / 2, centred_label_y(title, size, top), size, colour, limit);
        };
        auto icon = [&](int x, int top, int size) {
            size = std::max(12, size + response.grow);
            if (id == last_played_tile && summary_ready && summary.groups[0].last_game) {
                game_icon(r, *summary.groups[0].last_game, x - size / 2, top - size / 2, size);
            } else {
                category_icon(r, id, x - size / 2, top - size / 2, size);
            }
        };
        if (view == H::Directory) {
            if (response.energy > 0) {
                blend_rect(r, b.x, b.y, b.w, b.h, theme.at("accent"), int(98 * response.energy));
            }
            if (focus) {
                rect(r, b.x, b.y, b.w, b.h, "accent");
            }
            const char* ink = focus ? "on_accent" : "ink";
            rect(r, 37, cy, 21, 2, focus ? ink : "line");
            raw_label(r, number(i), 69, cy - 11, 16, focus ? ink : "muted", 32);
            raw_label(r, title + "/", 112, centred_label_y(title, 21, cy), 21, ink, 248);
            if (focus) {
                rect(r, 360, cy + 7, 12, 3, ink);
                icon(511, y + 165, 124);
                label_at(512, y + 265, 22, 217, "accent");
                const auto pos = std::to_string(before + i + 1) + " / " + std::to_string(all);
                raw_label(r, pos, 512 - label_width(pos, 16, false) / 2, y + 304, 16, "muted", 150);
            }
        } else if (view == H::Negative || view == H::Letters || view == H::GridStart) {
            if (view == H::Negative) {
                rect(r, cx - 91, cy - 45, 182, 89, focus ? "focus" : "panel");
                if (focus) {
                    chat_brackets(r, cx - 92, cy - 46, 184, 91, theme.at("accent"), 4);
                }
                icon(cx - 55, cy - lift, 55);
                raw_label(r, number(i), cx - 19, cy - 32, 14, "accent", 50);
                raw_label(r, title, cx - 19, cy, 17, "ink", 107);
            } else if (view == H::Letters) {
                icon(cx + 42, cy - 17 - lift, 65);
                if (focus) {
                    chat_brackets(r, cx - 81, cy - 50, 162, 95, theme.at("accent"), 4);
                }
                for (int k = 0; k < 3; ++k) {
                    rect(r, cx - 66, cy - 23 + k * 7, 47, 2, "line");
                }
                label_at(cx, cy + 29, 18, 150, focus ? "accent" : "ink");
            } else {
                rect(r, b.x + 7, b.y + 7, 126, 83, focus ? "focus" : "background");
                if (focus) {
                    rect(r, b.x + 7, b.y + 7, 126, 6, "accent");
                }
                icon(cx, cy - 9 - lift, 56);
                label_at(cx, cy + 26, 16, 123, focus ? "accent" : "ink");
            }
        } else if (view == H::Friends || view == H::Palace || view == H::Pool) {
            const bool paws = view == H::Friends, pool = view == H::Pool;
            const double t = preferences.animations ? world_frame * .001 : 0;
            const int rise = lift + (pool            ? int(4 * std::sin(t * 2 + i))
                                     : paws && focus ? int(8 * std::max(0., std::sin(t * 5)))
                                                     : 0);
            if (focus && !pool) {
                chat_brackets(r, cx - 42, cy - 49 - rise, 84, 76, theme.at("accent"), 4);
            }
            if (pool) {
                round_rect(r, cx - 52, cy + 7, 104, 16, 8, focus ? "accent" : "slot");
            }
            icon(cx, cy - 11 - rise, focus ? 72 : 60);
            const int width = std::min(138, label_width(title, 18, false) + 24);
            round_rect(r, cx - width / 2, cy + 22, width, 27, pool || paws ? 13 : 2, focus ? "accent" : "panel");
            label_at(cx, cy + 35, 18, width - 8, focus ? "on_accent" : "ink");
        } else if (view == H::Pond || view == H::Sky) {
            const bool sky = view == H::Sky;
            const int radius = focus ? 39 : 30;
            round_rect(r, cx - radius, cy - 10 - radius - lift, 2 * radius, 2 * radius, radius,
                       focus ? "accent" : "panel");
            icon(cx, cy - 10 - lift, 2 * radius - 7);
            const int width = std::min(140, label_width(title, 17, false) + 18);
            round_rect(r, cx - width / 2, cy + 24, width, 26, sky ? 0 : 13, "panel");
            label_at(cx, cy + 37, 17, width - 6, focus ? "accent" : "ink");
        } else if (records) {
            static constexpr Color sleeves[] = {
                {251, 176, 63}, {87, 173, 154}, {230, 94, 54}, {205, 194, 158}, {134, 168, 187}};
            const Color sleeve = sleeves[i % 5];
            const int top = b.y - lift;
            blend_rect(r, b.x, top, b.w, b.h - 4, sleeve, 255);
            rect(r, b.x + 5, top, 3, b.h - 4, "background");
            if (current) {
                for (int j = 0; j < 8; ++j) {
                    const int radius = 111 - j * 9;
                    round_rect(r, cx - radius, top + 128 - radius, 2 * radius, 2 * radius, radius,
                               j % 2 ? "panel" : "background");
                }
                icon(cx, top + 128, 108);
                rect(r, b.x, top + 256, b.w, 52, "background");
                label_at(cx, top + 282, 23, b.w - 10, "ink");
                if (focus) {
                    chat_brackets(r, b.x, top, b.w, b.h - 4, theme.at("ink"), 4);
                }
            } else {
                raw_label(r, number(i), b.x + 17, top + 10, 20, "background", 52);
                for (int j = 0; j < 5; ++j) {
                    rect(r, b.x + 8, top + 57 + j * 12, b.w - 8, 6, "background");
                }
                icon(cx + 3, top + 161, 64);
            }
        } else if (view == H::Arcade) {
            const auto edge = focus ? "accent" : "line";
            const int top = b.y - lift;
            rect(r, b.x + 10, top, b.w - 20, b.h, "background");
            for (int side : {b.x + 10, b.x + b.w - 15}) {
                rect(r, side, top, 5, b.h, edge);
            }
            round_rect(r, b.x, top, b.w, 54, 7, edge);
            rect(r, b.x + 4, top + 5, b.w - 8, 42, "panel");
            label_at(cx, top + 26, current ? 22 : 17, b.w - 16, "ink");
            round_rect(r, b.x + 23, top + 66, b.w - 46, b.h - 182, 18, "focus");
            icon(cx, top + b.h / 2 - 24, current ? 136 : 93);
            const int deck = top + b.h - 96;
            round_rect(r, b.x, deck, b.w, 33, 6, edge);
            rect(r, cx - 49, deck - 12, 7, 31, "ink");
            round_rect(r, cx - 58, deck - 28, 25, 25, 12, "accent");
            for (int dx : {12, 43}) {
                round_rect(r, cx + dx, deck + 6, 21, 20, 10, "background");
            }
            rect(r, cx - 20, deck + 48, 40, 10, "line");
        } else {
            const bool station = view == H::Stations, trail = view == H::Trail;
            const bool object = view == H::Room || view == H::Desktop;
            int size = station ? 52 : trail ? 51 : object ? 64 : 78;
            const int top = cy - 12 - lift;
            if (view == H::Room) {
                round_rect(r, cx - 39, top - 35, 78, 70, 7, focus ? "focus" : "panel");
            }
            if (station || trail) {
                const int radius = focus ? 34 : 29;
                round_rect(r, cx - radius, top - radius, radius * 2, radius * 2, radius, focus ? "accent" : "ink");
                round_rect(r, cx - radius + 5, top - radius + 5, radius * 2 - 10, radius * 2 - 10, radius - 5, "panel");
                size = focus ? 49 : 39;
            } else if (object) {
                if (focus) {
                    chat_brackets(r, cx - 42, top - 38, 84, 76, theme.at("accent"), 4);
                }
            } else if (focus) {
                alpha_round(r, cx - 43, top - 43, 86, 86, 43, theme.at("panel"), 225);
            }
            icon(cx, top, size);
            const int width = std::min(138, label_width(title, 17, false) + 22);
            round_rect(r, cx - width / 2, cy + 23, width, 27, station ? 1 : 5, focus ? "accent" : "panel");
            label_at(cx, cy + 36, 17, width - 10, focus ? "on_accent" : "ink");
        }
        if (rotate) {
            s.SetRenderTarget(r, previous);
            s.RenderCopyEx(r, tile_canvas, nullptr, &dst, tiles[i].angle, nullptr, SDL_FLIP_NONE);
        }
    }
    if (world().browse_covers()) { // a mark for every cover, those out of sight too
        const int half = std::min(14, 304 / count), wide = std::max(4, 2 * half - 8);
        for (int i = 0; i < count; ++i) {
            const int x = 320 + (2 * i + 1 - count) * half;
            rect(r, x - wide / 2, y + 385, wide, 5, tiles[size_t(i)].index == home_selected ? "accent" : "line");
        }
    }
}

// Compact controls retain the screen's own hit geometry and shortcut badges.
void App::menu_surface(SDL_Renderer* r, SDL_Rect b, bool focus) {
    using M = World::MenuView;
    const auto [x, y, w, h] = b;
    const auto face = focus ? "focus" : "panel", edge = focus ? "accent" : "line";
    if (world().menu_view >= M::Contact) {
        return detail_surface(r, b, focus, world().menu_view);
    }
    switch (world().menu_view) {
    case M::Console:
        rect(r, x, y, w, h, focus ? "focus" : "background");
        if (focus) {
            rect(r, x, y, 5, h, "accent");
        }
        rect(r, x, y + h - 1, w, 1, edge);
        break;
    case M::Timetable:
        rect(r, x, y, w, h, face);
        rect(r, x, y, 6, h, edge);
        rect(r, x + 44, y + 3, 1, h - 6, "line");
        break;
    case M::Journal:
    case M::Binder:
        rect(r, x, y, w, h, face);
        rect(r, x, y + h - 3, w, 2, edge);
        for (int i = 8; i < h; i += 16) {
            round_rect(r, x - 3, y + i - 3, 10, 6, 3, edge);
        }
        break;
    case M::Cabinet:
        round_rect(r, x, y + 3, w, h, 5, "ink");
        round_rect(r, x, y, w, h - 1, 4, focus ? "focus" : "slot");
        rect(r, x + 4, y + 3, w - 8, 2, "panel");
        if (focus) {
            rect(r, x, y + 3, 5, h - 6, "accent");
        }
        break;
    case M::Stereo:
        rect(r, x, y, w, h, face);
        rect(r, x, y, w, 2, "line");
        round_rect(r, x + 7, y + 8, 7, 7, 3, edge);
        break;
    case M::Market:
        rect(r, x, y + 4, w, h - 4, face);
        for (int j = 0; j < 10; ++j) {
            rect(r, x + j * w / 10, y, (j + 1) * w / 10 - j * w / 10, 6, j % 2 ? "panel" : edge);
        }
        rect(r, x, y + h - 4, w, 4, edge);
        break;
    case M::Mixer:
        rect(r, x, y, w, h, face);
        for (int j = 0; j < 5; ++j) {
            rect(r, x + 5, y + 5 + j * 6, 7, 4, focus || j > 2 ? "accent" : "line");
        }
        if (focus) {
            rect(r, x, y + h - 3, w, 3, "accent");
        }
        break;
    default:
        world_case(r, b, focus, false);
    }
}

void App::menu_backdrop(SDL_Renderer* r, int y) {
    using M = World::MenuView;
    const M view = world().menu_view;
    if (view == M::Journal) {
        round_rect(r, 15, y + 83, 558, 330, 8, "panel");
        rect(r, 213, y + 83, 4, 330, "line");
        for (int i = 0; i < 8; ++i) {
            round_rect(r, 198, y + 100 + 40 * i, 33, 9, 4, "muted");
        }
        // The selected waypoint on the facing map follows the page.
        for (int i = 0; i < 6; ++i) {
            const int x = 102 + int(52 * std::sin(i * 1.8)), top = y + 118 + i * 51;
            if (i) {
                color(r, "line");
                for (int k = -1; k <= 1; ++k) {
                    s.RenderDrawLine(r, x + k, top, 102 + k + int(52 * std::sin((i - 1) * 1.8)), top - 51);
                }
            }
            round_rect(r, x - 9, top - 9, 18, 18, 9, board_slot() % 6 == i ? "accent" : "line");
        }
    } else if (view == M::Market) {
        for (int i = 0; i < 16; ++i) {
            const int x = 12 + i * 39;
            round_rect(r, x, y + 79, 39, 36, 10, i % 2 ? "panel" : "accent");
            rect(r, x, y + 79, 39, 18, i % 2 ? "panel" : "accent");
        }
    } else if (view == M::Binder) {
        round_rect(r, 14, y + 82, 611, 334, 7, "panel");
        for (int i = 0; i < 8; ++i) {
            round_rect(r, 19, y + 95 + i * 41, 15, 15, 7, "ink");
            round_rect(r, 5, y + 98 + i * 41, 25, 7, 3, "line");
        }
        for (int i = 0; i < 4; ++i) {
            round_rect(r, 619, y + 93 + 81 * i, 16, 59, 4, i == board_slot() / 3 ? "accent" : "line");
        }
    } else if (view == M::Console || view == M::Timetable || view == M::Cabinet) {
        rect(r, 10, y + 78, view == M::Timetable ? 546 : 620, 341, view == M::Console ? "background" : "ink");
    }
    if (paged_board()) {
        for (int i = 0; i < 2; ++i) {
            const bool active = board_slot() / 6 == i;
            round_rect(r, 577, y + 82 + 166 * i, 55, 161, 6, active ? "accent" : "panel");
            const auto number = "0" + std::to_string(i + 1);
            raw_label(r, number, 592, y + 149 + 166 * i, 20, active ? "on_accent" : "ink", 38);
        }
    }
}

void App::menu_entry(SDL_Renderer* r, SDL_Rect b, int slot, const std::string& title, bool focus, bool pressed,
                     const std::function<void(int, int, int)>& icon) {
    using M = World::MenuView;
    const M view = world().menu_view;
    const int x = b.x, y = b.y, w = b.w, h = b.h, cx = x + w / 2, cy = y + h / 2 + (pressed ? 2 : 0);
    const auto number = (slot < 9 ? "0" : "") + std::to_string(slot + 1);
    const auto face = focus ? "focus" : "panel", ink = focus ? "accent" : "ink";
    auto caption = [&](int left, int mid, int width, int font, const char* key, bool center = false) {
        if (label_width(title, font, false) > width) {
            font = std::max(13, font - 3);
        }
        if (center) {
            left += std::max(0, width - label_width(title, font, false)) / 2;
        }
        raw_label(r, title, left, centred_label_y(title, font, mid), font, key, width);
    };
    if (view >= M::Contact) {
        detail_surface(r, b, focus, view);
        if (view == M::Playhouse || view == M::Bamboo || view == M::Observatory) {
            icon(cx, cy - 12, focus ? 66 : 54);
            caption(x + 7, cy + 33, w - 14, 17, ink, true);
        } else {
            const int left = view == M::Postal ? 71 : 59;
            icon(x + left / 2 + 3, cy, view == M::Postal ? 38 : 43);
            caption(x + left, cy, w - left - 12, 18, ink);
        }
    } else if (view == M::Timetable) {
        rect(r, x, y, w, h - 2, focus ? "accent" : "ink");
        raw_label(r, number, x + 10, cy - 14, 22, "panel", 40);
        rect(r, x + 56, y, 2, h - 3, "line");
        caption(x + 75, cy, 205, 20, "panel");
        rect(r, x + 287, y, 2, h - 3, "line");
        const auto value = board_item(slot).second;
        raw_label(r, value, x + 300, centred_label_y(value, 16, cy), 16, "panel", 177);
        round_rect(r, x + w - 47, cy - 21, 42, 42, 4, "panel");
        icon(x + w - 26, cy, 34);
    } else if (view == M::Console) {
        if (focus) {
            rect(r, x, y, w, h, "accent");
        }
        raw_label(r, focus ? ">_" : "./", x + 8, cy - 12, 18, focus ? "on_accent" : "line", 28);
        icon(x + 54, cy, 42);
        caption(x + 82, cy, w - 124, 18, focus ? "on_accent" : "ink");
        raw_label(r, number, x + w - 35, cy - 10, 15, focus ? "on_accent" : "muted", 32);
    } else if (view == M::Journal) {
        rect(r, x, y + h - 1, w - 10, 1, "line");
        if (focus) {
            rect(r, x, y + 2, w - 10, h - 5, "focus");
        }
        icon(x + 29, cy, 35);
        caption(x + 60, cy, w - 112, 19, ink);
        raw_label(r, number, x + w - 46, cy - 10, 15, "muted", 35);
    } else if (view == M::Cabinet) {
        const int pull = focus ? 5 + int(3 * world_pop()) : 0;
        round_rect(r, x, y + 2, w, h - 3, 4, focus ? "focus" : "slot");
        rect(r, x + 4, y + 3, w - 8, 3, "panel");
        if (focus) {
            rect(r, x, y + 3, 5, h - 6, "accent");
        }
        icon(x + 31 + pull, cy, 32);
        caption(x + 58 + pull, cy, w - 130, 18, ink);
        round_rect(r, x + w - 57, cy - 7 + pull, 40, 14, 6, "ink");
        round_rect(r, x + w - 55, cy - 9 + pull, 36, 10, 4, focus ? "accent" : "line");
    } else if (view == M::Stereo) {
        rect(r, x, y, w, h, "panel");
        rect(r, x, y, w, 2, "line");
        for (int k = -5; k <= 5; ++k) {
            const double a = k * .41;
            rect(r, cx + int(37 * std::sin(a)), y + 44 - int(37 * std::cos(a)), 3, 3, ink);
        }
        round_rect(r, cx - 31, y + 14, 62, 62, 31, "background");
        round_rect(r, cx - 27, y + 17, 54, 54, 27, focus ? "accent" : "line");
        round_rect(r, cx - 24, y + 20, 48, 48, 24, "slot");
        icon(cx, y + 44, 33);
        rect(r, cx + (focus ? 14 : -18), y + 22, 4, 9, ink);
        caption(x + 3, y + 91, w - 6, 17, ink, true);
    } else if (view == M::Mixer) {
        rect(r, x, y, w - 2, h, face);
        const int level = focus ? 17 + int(6 * world_pop()) : 55;
        rect(r, cx - 4, y + 9, 8, 68, "background");
        for (int j = 0; j < 9; ++j) {
            const int tick = 11 + j * 8;
            rect(r, cx - 24, y + tick, j % 2 ? 8 : 14, 2, "line");
            blend_rect(r, cx + 20, y + tick, 9, 5, theme.at(tick >= level ? "accent" : "line"), 225);
        }
        round_rect(r, cx - 19, y + level, 38, 18, 3, ink);
        rect(r, cx - 18, y + level + 7, 36, 3, "background");
        icon(cx, y + 109, 54);
        caption(x + 2, y + 149, w - 5, 15, ink, true);
    } else if (view == M::Market) {
        rect(r, x, y + 4, w, h - 7, "slot");
        rect(r, x, y + h - 8, w, 7, "line");
        icon(cx, y + 34, focus ? 66 : 54);
        round_rect(r, x + 5, y + 63, w - 10, 29, 5, focus ? "accent" : "panel");
        caption(x + 8, y + 77, w - 16, 17, focus ? "on_accent" : "ink", true);
    } else if (view == M::Binder) {
        if (focus) {
            rect(r, x, y + 7, w - 3, h - 14, "focus");
        }
        rect(r, x + 5, y + h - 6, w - 11, 1, "line");
        icon(x + 31, cy, 43);
        caption(x + 58, cy, w - 62, 17, ink);
    }
}
