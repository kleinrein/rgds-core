#pragma once
// The app store (docs/STORE.md#on-the-handheld): Home's Store tile in the Sound toy's old place, and the store's two
// screens. The lower screen is the instrument: one list, grouped by category under captions (L and R jump between the
// groups), with Install, Update and Open. The upper screen shows the focused entry big: its picture, who made it, its
// licence and what it needs. When an install finishes, the entry's picture leaves the upper screen and lands on its row
// below, one motion across the hinge. Data comes from runtime/app_store.py's st_ fields. Members of App in main.cpp;
// included once, right after the class.

// ---- the tile ----

bool App::store_available() const {
    if (o.game_menu || probe) {
        return false;
    }
    const auto& who = active_profile();
    return !who.restricted || (!who.simple && who.allow_store);
}

// A Kid profile's age limit goes with every list and install; "only picked games" lists only what suits everyone.
int App::store_max_age() const {
    const auto& who = active_profile();
    if (!who.restricted) {
        return -1;
    }
    return who.age == only_picked_games ? 0 : who.age;
}

// The bag: the pixel icons' 12 x 12 style, a solid silhouette with the handle's two rivets punched out.
void App::store_glyph(SDL_Renderer* r, int cx, int cy, int size, Color ink) {
    static constexpr std::string_view bag = "............"
                                            "....####...."
                                            "...##..##..."
                                            "...#....#..."
                                            ".##########."
                                            ".##.####.##."
                                            ".##########."
                                            ".##########."
                                            ".##########."
                                            ".++++++++++."
                                            "..########.."
                                            "............";
    draw_pixel_glyph(s, r, bag, cx, cy, size, ink);
}

// The update count on the tile's icon, as the update banner's badge: accent glass in a panel ring.
void App::store_badge(SDL_Renderer* r, int right, int top, int size) {
    if (store_update_count <= 0) {
        return;
    }
    const std::string count = store_update_count > 9 ? "9+" : std::to_string(store_update_count);
    const int d = std::clamp(size * 2 / 5, 20, 30), x = right - d * 3 / 4, y = top - d / 4;
    alpha_round(r, x, y + 2, d, d, d / 2, shadow_colour(), preferences.dark ? 70 : 36);
    fill_round(r, x - 2, y - 2, d + 4, d + 4, d / 2 + 2, theme.at("panel"));
    fill_round(r, x, y, d, d, d / 2, theme.at("accent"));
    const int text = d >= 26 ? 16 : 14, w = label_width(count, text, false);
    raw_label_colour(r, count, x + (d - w) / 2, centred_label_y(count, text, y + d / 2), text, theme.at("on_accent"),
                     d);
}

// Home's upper screen on the Store tile.
void App::store_home_top(SDL_Renderer* r, int y) {
    category_icon(r, home_selected, 272, y + 132, 96);
    centered(r, "Apps", y + 261, 2, "ink");
    const std::string line = store_update_count == 1 ? locale.text("1 update waiting")
                             : store_update_count > 1
                                 ? locale.text(std::to_string(store_update_count) + " updates waiting")
                                 : locale.text("Apps made for both screens");
    centered_wrapped(r, line, y + 312, 18, 500, 2, "muted");
}

// ---- requests ----

void App::store_open() {
    if (!store_available()) {
        status = "Not on this profile";
        emit_sound(MenuCue::Error);
        dirty = true;
        return;
    }
    settings.page = Page::Store;
    store_flight = {};
    store_browse();
}

void App::store_browse() {
    settings.focus = 0;
    list_scroll = 0;
    list_focus = -1;
    // the previous list's rows must not flash up while this one comes (the feed's state and the badge stay)
    for (auto it = device_status.begin(); it != device_status.end();) {
        const auto& key = it->first;
        const bool row = key.rfind("st_", 0) == 0 && key.size() > 3 && std::isdigit(static_cast<unsigned char>(key[3]));
        it = row || key == "st_section" || key == "st_count" ? device_status.erase(it) : std::next(it);
    }
    store_queued = true;
    store_kick();
    dirty = true;
}

// Sends the waiting list request once the worker is free; a list still on its way gives way to it, artwork indexing
// and the background refreshes too (start_worker stops those). A download in progress finishes first.
void App::store_kick() {
    if (!store_queued) {
        return;
    }
    if (worker > 0 && worker_action == "device.store-browse") {
        stop_worker();
    }
    if (worker > 0 && worker_action != "index" && worker_action != "device.info" &&
        worker_action != "device.update-auto") {
        return;
    }
    store_queued = false;
    std::ostringstream payload;
    payload << "{\"section\":\"all\",\"lang\":" << std::quoted(preferences.language);
    if (const int age = store_max_age(); age >= 0) {
        payload << ",\"max_age\":" << age;
    }
    payload << '}';
    start_worker("device.store-browse", payload.str());
    dirty = true;
}

void App::store_get(const std::string& id) {
    std::ostringstream payload;
    payload << "{\"id\":" << std::quoted(id);
    if (const int age = store_max_age(); age >= 0) {
        payload << ",\"max_age\":" << age;
    }
    payload << '}';
    start_worker("device.store-get", payload.str());
    if (worker > 0 && worker_action == "device.store-get") {
        store_job = "get";
        store_job_id = id;
    }
    dirty = true;
}

void App::store_choose() {
    const int rows = store_rows();
    if (store_retry()) {
        store_browse();
        return;
    }
    if (!rows || store_blocked()) {
        return;
    }
    const int entry = store_entry(std::clamp(settings.focus, 0, rows - 1));
    if (entry >= 0 && store_field(entry, "action") == "open") {
        if (!store_launch(store_field(entry, "id"))) {
            notify("The app is not on the Apps shelf yet.");
        }
        return;
    }
    if (!store_job.empty() || (worker > 0 && worker_action == "device.store-get")) {
        notify("One download at a time.");
        return;
    }
    if (store_queued) {
        notify("One moment.");
        return;
    }
    std::vector<std::string> ids;
    if (entry < 0) {
        // Update all: what this list shows with an update, one after another
        for (int n = 0; n < store_entries(); n++) {
            if (store_field(n, "action") == "update") {
                ids.push_back(store_field(n, "id"));
            }
        }
    } else {
        ids.push_back(store_field(entry, "id"));
    }
    if (ids.empty() || ids.front().empty()) {
        return;
    }
    store_update_queue.assign(ids.begin() + 1, ids.end());
    store_get(ids.front());
}

// X: an installed app leaves (its saved data stays unless asked), after a confirmation.
void App::store_remove() {
    const int rows = store_rows();
    if (!rows) {
        return;
    }
    const int entry = store_entry(std::clamp(settings.focus, 0, rows - 1));
    if (entry < 0 || store_field(entry, "installed").empty() || store_field(entry, "kind") == "pack") {
        return;
    }
    if (!store_job.empty()) {
        notify("One moment.");
        return;
    }
    const std::string id = store_field(entry, "id");
    show_picker("Remove this app?", {"Remove", "Remove data too", "Cancel"}, 0, [this, id](int choice) {
        if (choice < 0 || choice > 1) {
            return;
        }
        std::ostringstream payload;
        payload << "{\"id\":" << std::quoted(id) << ",\"forget_data\":" << (choice == 1 ? "true" : "false") << '}';
        start_worker("device.store-remove", payload.str());
        if (worker > 0 && worker_action == "device.store-remove") {
            store_job = "remove";
            store_job_id = id;
        }
        dirty = true;
    });
}

// Open: an installed app is a game on the apps system, started as the library starts it.
bool App::store_launch(const std::string& id) {
    if (id.empty()) {
        return false;
    }
    for (const auto& game : all_games) {
        if (game.system == "apps" && game.path.parent_path().filename() == id) {
            play_game(game);
            return true;
        }
    }
    std::vector<fs::path> roots;
    for (const auto& [system, root] : o.system_roots) {
        if (system == "apps") {
            roots.push_back(root);
        }
    }
    roots.push_back("/data/apps");
    roots.push_back("/mnt/mmc/apps");
    for (const auto& root : roots) {
        std::error_code ec;
        const auto ini = root / id / "app.ini";
        if (fs::is_regular_file(ini, ec)) {
            play_game(Game{id, ini, false, "apps"});
            return true;
        }
    }
    return false;
}

void App::store_action(int code) {
    const int rows = store_rows();
    if (code == 3) {
        // back on Home's Store tile
        settings.page = Page::Library;
        store_flight = {};
        if (home_menu && store_available()) {
            select_navigation(store_tile(), false);
        }
        view_route = ViewTravel::Back;
    } else if (code == 8 || code == 9) {
        if (rows) {
            settings.focus = std::clamp(settings.focus + (code == 8 ? -1 : 1), 0, rows - 1);
        }
    } else if ((code == 0 || code == 1 || code == 13 || code == 14) && rows) {
        // L/R (and Left/Right): to the first row of the group before or after the focused one's, round the ends
        std::vector<int> starts;
        for (int row = 0; row < rows; row++) {
            if (store_group(row)) {
                starts.push_back(row);
            }
        }
        if (starts.size() > 1) {
            const int focus = std::clamp(settings.focus, 0, rows - 1);
            int here = 0;
            for (int i = 0; i < int(starts.size()); i++) {
                if (starts[size_t(i)] <= focus) {
                    here = i;
                }
            }
            const int n = int(starts.size()), step = code == 0 || code == 13 ? -1 : 1;
            // L inside a group goes to that group's top first
            const int to = step < 0 && focus != starts[size_t(here)] ? here : (here + step + n) % n;
            settings.focus = starts[size_t(to)];
        }
    } else if (code == 2 || code == 4) {
        store_choose();
    } else if (code == 11) {
        store_remove();
    } else if (code == 12) {
        // TODO(store search): Y opens a search with the on-screen keyboard (docs/STORE.md#on-the-handheld).
    }
    dirty = true;
}

// ---- touch ----

// The caption over `row` (list_group): the first row of each category, and Updates over Update all.
const char* App::store_group(int row) const {
    const int rows = store_rows();
    if (row < 0 || row >= rows) {
        return nullptr;
    }
    const int entry = store_entry(row);
    if (entry < 0) {
        return "Updates";
    }
    const std::string category = store_field(entry, "category");
    if (entry > 0 && store_field(entry - 1, "category") == category) {
        return nullptr;
    }
    return store_group_name(category);
}

int App::store_groups() const {
    int groups = 0;
    for (int row = 0, rows = store_rows(); row < rows; row++) {
        if (store_group(row)) {
            groups++;
        }
    }
    return groups;
}

bool App::store_touch(int x, int y) {
    if (store_retry() && point_in(store_retry_box, x, y)) {
        store_browse();
        return true;
    }
    if (x >= 24 && x < 590 && y >= list_top && y < list_top + list_height && store_rows() > 0) {
        sync_list();
        const int index = row_at(y - list_top + list_scroll);
        if (index < 0) {
            return true;
        }
        // A tap picks the row and shows it above; a second tap, or a tap on its button, does what A does.
        const bool button = x >= 440;
        if (index != settings.focus && !button) {
            settings.focus = index;
            dirty = true;
            return true;
        }
        settings.focus = index;
        store_choose();
        dirty = true;
        return true;
    }
    return false;
}

// ---- the run loop ----

void App::store_tick(Uint32 now) {
    // the badge's count outlives device jobs that rewrite the status without it
    if (const auto updates = store_value("st_updates"); !updates.empty()) {
        const int count = std::max(0, std::atoi(updates.c_str()));
        if (count != store_update_count) {
            store_update_count = count;
            dirty = true;
        }
    }
    // Once per card: the Sound toy had this tile, so say where it went. A card whose ui.ini has no toy_moved key yet
    // comes from a release with the toy on Home; a new card (no ui.ini yet) never had it. The host preview speaks only
    // when ui.ini says toy_moved=0, so other previews stay quiet.
    if (!toy_note_due) {
        bool had_toy = false, marked = false;
        std::ifstream ui(o.preferences.parent_path() / "ui.ini");
        for (std::string line; std::getline(ui, line);) {
            if (line.rfind("toy_moved=", 0) == 0) {
                marked = true;
                had_toy = line == "toy_moved=0";
            }
        }
        if (!o.preview && ui.is_open() && !marked) {
            had_toy = true;
        }
        toy_note_due = had_toy && preferences.sound_toy && !preferences.toy_moved && settings.page != Page::Welcome;
        if (!*toy_note_due) {
            preferences.toy_moved = true; // written with the next save: nothing to say on this card
        }
    }
    if (*toy_note_due && library_ready && home_menu && settings.page == Page::Library && !launching &&
        store_available()) {
        toy_note_due = false;
        preferences.toy_moved = true;
        remember_appearance(false);
        notify("The Sound toy is on the Apps shelf now");
    }
    // The badge: one quiet check a minute after boot, once online.
    if (!store_checked && !o.preview && !o.game_menu && !launching && worker <= 0 && now >= 60000 &&
        device_status["wifi_connected"] == "1" && store_available()) {
        store_checked = true;
        start_worker("device.store-check");
    }
    // An install or removal finished: the Apps shelf changes, and an install's picture crosses to its row.
    const std::string action = store_job.empty() ? std::string() : "device.store-" + store_job;
    if (!store_job.empty() && (worker <= 0 || worker_action != action)) {
        const bool ok = worker_action == action ? worker_ok : store_value("state") != "error";
        const std::string job = std::exchange(store_job, std::string()),
                          id = std::exchange(store_job_id, std::string());
        if (ok) {
            refresh_other_systems();
            if (job == "get") {
                const auto message = store_value("message");
                if (!message.empty()) {
                    notify(message);
                }
                if (preferences.animations && settings.page == Page::Store) {
                    for (int row = 0; row < store_rows(); row++) {
                        const int entry = store_entry(row);
                        if (entry < 0 || store_field(entry, "id") != id) {
                            continue;
                        }
                        std::string picture = store_field(entry, "shot");
                        std::error_code ec;
                        if (picture.empty() || !fs::exists(picture, ec)) {
                            picture = store_field(entry, "cover");
                        }
                        if (!picture.empty() && fs::exists(picture, ec) && store_art_box.w > 0) {
                            store_flight = {picture, row, now, store_art_box};
                        }
                        break;
                    }
                }
                if (!store_update_queue.empty()) {
                    const auto next = store_update_queue.front();
                    store_update_queue.erase(store_update_queue.begin());
                    store_get(next);
                }
            }
        } else {
            store_update_queue.clear();
        }
        dirty = true;
    }
    if (settings.page == Page::Store) {
        store_kick();
    } else if (store_flight.at) {
        store_flight = {};
    }
    if (store_flight.at && now - store_flight.at >= store_flight_ms + 300) {
        store_flight = {};
        dirty = true;
    }
    // the loader, the glitter bar and the flight move at the panel's pace
    if (settings.page == Page::Store && preferences.animations &&
        (store_loading() || (worker > 0 && worker_action == "device.store-get") || store_flight.at) &&
        now - store_frame_at >= 16) {
        store_frame_at = now;
        dirty = true;
    }
}

// ---- drawing ----

void App::store_note(SDL_Renderer* r, SDL_Rect card, int icon, const std::string& title, const std::string& line) {
    alpha_round(r, card.x, card.y + 3, card.w, card.h, 18, shadow_colour(), preferences.dark ? 60 : 20);
    fill_round(r, card.x, card.y, card.w, card.h, 18, theme.at("accent"));
    fill_round(r, card.x + 2, card.y + 2, card.w - 4, card.h - 4, 16, theme.at("panel"));
    const int cy = card.y + card.h / 2, big = card.h >= 300;
    const int icon_y = cy - (big ? 92 : 50), title_y = icon_y + (big ? 42 : 32);
    if (icon < 0) {
        store_glyph(r, 320, icon_y, big ? 48 : 36, theme.at("accent"));
    } else {
        ui_icon(r, SettingsIcon(icon), 320, icon_y, big ? 40 : 30, "accent");
    }
    const int title_size = big ? 24 : 20, line_size = big ? 18 : 16, width = card.w - 72;
    centered_wrapped(r, locale.text(title), title_y, title_size, width, 2, "ink");
    const int title_rows = label_width(locale.text(title), title_size, false) > width ? 2 : 1;
    if (!line.empty()) {
        centered_wrapped(r, locale.text(line), title_y + title_rows * (title_size + 8) + 10, line_size, width, 3,
                         "muted");
    }
}

// The flight: from the upper screen's picture to the row's well below, over both panels as one space (the lower
// panel continues where the upper one ends). Cubic ease in and out, a slight swing, and the picture becomes the
// app's cover as it shrinks.
void App::store_flight_draw(SDL_Renderer* r, int y, int panel) {
    if (!store_flight.at || store_flight.row < 0 || store_flight.row >= store_rows()) {
        return;
    }
    const Uint32 now = s.GetTicks();
    const double t = std::clamp((now - store_flight.at) / double(store_flight_ms), 0.0, 1.0);
    if (t >= 1) {
        return;
    }
    const double e = t < .5 ? 4 * t * t * t : 1 - std::pow(-2 * t + 2, 3) / 2;
    const SDL_Rect from = store_flight.from;
    const SDL_Rect to{38, 480 + list_top + row_top(store_flight.row) - list_scroll - list_shift() + 11, 44, 44};
    auto mix = [&](int a, int b) {
        return int(std::lround(a + (b - a) * e));
    };
    const int swing = int(std::lround(std::sin(e * M_PI) * 36)); // a gentle arc, out towards the middle
    SDL_Rect box{mix(from.x, to.x) + swing, mix(from.y, to.y) - panel * 480 + y, mix(from.w, to.w), mix(from.h, to.h)};
    if (box.y + box.h < y || box.y > y + 480) {
        return;
    }
    SDL_Rect clip{0, y, 640, 480};
    s.RenderSetClipRect(r, &clip);
    const int radius = mix(10, well_radius);
    alpha_round(r, box.x, box.y + 4, box.w, box.h, radius, shadow_colour(), preferences.dark ? 80 : 40);
    const fs::path cover = store_field(store_entry(store_flight.row), "cover");
    const double k = std::clamp((e - .45) / .55, 0.0, 1.0); // the cover takes over in the second half
    if (!media.ready(r, store_flight.cover)) {
        media.request(r, store_flight.cover);
    }
    std::error_code ec;
    const bool has_cover = !cover.empty() && fs::exists(cover, ec);
    if (has_cover && !media.ready(r, cover)) {
        media.request(r, cover);
    }
    if (!has_cover || cover != store_flight.cover || k < 1) {
        media.draw(r, store_flight.cover, box, false, Uint8(std::lround(255 * (has_cover ? 1 - k : 1))), true, radius);
    }
    if (has_cover && k > 0) {
        media.draw(r, cover, box, false, Uint8(std::lround(255 * k)), true, radius);
    }
    s.RenderSetClipRect(r, nullptr);
}

void App::store_top(SDL_Renderer* r, int y) {
    const int rows = store_rows(), card_y = y + top_card_y;
    const SDL_Rect card{24, card_y, 592, top_card_h};
    const std::string feed = store_value("st_feed");
    store_art_box = {};
    if (store_loading()) {
        settings_card(r, card.x, card.y, card.w, card.h);
        busy_ring(r, 320, card_y + top_card_h / 2, 34, 5);
        return;
    }
    if (!rows) {
        const bool failed = store_value("state") == "error" && worker_action == "device.store-browse";
        if (feed == "none") {
            store_note(r, card, int(SettingsIcon::Wifi), "The store needs the internet the first time",
                       "Connect to Wi-Fi, then open the Store again.");
        } else if (feed == "untrusted") {
            store_note(r, card, int(SettingsIcon::Key), "The store list could not be verified",
                       "Nothing is installed from it until it can be checked again.");
        } else {
            store_note(r, card, -1, failed ? "The store did not open" : "Nothing here yet",
                       failed ? store_value("message") : "New apps arrive with the store's list.");
        }
        return;
    }
    settings_card(r, card.x, card.y, card.w, card.h);
    const int entry = store_entry(std::clamp(settings.focus, 0, rows - 1));
    const Uint32 now = s.GetTicks();
    if (entry < 0) {
        // Update all: the bag, the count and the apps it covers
        store_glyph(r, 320, card_y + 92, 72, theme.at("accent"));
        centered(r, "Update all", card_y + 150, 2, "ink");
        std::string names;
        for (int n = 0; n < store_entries(); n++) {
            if (store_field(n, "action") == "update") {
                names += (names.empty() ? "" : "  ·  ") + store_field(n, "name");
            }
        }
        centered_wrapped(r,
                         locale.text(store_update_count == 1 ? std::string("1 update waiting")
                                                             : std::to_string(store_update_count) + " updates waiting"),
                         card_y + 206, 18, 520, 1, "muted");
        if (!names.empty()) {
            centered_wrapped(r, names, card_y + 248, 18, 520, 3, "ink");
        }
        return;
    }

    // The picture on the left: the screenshot, else the cover, else an installed app's icon, else the bag on a slot.
    const bool reverse = world_visible() && !world().glass;
    const SDL_Rect frame{reverse ? 260 : 44, card_y + 20, 336, 252};
    if (world_visible()) {
        world_case(r, {frame.x - 9, frame.y - 9, 354, 270}, true, false);
    }
    std::error_code ec;
    std::string picture = store_field(entry, "shot");
    if (picture.empty() || !fs::exists(picture, ec)) {
        picture = store_field(entry, "cover");
    }
    const std::string icon = store_field(entry, "icon");
    const bool lifted = store_flight.at && store_flight.row == settings.focus &&
                        now - store_flight.at < store_flight_ms; // on its way down
    if (!picture.empty() && fs::exists(picture, ec)) {
        if (!media.ready(r, picture)) {
            media.request(r, picture);
        }
        SDL_Rect box = media.fitted_box(r, picture, frame);
        store_art_box = {box.x, box.y - y, box.w, box.h};
        if (lifted) {
            round_rect(r, box.x, box.y, box.w, box.h, 10, "slot");
        } else {
            alpha_round(r, box.x - 2, box.y + 4, box.w + 4, box.h + 4, 12, shadow_colour(), preferences.dark ? 70 : 28);
            round_rect(r, box.x - 4, box.y - 4, box.w + 8, box.h + 8, 12, "line");
            round_rect(r, box.x - 3, box.y - 3, box.w + 6, box.h + 6, 11, "panel");
            media.draw(r, picture, box, false, 255, false, 8);
        }
    } else if (!icon.empty() && fs::exists(icon, ec)) {
        // An icon is drawn at about its own size on the slot, not blown up to fill the frame.
        round_rect(r, frame.x, frame.y, frame.w, frame.h, 14, "slot");
        if (!media.ready(r, icon)) {
            media.request(r, icon);
        }
        const int side = 152;
        media.draw(r, icon, {frame.x + (frame.w - side) / 2, frame.y + (frame.h - side) / 2, side, side});
        store_art_box = {frame.x, frame.y - y, frame.w, frame.h};
    } else {
        round_rect(r, frame.x, frame.y, frame.w, frame.h, 14, "slot");
        if (!world_visible() || !world_icon(r, "apps", frame.x + 92, frame.y + 50, 152)) {
            store_glyph(r, frame.x + frame.w / 2, frame.y + frame.h / 2, world_visible() ? 116 : 72, theme.at("muted"));
        }
        store_art_box = {frame.x, frame.y - y, frame.w, frame.h};
    }

    // The right column: the name, who made it, version and size, then what it is and what it needs as chips.
    const int left = reverse ? 40 : 400, width = 200;
    int at = card_y + 22;
    const std::string name = store_field(entry, "name"), author = store_field(entry, "author");
    raw_wrapped(r, name, left, at, 26, width, 2);
    at += (label_width(name, 26, false) > width ? 2 : 1) * 34 + 4;
    if (!author.empty()) {
        raw_label(r, author, left, at, 18, "muted", width);
        at += 28;
    }
    const std::string action = store_field(entry, "action"), installed = store_field(entry, "installed"),
                      version = store_field(entry, "version");
    // quiet lines: the version (an update: the one here, a chevron, the new one) and the size, then the licence
    const double bytes = std::atof(store_field(entry, "size").c_str());
    const std::string size = bytes > 0 ? homebrew_size(bytes) : "", license = store_field(entry, "license");
    if (!version.empty() || !size.empty()) {
        int fx = left;
        const int fy = at + 11;
        auto piece = [&](const std::string& text, const char* ink) {
            raw_label(r, text, fx, centred_label_y(text, 16, fy), 16, ink, std::max(0, left + width - fx));
            fx += label_width(text, 16, false);
        };
        if (action == "update" && !installed.empty()) {
            piece(installed, "muted");
            ui_icon(r, SettingsIcon::Chevron, fx + 11, fy, 12, "accent");
            fx += 22;
        }
        piece(version, "muted");
        if (!size.empty()) {
            piece((version.empty() ? "" : "  ·  ") + size, "muted");
        }
        at += 30;
    }
    if (!license.empty()) {
        raw_label(r, license, left, at, 16, "muted", width);
        at += 30;
    }
    at += 4;
    int x = left;
    auto chip = [&](const std::string& text, bool accent) {
        if (text.empty()) {
            return;
        }
        const int w = std::min(width, label_width(text, 14, false) + 26);
        if (x + w > left + width) {
            x = left;
            at += 38;
        }
        if (accent) {
            fill_round(r, x, at, w, 30, 15, theme.at("accent"));
        } else {
            round_rect(r, x, at, w, 30, 15, "line");
            round_rect(r, x + 1, at + 1, w - 2, 28, 14, "slot");
        }
        raw_label_colour(r, text, x + 13, centred_label_y(text, 14, at + 15), 14,
                         accent ? theme.at("on_accent") : theme.at("ink"), w - 20);
        x += w + 8;
    };
    // Only what a reader would want to know before installing; Install/Update/Open is on the row and on A.
    if (store_field(entry, "network") == "1") {
        chip(locale.text("Uses the internet"), false);
    }
    if (store_field(entry, "kind") == "listed") {
        chip(locale.text("From the author's GitHub"), false);
    }
    at += x > left ? 46 : 8;

    // Under the picture, across the card: what it is, or the download's bar while it comes.
    const int text_top = std::max(card_y + 292, at), bottom = card_y + top_card_h - 20;
    const bool failed = worker <= 0 && worker_action == "device.store-get" && store_value("state") == "error" &&
                        store_value("st_get") == store_field(entry, "id");
    if (store_downloading(entry)) {
        const double size = std::atof(store_value("st_size").c_str()),
                     got = std::atof(store_value("st_received").c_str());
        const double fraction = size > 0 ? std::clamp(got / size, 0.0, 1.0) : 0;
        glitter_bar(r, 44, text_top + 6, 552, 26, fraction, now, true);
        raw_label(r, homebrew_size(got) + " / " + homebrew_size(size), 44, text_top + 44, 15, "muted", 552);
    } else {
        const std::string about = failed ? store_value("message") : store_field(entry, "about");
        const int lines = std::max(1, (bottom - text_top) / 27);
        if (!about.empty()) {
            raw_wrapped(r, about, 44, text_top, 19, 552, lines);
        }
    }
    store_flight_draw(r, y, 0);
}

void App::store_row(SDL_Renderer* r, int y, int row) {
    const int top = y + list_top + row_top(row) - list_scroll - list_shift();
    const bool focused = row == settings.focus;
    int dx = 24, ry = top;
    move_element(uint32_t(row), dx, ry, 566, 66, focused, list_top, list_top + list_height, 20, 595);
    dx -= 24;
    settings_card(r, 24 + dx, ry, 566, 66, focused);
    const SDL_Rect well{38 + dx, ry + 11, 44, 44};
    const int entry = store_entry(row);
    if (entry < 0) {
        round_rect(r, well.x, well.y, well.w, well.h, well_radius, focused ? "accent" : "slot");
        ui_icon(r, SettingsIcon::Refresh, well.x + 22, well.y + 22, 25, focused ? "on_accent" : "accent");
        label(r, "Update all", 98 + dx, ry + 8, 22, "ink", 440);
        label(r,
              store_update_count == 1 ? std::string("1 update waiting")
                                      : std::to_string(store_update_count) + " updates waiting",
              98 + dx, ry + 38, 15, focused ? "ink" : "muted", 440);
        return;
    }
    const Uint32 now = s.GetTicks();
    const bool flying = store_flight.at && store_flight.row == row;
    const Uint32 since = flying ? now - store_flight.at : 0;
    const std::string cover = store_field(entry, "cover");
    std::error_code ec;
    const bool has_cover = !cover.empty() && fs::exists(cover, ec);
    // Without a cover, an installed app shows its own icon, whole and without a slot, as Home shows its icons.
    const std::string icon = has_cover ? std::string() : store_field(entry, "icon");
    const bool has_icon = !icon.empty() && fs::exists(icon, ec);
    if (!has_icon) {
        round_rect(r, well.x, well.y, well.w, well.h, well_radius, "slot");
    }
    if (!(flying && since < store_flight_ms)) { // the picture is still on its way down
        if (has_cover) {
            if (!media.ready(r, cover)) {
                media.request(r, cover);
            }
            media.draw(r, cover, well, false, 255, true, well_radius);
        } else if (has_icon) {
            if (!media.ready(r, icon)) {
                media.request(r, icon);
            }
            media.draw(r, icon, well);
        } else {
            store_glyph(r, well.x + 22, well.y + 22, 24, theme.at("muted"));
        }
    }
    if (flying && since >= store_flight_ms) {
        // landed: an accent ring settles out around the well
        const double fade = 1 - std::clamp((since - store_flight_ms) / 300.0, 0.0, 1.0);
        const int grow = int(std::lround(6 * (1 - fade)));
        alpha_round(r, well.x - 3 - grow, well.y - 3 - grow, well.w + 6 + grow * 2, well.h + 6 + grow * 2,
                    well_radius + 3 + grow, theme.at("accent"), int(110 * fade));
        if (has_cover) {
            media.draw(r, cover, well, false, 255, true, well_radius);
        }
    }

    // The value on the right: a percentage while it downloads, Update in accent, Installed, or the size.
    const std::string action = store_field(entry, "action");
    const bool downloading = store_downloading(entry);
    double fraction = 0;
    std::string value;
    if (downloading) {
        const double size = std::atof(store_value("st_size").c_str()),
                     got = std::atof(store_value("st_received").c_str());
        fraction = size > 0 ? std::clamp(got / size, 0.0, 1.0) : 0;
        value = std::to_string(int(fraction * 100)) + "%";
    } else if (action == "update") {
        value = locale.text("Update");
    } else if (action == "open") {
        value = locale.text("Installed");
    } else {
        value = homebrew_size(std::atof(store_field(entry, "size").c_str()));
    }
    const bool check = !downloading && action == "open";
    const int value_width = std::min(200, label_width(value, 16, false) + 30 + (check ? 22 : 0));
    const int vx = 574 - value_width + dx, cy = ry + 33;
    if (!downloading && action == "update") {
        raised_pill(r, vx, ry + 18, value_width, 30, 15, theme.at("accent"), 0, false);
        raw_label_colour(r, value, vx + 15, centred_label_y(value, 16, cy), 16, theme.at("on_accent"),
                         value_width - 24);
    } else {
        round_rect(r, vx, ry + 18, value_width, 30, 15, focused ? "panel" : "slot");
        int tx = vx + 15;
        if (check) {
            ui_icon(r, SettingsIcon::Check, tx + 7, cy, 14, "accent");
            tx += 22;
        }
        raw_label(r, value, tx, centred_label_y(value, 16, cy), 16, check ? "ink" : "accent", value_width - 24);
    }
    const int text_width = 464 - value_width - 16;
    raw_label(r, store_field(entry, "name"), 98 + dx, ry + 8, 22, "ink", text_width);
    if (downloading) {
        glitter_bar(r, 98 + dx, ry + 42, text_width, 12, fraction, now, true);
    } else {
        raw_label(r, store_field(entry, "author"), 98 + dx, ry + 38, 15, focused ? "ink" : "muted", text_width);
    }
}

void App::store_footer(SDL_Renderer* r, int y) {
    rect(r, 0, y + 424, 640, 56, "background");
    rect(r, 24, y + 424, 592, 1, "line");
    footer_button(r, 12, y + 432, 160, "Back", "B", false, footer_pressed(true));
    const int rows = store_rows();
    if (picker_open) {
        return;
    }
    std::vector<KeyHint> hints;
    if (store_groups() > 1) {
        hints.push_back({"L R", "Groups"});
    }
    if (!rows || store_blocked()) {
        key_hints(r, 320, y + 452, hints, 0, 16, 280);
        if (store_retry()) {
            footer_button(r, 468, y + 432, 160, "Try again", "A", true, footer_pressed(false));
        }
        return;
    }
    const int entry = store_entry(std::clamp(settings.focus, 0, rows - 1));
    if (entry >= 0 && !store_field(entry, "installed").empty() && store_field(entry, "kind") != "pack") {
        hints.push_back({"X", "Remove"});
    }
    key_hints(r, 320, y + 452, hints, 0, 16, 280);
    const std::string action = entry < 0 ? "" : store_field(entry, "action");
    const std::string button = entry < 0                  ? "Update all"
                               : store_downloading(entry) ? "Downloading…"
                               : action == "open"         ? "Open"
                               : action == "update"       ? "Update"
                                                          : "Install";
    footer_button(r, 468, y + 432, 160, button, "A", true, footer_pressed(false));
}

void App::store_bottom(SDL_Renderer* r, int y) {
    sync_list();
    const int rows = store_rows();
    if (world_visible()) {
        pattern(r, y, 480, true);
    }
    settings_header(r, y, "Apps");
    SDL_Rect clip{20, y + list_top, 575, list_height};
    s.RenderSetClipRect(r, &clip);
    visible_rows(rows, [&](int i, int top, const char* group) {
        if (group && *group) {
            label(r, group, 44, y + list_top + top - 25, 15, "muted", 520);
        }
        store_row(r, y, i);
    });
    s.RenderSetClipRect(r, nullptr);
    if (rows) {
        list_scrollbar(r, y);
    } else if (store_loading()) {
        busy_ring(r, 320, y + 250, 26, 4);
    } else if (store_retry()) {
        // the upper screen says why; here is the one thing to do about it
        const SDL_Rect b = store_retry_box;
        const bool pressed = pointer_down && point_in(b, contact_x, contact_y) && point_in(b, down_x, down_y);
        store_glyph(r, 320, y + 150, 48, theme.at("muted"));
        secondary_button(r, b.x, y + b.y, b.w, b.h, b.h / 2, pressed);
        const std::string text = locale.text("Try again");
        const int w = std::min(b.w - 64, label_width(text, 20, false)), sink = pressed ? 2 : 0;
        ui_icon(r, SettingsIcon::Refresh, b.x + (b.w - w) / 2 - 14, y + b.y + b.h / 2 + sink, 20, "accent");
        raw_label(r, text, b.x + (b.w - w) / 2 + 6, centred_label_y(text, 20, y + b.y + b.h / 2 + sink), 20, "ink",
                  w + 4);
    } else {
        store_glyph(r, 320, y + 250, 72, blend(theme.at("background"), theme.at("line"), 60)); // a quiet shelf
    }
    store_footer(r, y);
    store_flight_draw(r, y, 1);
}
