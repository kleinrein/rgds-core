#pragma once
// The Systems step as a grid: every system on a wall of tiles, laid out as the games' zoom walls are
// (ZoomWall::at, library_zoom.hpp), instead of the carousel. Three levels, as for the games: 0 the carousel, 1 a
// grid of six across, 2 every system at once, as large as fits (systems_wall_at). The header's grid button steps
// through them, and a pinch across
// both screens steps one level per pinch (closing the fingers makes the tiles smaller, spreading them larger). The
// level is kept in ui.ini (systems_layout=grid|small). Between the two grids the tiles glide to their new places.
// The upper screen keeps showing the selected system's card.
// Members of App in main.cpp; included once, right after the class.

// A level's geometry. Level 1 is the games' first wall, six across, scrolling. Level 2 is the whole set: the columns
// that give the largest square tiles with every system on the screen at once, never larger than level 1's, and only
// below 40 px (more systems than that fits) does it scroll.
ZoomWall App::systems_wall_at(int level) const {
    const ZoomWall grid = ZoomWall::at(1);
    if (level != 2) {
        return grid;
    }
    const int count = std::max<int>(1, int(listed_systems.size())), width = 640 - 2 * 24, height = ZoomWall::height - 8;
    ZoomWall best{grid.columns, 40, 5};
    for (int columns = 1; columns <= count; columns++) {
        const int rows = (count + columns - 1) / columns;
        // A gap a ninth of the tile, as on the walls.
        const int tile = std::min({grid.tile, width * 9 / (columns * 10 - 1), height * 9 / (rows * 10 - 1)});
        if (tile > best.tile || (tile == best.tile && columns > best.columns)) {
            best = {columns, tile, std::max(4, tile / 9)};
        }
    }
    return best;
}

ZoomWall App::systems_wall() const {
    return systems_wall_at(preferences.systems_grid);
}

bool App::systems_grid() const {
    return settings.page == Page::Library && systems_menu && preferences.systems_grid > 0;
}

void App::systems_grid_set(int level) {
    level = std::clamp(level, 0, LibraryZoom::deepest);
    const int before = preferences.systems_grid;
    if (before == level) {
        return;
    }
    // Grid to grid, the tiles glide from where they stood.
    systems_grid_from = before;
    systems_grid_from_scroll = systems_grid_scroll + int(std::lround(systems_grid_motion.stretch(systems_grid_scroll)));
    systems_grid_changed_at = s.GetTicks();
    preferences.systems_grid = level;
    save_preferences(o.preferences, preferences);
    systems_grid_motion.stop();
    systems_grid_finger = false;
    if (level > 0) {
        systems_grid_scroll = systems_wall_at(level).centred(systems_selected, listed_systems.size());
    }
    systems_grid_revealed = systems_selected;
    carousel.reset(systems_selected);
    haptics.play(level > before ? Haptic::Open : Haptic::Back);
    sound_intent(level > before ? MenuCue::Open : MenuCue::Back);
    selected_at = s.GetTicks();
    dirty = true;
}

// A pinch on the Systems step steps the level: each half level the fingers travel from where they met is one step,
// so one pinch can go from the carousel to the small grid. A detent each step, as on the games' walls.
void App::systems_grid_pinch(Uint32 now) {
    (void)now;
    const int to =
        std::clamp(systems_grid_pinch_base + int(std::lround(cross_pinch.levels())), 0, LibraryZoom::deepest);
    if (to != preferences.systems_grid) {
        systems_grid_set(to);
    }
}

bool App::systems_grid_pointer(int kind, int x, int y) {
    const Uint32 now = s.GetTicks();
    const size_t count = listed_systems.size();
    if (kind == 0) {
        systems_grid_finger = false;
        if (!systems_grid() || !count || picker_open || y < ZoomWall::top - 8) {
            return false; // the header keeps its taps
        }
        if (gestures_available() && (y >= 470 || x <= 10)) {
            return false; // the edges keep their gestures
        }
        systems_grid_finger = true;
        systems_grid_dragged = systems_grid_rail = false;
        systems_grid_down_x = contact_x = down_x = x;
        systems_grid_down_y = contact_y = down_y = y;
        pointer_down = true;
        pointer_at = now;
        systems_grid_down_scroll = systems_grid_scroll;
        if (const auto rail = systems_wall().rail(count); x >= wall_rail_x - 2 && rail.hit(y)) {
            systems_grid_rail = systems_grid_dragged = true;
            systems_grid_motion.stop();
            systems_grid_grab = rail.grab(y, systems_grid_scroll);
            systems_grid_scroll = rail.seek(y, systems_grid_grab);
        } else {
            systems_grid_motion.begin(now, systems_grid_scroll);
        }
        dirty = true;
        return true;
    }
    if (!systems_grid_finger) {
        return false;
    }
    contact_x = x;
    contact_y = y;
    const auto wall = systems_wall();
    if (systems_grid_dragged || std::abs(y - systems_grid_down_y) > 8 || std::abs(x - systems_grid_down_x) > 12) {
        systems_grid_dragged = true;
    }
    if (kind == 1) {
        if (systems_grid_rail) {
            systems_grid_scroll = wall.rail(count).seek(y, systems_grid_grab);
            dirty = true;
        } else if (systems_grid_dragged && systems_grid_motion.dragging) {
            systems_grid_scroll = systems_grid_motion.drag(now, systems_grid_down_scroll - (y - systems_grid_down_y), 0,
                                                           wall.maximum(count));
            dirty = true;
        }
        return true;
    }
    systems_grid_finger = false;
    pointer_down = false;
    pointer_source = PointerSource::None;
    dirty = true;
    if (systems_grid_rail) {
        return true;
    }
    if (systems_grid_dragged) {
        systems_grid_motion.release(now, 0, wall.maximum(count));
        return true;
    }
    systems_grid_motion.stop();
    if (kind != 2) {
        return true;
    }
    const int index = wall.hit(x, y, systems_grid_scroll, count);
    if (index < 0) {
        return true;
    }
    // A tap opens the system straight away, as A does, on either grid.
    if (size_t(index) != systems_selected) {
        select_navigation(size_t(index), false);
    }
    launch();
    return true;
}

// The D-pad moves over the grid, L and R page. A, B and the rest act as on the carousel.
bool App::systems_grid_action(int code) {
    if (!systems_grid()) {
        return false;
    }
    const size_t count = listed_systems.size();
    if (!count) {
        return false;
    }
    const auto wall = systems_wall();
    const long columns = wall.columns, page = columns * std::max(1, ZoomWall::height / wall.stride());
    const size_t selected = systems_selected;
    long next = long(selected);
    if (code == 0 || code == 1) {
        next = (next + (code == 0 ? -1 : 1) + long(count)) % long(count);
    } else if (code == 8 || code == 9) {
        next += code == 8 ? -columns : columns;
        // Down from the last full row lands on the last system; past either end stays.
        if (next >= long(count) && wall.rows(count) > int(selected / size_t(columns)) + 1) {
            next = long(count) - 1;
        }
        if (next < 0 || next >= long(count)) {
            next = long(selected);
        }
    } else if (code == 13 || code == 14) {
        next = std::clamp(next + (code == 13 ? -page : page), 0L, long(count) - 1);
    } else {
        return false;
    }
    if (size_t(next) != selected) {
        sound_intent(MenuCue::Navigate);
        select_navigation(size_t(next));
    }
    dirty = true;
    return true;
}

// While a change of level is still gliding (systems_grid_render draws it, the carousel included).
bool App::systems_grid_morphing() const {
    return settings.page == Page::Library && systems_menu && preferences.animations && systems_grid_changed_at &&
           systems_grid_from != preferences.systems_grid && s.GetTicks() - systems_grid_changed_at < systems_glide_ms;
}

bool App::systems_grid_update(Uint32 now) {
    if (!systems_grid()) {
        systems_grid_motion.stop();
        systems_grid_finger = false;
        return systems_grid_morphing(); // back to the carousel: the glide still draws
    }
    const size_t count = listed_systems.size();
    const auto wall = systems_wall();
    bool moving = systems_grid_morphing();
    if (systems_grid_revealed == SIZE_MAX) { // first look at the grid: the selection in its middle
        systems_grid_scroll = wall.centred(systems_selected, count);
        systems_grid_revealed = systems_selected;
        moving = true;
    }
    systems_grid_scroll = std::clamp(systems_grid_scroll, 0, wall.maximum(count));
    if (systems_grid_motion.active()) {
        moving |= systems_grid_motion.step(now, systems_grid_scroll, 0, wall.maximum(count));
    }
    // The selection moved by a key: the grid glides to show it.
    if (systems_selected != systems_grid_revealed && !systems_grid_motion.dragging) {
        const int to = wall.revealed(systems_selected, count, systems_grid_scroll);
        systems_grid_motion.glide(now, systems_grid_scroll, to, preferences.animations);
        systems_grid_scroll = to;
        systems_grid_revealed = systems_selected;
        moving = true;
    }
    return moving;
}

bool App::systems_grid_render(SDL_Renderer* r, int y, bool prepass) {
    const bool morph = systems_grid_morphing();
    if (prepass && !morph && settings.page == Page::Library && systems_menu) {
        systems_sprites_warm(r);
    }
    if (!systems_grid() && !morph) {
        return false;
    }
    const size_t count = listed_systems.size();
    if (!count) {
        return true;
    }
    const int level = preferences.systems_grid, from = systems_grid_from;
    const auto wall = systems_wall();
    const int shift = int(std::lround(systems_grid_motion.stretch(systems_grid_scroll))),
              scroll = systems_grid_scroll + shift;
    // A change of level: each tile travels from its place on the level it left (a grid, or the carousel) to its place
    // on the new one, the ones far from the selection a little later, as the games' walls unfold.
    const Uint32 now = s.GetTicks();
    const double progress = morph ? std::min(1.0, double(now - systems_grid_changed_at) / systems_glide_ms) : 1;

    // Where a tile stands on a level, and the share of it its icon takes.
    struct Spot {
        double x, y, size, icon;
        int rest_size = 0; // the size of the level the tile is nearer to, whose texture it is copied from
        double rest_icon = 0;
    };

    auto spot = [&](int on, size_t index, int at_scroll) {
        if (on == 0) { // the carousel as panels.hpp draws it, its tiles past the stage's edges stacked out of sight
            const double distance = std::clamp(double(index) - carousel.position, -4.0, 4.0);
            return Spot{320 + distance * carousel.item_spacing - 64, 196, 128, 72.0 / 128};
        }
        const auto grid = systems_wall_at(on);
        return Spot{double(grid.x(index)), double(grid.y(index, at_scroll)), double(grid.tile),
                    grid.tile >= 64 ? 64.0 / 88 : 40.0 / 50};
    };
    const auto rows = systems_wall_at(level > 0 ? level : from);
    const int focus_row = int(systems_selected / size_t(rows.columns)),
              focus_column = int(systems_selected % size_t(rows.columns));
    auto place = [&](size_t index) {
        Spot b = spot(level, index, scroll);
        b.rest_size = int(std::lround(b.size));
        b.rest_icon = b.icon;
        if (!morph) {
            return b;
        }
        const double distance = std::hypot(double(int(index / size_t(rows.columns)) - focus_row),
                                           double(int(index % size_t(rows.columns)) - focus_column)),
                     delay = std::min(1.0, distance / 7) * .3, t = std::clamp((progress - delay) / (1 - .3), 0.0, 1.0),
                     e = t * t * (3 - 2 * t);
        const Spot a = spot(from, index, systems_grid_from_scroll);
        const Spot& rest = e < .5 ? a : b;
        return Spot{a.x + (b.x - a.x) * e,          a.y + (b.y - a.y) * e,       a.size + (b.size - a.size) * e,
                    a.icon + (b.icon - a.icon) * e, int(std::lround(rest.size)), rest.icon};
    };
    // Before the frame: the tiles' textures this frame will copy (systems_sprite). Building them inside the frame
    // would switch render targets mid-frame, which on the handheld's tiled GPU stores and reloads the half-drawn panel.
    if (prepass) {
        int budget = 48;
        auto build = [&](size_t index) {
            if (index == systems_selected) {
                return; // drawn directly: it wears the ring and pops
            }
            const Spot at = place(index);
            if (at.x > 640 || at.x + at.size < 0 || at.y > 480 || at.y + at.size < ZoomWall::top - 8) {
                return;
            }
            systems_sprite(r, index, at.rest_size, at.rest_icon, budget);
        };
        if (morph) {
            for (size_t i = 0; i < count; i++) {
                build(i);
            }
        } else {
            for (int i = wall.first(scroll); i < wall.last(scroll, count); i++) {
                build(size_t(i));
            }
        }
        return true;
    }
    SDL_Rect clip{0, y + ZoomWall::top - 8, 640, 480 - ZoomWall::top + 8};
    s.RenderSetClipRect(r, &clip);
    // The carousel's rail lingers at the carousel's end of the glide, as when the games zoom out.
    if (morph && ((from == 0 && progress < .35) || (level == 0 && progress > .65))) {
        draw_rail(r, y, count, carousel.position, {0, 0, 0}, false);
    }
    if (level > 0) { // a world's shelves and routes, in with the grid
        wall_rows(r, y, wall, scroll, count, int(std::lround(255 * progress * progress)));
    }
    auto tile = [&](size_t index) {
        const bool selected = index == systems_selected;
        const Spot at = place(index);
        int size = int(std::lround(at.size)), x = int(std::lround(at.x)), top = y + int(std::lround(at.y));
        if (x > 640 || x + size < 0) {
            return;
        }
        if (top + size < y + ZoomWall::top - 8 || top > y + 480) {
            return;
        }
        if (selected && preferences.animations) {
            // A newly picked tile pops: a quick swell and back, about its centre (as on the games' wall).
            const double t = std::min(1.0, (now - selected_at) / 170.0), pop = std::sin(t * 3.14159265) * .08;
            const int grow = int(std::lround(size * pop));
            x -= grow / 2;
            top -= grow / 2;
            size += grow;
        }
        const bool pressed = selected && systems_grid_finger && !systems_grid_dragged &&
                             wall.hit(contact_x, contact_y, systems_grid_scroll, count) == int(index);
        // Every other tile is one copy of its texture, scaled mid-glide: a drawn tile is a dozen draws, and on the
        // handheld's GPU every draw costs, so a glide of 25 drawn tiles stuttered (2026-11-28).
        if (!selected) {
            int none = 0;
            if (SDL_Texture* sprite = systems_sprite(r, index, at.rest_size, at.rest_icon, none)) {
                const double k = double(size) / at.rest_size;
                SDL_Rect to{x - int(std::lround(2 * k)), top - int(std::lround(2 * k)),
                            int(std::lround((at.rest_size + 4) * k)), int(std::lround((at.rest_size + 6) * k))};
                if (size == at.rest_size) {
                    to = {x - 2, top - 2, size + 4, size + 6};
                }
                s.RenderCopy(r, sprite, nullptr, &to);
                return;
            }
        }
        if (wall_styled()) {
            int corner = 0;
            const SDL_Rect art = wall_face(r, {x + pressed, top + pressed, size - 2 * pressed, size - 2 * pressed},
                                           selected, false, corner);
            system_icon(r, index, art.x, art.y, art.w);
            return;
        }
        const int radius = std::clamp(size / 8, 4, card_radius), inset = pressed ? 1 : 0;
        if (selected) {
            const int ring = size >= 64 ? 3 : 2;
            alpha_round(r, x - ring - 2, top - ring, size + 2 * ring + 4, size + 2 * ring + 4, radius + ring + 2,
                        theme.at("accent"), 70);
            round_rect(r, x - ring, top - ring, size + 2 * ring, size + 2 * ring, radius + ring, "accent");
        } else {
            if (size >= 64) {
                round_rect(r, x, top + 3, size, size, radius, "slot"); // the lip; too small to see below
            }
            round_rect(r, x, top, size, size, radius, "line");
        }
        round_rect(r, x + 1 + inset, top + 1 + inset, size - 2 - 2 * inset, size - 2 - 2 * inset, radius - 1,
                   pressed ? "line" : "panel");
        const int icon = int(std::lround(size * at.icon));
        system_icon(r, index, x + (size - icon) / 2, top + (size - icon) / 2, icon);
    };
    if (morph) {
        for (size_t i = 0; i < count; i++) {
            if (i != systems_selected) {
                tile(i);
            }
        }
    } else {
        for (int i = wall.first(scroll); i < wall.last(scroll, count); i++) {
            if (size_t(i) != systems_selected) {
                tile(size_t(i));
            }
        }
    }
    tile(systems_selected); // the selected one last, over its neighbours
    s.RenderSetClipRect(r, nullptr);
    // A grid taller than the screen has a scrollbar, as the games' wall does.
    if (const auto rail = wall.rail(count); level > 0 && !morph && rail.shown()) { // once the glide is over
        draw_scrollbar(r, wall_rail_x, y + rail.top, rail.height, rail.thumb, rail.offset(scroll),
                       systems_grid_finger && systems_grid_dragged, false, wall_rail_w);
    }
    return true;
}

// One tile at rest, drawn once to a texture and copied from then on (as the games' wall does, zoom_sprite). Its
// picture must be loaded first: until then the tile is drawn directly and nothing is kept. `budget` caps how many
// are drawn in one pass; with none left only what is already there is returned.
SDL_Texture* App::systems_sprite(SDL_Renderer* r, size_t index, int size, double icon_share, int& budget) {
    if (size < 8 || size > 256 || index >= listed_systems.size()) {
        return nullptr;
    }
    const std::string& id = listed_systems[index];
    const Color line = theme.at("line"), panel = theme.at("panel"), slot = theme.at("slot"),
                accent = theme.at("accent");
    std::string key = std::to_string(reinterpret_cast<uintptr_t>(r));
    for (const std::string& part : {id, std::to_string(size), std::to_string(int(std::lround(icon_share * 1000)))}) {
        key += '|';
        key += part;
    }
    for (int v : {line.r | line.g << 8 | line.b << 16, panel.r | panel.g << 8 | panel.b << 16,
                  slot.r | slot.g << 8 | slot.b << 16, accent.r | accent.g << 8 | accent.b << 16, int(preferences.dark),
                  int(preferences.rich_icons)}) {
        key += '|';
        key += std::to_string(v);
    }
    key += wall_look_key();
    if (auto found = systems_sprites.find(key); found != systems_sprites.end()) {
        return found->second;
    }
    if (budget <= 0) {
        return nullptr;
    }
    const fs::path picture = asset_path("systems/" + id + ".bmp");
    if (preferences.rich_icons && !media.ready(r, picture) && !media.known(r, picture)) {
        media.request(r, picture);
        return nullptr; // its picture is on its way: drawn directly meanwhile
    }
    budget--;
    // A small bounded cache: a few sizes of a few dozen systems. Past the bound it starts again.
    if (systems_sprites.size() > 200) {
        systems_sprites_clear();
    }
    const float k = panel_scale(s, r);
    const bool native = k > 1.2f && panel_part("tiles"); // the RG DS Plus: drawn at the panel's own pixels
    const char* quality = s.GetHint("SDL_RENDER_SCALE_QUALITY");
    const std::string before = quality ? quality : "";
    s.SetHint("SDL_RENDER_SCALE_QUALITY", "1"); // smooth when scaled mid-glide
    const int w = native ? int(std::lround((size + 4) * k)) : size + 4,
              h = native ? int(std::lround((size + 6) * k)) : size + 6;
    SDL_Texture* texture = s.CreateTexture(r, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_TARGET, w, h);
    s.SetHint("SDL_RENDER_SCALE_QUALITY", before.empty() ? "0" : before.c_str());
    if (!texture) {
        s.ClearError();
        return nullptr;
    }
    s.SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
    SDL_Texture* previous = s.GetRenderTarget(r);
    int logical_w = 0, logical_h = 0;
    if (native) {
        s.RenderGetLogicalSize(r, &logical_w, &logical_h);
    }
    if (s.SetRenderTarget(r, texture) != 0) {
        s.ClearError();
        s.DestroyTexture(texture);
        return nullptr;
    }
    // Cleared to the card's edge colour, see-through, so a scaled edge blends into the card and not into black.
    s.SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);
    s.SetRenderDrawColor(r, line.r, line.g, line.b, 0);
    s.RenderClear(r);
    if (native) {
        s.RenderSetLogicalSize(r, size + 4, size + 6);
    }
    const int x = 2, top = 2, radius = std::clamp(size / 8, 4, card_radius);
    if (wall_styled()) {
        int corner = 0;
        const SDL_Rect art = wall_face(r, {x, top, size, size}, false, false, corner);
        system_icon(r, index, art.x, art.y, art.w);
    } else {
        if (size >= 64) {
            round_rect(r, x, top + 3, size, size, radius, "slot"); // the lip; too small to see below
        }
        round_rect(r, x, top, size, size, radius, "line");
        round_rect(r, x + 1, top + 1, size - 2, size - 2, radius - 1, "panel");
        const int icon = int(std::lround(size * icon_share));
        system_icon(r, index, x + (size - icon) / 2, top + (size - icon) / 2, icon);
    }
    s.SetRenderTarget(r, previous);
    if (native) {
        s.RenderSetLogicalSize(r, logical_w, logical_h);
    }
    s.SetRenderDrawBlendMode(r, o.game_menu ? SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE);
    s.ClearError();
    systems_sprites[key] = texture;
    return texture;
}

void App::systems_sprites_clear() {
    for (auto& [name, texture] : systems_sprites) {
        if (texture) {
            s.DestroyTexture(texture);
        }
    }
    systems_sprites.clear();
}

// While the Systems page rests, every tile's texture for every level (the carousel's size included, where a glide
// starts or ends) is drawn ahead, a few a frame, so the first glide to a level copies textures from its first frame
// instead of drawing two dozen in one and stalling.
void App::systems_sprites_warm(SDL_Renderer* r) {
    int budget = 4;
    bool more = false;
    const size_t count = listed_systems.size();
    for (int level = 0; level <= LibraryZoom::deepest && budget > 0; level++) {
        const auto grid = systems_wall_at(level);
        const int size = level == 0 ? 128 : grid.tile;
        const double share = level == 0 ? 72.0 / 128 : grid.tile >= 64 ? 64.0 / 88 : 40.0 / 50;
        for (size_t index = 0; index < count; index++) {
            if (!systems_sprite(r, index, size, share, budget)) {
                more = true;
            }
        }
    }
    if (more) {
        dirty = true; // one more frame for the rest; nothing is drawn once all are there
    }
}
