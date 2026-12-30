#pragma once
// Home's editor (docs/UI.md#home-tiles): the player's tiles on a board, a tray of things to add under it, and the real
// Home of the theme that is up on the upper screen, changing as the tiles are dragged. Members of App in main.cpp;
// included once, right after home_tiles.hpp.

namespace home_board {
inline constexpr int columns = 5, cell_w = 124, cell_h = 108, left = 10, board_y = 60, height = 240;
inline constexpr int tray = 304, tabs = 311, tab_h = 34, strip = 351, strip_h = 96, pitch = 106;
inline constexpr SDL_Rect undo{12, 9, 52, 40}, reset{72, 9, 52, 40}, name{136, 9, 368, 40}, done{516, 9, 112, 40};

// A slot's own corner on the board, before any scroll.
inline int slot_x(int slot) {
    return left + slot % columns * cell_w;
}

inline int slot_y(int slot) {
    return slot / columns * cell_h;
}

inline std::pair<double, double> around(int cx, int cy) {
    const int x = cx - cell_w / 2, y = cy - cell_h / 2 - board_y;
    return {x, y};
}
} // namespace home_board

static bool same_pins(const std::vector<HomePin>& a, const std::vector<HomePin>& b) {
    return a.size() == b.size() &&
           std::equal(a.begin(), a.end(), b.begin(), [](const auto& x, const auto& y) { return x.line() == y.line(); });
}

bool App::home_editing() const {
    return he.open && home_menu && settings.page == Page::Library && !o.game_menu && !probe && !launching &&
           !chat_open && !music_open && !vt.open;
}

// ---- Opening and leaving -------------------------------------------------------------------------------------------

void App::home_editor_open() {
    if (he.open || o.game_menu || !home_menu) {
        return;
    }
    using namespace home_board;
    he = {};
    he.open = true;
    he.opened_at = he.ticked_at = s.GetTicks();
    he.saved = preferences.home_tiles;
    home_bar_focus = -1;
    // The tiles fly to the board from where the theme has them.
    if (preferences.home_layout == 1) {
        for (const auto& tile : home_column_tiles()) {
            he.seats[home_target(tile.index)] = around(tile.box.x + tile.box.w / 2, tile.box.y + tile.box.h / 2);
        }
    }
    home_tray_open(summary_ready && !summary.recent_games.empty() ? 0 : 1);
    he.scroll = he.scroll_to = home_board_reveal(int(home_position()));
    haptics.play(Haptic::Open);
    emit_sound(MenuCue::Open);
    dirty = true;
}

// From Home, with the finger still down on a tile: it comes along in the finger.
void App::home_editor_grab() {
    size_t tile = home_selected;
    if (preferences.home_layout == 1) {
        for (const auto& item : home_column_tiles()) {
            if (item.contains(down_x, down_y)) {
                tile = item.index;
                break;
            }
        }
    } else {
        const auto list = home_list();
        const long raw = std::lround(carousel.position + (down_x - 320) / carousel.item_spacing);
        if (!carousel.loop && (raw < 0 || raw >= long(list.size()))) {
            return;
        }
        tile = list[carousel.item(raw)];
        carousel.dragging = false;
    }
    tap_pending = home_swipe = false;
    home_editor_open();
    if (!he.open) {
        return;
    }
    select_tile(tile, false);
    he.touch = HomeEditor::Touch::Tile;
    he.pressed = home_target(tile);
    he.press_x = he.finger_x = contact_x;
    he.press_y = he.finger_y = contact_y;
    home_lift(he.pressed);
    he.armed = false; // the finger may already be over the bin
}

void App::home_editor_close() {
    if (!he.open) {
        return;
    }
    home_drop(true);
    he = {};
    home_selected = home_fit(home_selected);
    select_tile(home_selected, false);
    emit_sound(MenuCue::Back);
    dirty = true;
}

// ---- The board -----------------------------------------------------------------------------------------------------

std::vector<HomePin> App::home_board_pins() const {
    std::vector<HomePin> pins;
    if (preferences.home_tiles.empty()) {
        for (size_t tile : home_default()) {
            pins.push_back({home_target(tile), "", "", ""});
        }
        return pins;
    }
    for (const auto& pin : preferences.home_tiles) {
        if (home_tile_id(pin)) {
            pins.push_back(pin);
        }
    }
    return pins;
}

double App::home_board_limit() const {
    using namespace home_board;
    const int rows = (int(home_board_pins().size()) + columns - 1) / columns;
    return std::max(0, rows * cell_h - height);
}

// The scroll that shows a slot's whole row.
double App::home_board_reveal(int slot) const {
    using namespace home_board;
    const double row = slot_y(slot);
    return std::clamp(std::clamp(he.scroll_to, row + cell_h - height, row), 0.0, home_board_limit());
}

int App::home_board_slot(const std::string& target) const {
    const auto pins = home_board_pins();
    const auto at = std::find_if(pins.begin(), pins.end(), [&](const HomePin& pin) { return pin.target == target; });
    return at == pins.end() ? -1 : int(at - pins.begin());
}

// Puts a pin at a place on the board; whatever is out of sight keeps its own place.
void App::home_place(const HomePin& pin, int slot) {
    home_edit_begin();
    auto& pins = preferences.home_tiles;
    pins.erase(std::remove_if(pins.begin(), pins.end(), [&](const HomePin& p) { return p.target == pin.target; }),
               pins.end());
    home_present.reset();
    const auto shown = home_board_pins();
    auto at = pins.end();
    if (slot < int(shown.size())) {
        at = std::find_if(pins.begin(), pins.end(),
                          [&](const HomePin& p) { return p.target == shown[size_t(std::max(0, slot))].target; });
    }
    pins.insert(at, pin);
    home_present.reset();
    home_editor_select(pin.target);
}

void App::home_editor_select(const std::string& target) {
    for (const auto& pin : home_board_pins()) {
        if (pin.target == target) {
            home_selected = *home_tile_id(pin);
        }
    }
    home_selected = home_fit(home_selected);
    select_tile(home_selected, false);
    he.revision++;
    dirty = true;
}

// ---- Holding a tile ------------------------------------------------------------------------------------------------

void App::home_lift(const std::string& target) {
    for (const auto& pin : home_board_pins()) {
        if (pin.target == target) {
            he.before = preferences.home_tiles;
            he.held = pin;
            he.from_tray = false;
            he.armed = true;
            home_editor_select(target);
            haptics.play(Haptic::Hold);
            emit_sound(MenuCue::Enable);
        }
    }
}

void App::home_lift_tray(int item) {
    const auto& pin = he.items.at(size_t(item));
    if (!pin.valid()) {
        notify("This name cannot be shown on Home.");
        he.touch = HomeEditor::Touch::None;
        return;
    }
    if (home_board_slot(pin.target) >= 0) { // on Home already: this is the same tile
        home_lift(pin.target);
        he.from_tray = true;
        he.armed = false;
        return;
    }
    he.before = preferences.home_tiles;
    he.held = pin;
    he.from_tray = true;
    he.armed = true;
    haptics.play(Haptic::Hold);
    emit_sound(MenuCue::Enable);
    dirty = true;
}

// The finger moved with a tile: the others make room for it, or close up again when it is over the tray.
void App::home_hover() {
    using namespace home_board;
    if (!he.held) {
        return;
    }
    const bool below = he.finger_y >= tray;
    if (!below) {
        he.armed = true; // only from here on is the tray a bin: a tile held low on Home starts over it
    }
    if (!he.armed) {
        return;
    }
    const auto target = he.held->target;
    const int now_at = home_board_slot(target);
    if (below) {
        if (he.from_tray) { // back where it came from: Home is as it was
            if (!same_pins(preferences.home_tiles, he.before)) {
                preferences.home_tiles = he.before;
                home_present.reset();
                he.seats.erase(target);
                home_editor_select(target);
                haptics.play(Haptic::Detent);
            }
        } else if (now_at >= 0 && target != "settings") {
            home_edit_begin();
            auto& pins = preferences.home_tiles;
            pins.erase(
                std::remove_if(pins.begin(), pins.end(), [&](const HomePin& pin) { return pin.target == target; }),
                pins.end());
            he.seats.erase(target);
            home_editor_select(home_target(home_fit(home_selected)));
            haptics.play(Haptic::Detent);
        }
        return;
    }
    const int count = int(home_board_pins().size()) - (now_at >= 0 ? 1 : 0);
    const int column = std::clamp((he.finger_x - left) / cell_w, 0, columns - 1);
    const int row = std::max(0, int((he.finger_y - board_y + he.scroll) / cell_h));
    const int slot = std::min(row * columns + column, count);
    if (slot != now_at) {
        home_place(*he.held, slot);
        haptics.play(Haptic::Detent);
        emit_sound(MenuCue::Navigate);
    }
}

void App::home_drop(bool keep) {
    using namespace home_board;
    if (!he.held) {
        return;
    }
    const auto target = he.held->target;
    he.held.reset();
    if (target == "settings" && !he.by_key && he.armed && he.finger_y >= tray) {
        keep = false; // the bin does not take it: it springs back
        haptics.play(Haptic::Error);
    }
    if (!keep) {
        preferences.home_tiles = he.before;
        home_present.reset();
        home_editor_select(target);
        return;
    }
    if (home_board_slot(target) < 0) {
        if (!he.from_tray) {
            home_puff(he.finger_x, he.finger_y);
            haptics.play(Haptic::Off);
            emit_sound(MenuCue::Disable);
        }
    } else {
        if (!he.by_key) { // it lands from the finger
            auto& seat = he.seats[target] = around(he.finger_x, he.finger_y);
            seat.second += he.scroll;
        }
        he.landed = target;
        he.landed_at = s.GetTicks();
        haptics.play(Haptic::Select);
        emit_sound(MenuCue::Confirm);
    }
    if (he.before.empty()) { // put back where it was: still the theme's own order
        const auto shown = home_board_pins();
        auto edited = std::exchange(preferences.home_tiles, {});
        if (!same_pins(shown, home_board_pins())) {
            preferences.home_tiles = std::move(edited);
        }
    }
    home_edit_done(target);
}

void App::home_puff(int x, int y) {
    he.puff_x = x;
    he.puff_y = y;
    he.puff_at = std::max<Uint32>(1, s.GetTicks());
}

// Every change comes by here once (home_edit_done), so each one can be undone.
void App::home_editor_changed() {
    if (!he.open) {
        return;
    }
    const auto& now = preferences.home_tiles;
    if (!same_pins(now, he.saved)) {
        he.undo.push_back(std::exchange(he.saved, now));
        if (he.undo.size() > 50) {
            he.undo.erase(he.undo.begin());
        }
    }
    he.revision++;
    he.scroll_to = home_board_reveal(int(home_position()));
}

void App::home_editor_button(int button) {
    he.in_tray = false;
    if (button == 0 && !he.undo.empty()) {
        const auto target = home_target(home_selected);
        preferences.home_tiles = he.saved = he.undo.back();
        he.undo.pop_back();
        home_edit_done(target);
        haptics.play(Haptic::Back);
        emit_sound(MenuCue::Back);
    } else if (button == 1 && !preferences.home_tiles.empty()) { // no question first: Undo is right beside it
        preferences.home_tiles.clear();
        home_edit_done();
        haptics.play(Haptic::Save);
        emit_sound(MenuCue::Save);
    } else if (button == 2) {
        begin_edit(21);
    } else if (button == 3) {
        home_editor_close();
    }
    dirty = true;
}

// ---- The tray ------------------------------------------------------------------------------------------------------

void App::home_tray_open(int tab) {
    he.tab = (tab + 5) % 5;
    he.source = home_tray_source();
    he.items.clear();
    he.slide = he.slide_speed = 0;
    he.item = 0;
    auto add_game = [&](const Game& game) {
        if (!game.demo && !game.path.empty()) {
            he.items.push_back({"game:" + game.path.string(), "", game.system, game.title});
        }
    };
    auto app = [](const Game& game) {
        return game.system == "ports" || game.system == "apps" || game.system == "android";
    };
    if (he.tab == 0) {
        std::for_each(summary.recent_games.begin(), summary.recent_games.end(), add_game);
    } else if (he.tab == 1 || he.tab == 3) {
        if (he.tab == 3) {
            std::vector<size_t> own{1, 2, 3, last_played_tile};
            const auto apps = home_apps();
            own.insert(own.end(), apps.begin(), apps.end());
            for (size_t tile : own) {
                he.items.push_back({home_target(tile), "", "", ""});
            }
            for (const char* shelf : {"ports", "apps", "android"}) {
                if (const auto& entry = pinned_entry(shelf)) {
                    add_game(*entry);
                }
            }
        }
        std::vector<std::pair<std::string, const Game*>> sorted;
        for (const auto& game : all_games) {
            if (app(game) == (he.tab == 3)) {
                sorted.emplace_back(lower(library_title(game.title)), &game);
            }
        }
        std::stable_sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        for (const auto& entry : sorted) {
            add_game(*entry.second);
        }
    } else if (he.tab == 2) {
        for (const auto& id : listed_systems) {
            he.items.push_back({"system:" + id, "", "", ""});
        }
    } else {
        for (int id : section_order) {
            he.items.push_back({"page:" + std::to_string(id), "", "", ""});
            if (id == 2) {
                he.items.push_back({"page:7", "", "", ""}); // Statistics has no Settings row of its own
            }
        }
    }
    dirty = true;
}

// Changes when the tray's games, systems or recents do.
std::string App::home_tray_source() const {
    return std::to_string(library_revision) + '|' + std::to_string(library_ready) + std::to_string(visibility_loading) +
           std::to_string(summary_ready) + '|' + std::to_string(summary.recent_games.size());
}

// The card was read, or a rule changed, with the editor open: the same page of the tray, filled again.
void App::home_tray_refresh() {
    const double slide = he.slide;
    const int item = he.item;
    home_tray_open(he.tab);
    he.slide = std::clamp(slide, 0.0, home_tray_limit());
    he.item = std::clamp(item, 0, std::max(0, int(he.items.size()) + home_tray_lead() - 1));
}

// A long library starts with a way to look a game up.
int App::home_tray_lead() const {
    return he.tab == 1 && he.items.size() > 8 ? 1 : 0;
}

double App::home_tray_limit() const {
    return std::max(0, (int(he.items.size()) + home_tray_lead()) * home_board::pitch + 16 - 640);
}

// A tap: on to the end of Home, flying there from the tray. What is on Home already is only pointed out.
void App::home_tray_tap(int place) {
    using namespace home_board;
    const int item = place - home_tray_lead();
    if (item < 0) {
        home_add_game();
        return;
    }
    if (item >= int(he.items.size())) {
        return;
    }
    const auto pin = he.items[size_t(item)];
    if (const int slot = home_board_slot(pin.target); slot >= 0) {
        home_editor_select(pin.target);
        he.scroll_to = home_board_reveal(slot);
        he.landed = pin.target;
        he.landed_at = s.GetTicks();
        emit_sound(MenuCue::Navigate);
        return;
    }
    if (!pin.valid()) {
        notify("This name cannot be shown on Home.");
        return;
    }
    he.seats[pin.target] = {8 + place * pitch - he.slide - (cell_w - pitch) / 2.0, strip - board_y + he.scroll};
    home_place(pin, int(home_board_pins().size()));
    he.landed = pin.target;
    he.landed_at = s.GetTicks();
    home_edit_done(pin.target);
    haptics.play(Haptic::Favourite);
    emit_sound(MenuCue::Favourite);
}

// ---- Buttons -------------------------------------------------------------------------------------------------------

void App::home_editor_action(int code) {
    using namespace home_board;
    last_activity = s.GetTicks();
    dirty = true;
    if (he.held && !he.by_key) {
        return; // the finger has it
    }
    const auto pins = home_board_pins();
    const int count = int(pins.size()), at = int(home_position());
    if (code == 4 || code == 7) {
        return home_editor_close();
    }
    if (he.held) {
        const int to = code == 0   ? at - 1
                       : code == 1 ? at + 1
                       : code == 8 ? at - columns
                       : code == 9 ? std::min(at + columns, count - 1)
                                   : at;
        if (code == 2 || code == 3) {
            home_drop(code == 2);
        } else if (to >= 0 && to < count && to != at) {
            home_place(*he.held, to);
            he.scroll_to = home_board_reveal(to);
            haptics.play(Haptic::Tick);
            emit_sound(MenuCue::Navigate);
        }
        return;
    }
    if (code == 13 || code == 14 || code == 15 || code == 16) {
        home_tray_open(he.tab + (code == 13 || code == 15 ? -1 : 1));
        he.in_tray = true;
        emit_sound(MenuCue::Navigate);
        return;
    }
    if (he.in_tray) {
        const int places = int(he.items.size()) + home_tray_lead();
        if (code == 0 || code == 1) {
            he.item = std::clamp(he.item + (code ? 1 : -1), 0, std::max(0, places - 1));
            he.slide_speed = 0;
            he.slide =
                std::clamp(std::clamp(he.slide, double((he.item + 1) * pitch + 16 - 640), double(he.item * pitch)), 0.0,
                           home_tray_limit());
            emit_sound(MenuCue::Navigate);
        } else if (code == 8 || code == 3) {
            he.in_tray = false;
            emit_sound(MenuCue::Navigate);
        } else if (code == 2) {
            home_tray_tap(he.item);
        }
        return;
    }
    if (code == 0 || code == 1 || code == 8 || code == 9) {
        const int to = code == 0 ? at - 1 : code == 1 ? at + 1 : code == 8 ? at - columns : at + columns;
        if (code == 9 && at / columns == (count - 1) / columns) {
            he.in_tray = true;
        } else if (to >= 0) {
            home_editor_select(pins[size_t(std::min(to, count - 1))].target);
            he.scroll_to = home_board_reveal(int(home_position()));
        }
        emit_sound(MenuCue::Navigate);
    } else if (code == 2) {
        he.by_key = true;
        home_lift(home_target(home_selected));
    } else if (code == 3) {
        home_editor_close();
    } else if (code == 11) {
        home_editor_remove(home_target(home_selected));
    } else if (code == 12) {
        home_editor_button(2);
    }
}

void App::home_editor_remove(const std::string& target) {
    using namespace home_board;
    if (target == "settings") {
        notify("Settings always stays on Home");
        return;
    }
    const int slot = home_board_slot(target);
    home_puff(slot_x(slot) + cell_w / 2, int(board_y + slot_y(slot) - he.scroll) + cell_h / 2);
    he.seats.erase(target);
    home_remove(target);
    haptics.play(Haptic::Off);
    emit_sound(MenuCue::Disable);
}

// ---- Touch ---------------------------------------------------------------------------------------------------------

void App::home_editor_press(int x, int y) {
    using namespace home_board;
    using Touch = HomeEditor::Touch;
    last_activity = s.GetTicks();
    if (he.held) {
        home_drop(true); // one picked up with A
    }
    he.by_key = false;
    he.touch = Touch::None;
    he.pressed.clear();
    he.press_x = he.finger_x = x;
    he.press_y = he.finger_y = y;
    he.slide_from = he.slide;
    he.scroll_from = he.scroll;
    he.slide_speed = 0;
    he.finger.reset();
    he.finger.add(pointer_at, x);
    const std::array<SDL_Rect, 4> buttons{undo, reset, name, done};
    for (int i = 0; i < 4; i++) {
        if (point_in(buttons[size_t(i)], x, y)) {
            he.touch = Touch::Button;
            he.button = i;
        }
    }
    if (y >= board_y && y < board_y + height) {
        const int slot =
            int((y - board_y + he.scroll) / cell_h) * columns + std::clamp((x - left) / cell_w, 0, columns - 1);
        const auto pins = home_board_pins();
        he.touch = Touch::Board;
        if (slot < int(pins.size())) {
            he.touch = Touch::Tile;
            he.pressed = pins[size_t(slot)].target;
        }
    } else if (y >= tabs - 6 && y < strip - 4) {
        he.touch = Touch::Tab;
    } else if (y >= strip - 4 && y < strip + strip_h) {
        he.touch = Touch::Strip;
        he.button = int((x - 8 + he.slide) / pitch);
    }
    dirty = true;
}

void App::home_editor_drag(int x, int y) {
    using Touch = HomeEditor::Touch;
    he.finger_x = x;
    he.finger_y = y;
    last_activity = s.GetTicks();
    dirty = true;
    if (he.held) {
        return home_hover();
    }
    const int dx = x - he.press_x, dy = y - he.press_y;
    if (he.touch == Touch::Tile && std::max(std::abs(dx), std::abs(dy)) > 10) {
        // A quick push up or down on a long board scrolls it; anything else takes the tile along.
        if (home_board_limit() > 0 && std::abs(dy) > 2 * std::abs(dx) && last_activity - pointer_at < 110) {
            he.touch = Touch::Board;
        } else {
            home_lift(he.pressed);
            return home_hover();
        }
    }
    if (he.touch == Touch::Board) {
        he.scroll = he.scroll_to = std::clamp(he.scroll_from - dy, 0.0, home_board_limit());
    } else if (he.touch == Touch::Strip && he.button - home_tray_lead() >= 0 &&
               he.button - home_tray_lead() < int(he.items.size()) && dy < -14 && -dy > std::abs(dx)) {
        home_lift_tray(he.button - home_tray_lead());
        home_hover();
    } else if (he.touch == Touch::Strip && std::abs(dx) > 10) {
        he.touch = Touch::Slide;
    }
    if (he.touch == Touch::Slide) {
        he.finger.add(last_activity, x);
        he.slide = std::clamp(he.slide_from - dx, 0.0, home_tray_limit());
    }
}

void App::home_editor_release(int x, int y) {
    using namespace home_board;
    using Touch = HomeEditor::Touch;
    const auto touch = std::exchange(he.touch, Touch::None);
    dirty = true;
    if (he.held) {
        return home_drop(true);
    }
    if (touch == Touch::Slide) {
        he.slide_speed = std::clamp(-he.finger.estimate(s.GetTicks()), -5.0, 5.0);
        return;
    }
    if (std::abs(x - he.press_x) > 14 || std::abs(y - he.press_y) > 14) {
        return;
    }
    if (touch == Touch::Button) {
        home_editor_button(he.button);
    } else if (touch == Touch::Tab) {
        const int tab = std::clamp((x - 8) * 5 / 624, 0, 4);
        he.in_tray = false;
        home_tray_open(tab);
        emit_sound(MenuCue::Navigate);
    } else if (touch == Touch::Strip) {
        he.in_tray = false;
        home_tray_tap(he.button);
    } else if (touch == Touch::Tile) {
        he.in_tray = false;
        const int slot = home_board_slot(he.pressed);
        const int bx = slot_x(slot), by = int(board_y + slot_y(slot) - he.scroll);
        if (he.pressed != "settings" && x < bx + 40 && y < by + 40) {
            home_editor_remove(he.pressed);
        } else {
            home_editor_select(he.pressed);
            emit_sound(MenuCue::Navigate);
        }
    }
}

// ---- Motion --------------------------------------------------------------------------------------------------------

void App::home_editor_tick(Uint32 now) {
    using namespace home_board;
    using Touch = HomeEditor::Touch;
    if (!he.open) {
        return;
    }
    if (!home_editing()) {
        if (settings.page != Page::Keyboard) { // renaming comes back here
            home_drop(true);
            he = {};
        }
        return;
    }
    if (!pointer_down && he.touch != Touch::None) { // the finger was lost without a release
        he.touch = Touch::None;
        if (!he.by_key) {
            home_drop(true);
        }
    }
    if (he.touch == Touch::None && !he.held && he.source != home_tray_source()) {
        home_tray_refresh();
    }
    const double dt = std::min(50.0, double(now - he.ticked_at));
    he.ticked_at = now;
    const double ease = preferences.animations ? 1 - std::exp(-dt / 62) : 1;
    bool moving = now - he.opened_at < 260 || (he.puff_at && now - he.puff_at < 420) ||
                  (he.landed_at && now - he.landed_at < 340);
    if (he.touch == Touch::Tile && !he.held && now - pointer_at >= 170) {
        home_lift(he.pressed);
    } else if (he.touch == Touch::Strip && !he.held && now - pointer_at >= 260) {
        const int item = he.button - home_tray_lead();
        if (item >= 0 && item < int(he.items.size())) {
            home_lift_tray(item);
        }
    }
    if (he.held && !he.by_key && he.armed && he.finger_y < tray) { // held near an end, the board comes along
        const double pull = he.finger_y < board_y + 26 ? -1 : he.finger_y > board_y + height - 26 ? 1 : 0;
        if (pull != 0) {
            const double to = std::clamp(he.scroll + pull * dt * .32, 0.0, home_board_limit());
            if (to != he.scroll) {
                he.scroll = he.scroll_to = to;
                moving = true;
                home_hover();
            }
        }
    }
    he.scroll_to = std::clamp(he.scroll_to, 0.0, home_board_limit());
    if (std::abs(he.scroll_to - he.scroll) > .5) {
        he.scroll += (he.scroll_to - he.scroll) * ease;
        moving = true;
    } else {
        he.scroll = he.scroll_to;
    }
    if (std::abs(he.slide_speed) > .02) {
        he.slide = std::clamp(he.slide + he.slide_speed * dt, 0.0, home_tray_limit());
        he.slide_speed *= std::exp(-dt * .0035);
        moving = true;
    }
    int slot = 0;
    for (const auto& pin : home_board_pins()) {
        const double x = slot_x(slot), y = slot_y(slot);
        auto [seat, fresh] = he.seats.try_emplace(pin.target, x, y);
        if (std::abs(seat->second.first - x) + std::abs(seat->second.second - y) > .7) {
            seat->second.first += (x - seat->second.first) * ease;
            seat->second.second += (y - seat->second.second) * ease;
            moving = true;
        } else {
            seat->second = {x, y};
        }
        slot++;
    }
    // The tiles wobble while they can be moved, but not for ever.
    const bool wobble = preferences.animations && now - last_activity < 15000 && now - he.drawn_at >= 33;
    if (moving || wobble) {
        he.drawn_at = now;
        dirty = true;
    }
}

// ---- Drawing -------------------------------------------------------------------------------------------------------

std::string App::home_pin_title(const HomePin& pin) {
    if (!pin.name.empty()) {
        return pin.name;
    }
    if (pin.target.rfind("game:", 0) == 0) {
        return library_title(pin.title);
    }
    const auto id = home_tile_id(pin);
    return id ? locale.text(category_title(*id)) : "";
}

void App::home_pin_icon(SDL_Renderer* r, const HomePin& pin, int x, int y, int size) {
    if (pin.target.rfind("game:", 0) == 0) {
        const Game game{pin.title, fs::path(pin.target.substr(5)), false, pin.system};
        request_icon(r, game);
        game_icon(r, game, x, y, size);
    } else if (const auto id = home_tile_id(pin)) {
        category_icon(r, *id, x, y, size);
    }
}

void App::home_card(SDL_Renderer* r, const HomePin& pin, SDL_Rect b, int icon, bool lifted, bool selected) {
    if (lifted) {
        for (int i = 10; i > 0; i -= 2) {
            alpha_round(r, b.x - i / 2, b.y + 8 - i / 2, b.w + i, b.h + i, card_radius + i / 2, {0, 0, 0}, 16);
        }
    }
    round_rect(r, b.x, b.y + 2, b.w, b.h, card_radius, "slot");
    round_rect(r, b.x, b.y, b.w, b.h, card_radius, lifted || selected ? "accent" : "line");
    const int edge = lifted || selected ? 3 : 1;
    round_rect(r, b.x + edge, b.y + edge, b.w - 2 * edge, b.h - 2 * edge, card_radius - edge, "panel");
    home_pin_icon(r, pin, b.x + (b.w - icon) / 2, b.y + 11, icon);
    const auto title = home_pin_title(pin);
    const int w = std::min(b.w - 12, label_width(title, 15, false));
    raw_label(r, title, b.x + (b.w - w) / 2, centred_label_y(title, 15, b.y + (b.h + 11 + icon) / 2), 15, "ink",
              b.w - 12);
}

// The upper screen: Home itself, as the theme draws it on the lower one.
void App::home_editor_top(SDL_Renderer* r, int y) {
    const bool down = std::exchange(pointer_down, false);
    const bool opened = std::exchange(picker_open, false);
    he.preview = true;
    bottom(r, y);
    he.preview = false;
    picker_open = opened;
    pointer_down = down;
}

void App::home_editor_bottom(SDL_Renderer* r, int y) {
    using namespace home_board;
    using Touch = HomeEditor::Touch;
    const Uint32 now = s.GetTicks();
    const double shown = preferences.animations ? std::min(1.0, (now - he.opened_at) / 240.0) : 1;
    const int rise = int(std::lround(176 * std::pow(1 - shown, 3)));
    rect(r, 0, y, 640, 480, "background");
    for (int dy = board_y + 12; dy < tray; dy += 24) {
        for (int dx = 20; dx < 640; dx += 24) {
            rect(r, dx, y + dy, 2, 2, "slot");
        }
    }

    // The board
    const auto pins = home_board_pins();
    const SDL_Rect clip{0, y + board_y - 4, 640, height + 4};
    s.RenderSetClipRect(r, &clip);
    int slot = 0;
    for (const auto& pin : pins) {
        const bool held = he.held && he.held->target == pin.target;
        const double home_x = slot_x(slot), home_y = slot_y(slot);
        if (held && !he.by_key) { // its place, waiting
            const SDL_Rect b{int(home_x) + 6, int(y + board_y + home_y - he.scroll) + 6, cell_w - 12, cell_h - 12};
            round_rect(r, b.x, b.y, b.w, b.h, card_radius, "accent");
            round_rect(r, b.x + 2, b.y + 2, b.w - 4, b.h - 4, card_radius - 2, "background");
            alpha_round(r, b.x + 2, b.y + 2, b.w - 4, b.h - 4, card_radius - 2, theme.at("accent"), 34);
            slot++;
            continue;
        }
        const auto found = he.seats.find(pin.target);
        double x = found == he.seats.end() ? home_x : found->second.first;
        double top_y = (found == he.seats.end() ? home_y : found->second.second) - he.scroll;
        if (preferences.animations && !(held && he.by_key)) {
            const double phase = now * .0115 + slot * 2.1;
            x += std::sin(phase) * 1.3;
            top_y += std::cos(phase * 1.17) * 1.3;
        }
        SDL_Rect b{int(std::lround(x)) + 6, int(std::lround(y + board_y + top_y)) + 6, cell_w - 12, cell_h - 12};
        if (he.landed == pin.target && now - he.landed_at < 320 && preferences.animations) {
            const int pop = int(6 * std::sin((now - he.landed_at) / 320.0 * 3.14159));
            b = {b.x - pop, b.y - pop, b.w + 2 * pop, b.h + 2 * pop};
        }
        if (held) {
            b.y -= 6;
        }
        const bool selected = !he.in_tray && home_target(home_selected) == pin.target;
        home_card(r, pin, b, 50, held, selected);
        if (pin.target != "settings" && !he.held) {
            round_rect(r, b.x - 5, b.y - 5, 26, 26, 13, "background");
            round_rect(r, b.x - 3, b.y - 3, 22, 22, 11, "muted");
            rect(r, b.x + 3, b.y + 7, 10, 3, "panel");
        }
        slot++;
    }
    s.RenderSetClipRect(r, nullptr);
    if (const double limit = home_board_limit(); limit > 0) {
        const int bar = int(height * height / (height + limit));
        round_rect(r, 632, y + board_y + int((height - bar) * he.scroll / limit), 4, bar, 2, "muted");
    }

    // The bar over it
    rect(r, 0, y, 640, board_y - 4, "background");
    const bool can_undo = !he.undo.empty(), can_reset = !preferences.home_tiles.empty();
    auto pressed = [&](int i) {
        return pointer_down && he.touch == Touch::Button && he.button == i;
    };
    auto button = [&](SDL_Rect b, int i, SettingsIcon icon, bool on) {
        raised_pill(r, b.x, y + b.y, b.w, b.h, control_radius, theme.at("panel"), pressed(i) && on ? 1 : 0, true,
                    false);
        draw_settings_icon(s, r, icon, b.x + b.w / 2, y + b.y + b.h / 2 + (pressed(i) && on ? 2 : 0), 24,
                           theme.at(on ? "accent" : "line"));
    };
    button(undo, 0, SettingsIcon::Back, can_undo);
    button(reset, 1, SettingsIcon::Refresh, can_reset);
    raised_pill(r, name.x, y + name.y, name.w, name.h, control_radius, theme.at("panel"), pressed(2) ? 1 : 0, true,
                false);
    {
        const auto title = locale.text(category_title(home_selected));
        const int sink = pressed(2) ? 2 : 0, w = std::min(name.w - 70, label_width(title, 20, false));
        const int x = name.x + (name.w - w - 28) / 2, cy = y + name.y + name.h / 2 + sink;
        raw_label(r, title, x, centred_label_y(title, 20, cy), 20, "ink", name.w - 70);
        draw_settings_icon(s, r, SettingsIcon::Type, x + w + 20, cy, 20, theme.at("muted"));
    }
    raised_pill(r, done.x, y + done.y, done.w, done.h, control_radius, theme.at("accent"), pressed(3) ? 1 : 0);
    {
        const auto title = locale.text("Done");
        const int w = std::min(done.w - 16, label_width(title, 20, false));
        raw_label(r, title, done.x + (done.w - w) / 2,
                  centred_label_y(title, 20, y + done.y + done.h / 2 + (pressed(3) ? 2 : 0)), 20, "on_accent",
                  done.w - 16);
    }

    // The tray, or the bin while a finger holds a tile
    const int ty = y + rise;
    rect(r, 0, ty + tray, 640, 480 - tray - rise, "panel");
    rect(r, 0, ty + tray, 640, 1, "line");
    if (he.held && !he.by_key) {
        const bool over = he.armed && he.finger_y >= tray, fixed = he.held->target == "settings";
        const Color ink = theme.at(over && !fixed ? "on_accent" : "muted");
        const SDL_Rect b{16, ty + tray + 14, 608, 148};
        round_rect(r, b.x, b.y, b.w, b.h, card_radius, over && !fixed ? "accent" : "line");
        if (!over || fixed) {
            round_rect(r, b.x + 2, b.y + 2, b.w - 4, b.h - 4, card_radius - 2, "background");
        }
        draw_settings_icon(s, r,
                           fixed          ? SettingsIcon::Home
                           : he.from_tray ? SettingsIcon::Back
                                          : SettingsIcon::Trash,
                           320, b.y + 54, over && !fixed ? 60 : 48, ink);
        const auto text = locale.text(fixed          ? "Settings always stays on Home"
                                      : he.from_tray ? "Drag it up to Home"
                                                     : "Drop here to remove");
        const int w = std::min(560, label_width(text, 20, false));
        raw_label_colour(r, text, 320 - w / 2, centred_label_y(text, 20, b.y + 114), 20, ink, 560);
    } else {
        static constexpr std::array<const char*, 5> names = {"Recents", "Games", "Systems", "Apps", "Settings"};
        for (int i = 0; i < 5; i++) {
            const SDL_Rect b{8 + i * 125, ty + tabs, 121, tab_h};
            const bool on = i == he.tab;
            round_rect(r, b.x, b.y, b.w, b.h, control_radius, on ? "accent" : "slot");
            const auto title = locale.text(names[size_t(i)]);
            const int w = std::min(b.w - 12, label_width(title, 17, false));
            raw_label(r, title, b.x + (b.w - w) / 2, centred_label_y(title, 17, b.y + b.h / 2), 17,
                      on ? "on_accent" : "ink", b.w - 12);
        }
        std::set<std::string> there;
        for (const auto& pin : pins) {
            there.insert(pin.target);
        }
        const int lead = home_tray_lead(), places = int(he.items.size()) + lead;
        const int first = std::max(0, int(he.slide / pitch)), last = std::min(places, first + 640 / pitch + 2);
        for (int i = first; i < last; i++) {
            const SDL_Rect b{int(8 + i * pitch - he.slide), ty + strip, pitch - 8, strip_h - 6};
            const bool selected = he.in_tray && he.item == i;
            if (i < lead) {
                round_rect(r, b.x, b.y, b.w, b.h, card_radius, selected ? "accent" : "line");
                round_rect(r, b.x + 2, b.y + 2, b.w - 4, b.h - 4, card_radius - 2, "background");
                round_rect(r, b.x + 33, b.y + 15, 30, 30, 15, "accent");
                round_rect(r, b.x + 38, b.y + 20, 20, 20, 10, "background");
                for (int d = 0; d < 12; d++) {
                    rect(r, b.x + 57 + d, b.y + 39 + d, 5, 5, "accent");
                }
                const auto title = locale.text("Search");
                const int w = std::min(b.w - 10, label_width(title, 15, false));
                raw_label(r, title, b.x + (b.w - w) / 2, centred_label_y(title, 15, b.y + 71), 15, "ink", b.w - 10);
                continue;
            }
            const auto& pin = he.items[size_t(i - lead)];
            home_card(r, pin, b, 44, false, selected);
            if (there.count(pin.target)) {
                alpha_round(r, b.x + 3, b.y + 3, b.w - 6, b.h - 6, card_radius - 3, theme.at("panel"), 150);
                round_rect(r, b.x + b.w - 24, b.y - 3, 26, 26, 13, "panel");
                round_rect(r, b.x + b.w - 22, b.y - 1, 22, 22, 11, "accent");
                check_mark(r, b.x + b.w - 11, b.y + 10, theme.at("on_accent"));
            }
        }
        if (!places) {
            const auto text = locale.text(!library_ready ? "Preparing your cartridges…"
                                          : he.tab == 0  ? "Nothing played yet"
                                                         : "No games yet");
            const int w = std::min(600, label_width(text, 18, false));
            raw_label(r, text, 320 - w / 2, centred_label_y(text, 18, ty + strip + strip_h / 2), 18, "muted", 600);
        }
        std::vector<KeyHint> hints;
        if (he.held) {
            hints = {{"A", "Put down"}, {"B", "Cancel"}};
        } else if (he.in_tray) {
            hints = {{"A", "Add"}, {"L", ""}, {"R", "Next"}, {"B", "Back"}};
        } else {
            hints = {{"A", "Move"}, {"X", "Remove"}, {"Y", "Rename"}, {"B", "Done"}};
        }
        key_hints(r, 320, ty + 462, hints, 0, 16, 620);
    }

    if (he.puff_at && now - he.puff_at < 400 && preferences.animations) {
        const double t = (now - he.puff_at) / 400.0;
        for (int i = 0; i < 10; i++) {
            const double turn = i * .6283 + .3, far = (i % 2 ? 66 : 44) * (1 - std::pow(1 - t, 3));
            const int d = std::max(2, int((i % 2 ? 12 : 18) * (1 - t)));
            alpha_round(r, he.puff_x + int(std::cos(turn) * far) - d / 2,
                        y + he.puff_y + int(std::sin(turn) * far) - d / 2, d, d, d / 2,
                        theme.at(i % 3 ? "accent" : "muted"), int(230 * (1 - t)));
        }
    }
    if (he.held && !he.by_key) {
        const SDL_Rect b{he.finger_x - 62, y + he.finger_y - 66, 124, 108};
        const SDL_Rect panel{0, y, 640, 480};
        s.RenderSetClipRect(r, &panel);
        home_card(r, *he.held, b, 58, true, true);
        s.RenderSetClipRect(r, nullptr);
    }
    if (picker_open || picker_closing()) {
        render_picker(r, y);
    }
}
