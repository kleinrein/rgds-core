#pragma once
// Game options > Updates & mods (a 3DS game): what lies on the card for it, each with a switch, and Add files.
// The files are found by platform/ctr_content.hpp, on a worker: a card just put in can take a while. What is on is
// kept in the player's folder for the game (addons.ini, differences only), and the runtime reads it at the start.
// Members of App in main.cpp; included once, right after the class.

// Game options' 3DS rows depend on files; they are looked at once, as the page opens.
void App::ctr_options_opened() {
    engine_3ds_features.clear();
    addons_row = engine_row = -1;
    if (o.game_menu || !other_system_selected() || model.games[model.selected].system != "3ds") {
        return;
    }
    const auto& game = model.games[model.selected];
    int row = game_options_base() - 1;
    const bool content = engine_3ds_has("content");
    if (!content || game_preferences.engine_3ds >= 0 || pocket_native_build(game.path)) {
        engine_row = row++;
    }
    if (content) {
        addons_row = row;
        read_addons(game);
    }
}

// What the installed 3DS engine can do (its features file); an older one lacks some of it.
bool App::engine_3ds_has(const std::string& feature) const {
    const auto found = engine_3ds_features.find(feature);
    if (found != engine_3ds_features.end()) {
        return found->second;
    }
    const auto folder = ctr_content::engine_folder();
    return engine_3ds_features[feature] = folder && ctr_content::engine_has(*folder, feature);
}

void App::read_addons(const Game& game) {
    if (addons_game.path != game.path) {
        addons_found = {};
        addon_rows.clear();
    }
    addons_game = game;
    addons_choices = ctr_content::read_choices(library_cache.player_folder(game) / "addons.ini");
    addon_reader.request(game.path, o.data / "cache/3ds-content.tsv");
}

void App::poll_addons() {
    auto found = addon_reader.poll();
    if (!found) {
        return;
    }
    const bool here = settings.page == Page::GameAddons && !addon_rows.empty();
    const std::string focused = here ? addon_rows[size_t(settings.focus)].name : "";
    addons_found = std::move(*found);
    addon_rows.clear();
    if (addons_found.update) {
        addon_rows.push_back({AddonRow::Update, "Game update"});
    }
    if (!addons_found.extra.empty()) {
        addon_rows.push_back({AddonRow::Extra, "Extra content"});
    }
    for (const auto& mod : addons_found.mods) {
        addon_rows.push_back({AddonRow::Mod, mod.name, mod.fault});
    }
    for (const auto& cia : addons_found.unusable) {
        addon_rows.push_back({cia.kind == ctr_content::Kind::Update ? AddonRow::Update : AddonRow::Extra,
                              cia.path.filename().string(), cia.fault});
    }
    addon_rows.push_back({AddonRow::Add, "Add files"});
    if (here) { // new files must not move the focus to another row
        const auto row = std::find_if(addon_rows.begin(), addon_rows.end(),
                                      [&](const AddonRow& candidate) { return candidate.name == focused; });
        settings.focus = row == addon_rows.end() ? 0 : int(row - addon_rows.begin());
    }
    dirty = true;
}

// A mod's or a file's own name is data; the other rows' names are texts.
bool App::addon_named(const AddonRow& row) {
    return row.kind == AddonRow::Mod || row.fault != ctr_content::Fault::None;
}

bool App::addon_on(const AddonRow& row) const {
    return row.kind == AddonRow::Update  ? addons_choices.update
           : row.kind == AddonRow::Extra ? addons_choices.extra
                                         : addons_choices.mods_on.count(row.name) > 0;
}

// The Game options row: what is on.
std::string App::addons_value() {
    if (addon_rows.empty()) {
        return ""; // still looking
    }
    const auto set = ctr_content::choose(addons_found, addons_choices);
    std::vector<std::string> on;
    if (set.update) {
        on.push_back("Game update");
    }
    if (!set.extra.empty()) {
        on.push_back("Extra content");
    }
    if (!set.mods.empty()) {
        on.push_back(set.mods.size() == 1 ? "1 mod" : std::to_string(set.mods.size()) + " mods");
    }
    if (on.empty()) {
        return addon_rows.size() == 1 ? "None" : "Off";
    }
    std::string text;
    for (const auto& part : on) {
        text += (text.empty() ? "" : " · ") + locale.text(part);
    }
    return text;
}

void App::addons_option_row(SDL_Renderer* r, int y, int i) {
    const auto value = addons_value();
    const bool fits = label_width(value, 18, false) <= 178; // the value's pill; a longer list goes under the title
    list_row(r, y, i, "Updates & mods", fits ? value : "", true, nullptr, false, fits ? "" : value);
}

void App::open_addons() {
    settings.page = Page::GameAddons;
    settings.focus = 0;
    list_scroll = 0;
    status.clear();
    dirty = true;
}

void App::addons_row_draw(SDL_Renderer* r, int y, int i) {
    const auto& row = addon_rows[size_t(i)];
    const std::string title = addon_named(row) ? row.name : locale.text(row.name);
    if (row.kind == AddonRow::Add) {
        list_row(r, y, i, title);
    } else if (row.fault != ctr_content::Fault::None) {
        list_row(r, y, i, title, "Can't be used", false);
    } else {
        list_row(r, y, i, title, addon_on(row) ? "On" : "Off");
    }
}

SettingsIcon App::addons_row_icon(int i) const {
    const auto kind = addon_rows[size_t(i)].kind;
    return kind == AddonRow::Update  ? SettingsIcon::Load
           : kind == AddonRow::Extra ? SettingsIcon::Cartridge
           : kind == AddonRow::Mod   ? SettingsIcon::Spark
                                     : SettingsIcon::Folder;
}

// The upper screen's title: a mod's or a file's name in full, for a list row may cut it.
std::string App::addons_heading() {
    if (addon_rows.empty()) {
        return "Updates & mods";
    }
    const auto& row = addon_rows[size_t(std::clamp(settings.focus, 0, int(addon_rows.size()) - 1))];
    if (!addon_named(row)) {
        return "Updates & mods";
    }
    std::string name = row.name;
    for (size_t keep = name.size(); keep && label_width(name, 24, false) > 540;) { // it has one line there
        do {
            --keep;
        } while (keep && (static_cast<unsigned char>(row.name[keep]) & 0xc0) == 0x80); // whole characters
        name = row.name.substr(0, keep) + "…";
    }
    return name;
}

// The upper screen: what the focused row is.
std::string App::addons_tip() const {
    using ctr_content::Fault;
    if (addon_rows.empty()) {
        return "Loading…";
    }
    const auto& row = addon_rows[size_t(std::clamp(settings.focus, 0, int(addon_rows.size()) - 1))];
    if (row.kind == AddonRow::Add) {
        return "Send an update, extra content or a mod for this game from your phone, or put it on the card.";
    }
    if (row.fault != Fault::None) {
        return addon_fault_text(row.fault == Fault::Encrypted ? "encrypted"
                                : row.fault == Fault::Broken  ? "broken"
                                                              : "empty");
    }
    if (row.kind == AddonRow::Update) {
        return addons_choices.update ? "Fixes and changes the maker released after the game."
                                     : "Saves made with the update may not work without it.";
    }
    return row.kind == AddonRow::Extra ? "Extra levels, characters or items made for this game."
                                       : "A change made by fans. Turn it off if the game acts up.";
}

std::string App::addon_fault_text(const std::string& fault) {
    return fault == "encrypted" ? "This file is encrypted. Copy the decrypted file instead."
           : fault == "broken"  ? "This file is damaged. Copy it again."
           : fault == "empty"   ? "There is nothing in this mod the game can use."
           : fault == "nospace" ? "Not enough space on the card."
                                : "";
}

void App::addons_action(int code) {
    dirty = true;
    if (code == 3) {
        settings.page = Page::GameOptions;
        settings.focus = addons_row;
        return;
    }
    if (addon_rows.empty()) {
        return;
    }
    if (code == 8 || code == 9) {
        settings.focus = std::clamp(settings.focus + (code == 8 ? -1 : 1), 0, list_count() - 1);
        return;
    }
    const auto row = addon_rows[size_t(settings.focus)];
    const bool choose = code == 2 || code == 4;
    if (row.kind == AddonRow::Add) {
        if (choose && !beam.status.job.empty()) {
            notify("Finish the transfer first");
        } else if (choose) {
            port_files_open(addons_game, true);
        }
        return;
    }
    if (row.fault != ctr_content::Fault::None || (!choose && code != 0 && code != 1)) {
        return;
    }
    const bool on = choose ? !addon_on(row) : code == 1;
    if (on == addon_on(row)) {
        return;
    }
    if (row.kind == AddonRow::Update) {
        addons_choices.update = on;
        nearby.game_ids.erase(addons_game.path.string()); // the update is part of what both handhelds must have
    } else if (row.kind == AddonRow::Extra) {
        addons_choices.extra = on;
    } else if (on) {
        addons_choices.mods_on.insert(row.name);
    } else {
        addons_choices.mods_on.erase(row.name);
    }
    const auto folder = library_cache.player_folder(addons_game);
    std::error_code ec;
    fs::create_directories(folder, ec);
    ctr_content::write_choices(folder / "addons.ini", addons_choices);
    fs::remove(folder / "addons.trying", ec); // the last start stopped with other choices: nothing to ask about
    emit_sound(on ? MenuCue::Enable : MenuCue::Disable);
}

// A file came from a phone or computer (runtime/port_files.py): say what it was. In a session opened from here that is
// this game's unless it says otherwise; from Beam its title finds the game.
void App::addon_arrived(std::map<std::string, std::string>& status) {
    const std::string kind = status["addon"], fault = status["addon_fault"];
    if (kind == "refused" && fault != "wronggame") {
        const auto text = addon_fault_text(fault);
        if (!text.empty()) {
            toast(text, toast::Severity::Warning);
        }
        return;
    }
    const uint64_t title = std::strtoull(status["addon_title"].c_str(), nullptr, 16);
    const uint32_t high = uint32_t(title >> 32), low = uint32_t(title);
    const bool update = kind == "update" || (kind == "refused" && high == ctr_content::UPDATE_HIGH),
               extra = kind == "extra" || (kind == "refused" && high == ctr_content::EXTRA_HIGH);
    if (!update && !extra && kind != "mod" && kind != "refused") {
        return; // codes and games: the page itself says they arrived
    }
    const bool wrong = kind == "refused"; // kept, but for another game than the one it was sent to
    const bool known = !wrong || update || extra || high == ctr_content::GAME_HIGH;
    const Game* game = wrong || port_files_game.path.empty() ? nullptr : &port_files_game;
    for (size_t i = 0; !game && title && known && i < all_games.size(); i++) {
        if (all_games[i].system == "3ds") {
            const auto own = uint32_t(ctr_content::game_title(all_games[i].path));
            if (own && (extra ? own >> 8 == low >> 8 : own == low)) {
                game = &all_games[i];
            }
        }
    }
    nearby.updates.clear();
    if (game) {
        nearby.game_ids.erase(game->path.string());
    }
    const std::string name = game ? library_title(game->title) : "";
    if (wrong) {
        toast(game ? "This file is for another game: " + name : "This file is for another game.",
              toast::Severity::Warning);
    } else if (game) {
        toast(update  ? "Update added to " + name
              : extra ? "Extra content added to " + name
                      : "Mod added to " + name + ". Turn it on in Updates & mods.",
              toast::Severity::Success);
    }
}
