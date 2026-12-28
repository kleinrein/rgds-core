#pragma once
// Library > Starting games: how a game with a checkpoint starts. One choice for every system (preferences.ini
// auto_load, and start=ask), each system's own above it when it has one (system-defaults/<system>.ini start=), and
// Save when you leave (auto_save) beside them. Continue takes the game back to where it was left, Ask each time
// puts the question as it starts, From the start boots it fresh (in-game saves are the game's own and stay).
// The launcher decides and tells the runner (RGDS_FORCE_AUTOLOAD, or RGDS_START_FRESH: runtime/emulators.py).
// A checkpoint that does not fit what is on now (a 3DS game's updates and mods), or that is older than a session played
// with someone, puts a question of its own whatever the setting; so does a game that stopped at once with its mods.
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
        if (id != "ports" && id != "apps" && id != "android" && id != "homebrew" && id != "switch") {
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

// The upper screen beside a start question that says why it asks.
void App::start_note_top(SDL_Renderer* r, int y) {
    dsi_note(r, y + 96, y, SettingsIcon::Cartridge, picker_title);
    centered_wrapped(r, locale.text(picker_note), y + 292, 20, 528, 3, "ink");
}

// Launching a game whose system asks: the question first, if there is a checkpoint to continue; its answer launches.
// True when the question is up (the launch waits for it). One question at most.
bool App::ask_how_to_start(bool from_home) {
    const int chosen = pending_start;
    pending_start = 0;
    start_choice = 0;
    start_plain = false;
    if (resume_launch || model.games.empty() || launching_core == unsigned(portmaster_core)) {
        return false;
    }
    const auto& game = model.games[model.selected];
    if (game.demo) {
        return false;
    }
    // The answers: 1 continue, 2 start over, 3 try again as the setting says, 4 the same without updates and mods.
    const int mode = chosen == 1 ? 0 : chosen == 2 ? 2 : start_mode(game.system);
    start_choice = mode == 2 ? 2 : 1;
    start_plain = chosen == 4;
    if (chosen || start_together) {
        return false;
    }
    const bool quiet = profiles.enabled() && active_profile().simple; // a Little kid's profile: no questions there
    std::error_code ec;
    const auto folder = library_cache.player_folder(game);
    const auto checkpoint = folder / ("auto-" + std::string(core_ids[launching_core]) + ".dss");
    const auto ask = [&](std::vector<std::string> answers, int first, const char* note) {
        start_choice = 0;
        show_picker(library_title(game.title), std::move(answers), 0, [this, from_home, first](int n) {
            pending_start = first + (n == 1);
            launch(from_home);
        });
        picker_note = note;
        return true;
    };
    const int engine = library_cache.options(game).engine_3ds;
    const bool content = game.system == "3ds" && engine_3ds_has("content") &&
                         (engine < 0 ? !pocket_native_build(game.path) : engine == 0);
    if (content && fs::exists(folder / "addons.trying", ec)) {
        if (!quiet) {
            return ask(
                {"Try again", "Start without updates and mods"}, 3,
                "The game stopped last time with updates or mods on. Without them it starts from the title screen. Your in-game saves are kept.");
        }
        start_plain = true; // it would stop at every start, and a Little kid has no menu to turn them off
    }
    if (mode == 2 || !fs::is_regular_file(checkpoint, ec)) {
        return false; // nothing to continue
    }
    if (content && !start_plain) {
        const auto choices = ctr_content::read_choices(folder / "addons.ini");
        const auto set = ctr_content::choose(
            ctr_content::find(game.path, o.data / "cache/3ds-content.tsv", &choices.mods_on), choices);
        if (ctr_content::differs(checkpoint, set)) {
            // The runner continues it with the files it was made with, or refuses when they are gone.
            const auto text = ctr_content::state_text(checkpoint);
            const auto made = text ? ctr_content::parse(*text, nullptr) : std::nullopt;
            if (text && !(made && ctr_content::still_there(*made))) {
                if (quiet) {
                    start_choice = 2;
                    return false;
                }
                return ask({"Start over"}, 2,
                           "The update or mods you left off with are gone. Your in-game saves are kept.");
            }
            if (!quiet) {
                return ask({"Continue as it was", "Start with the new files"}, 1,
                           "You left off with other updates or mods. Your in-game saves are kept either way.");
            }
        }
    }
    struct stat saved{};
    if (std::atoll(fields(folder / "session.ini")["ended"].c_str()) > 0 && ::stat(checkpoint.c_str(), &saved) == 0 &&
        std::atoll(fields(folder / "session.ini")["ended"].c_str()) > static_cast<long long>(saved.st_mtime)) {
        if (quiet) {
            start_choice = 0; // the runner starts it fresh: the checkpoint would undo what was won together
            return false;
        }
        return ask({"Continue where you left off", "Start over"}, 1, "You played together after this point.");
    }
    if (mode != 1 || quiet) {
        return false;
    }
    return ask({"Continue where you left off", "Start over"}, 1, "");
}
