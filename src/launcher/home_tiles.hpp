#pragma once
// Home's own tiles (docs/UI.md#home-tiles): the player's list, one for every theme, and how it is edited.
// Members of App in main.cpp; included once, right after the class.

// ---- What Home shows ----------------------------------------------------------------------------------------------

// The standard tiles, in the reading order of the layout that is up.
std::vector<size_t> App::home_default() const {
    std::vector<size_t> list;
    const auto apps = home_apps();
    if (!world_visible()) {
        if (preferences.home_layout != 1) {
            for (size_t i = 0; i < home_shown(); i++) {
                list.push_back(i);
            }
            return list;
        }
        list = {last_played_tile, 1, 2, 3, 0};
    } else if (const auto& pack = world(); pack.home_view != World::HomeView::Rows) {
        // Spatial views keep the pack's reading order. Resume has its own position.
        for (const auto& row : pack.rows) {
            for (int id : row.slots) {
                if (id >= 0) {
                    list.push_back(size_t(id));
                }
            }
        }
        if (list.empty()) {
            list = {1, 2, 3, 0};
        }
        list.push_back(last_played_tile);
    } else if (pack.finish == World::Finish::LCD) {
        list = pack.breeze ? std::vector<size_t>{3, 2, 1, last_played_tile, 0}
                           : std::vector<size_t>{1, last_played_tile, 2, 3, 0};
    } else if (!pack.rows.empty()) {
        for (const auto& row : pack.rows) {
            for (int id : row.slots) {
                if (id == -2) {
                    list.insert(list.end(), apps.begin(), apps.end());
                } else {
                    list.push_back(id == -1 ? last_played_tile : size_t(id));
                }
            }
        }
        return list;
    } else if (pack.orbit) {
        list = {1, last_played_tile, 2, 3, 0};
    } else {
        list = {last_played_tile, 1, 2, 3, 0};
    }
    list.insert(list.end(), apps.begin(), apps.end());
    return list;
}

// The tile a pin is right now, or nothing while this profile, this card or these settings have no such thing. The pin
// itself stays in the list, so it is back in its place with the card.
std::optional<size_t> App::home_tile_id(const HomePin& pin) const {
    const auto& target = pin.target;
    if (HomePin::built_in(target)) {
        const auto when = [](bool shown, size_t id) {
            return shown ? std::optional<size_t>(id) : std::nullopt;
        };
        return target == "settings"     ? when(true, 0)
               : target == "games"      ? when(true, 1)
               : target == "favourites" ? when(true, 2)
               : target == "recents"    ? when(true, 3)
               : target == "resume"     ? when(true, last_played_tile)
               : target == "chat"       ? when(!pictochat_hidden(), pictochat_tile)
               : target == "media"      ? when(app_slot(), music_tile())
               : target == "album"      ? when(true, album_tile())
                                        : when(store_available(), store_tile());
    }
    // Until the card is read a tile keeps its place, except on a restricted profile: what it may not see must not
    // flash up first.
    const bool waiting = !library_ready || visibility_loading;
    if (waiting && !profiles.profiles().empty() && active_profile().restricted) {
        return std::nullopt;
    }
    if (!waiting && target.rfind("system:", 0) == 0 &&
        std::find(listed_systems.begin(), listed_systems.end(), target.substr(7)) == listed_systems.end()) {
        return std::nullopt;
    }
    if (!waiting && target.rfind("game:", 0) == 0) {
        if (!home_present) {
            std::set<std::string> wanted;
            for (const auto& other : preferences.home_tiles) {
                if (other.target.rfind("game:", 0) == 0) {
                    wanted.insert(other.target.substr(5));
                }
            }
            home_present.emplace();
            auto look = [&](const Game& game) {
                if (!wanted.empty() && wanted.count(game.path.string())) {
                    home_present->insert(game.path.string());
                }
            };
            std::for_each(all_games.begin(), all_games.end(), look);
            for (const char* shelf : {"ports", "apps", "android"}) {
                if (const auto& entry = pinned_entry(shelf)) {
                    look(*entry);
                }
            }
        }
        if (!home_present->count(target.substr(5))) {
            return std::nullopt;
        }
    }
    auto [at, fresh] = home_ids.emplace(target, home_pin_base + home_targets.size());
    if (fresh) {
        home_targets.push_back(target);
    }
    return at->second;
}

std::vector<size_t> App::home_list() const {
    if (preferences.home_tiles.empty()) {
        return home_default();
    }
    std::vector<size_t> list;
    list.reserve(preferences.home_tiles.size());
    for (const auto& pin : preferences.home_tiles) {
        if (const auto id = home_tile_id(pin)) {
            list.push_back(*id);
        }
    }
    if (list.empty()) {
        list.push_back(0);
    }
    return list;
}

std::string App::home_target(size_t tile) const {
    if (tile >= home_pin_base) {
        return tile - home_pin_base < home_targets.size() ? home_targets[tile - home_pin_base] : "";
    }
    return tile == 0                  ? "settings"
           : tile == 1                ? "games"
           : tile == 2                ? "favourites"
           : tile == 3                ? "recents"
           : tile == last_played_tile ? "resume"
           : pictochat_at(tile)       ? "chat"
           : album_at(tile)           ? "album"
           : store_at(tile)           ? "apps"
                                      : "media";
}

const HomePin* App::home_pin(size_t tile) const {
    if (preferences.home_tiles.empty()) {
        return nullptr;
    }
    const auto target = home_target(tile);
    const auto& pins = preferences.home_tiles;
    const auto at = std::find_if(pins.begin(), pins.end(), [&](const HomePin& pin) { return pin.target == target; });
    return at == pins.end() ? nullptr : &*at;
}

std::optional<Game> App::home_game(size_t tile) const {
    const auto* pin = tile >= home_pin_base ? home_pin(tile) : nullptr;
    if (!pin || pin->target.rfind("game:", 0) != 0) {
        return std::nullopt;
    }
    return Game{pin->title, fs::path(pin->target.substr(5)), false, pin->system};
}

std::string App::home_system(size_t tile) const {
    const auto target = tile >= home_pin_base ? home_target(tile) : "";
    return target.rfind("system:", 0) == 0 ? target.substr(7) : "";
}

int App::home_section(size_t tile) const {
    const auto target = tile >= home_pin_base ? home_target(tile) : "";
    return target.rfind("page:", 0) == 0 ? std::stoi(target.substr(5)) : -1;
}

// The quiet line under a wide tile's name.
std::string App::home_note(size_t tile) {
    if (tile == 0) {
        return locale.text("Theme, sound and Wi-Fi");
    }
    auto count = [&](size_t games) {
        return locale.text(std::to_string(games) + (games == 1 ? " game" : " games"));
    };
    if (tile >= 1 && tile <= 3) {
        return summary_ready ? count(size_t(summary.groups[tile - 1].games)) : "…";
    }
    if (const auto game = home_game(tile)) {
        return system_info(game->system).name;
    }
    if (const auto system = home_system(tile); !system.empty()) {
        return library_ready ? count(system_games(system)) : "…";
    }
    return home_section(tile) >= 0 ? locale.text("Settings") : "";
}

size_t App::home_position() const {
    const auto list = home_list();
    const auto at = std::find(list.begin(), list.end(), home_selected);
    return at == list.end() ? 0 : size_t(at - list.begin());
}

// ---- Pages and the endless rows ------------------------------------------------------------------------------------

bool App::home_paged() const {
    if (preferences.home_layout != 1) {
        return false;
    }
    return !world_visible() || !(world().browse_covers() ||
                                 (world().home_view == World::HomeView::Rows && world().finish == World::Finish::LCD));
}

int App::home_page_count() const {
    return home_paged() ? int((home_list().size() + home_page_size - 1) / home_page_size) : 1;
}

std::vector<size_t> App::home_page() const {
    auto list = home_list();
    if (!home_paged() || list.size() <= home_page_size) {
        return list;
    }
    const auto at = std::find(list.begin(), list.end(), home_selected);
    const size_t first = at == list.end() ? 0 : size_t(at - list.begin()) / home_page_size * home_page_size;
    return {list.begin() + long(first), list.begin() + long(std::min(first + home_page_size, list.size()))};
}

// To the page beside this one, round from the last to the first, onto the tile level with the one left behind.
bool App::home_turn(int direction, SDL_Rect from) {
    const int pages = home_page_count();
    if (pages < 2) {
        return false;
    }
    const int page = (int(home_position() / home_page_size) + direction + pages) % pages;
    home_selected = home_list()[size_t(page) * home_page_size];
    const int level = from.y + from.h / 2;
    size_t best = home_selected;
    int nearest = 100000;
    for (const auto& tile : home_column_tiles()) {
        const int edge = direction > 0 ? tile.box.x : 640 - tile.box.x - tile.box.w;
        const int score = 4 * std::abs(tile.box.y + tile.box.h / 2 - level) + edge;
        if (score < nearest) {
            nearest = score;
            best = tile.index;
        }
    }
    select_tile(best, false);
    home_page_shift = direction > 0 ? 640 : -640;
    home_page_at = s.GetTicks();
    return true;
}

void App::home_page_dots(SDL_Renderer* r, int y) {
    const int pages = home_page_count(), page = int(home_position() / home_page_size);
    if (pages < 2) {
        return;
    }
    const int pitch = std::min(18, 200 / pages), width = pages * pitch + 14;
    fill_round(r, 320 - width / 2, y + 398, width, 16, 8, theme.at("panel"));
    for (int i = 0; i < pages; i++) {
        const int cx = 320 + (2 * i + 1 - pages) * pitch / 2;
        round_rect(r, cx - 4, y + 402, 8, 8, 4, i == page ? "accent" : "line");
    }
}

// The carousel comes round again once there are more tiles than the panel can show at a time.
void App::home_loop() {
    const auto count = home_menu && preferences.home_layout != 1 ? home_list().size() : 0;
    carousel.loop = count >= Carousel::loop_from ? int(count) : 0;
}

// ---- Opening a tile of the player's own ----------------------------------------------------------------------------

void App::open_home_pin(size_t tile) {
    if (const int section = home_section(tile); section >= 0) {
        settings.open();
        settings.section = section;
        if (section == 8) {
            if (hardware.poweroff) {
                confirm("poweroff", Page::Library);
            } else {
                settings.page = Page::Library;
            }
        } else if (section == 11) {
            open_profiles();
        } else if (section == 12) {
            open_files();
        } else if (section == 6) {
            open_controls(false);
        } else if (section == 9) {
            open_updates(Page::Library);
        } else {
            settings.enter();
            if (settings.page == Page::System) {
                start_worker("device.startup-info");
            }
        }
        settings.from_tile = settings.page != Page::Library;
        return;
    }
    if (!library_ready) {
        status = "Preparing your cartridges…";
        return;
    }
    if (const auto system = home_system(tile); !system.empty()) {
        const auto at = std::find(listed_systems.begin(), listed_systems.end(), system);
        if (at == listed_systems.end()) {
            return;
        }
        if (system != "homebrew") {
            home_menu = false;
            if (games_all_view()) {
                browse_system = system; // Games opens every game on this profile: narrowed to the system for now
                home_browsing = true;
            }
        }
        choose_system(size_t(at - listed_systems.begin()));
        return;
    }
    const auto game = home_game(tile);
    if (!game) {
        return;
    }
    if (is_tool_entry(game->path)) { // PortMaster, Android and the Sound toy are pinned on a shelf, not in the library
        model.games = {*game};
        model.selected = 0;
        launch(true);
        return;
    }
    play_game(*game);
}

// ---- Editing -------------------------------------------------------------------------------------------------------

// The first change takes over the tiles as they are; the built-in ones this profile has not got now keep a place too.
void App::home_edit_begin() {
    if (!preferences.home_tiles.empty()) {
        return;
    }
    std::vector<HomePin> pins;
    for (size_t tile : home_default()) {
        pins.push_back({home_target(tile), "", "", ""});
    }
    for (const char* name : {"chat", "media", "album", "apps"}) {
        if (std::none_of(pins.begin(), pins.end(), [&](const HomePin& pin) { return pin.target == name; })) {
            pins.push_back({name, "", "", ""});
        }
    }
    preferences.home_tiles = std::move(pins);
}

void App::home_edit_done(const std::string& select) {
    home_present.reset();
    remember_appearance(false);
    for (const auto& pin : preferences.home_tiles) {
        if (pin.target == select) {
            if (const auto id = home_tile_id(pin)) {
                home_selected = *id;
            }
        }
    }
    home_selected = home_fit(home_selected);
    if (home_menu) {
        select_tile(home_selected, false);
    }
    home_editor_changed();
    dirty = true;
}

// A library of several systems is chosen from one system at a time.
void App::home_add_game() {
    std::vector<std::string> ids, names;
    for (const auto& id : listed_systems) {
        if (system_games(id) || pinned_entry(id)) {
            ids.push_back(id);
            names.emplace_back(system_info(id).name);
        }
    }
    if (ids.empty()) {
        notify(library_ready ? "No games yet" : "Preparing your cartridges…");
        return;
    }
    if (ids.size() == 1) {
        home_add_games(ids.front());
        return;
    }
    show_picker("Game or app", names, 0, [this, ids](int n) { home_add_games(ids.at(size_t(n))); });
}

void App::home_add_games(const std::string& system) {
    std::vector<std::pair<std::string, Game>> sorted;
    for (const auto& game : all_games) {
        if (game.system == system && !game.path.empty() && !game.demo) {
            sorted.emplace_back(lower(library_title(game.title)), game);
        }
    }
    std::stable_sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<Game> games;
    if (const auto& entry = pinned_entry(system)) {
        games.push_back(*entry);
    }
    for (auto& item : sorted) {
        games.push_back(std::move(item.second));
    }
    if (games.empty()) {
        notify("No games yet");
        return;
    }
    std::vector<std::string> names;
    names.reserve(games.size());
    for (const auto& game : games) {
        names.push_back(library_title(game.title));
    }
    show_picker(system_info(system).name, names, 0, [this, games](int n) {
        const auto& game = games.at(size_t(n));
        home_put({"game:" + game.path.string(), "", game.system, game.title});
    });
    picker_games = std::move(games);
}

// After the selected tile. A tile is on Home once: asked for again, it is only selected.
void App::home_put(HomePin pin) {
    if (!pin.valid()) {
        notify("This name cannot be shown on Home.");
        return;
    }
    const auto here = home_target(home_selected);
    home_edit_begin();
    auto& pins = preferences.home_tiles;
    auto find = [&](const std::string& target) {
        return std::find_if(pins.begin(), pins.end(), [&](const HomePin& other) { return other.target == target; });
    };
    if (const auto same = find(pin.target); same != pins.end()) {
        home_present.reset();
        if (home_tile_id(*same)) {
            home_edit_done(pin.target);
            notify("Already on Home");
            return;
        }
        pins.erase(same); // it was there out of sight
    }
    const auto target = pin.target;
    if (const auto at = find(here); at == pins.end()) {
        pins.push_back(std::move(pin));
    } else {
        pins.insert(at + 1, std::move(pin));
    }
    home_edit_done(target);
}

void App::home_remove(const std::string& target) {
    if (target == "settings") {
        return;
    }
    const size_t place = home_position();
    home_edit_begin();
    auto& pins = preferences.home_tiles;
    pins.erase(std::remove_if(pins.begin(), pins.end(), [&](const HomePin& pin) { return pin.target == target; }),
               pins.end());
    home_present.reset();
    const auto list = home_list();
    if (std::find(list.begin(), list.end(), home_selected) == list.end()) {
        home_selected = list[std::min(place, list.size() - 1)];
    }
    home_edit_done();
}

// The keyboard is done: an empty name, or the tile's own, puts the original back.
void App::home_renamed(const std::string& name) {
    const auto* now = home_pin(home_selected);
    if (name == locale.text(category_title(home_selected)) || (name.empty() && (!now || now->name.empty()))) {
        return; // nothing new: a standard Home stays the theme's own
    }
    home_edit_begin();
    const auto target = home_target(home_selected);
    for (auto& pin : preferences.home_tiles) {
        if (pin.target == target) {
            pin.name.clear();
            if (name != locale.text(category_title(home_selected))) {
                pin.name = name;
            }
        }
    }
    home_edit_done();
}

// ---- A held finger, and the library's side of it -------------------------------------------------------------------

// A finger resting on a tile: after half a second the editor opens with the tile in it.
bool App::home_hold() const {
    if (lite_home()) {
        return false;
    }
    if (!pointer_down || probe || !home_menu || he.open || settings.page != Page::Library || picker_open || launching ||
        chat_open || music_open || edge_gesture != EdgeGesture::None) {
        return false;
    }
    if (preferences.home_layout != 1) {
        return carousel.dragging && !carousel.moved && !carousel.range && down_y >= 190 && down_y < 332 &&
               std::abs(carousel.position - std::round(carousel.position)) < .08;
    }
    if (!tap_pending) {
        return false;
    }
    const auto tiles = home_column_tiles();
    return std::any_of(tiles.begin(), tiles.end(), [&](const HomeTile& tile) { return tile.contains(down_x, down_y); });
}

int App::game_home_row() const {
    if (o.game_menu || model.games.empty() || model.selected >= model.games.size() ||
        model.games[model.selected].demo || model.games[model.selected].path.empty()) {
        return -1;
    }
    return game_remove_row() + (game_removable() ? 1 : 0) + (game_visibility_row() >= 0 ? 1 : 0);
}

bool App::game_on_home() const {
    const auto target = "game:" + model.games[model.selected].path.string();
    return std::any_of(preferences.home_tiles.begin(), preferences.home_tiles.end(),
                       [&](const HomePin& pin) { return pin.target == target; });
}

void App::toggle_game_on_home() {
    const auto& game = model.games[model.selected];
    HomePin pin{"game:" + game.path.string(), "", game.system, game.title};
    if (game_on_home()) {
        home_remove(pin.target);
        notify("Removed from Home");
    } else if (!pin.valid()) {
        notify("This name cannot be shown on Home.");
    } else {
        home_edit_begin();
        preferences.home_tiles.push_back(std::move(pin)); // last: Home itself is out of sight
        home_edit_done();
        notify("Added to Home");
    }
}

// The carousel's upper screen for a tile of the player's own, and for the last played game.
void App::home_pin_top(SDL_Renderer* r, int y) {
    const bool resume = home_selected == last_played_tile;
    const bool played = resume && summary_ready && summary.groups[0].last_game;
    if (played) {
        game_icon(r, *summary.groups[0].last_game, 272, y + 132, 96);
    } else {
        category_icon(r, home_selected, 272, y + 132, 96);
    }
    centered(r, played ? summary.groups[0].last_title : category_title(home_selected), y + 261, 2, "ink");
    centered_wrapped(r,
                     played   ? category_title(home_selected)
                     : resume ? summary_ready ? "Nothing played yet" : "Preparing…"
                              : home_note(home_selected),
                     y + 312, 18, 500, 2, "muted");
}
