#pragma once

// Draw inside the supplied hit bounds. List scrolling, clipping, disabled
// controls and drag endpoints remain the responsibility of the caller.
void App::detail_surface(SDL_Renderer* r, SDL_Rect b, bool focused, World::MenuView style) {
    using M = World::MenuView;
    const auto [x, y, w, h] = b;
    const auto face = focused ? "focus" : "panel", edge = focused ? "accent" : "line";
    const int right = x + w, bottom = y + h;
    if (style == M::Grid || (style == M::Pearl && world().breeze)) {
        return world_case(r, b, focused, false);
    }
    const int radius = style == M::Reef || style == M::Splash                            ? std::min(28, h / 2)
                       : style == M::Playhouse                                           ? 22
                       : style == M::Bamboo                                              ? 16
                       : style == M::Cabinet || style == M::Market || style == M::Stereo ? 7
                                                                                         : 1;
    round_rect(r, x, y, w, h, radius, face);
    switch (style) {
    case M::Playhouse:
        for (int i : {x + 14, right - 34}) {
            round_rect(r, i, y - 4, 20, 15, 7, edge);
            round_rect(r, i + 4, y, 12, 9, 4, face);
        }
        round_rect(r, x + 22, bottom - 5, w - 44, 5, 2, edge);
        break;
    case M::Court:
        for (int i : {y, bottom - 3}) {
            rect(r, x, i, w, 3, edge);
            for (int k = -5; k <= 5; ++k) {
                rect(r, x + w / 2 - 6 + std::abs(k), i + k + 1, 13 - 2 * std::abs(k), 1, "accent");
            }
        }
        break;
    case M::Splash:
        round_rect(r, x + h / 2, bottom - 5, std::max(1, w - h), 4, 2, edge);
        for (int i : {0, 1}) {
            round_rect(r, right - 18 - 9 * i, y + h / 2 - 4 + i * 7, 6, 6, 3, edge);
        }
        break;
    case M::Contact:
        for (int j : {y + 2, bottom - 7}) {
            for (int i = x + 7; i < right - 12; i += 20) {
                rect(r, i, j, 10, 5, edge);
            }
        }
        if (focused) {
            chat_brackets(r, x, y, w, h, theme.at("accent"), 3);
        }
        break;
    case M::Postal:
        for (int i = x + 3; i < right - 15; i += 18) {
            rect(r, i, y, 12, 4, (i - x) % 36 < 18 ? "ink" : "accent");
        }
        if (h < 75 && w < 400) {
            for (int j = y + 9; j < bottom - 4; j += 10) {
                rect(r, x + 54, j, 2, 5, "line");
            }
        }
        rect(r, x, bottom - 3, w, 3, edge);
        break;
    case M::Garage:
        rect(r, x, y, 7, h, edge);
        for (int i = 0; i < 4; ++i) {
            for (int j = 0; j < 2; ++j) {
                rect(r, right - 25 + i * 6, y + j * 6, 6, 6, (i + j) % 2 ? edge : "background");
            }
        }
        rect(r, x + 9, bottom - 4, w - 9, 3, "slot");
        break;
    case M::Bamboo:
        for (int i : {x + 5, right - 10}) {
            round_rect(r, i, y + 6, 5, h - 12, 2, edge);
            for (int j = y + 16; j < bottom - 5; j += 26) {
                rect(r, i - 2, j, 9, 3, "slot");
            }
        }
        break;
    case M::Observatory:
        for (int i : {x + 8, right - 9}) {
            for (int j : {y + 8, bottom - 9}) {
                rect(r, i - 5, j, 11, 1, edge);
                rect(r, i, j - 5, 1, 11, edge);
            }
        }
        rect(r, x + 19, bottom - 4, w - 38, 2, edge);
        break;
    case M::Console:
        rect(r, x, bottom - 1, w, 1, "line");
        if (focused) {
            rect(r, x, y, 5, h, "accent");
        }
        break;
    case M::Cabinet:
        rect(r, x + 4, y + 2, w - 8, 4, "slot");
        round_rect(r, x + 1, bottom - 6, w - 2, 6, 3, edge);
        round_rect(r, x + w / 2 - 22, bottom - 10, 44, 8, 4, "muted");
        break;
    case M::Binder:
        for (int j = y + 12; j < bottom - 4; j += 20) {
            round_rect(r, x - 4, j, 14, 6, 3, "line");
        }
        rect(r, right - 6, y + 4, 6, h - 8, edge);
        rect(r, x + 14, bottom - 2, w - 22, 1, "line");
        break;
    case M::Timetable:
        rect(r, x, y, 7, h, edge);
        rect(r, x + 8, bottom - 2, w - 8, 2, "line");
        if (w > 400 && h < 220) {
            for (int j = y + 4; j < bottom - 6; j += 10) {
                rect(r, x + 57, j, 2, 6, edge);
            }
        }
        break;
    case M::Stereo:
        for (int i : {x + 9, right - 15}) {
            for (int j : {y + 6, bottom - 12}) {
                round_rect(r, i, j, 6, 6, 3, "line");
            }
        }
        rect(r, x + 22, y + 2, w - 44, 2, edge);
        break;
    case M::Journal:
        for (int j = y + 10; j < bottom - 4; j += 12) {
            round_rect(r, x + 5, j, 4, 4, 2, edge);
        }
        rect(r, x + 16, bottom - 3, w - 18, 2, edge);
        break;
    case M::Market:
        for (int i = x + 6; i < right - 14; i += 24) {
            rect(r, i, y, 12, 5, edge);
        }
        rect(r, x + 3, bottom - 4, w - 6, 4, "line");
        break;
    case M::Mixer:
        for (int j = 0; j < 5; ++j) {
            rect(r, x + 5, y + 6 + j * 7, 6, 5, j >= 3 || focused ? edge : "slot");
        }
        rect(r, x, bottom - 3, w, 3, edge);
        break;
    case M::Pearl:
        rect(r, x, y, w, 2, "line");
        rect(r, x, bottom - 3, w, 3, "line");
        if (focused) {
            chat_brackets(r, x, y, w, h, theme.at("accent"), 4);
        }
        break;
    case M::Reef:
        alpha_round(r, x + 18, y + 3, w - 36, 7, 3, {255, 255, 255}, 135);
        round_rect(r, x + 22, bottom - 5, w - 44, 4, 2, edge);
        break;
    default:
        break;
    }
}

// True when the walls of small tiles wear the world's library style (library_zoom_screen.hpp, systems_grid.hpp).
bool App::wall_styled() const {
    return world_visible() && world().library_view != World::MenuView::Grid;
}

// What a wall tile's look depends on, for the keys of its cached textures.
std::string App::wall_look_key() const {
    std::string key = "|w" + std::to_string(wall_styled() ? int(world_index) : 0);
    for (const char* name : {"line", "panel", "slot", "accent", "ink", "muted", "background"}) {
        const Color c = theme.at(name);
        key += '|' + std::to_string(c.r | c.g << 8 | c.b << 16);
    }
    return key;
}

// One small tile in the style of the world's carousel, from 40 px up. Everything stays inside `b` (and the 3 px lip
// below it), because a tile at rest is copied from a texture with no more room than that; only the selected tile,
// always drawn directly, has a ring around it. Covers keep a square card so the artwork is never cropped to a disc.
// Returns where the picture goes and, in `corner`, how round its corners are.
SDL_Rect App::wall_face(SDL_Renderer* r, SDL_Rect b, bool selected, bool cover, int& corner) {
    using M = World::MenuView;
    const auto style = world().library_view;
    const int x = b.x, y = b.y, s = b.w, right = x + s, bottom = y + s, cx = x + s / 2, cy = y + s / 2;
    const int u = std::max(2, s / 22); // the thickness of a trim
    const bool large = s >= 64;
    const char *face = selected ? "focus" : "panel", *edge = selected ? "accent" : "line";
    const bool round =
        !cover && (style == M::Reef || style == M::Timetable || style == M::Stereo || style == M::Bamboo ||
                   style == M::Observatory || style == M::Market || style == M::Splash);
    const int radius = round                                                             ? s / 2
                       : style == M::Splash                                              ? s / 4
                       : style == M::Reef || style == M::Playhouse                       ? s / 5
                       : style == M::Bamboo                                              ? s / 8
                       : style == M::Cabinet || style == M::Market || style == M::Stereo ? s / 14
                                                                                         : 1;
    if (selected) {
        const int ring = large ? 3 : 2;
        alpha_round(r, x - ring - 2, y - ring, s + 2 * ring + 4, s + 2 * ring + 4, radius + ring + 2,
                    theme.at("accent"), 70);
        round_rect(r, x - ring, y - ring, s + 2 * ring, s + 2 * ring, radius + ring, "accent");
    } else if (large) {
        round_rect(r, x, y + 3, s, s, radius, "slot"); // the lip
    }
    auto disc = [&](int diameter, const char* colour) {
        round_rect(r, cx - diameter / 2, cy - diameter / 2, diameter, diameter, diameter / 2, colour);
    };
    auto centred = [&](double share) {
        const int side = int(std::lround(s * share));
        return SDL_Rect{cx - side / 2, cy - side / 2, side, side};
    };
    if (round) {
        corner = 4;
        disc(s, edge);
        switch (style) {
        case M::Timetable: // a station on the route
            disc(s - 2 * u - 2, face);
            break;
        case M::Stereo: // a record: grooves and a label
            disc(s - 2, "background");
            disc(s - 2 - 2 * u, "slot");
            disc(s - 4 - 2 * u, "background");
            disc(s * 3 / 4, face);
            break;
        case M::Splash: // a swim ring
            disc(s - 2, face);
            disc(s - 2 - 2 * u, edge);
            disc(s - 2 - 3 * u, "panel");
            break;
        case M::Observatory: // a lens
            disc(s - 2, "background");
            rect(r, cx, y + 1, 1, u + 2, edge);
            rect(r, cx, bottom - u - 3, 1, u + 2, edge);
            break;
        case M::Reef:
            disc(s - 2, face);
            round_rect(r, cx - s / 5, y + u, s * 2 / 5, u, u / 2, "background");
            break;
        case M::Market: // hung fruit: a stalk and a leaf
            disc(s - 2, face);
            rect(r, cx - 1, y, 3, u + 2, "ink");
            round_rect(r, cx + 2, y + 1, 2 * u, u + 1, u / 2, "accent");
            break;
        default: // Bamboo's lily pad
            disc(s - 2, face);
            disc(s - 2 - 2 * u, "slot");
            disc(s - 4 - 2 * u, face);
            break;
        }
        return centred(large ? .62 : .64);
    }
    corner = std::max(1, radius - u / 2);
    round_rect(r, x, y, s, s, radius, edge);
    round_rect(r, x + 1, y + 1, s - 2, s - 2, std::max(0, radius - 1), face);
    SDL_Rect art{x + u, y + u, s - 2 * u, s - 2 * u};
    auto row = [&](int top, int count, int width, int height, const char* a, const char* other) {
        for (int i = 0; i < count; i++) {
            rect(r, x + (2 * i + 1) * s / (2 * count) - width / 2, top, width, height, i % 2 ? other : a);
        }
    };
    const int few = large ? 5 : 4;
    switch (style) {
    case M::Playhouse: // two ears over the card
        for (int i : {x + s / 7, right - s / 7 - 3 * u}) {
            round_rect(r, i, y + 1, 3 * u, 2 * u, u, edge);
            round_rect(r, i + u / 2 + 1, y + 2, 2 * u - 1, u, u / 2, "accent");
        }
        art.y = y + 2 * u + 1;
        art.h = bottom - u - art.y;
        corner = std::max(2, s / 8);
        break;
    case M::Court: // gilt rails with a jewel
        for (int i : {y, bottom - u}) {
            rect(r, x, i, s, u, edge);
        }
        art = {x + u, y + 2 * u, s - 2 * u, s - 4 * u};
        round_rect(r, cx - u, y, 2 * u, 2 * u, u, "accent");
        break;
    case M::Splash:
        round_rect(r, x + s / 5, bottom - u - 1, s * 3 / 5, u, u / 2, edge);
        art.h -= u;
        break;
    case M::Reef:
        round_rect(r, x + s / 5, bottom - u - 1, s * 3 / 5, u, u / 2, edge);
        art.h -= u;
        break;
    case M::Contact: // a frame of film
        rect(r, x + 1, y + 1, s - 2, s - 2, selected ? "focus" : "background");
        row(y + u / 2 + 1, few, 2 * u, u, "muted", "muted");
        row(bottom - u - u / 2 - 1, few, 2 * u, u, "muted", "muted");
        art = {x + u, y + 2 * u + 1, s - 2 * u, s - 4 * u - 2};
        break;
    case M::Postal: // an airmail edge
        row(y, 2 * (few / 2) + 2, s / (2 * (few / 2) + 2) - 2, u, "ink", "accent");
        rect(r, x, bottom - u / 2 - 1, s, u / 2 + 1, edge);
        art = {x + u, y + 2 * u, s - 2 * u, s - 3 * u - 1};
        break;
    case M::Garage: // a pit board and its flag
        rect(r, x, y, u + 1, s, edge);
        for (int i = 0; i < 6; i++) {
            rect(r, right - 1 - (i / 2 + 1) * u, y + 1 + i % 2 * u, u, u, (i / 2 + i) % 2 ? "ink" : "background");
        }
        art = {x + 2 * u + 1, y + 2 * u + 2, s - 3 * u - 1, s - 3 * u - 2};
        break;
    case M::Bamboo: // two canes
        for (int i : {x + u / 2 + 1, right - u - u / 2 - 1}) {
            round_rect(r, i, y + u, u, s - 2 * u, u / 2, edge);
            rect(r, i - 1, cy, u + 2, 2, face);
        }
        art = {x + 2 * u + 1, y + u, s - 4 * u - 2, s - 2 * u};
        break;
    case M::Observatory: // a plate with register marks
        for (int i : {x + u, right - u - 1}) {
            for (int j : {y + u, bottom - u - 1}) {
                rect(r, i - u / 2 - 1, j, u + 3, 1, "accent");
                rect(r, i, j - u / 2 - 1, 1, u + 3, "accent");
            }
        }
        art = {x + 2 * u, y + 2 * u, s - 4 * u, s - 4 * u};
        break;
    case M::Console:
        rect(r, x, y, u, s, selected ? "accent" : "line");
        rect(r, x + 2 * u, bottom - u, s / 3, 2, "accent");
        art = {x + 2 * u, y + u, s - 3 * u, s - 3 * u};
        break;
    case M::Cabinet: // a drawer front with its pull
        rect(r, x + 1, bottom - 3 * u, s - 2, 1, edge);
        round_rect(r, cx - s / 8, bottom - 2 * u, s / 4, u, u / 2, "muted");
        art = {x + u, y + u, s - 2 * u, s - 4 * u - 1};
        break;
    case M::Binder: // punched paper with an index tab
        for (int i = 0; i < few; i++) {
            round_rect(r, x + u / 2 + 1, y + (2 * i + 1) * s / (2 * few) - u / 2, u, u, u / 2, "line");
        }
        rect(r, right - u, y + s / 8, u, s / 3, "accent");
        art = {x + 2 * u + 1, y + u, s - 3 * u - 2, s - 2 * u};
        break;
    case M::Timetable: // a ticket with a torn stub
        rect(r, x, y, u, s, "accent");
        for (int i = 0; i < few; i++) {
            rect(r, x + 2 * u, y + (2 * i + 1) * s / (2 * few) - 2, 1, 4, "muted");
        }
        art = {x + 3 * u, y + u, s - 4 * u, s - 2 * u};
        break;
    case M::Stereo: { // a sleeve with its record half out
        const int d = s * 13 / 20;
        round_rect(r, right - d - 1, cy - d / 2, d, d, d / 2, "muted");
        round_rect(r, right - d, cy - d / 2 + 1, d - 2, d - 2, d / 2 - 1, "background");
        art = {x + u, y + u, s - 4 * u, s - 2 * u};
        break;
    }
    case M::Journal: // a page from the trail book
        for (int i = 0; i < few; i++) {
            rect(r, x + u, y + (2 * i + 1) * s / (2 * few) - 1, u / 2 + 1, 3, edge);
        }
        rect(r, x + 3 * u, bottom - u, s - 4 * u, 2, edge);
        art = {x + 3 * u - 1, y + u, s - 4 * u + 1, s - 3 * u};
        break;
    case M::Market: { // a stall under its awning
        const int stripes = 6, w = s / stripes;
        for (int i = 0; i < stripes; i++) {
            round_rect(r, x + i * s / stripes, y, w, 3 * u, u, i % 2 ? "line" : "accent");
        }
        art = {x + u, y + 3 * u + 1, s - 2 * u, s - 4 * u - 1};
        break;
    }
    case M::Mixer: // a channel strip: its meter and a lit base
        for (int i = 0; i < few; i++) {
            rect(r, x + u / 2 + 1, bottom - 2 * u - (i + 1) * (u + 2), u, u,
                 i < (selected ? few : 2) ? "accent" : "slot");
        }
        rect(r, x, bottom - u / 2 - 1, s, u / 2 + 1, edge);
        art = {x + 2 * u + 1, y + u, s - 3 * u - 1, s - 3 * u};
        break;
    case M::Pearl:
        if (world().breeze) {
            world_case(r, {x, y, s, s}, selected, false);
            break;
        }
        rect(r, x, bottom - u / 2 - 1, s, u / 2 + 1, selected ? "accent" : "muted");
        art.h -= u / 2;
        break;
    default:
        break;
    }
    if (!cover) { // an icon stands in the room the trims leave, a little smaller than a cover would
        const int side = std::min(art.w, art.h) * 4 / 5;
        art = {art.x + (art.w - side) / 2, art.y + (art.h - side) / 2, side, side};
        corner = 4;
    }
    return art;
}

// What holds a row of wall tiles together, drawn behind them: the route the stations sit on, the shelf under the
// drawers, the strip the frames are cut from. At most four fills a row (the handheld's GPU pays for every draw), and
// nothing on the dense wall, where rows almost touch. `alpha` fades it in and out with a change of level.
void App::wall_rows(SDL_Renderer* r, int y, const ZoomWall& wall, int scroll, size_t count, int alpha) {
    using M = World::MenuView;
    if (!wall_styled() || wall.tile < 64 || alpha <= 8 || !count) {
        return;
    }
    const int s = wall.tile, left = wall.left();
    for (int row = std::max(0, wall.first(scroll) / wall.columns); row < wall.rows(count); row++) {
        const int top = y + wall.y(size_t(row) * size_t(wall.columns), scroll);
        if (top > y + 480) {
            break;
        }
        const int last = int(std::min(count, size_t(row + 1) * size_t(wall.columns))) - 1 - row * wall.columns,
                  end = left + last * wall.stride() + s, cy = top + s / 2;
        auto bar = [&](int x, int at, int w, int h, const char* colour) {
            alpha_round(r, x, at, w, h, 0, theme.at(colour), alpha);
        };
        switch (world().library_view) {
        case M::Timetable: // the line runs on to the next row until the last stop
            bar(row ? 0 : left + s / 2, cy - 3,
                (row + 1 < wall.rows(count) ? 640 : end - s / 2) - (row ? 0 : left + s / 2), 7, "accent");
            break;
        case M::Contact:
            bar(0, top - 4, 640, s + 8, "background");
            bar(0, top - 4, 640, 1, "line");
            bar(0, top + s + 3, 640, 1, "line");
            break;
        case M::Cabinet:
        case M::Binder:
            bar(left - 14, top + s + 2, 640 - 2 * (left - 14), 5, "line");
            bar(left - 14, top + s + 6, 640 - 2 * (left - 14), 2, "muted");
            break;
        case M::Market:
            bar(left - 14, top - 2, 640 - 2 * (left - 14), 3, "line");
            break;
        case M::Court:
            bar(left - 14, top + s + 4, 640 - 2 * (left - 14), 2, "line");
            break;
        case M::Stereo:
            bar(left - 14, top + s + 3, 640 - 2 * (left - 14), 3, "line");
            bar(left - 14, top + s + 6, 640 - 2 * (left - 14), 2, "background");
            break;
        case M::Observatory:
        case M::Journal:
            bar(left, cy, end - left, 2, "muted");
            break;
        case M::Bamboo:
            bar(left - 14, top + s + 3, 640 - 2 * (left - 14), 4, "line");
            break;
        case M::Splash:
            bar(0, top + s * 3 / 4, 640, 5, "line");
            break;
        case M::Garage:
        case M::Postal:
        case M::Mixer:
        case M::Console:
            bar(left - 14, top + s + 5, 640 - 2 * (left - 14), 1, "line");
            break;
        default:
            break;
        }
    }
}

// Horizontal centres follow Carousel::tapped even while a flick is settling.
void App::library_tile(SDL_Renderer* r, int index, int cx, int y, double distance, bool selected) {
    using M = World::MenuView;
    const auto style = world().library_view;
    const int depth = int(std::min(2., std::abs(distance)) * 30);
    const int pop = selected ? int(9 * world_pop()) : 0;
    const auto ink = selected ? "accent" : "line";
    int cy = y + 251 - pop;
    int size = selected ? 80 : 60;
    const auto number = std::to_string(index + 1);
    auto frame = [&](int w, int h) {
        detail_surface(r, {cx - w / 2, cy - h / 2, w, h}, selected, style);
    };
    auto disc = [&](int diameter, const char* colour) {
        round_rect(r, cx - diameter / 2, cy - diameter / 2, diameter, diameter, diameter / 2, colour);
    };
    switch (style) {
    case M::Playhouse:
        cy += index % 2 ? 14 : -14;
        frame(124, 120);
        break;
    case M::Court:
        cy += depth;
        frame(121, selected ? 164 : 107);
        if (selected) {
            for (int i : {-1, 0, 1}) {
                round_rect(r, cx + i * 14 - 5, cy - 66 + 6 * std::abs(i), 10, 10, 5, "accent");
            }
        }
        break;
    case M::Splash:
        cy += int(18 * std::sin(distance * 2));
        round_rect(r, cx - 63, cy + 22, 126, 22, 11, ink);
        round_rect(r, cx - 49, cy + 47, 98, 5, 2, "line");
        disc(size + 8, "panel");
        break;
    case M::Timetable:
        cy += 9;
        rect(r, cx - 68, cy - 6, 136, 12, "accent");
        disc(110, ink);
        disc(96, "panel");
        round_rect(r, cx - 28, cy - 88, 56, 25, 2, "panel");
        raw_label(r, number, cx - label_width(number, 16, false) / 2, cy - 86, 16, "ink", 52);
        break;
    case M::Stereo:
        cy += depth;
        disc(132, "background");
        disc(125, ink);
        disc(121, "panel");
        disc(105, "background");
        disc(93, "slot");
        break;
    case M::Console:
        cy += (index % 2 ? 29 : -13);
        frame(128, 119);
        raw_label(r, "./" + number, cx - 56, cy - 55, 16, "accent", 110);
        cy += 8;
        break;
    case M::Contact:
        rect(r, cx - 68, cy - 73, 136, 146, "background");
        frame(132, 136);
        break;
    case M::Postal:
        cy += index % 2 ? 22 : -14;
        frame(123, 165);
        break;
    case M::Garage:
        cy += int(23 * distance);
        frame(126, 114);
        break;
    case M::Bamboo:
        cy += int(29 * std::sin(index * 2.));
        disc(selected ? 119 : 98, ink);
        disc(selected ? 111 : 90, "panel");
        break;
    case M::Observatory:
        cy -= depth;
        rect(r, cx - 68, cy, 136, 1, "muted");
        disc(selected ? 122 : 82, ink);
        disc(selected ? 118 : 78, "background");
        if (!selected) {
            size = 49;
        }
        break;
    case M::Journal:
        cy += depth;
        rect(r, cx - 2, cy + 38, 4, 48, "muted");
        frame(115, 104);
        break;
    case M::Market:
        cy += int(20 * std::cos(index * 2.));
        rect(r, cx - 2, y + 148, 4, cy - y - 148, "ink");
        disc(112, selected ? "focus" : "panel");
        break;
    case M::Mixer:
        cy += depth / 2;
        frame(124, 169);
        rect(r, cx - 49, cy - 56, 98, 106, "background");
        for (int j = 0; j < 3; ++j) {
            round_rect(r, cx + 9 + j * 13, cy + 58, 9, 9, 4, ink);
        }
        break;
    case M::Binder:
        cy += selected ? -9 : 15;
        frame(125, 159);
        rect(r, cx - 41, cy - 71, 82, 8, ink);
        break;
    case M::Cabinet:
        cy += selected ? 12 : -8;
        frame(130, 142);
        rect(r, cx - 68, y + 337, 136, 10, "line");
        break;
    case M::Pearl:
        frame(selected ? 124 : 105, selected ? 124 : 105);
        break;
    case M::Reef:
        cy += depth;
        world_orb(r, cx - 64, cy - 64, 128, selected);
        break;
    default:
        break;
    }
    if (systems_menu) {
        system_icon(r, size_t(index), cx - size / 2, cy - size / 2, size);
    } else {
        game_icon(r, size_t(index), cx - size / 2, cy - size / 2, size);
        if (game_loved(size_t(index))) {
            favourite_badge(r, cx + 42, cy - 40, 23);
        }
    }
    if (selected) {
        const auto caption =
            locale.text(systems_menu || is_tool_entry(model.games[size_t(index)].path) ? "OPEN" : "PLAY");
        const int width = std::min(132, label_width(caption, 18, false));
        round_rect(r, cx - width / 2 - 18, y + 362, width + 36, 36, std::min(world().radius, 18), "accent");
        raw_label(r, caption, cx - width / 2, centred_label_y(caption, 18, y + 380), 18, "on_accent", width);
    }
}

void App::library_info(SDL_Renderer* r, int y, const fs::path& box, const std::string& developer) {
    using M = World::MenuView;
    const auto view = world().library_view;
    const auto& game = model.games[model.selected];
    const auto& stats = library_cache.stats(game);
    SDL_Rect art{}, info{};
    switch (view) {
    case M::Playhouse:
        art = {25, 105, 246, 243};
        info = {284, 88, 329, 286};
        break;
    case M::Court:
        art = {213, 70, 214, 185};
        info = {64, 265, 512, 136};
        break;
    case M::Splash:
        art = {388, 121, 220, 215};
        info = {31, 93, 343, 292};
        break;
    case M::Contact:
        art = {37, 86, 267, 263};
        info = {313, 86, 294, 263};
        break;
    case M::Postal:
        art = {392, 79, 208, 239};
        info = {24, 126, 347, 265};
        break;
    case M::Garage:
        art = {34, 116, 215, 215};
        info = {266, 78, 351, 277};
        break;
    case M::Bamboo:
        art = {357, 83, 246, 260};
        info = {36, 107, 301, 270};
        break;
    case M::Observatory:
        art = {202, 69, 236, 183};
        info = {43, 264, 554, 132};
        break;
    case M::Console:
        art = {404, 103, 205, 210};
        info = {18, 88, 370, 304};
        break;
    case M::Stereo:
        art = {51, 91, 251, 251};
        info = {326, 116, 294, 271};
        break;
    case M::Journal:
        art = {40, 115, 218, 244};
        info = {275, 86, 342, 297};
        break;
    case M::Timetable:
        art = {408, 115, 207, 252};
        info = {16, 115, 384, 252};
        break;
    case M::Mixer:
        art = {193, 65, 254, 194};
        info = {32, 266, 576, 133};
        break;
    case M::Binder:
        art = {28, 86, 254, 283};
        info = {293, 86, 319, 283};
        break;
    case M::Market:
        art = {48, 93, 220, 215};
        info = {282, 106, 332, 273};
        break;
    case M::Cabinet:
        art = {377, 125, 225, 226};
        info = {36, 88, 324, 296};
        break;
    case M::Pearl:
        art = {209, 72, 222, 172};
        info = {48, 250, 544, 145};
        break;
    default:
        art = {47, 111, 238, 244};
        info = {300, 89, 314, 287};
        break;
    }
    art.y += y;
    info.y += y;
    detail_surface(r, art, true, view);
    detail_surface(r, info, false, view);
    const SDL_Rect inner{art.x + 14, art.y + 14, art.w - 28, art.h - 28};
    if (media.ready(r, box)) {
        media.draw(r, box, media.fitted_box(r, box, inner), false, 255, false, 4);
    } else {
        const int side = std::min(inner.w, inner.h) - 26;
        game_icon(r, model.selected, art.x + (art.w - side) / 2, art.y + (art.h - side) / 2, side);
    }
    if (stage_crowned) {
        spine_ribbon(r, inner);
    }
    if (stage_favourite) {
        favourite_badge(r, art.x + art.w - 20, art.y + 20, 34);
    }
    if (stage_manual) {
        manual_badge(r, art.x + art.w - 22, art.y + art.h - 22, 36);
    }
    if (stage_dual) {
        dual_badge(r, art.x + 22, art.y + art.h - 22, 36);
    }
    const bool wide = info.h < 170;
    const int left = info.x + 21, top = info.y + 15, width = info.w - 42;
    const auto system = std::string(system_info(game.system).name);
    raw_label(r, view == M::Console ? "> " + system : system, left, top, 17, "accent", wide ? width / 2 - 4 : width);
    raw_wrapped(r, game_title(model.selected), left, top + 31, wide ? 22 : 25, width, wide ? 2 : 3);
    const int rule = info.y + info.h - (wide ? 38 : 86);
    if (!wide) {
        raw_label(r, developer, left, rule - 31, 16, "muted", width);
    } else {
        raw_label(r, developer, left + width / 2, top, 15, "muted", width / 2);
    }
    rect(r, left, rule, width, 1, "line");
    for (int i : {0, 1}) {
        const int x = left + (wide ? i * width / 2 : 0), cy = rule + (wide ? 18 : 22 + i * 31);
        ui_icon(r, i ? SettingsIcon::Clock : SettingsIcon::Play, x + 10, cy, 18, "accent");
        raw_label(r, i ? caption_time(stats.seconds) : caption_plays(stats.sessions), x + 29, cy - 11, 17, "ink",
                  (wide ? width / 2 : width) - 32);
    }
    if (!stage_aged.empty()) {
        aged_note(r, stage_aged, wide ? 320 : art.x + art.w / 2, y + 409, 250);
    }
    cover_line(r, y, stats.seconds);
}
