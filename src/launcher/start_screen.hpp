#pragma once
// Library > Starting games: how a game with a checkpoint starts. One choice for every system (preferences.ini
// auto_load, and start=ask), each system's own above it when it has one (system-defaults/<system>.ini start=), and
// Save when you leave (auto_save) beside them. Continue takes the game back to where it was left, Ask each time
// puts the question as it starts, From the start boots it fresh (in-game saves are the game's own and stay).
// The launcher decides and tells the runner (RGDS_FORCE_AUTOLOAD, or RGDS_START_FRESH: runtime/emulators.py).
// Members of App in main.cpp; included once, right after the class.

int App::start_mode(const std::string& system) const {
    const int own = system.empty() ? -1 : system_view(system).start;
    return own >= 0 ? own : global_start();
}

std::string App::start_name(int mode) const {
    return mode == 1 ? "Ask each time" : mode == 2 ? "From the start" : "Continue";
}

// The systems with games on this card, in the library's order (the DS first); not PortMaster or the homebrew shelves,
// whose games keep no checkpoint of this kind.
std::vector<std::string> App::start_systems() const {
    std::vector<std::string> ids;
    for (const auto& id : listed_systems) {
        if (id != "ports" && id != "apps" && id != "homebrew") {
            ids.push_back(id);
        }
    }
    if (ids.empty()) {
        ids.push_back("nds");
    }
    return ids;
}

void App::open_starting_games() {
    system_views.clear(); // another session may have changed a system's file
    settings.page = Page::StartingGames;
    settings.focus = 0;
    status.clear();
    dirty = true;
}

void App::starting_games_action(int code) {
    if (code == 3) {
        back_to(Page::LibraryOptions);
        return;
    }
    if (code == 8 || code == 9) {
        settings.focus = std::clamp(settings.focus + (code == 8 ? -1 : 1), 0, list_count() - 1);
        dirty = true;
        return;
    }
    const bool step = code == 0 || code == 1, choose = code == 2 || code == 4;
    if (!step && !choose) {
        return;
    }
    const int row = settings.focus;
    if (row == 0) {
        auto set = [this](int mode) {
            preferences.auto_load = mode != 2;
            preferences.ask_start = mode == 1;
            remember_appearance();
            dirty = true;
        };
        if (step) {
            set((global_start() + (code == 0 ? 2 : 1)) % 3);
        } else {
            show_picker("When a game starts", {"Continue", "Ask each time", "From the start"}, global_start(), set);
        }
        return;
    }
    if (row == 1) {
        preferences.auto_save = step ? code == 1 : !preferences.auto_save;
        remember_appearance();
        dirty = true;
        return;
    }
    const auto ids = start_systems();
    if (row - 2 >= int(ids.size())) {
        return;
    }
    const std::string system = ids[size_t(row - 2)];
    auto set = [this, system](int own) {
        auto view = system_view(system);
        view.start = own;
        save_system_view(system, view);
    };
    // -1 follows every system's choice; Left/Right step through it and the three.
    const int own = system_view(system).start;
    if (step) {
        set((own + 1 + (code == 0 ? 3 : 1)) % 4 - 1);
        return;
    }
    std::vector<std::string> names = {inherited_label(locale.text(start_name(global_start())))};
    for (int mode = 0; mode < 3; mode++) {
        names.push_back(start_name(mode));
    }
    show_picker(system_info(system).name, names, own + 1, [set](int n) { set(std::clamp(n, 0, 3) - 1); });
}

// Launching a game whose system asks: the question first, if there is a checkpoint to continue; its answer launches.
// True when the question is up (the launch waits for it).
bool App::ask_how_to_start(bool from_home) {
    const int chosen = pending_start;
    pending_start = 0;
    start_choice = 0;
    if (resume_launch || model.games.empty() || launching_core == unsigned(portmaster_core)) {
        return false;
    }
    const auto& game = model.games[model.selected];
    if (game.demo) {
        return false;
    }
    const int mode = chosen ? (chosen == 1 ? 0 : 2) : start_mode(game.system);
    start_choice = mode == 2 ? 2 : 1;
    if (mode != 1) {
        return false;
    }
    std::error_code ec;
    const auto checkpoint =
        library_cache.player_folder(game) / ("auto-" + std::string(core_ids[launching_core]) + ".dss");
    // Nothing to continue, or a Little kid's profile (no questions there): the game starts as it would.
    if (!fs::is_regular_file(checkpoint, ec) || (profiles.enabled() && active_profile().simple)) {
        return false;
    }
    start_choice = 0;
    show_picker(library_title(game.title), {"Continue where you left off", "Start over"}, 0, [this, from_home](int n) {
        pending_start = n == 1 ? 2 : 1;
        launch(from_home);
    });
    return true;
}
