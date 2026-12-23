#pragma once
// Nearby in the launcher: the helper's life (runtime/nearby.py, one per profile, always on unless the profile says
// Off), the Home row on the upper screen, Settings > Connectivity > Nearby, Wave, Join and the befriend window. The
// state without SDL is nearby.hpp; docs/NETWORK.md#nearby has the whole story. Members of App in main.cpp; included
// once, right after the class.

fs::path App::nearby_helper_script() const {
    if (!o.app.empty()) {
        return o.app / "runtime/nearby.py";
    }
    std::error_code ec;
    return fs::weakly_canonical(o.executable.parent_path() / "../../runtime/nearby.py", ec);
}

// Kid and Little kid profiles follow their wireless permission; nothing runs without a profile folder (tests,
// previews, the in-game menu, which is a second launcher beside the first).
bool App::nearby_allowed() const {
    // A preview runs it only for tests that give it a peer (RGDS_NEARBY_ARGS="--targets ... --bind ...").
    if (o.player.empty() || o.game_menu || o.probe || (o.preview && !std::getenv("RGDS_NEARBY_ARGS"))) {
        return false;
    }
    const Profile& p = active_profile();
    return !p.restricted || p.allow_wireless;
}

int App::nearby_visibility() const {
    if (!nearby_allowed()) {
        return nearby::Off;
    }
    const int v = nearby.visibility;
    return active_profile().restricted ? std::min(v, int(nearby::Friends)) : v; // a Kid is never shown to strangers
}

void App::nearby_set_visibility(int visibility) {
    visibility = std::clamp(visibility, 0, 2);
    if (active_profile().restricted) {
        visibility = std::min(visibility, int(nearby::Friends));
    }
    if (visibility == nearby.visibility) {
        return;
    }
    nearby.visibility = visibility;
    if (!profile_write(nearby.folder / "settings.ini", "visibility=" + std::to_string(visibility) + "\n")) {
        notify("Could not save all settings. Check storage.");
    }
    nearby.said_me.clear();
    emit_sound(visibility ? MenuCue::Enable : MenuCue::Disable);
    dirty = true;
}

// What we tell friends we are doing: the game while one runs, the PictoChat room we are in, else Home.
std::string App::nearby_status_line() const {
    if (launching && launch_phase == LaunchPhase::Playing && model.selected < model.games.size()) {
        const auto& game = model.games[model.selected];
        std::string line = "STATUS\tgame\t" + game.system + "\t" + library_title(game.title);
        // A DS game says which one it is, and whether local wireless is on, so a friend can Join.
        if (game.system == "nds") {
            if (const std::string id = nearby_game_id(game); !id.empty()) {
                line += "\t" + id + "\t" + (nearby_open_to_join() ? "1" : "0");
            }
        }
        return line;
    }
    if (chat_open && chat.view == pictochat::View::Room) {
        return "STATUS\tchat\t" + std::to_string(chat.room);
    }
    return "STATUS\thome";
}

std::string App::nearby_me_line() const {
    // The DS name and colour PictoChat uses, so a friend sees the same handheld in both.
    pictochat::Chat profile;
    profile.load_profile(o.player / "pictochat.ini", preferences.accent);
    std::string name = profile.name;
    for (char& c : name) {
        if (c == '\t' || c == '\n' || c == '\r') {
            c = ' ';
        }
    }
    return "ME\t" + std::to_string(profile.colour) + "\t" + std::to_string(std::max(1, nearby_visibility())) + "\t" +
           name;
}

void App::nearby_stop() {
    if (nearby_helper.running()) {
        nearby_helper.write_line("QUIT");
        nearby_helper.stop();
    }
    const bool failed = nearby.status.failed;
    nearby.status = nearby::Status{};
    nearby.status.failed = failed;
    nearby.said_me.clear();
    nearby.said_status.clear();
}

void App::nearby_collect(const std::string& key, const std::string& day) {
    if (nearby_visibility() == nearby::Off || !nearby_friend(key) || !nearby::stamp_day(day)) {
        return;
    }
    if (nearby::collect(nearby.album[key], day)) {
        nearby.album_dirty = true;
        if (nearby.fresh_stamp.empty() && nearby.stamp_key != key) {
            nearby.fresh_stamp = key;
        }
        dirty = true;
    }
}

void App::nearby_save_album() {
    if (!nearby.album_dirty || nearby.folder.empty()) {
        return;
    }
    nearby.album_dirty = false;
    if (!profile_write(nearby.folder / "stamps.tsv", nearby::album_text(nearby.album))) {
        notify("Could not save all settings. Check storage.");
    }
}

#include "launcher/nearby_pocket.hpp"
#include "launcher/nearby_direct.hpp"

void App::nearby_sync(Uint32 now) {
    // The profile's folder: a switch of profile is a new identity, friends and visibility.
    const fs::path folder = o.player.empty() ? fs::path() : o.player / "nearby";
    if (folder != nearby.folder) {
        direct_stop();
        pocket_stop();
        nearby_save_album();
        nearby_stop();
        nearby = nearby::Ui{}; // no old invitations, names, waves or stamp cards follow a profile switch
        nearby.folder = folder;
        nearby.visibility = folder.empty() ? nearby::Off : nearby::read_visibility(folder / "settings.ini");
        nearby.friends = folder.empty() ? std::vector<nearby::Friend>{} : nearby::read_friends(folder / "friends.tsv");
        if (!nearby.friends.empty()) {
            nearby.album = nearby::read_album(folder / "stamps.tsv", nearby.friends);
        }
    }
    direct_tick();
    if (direct.phase == Direct::Linking || direct.phase == Direct::Closing ||
        (direct.phase == Direct::Connected && direct.chat)) {
        return;
    }
    const bool want = nearby_visibility() != nearby::Off;
    if (!want) {
        pocket_stop();
        nearby.pocket.met.clear();
        nearby.fresh_stamp.clear();
        nearby.stamp_key.clear();
        nearby.invites.clear();
        nearby.asked = {};
        if (nearby_helper.running()) {
            nearby_stop();
            dirty = true;
        }
        return;
    }
    pocket_tick(now);
    if (!launching) {
        nearby_save_album(); // BLE can meet a friend even when Wi-Fi isn't available.
    }
    if (!nearby_helper.running()) {
        if (nearby.starts >= 3 && now - nearby.rested_at < 60000) {
            return; // it keeps ending: rest a minute
        }
        if (now - nearby.started_at < 2000 && nearby.started_at) {
            return;
        }
        std::error_code ec;
        fs::create_directories(nearby.folder, ec);
        nearby.started_at = now;
        std::vector<std::string> args = {"--folder", nearby.folder.string()};
        if (direct.phase == Direct::Connected) {
            const auto network = direct.network(o.preview, 49330);
            args.insert(args.end(), network.begin(), network.end());
            args.insert(args.end(), {"--pictochat-port", "0"});
        } else if (const char* more = std::getenv("RGDS_NEARBY_ARGS")) {
            std::istringstream words(more);
            for (std::string word; words >> word;) {
                args.push_back(word);
            }
        }
        // rgds-run's Nearby (src/runtime/nearby.hpp, the same packets and lines) when the release has it, else nearby.py
        const fs::path native = o.app.empty() ? fs::path() : o.app / "bin/rgds-run";
        std::error_code native_ec;
        const bool use_native =
            !native.empty() && fs::is_regular_file(native, native_ec) && ::access(native.c_str(), X_OK) == 0;
        if (!(use_native ? nearby_helper.start(native, args, {native.string(), "nearby"})
                         : nearby_helper.start(nearby_helper_script(), args))) {
            return;
        }
        nearby.said_me.clear();
        nearby.said_status.clear();
    }
    if (now - nearby.polled_at >= 100 || !nearby.polled_at) {
        nearby.polled_at = now;
        for (const auto& line : nearby_helper.poll()) {
            nearby_handle(line, now);
        }
    }
    if (!nearby.status.here.empty() && now - nearby.checked_day >= 60000) {
        nearby.checked_day = now;
        const auto day = nearby::today();
        for (const auto& p : nearby.status.here) {
            nearby_collect(p.key, day);
        }
    }
    if (!launching) {
        nearby_save_album(); // no card writes on the game's critical path
    }
    if (!nearby_helper.running()) {
        return;
    }
    nearby_play_tick(now);
    // Looking for handhelds to befriend while the Nearby sheet is open (the helper's LOOK lasts a minute).
    const bool sheet =
        cc.sheet == cc::Sheet::Nearby && cc.shade.visible() && nearby.status.running && nearby.stamp_key.empty();
    if (sheet && (!nearby.looking || now - nearby.looked_at > 20000)) {
        nearby_helper.write_line("LOOK");
        nearby.looking = true;
        nearby.looked_at = now;
    } else if (!sheet && nearby.looking) {
        nearby_helper.write_line("STOP");
        nearby.looking = false;
    }
    if (nearby.me_line.empty() || nearby.said_me.empty() || now - nearby.me_at >= 3000) {
        nearby.me_line = nearby_me_line();
        nearby.me_at = now;
    }
    const std::string& me = nearby.me_line;
    const std::string doing = nearby_status_line();
    if (me != nearby.said_me) {
        nearby_helper.write_line(me);
        nearby.said_me = me;
    }
    if (doing != nearby.said_status) {
        nearby_helper.write_line(doing);
        nearby.said_status = doing;
    }
}

const nearby::Friend* App::nearby_friend(const std::string& key) const {
    for (const auto& f : nearby.friends) {
        if (f.key == key) {
            return &f;
        }
    }
    return nullptr;
}

std::string App::nearby_name(const std::string& key) const {
    for (const auto& p : nearby.status.here) {
        if (p.key == key && !p.name.empty()) {
            return p.name;
        }
    }
    const auto* f = nearby_friend(key);
    return f ? f->name : std::string("RG DS");
}

void App::nearby_handle(const std::string& line, Uint32 now) {
    if (line.rfind("PLAY\t", 0) == 0) {
        nearby::Play play;
        if (nearby::parse_play(line, play)) {
            nearby_play_event(play, now);
        }
        return;
    }
    nearby::Friend made;
    const bool was_running = nearby.status.running;
    const std::string event = nearby::apply(nearby.status, line, now, &made);
    if (line == "EXIT") {
        nearby.starts = now - nearby.started_at < 10000 ? nearby.starts + 1 : 0;
        if (nearby.starts >= 3) {
            nearby.rested_at = now;
        }
        nearby.said_me.clear();
        nearby.said_status.clear();
        nearby.looking = false;
        nearby.found_before.clear();
        if (was_running) {
            dirty = true;
        }
        return;
    }
    if (line.rfind("READY", 0) == 0) {
        nearby.starts = 0;
    }
    const bool away = launching && launch_phase == LaunchPhase::Playing;
    if (event.rfind("arrived ", 0) == 0) {
        nearby_collect(event.substr(8), nearby::today());
        if (!away && preferences.menu_haptics) {
            haptics.play(Haptic::Tick);
        }
    } else if (event.rfind("waved ", 0) == 0) {
        const std::string key = event.substr(6);
        if (away) {
            if (nearby.waved_while_away.size() < 8) {
                nearby.waved_while_away.push_back(key);
            }
        } else {
            haptics.play(Haptic::Notify);
            toast(nearby_name(key) + " waved", toast::Severity::Info);
        }
    } else if (event.rfind("asked ", 0) == 0) {
        nearby_request_arrived(event.substr(6), away);
    } else if (event.rfind("declined ", 0) == 0) {
        const auto* f = nearby::find_found(nearby.status, event.substr(9));
        toast((f ? f->name : std::string("RG DS")) + " said not now", toast::Severity::Info);
    } else if (event == "found") {
        nearby_found_changed();
    } else if (event == "friend") {
        if (!nearby_friend(made.key) && nearby.friends.size() < 64) {
            made.since = nearby::today();
            nearby.friends.push_back(made);
            if (!profile_write(nearby.folder / "friends.tsv", nearby::friends_text(nearby.friends))) {
                notify("Could not save all settings. Check storage.");
            }
        }
        nearby_collect(made.key, nearby::today());
        haptics.play(Haptic::Favourite);
        emit_sound(MenuCue::Enable);
        toast("You and " + made.name + " are friends now", toast::Severity::Success);
    }
    dirty = true;
}

// Back from a game: the waves that came in meanwhile, as one notice.
void App::nearby_back_home() {
    if (!nearby.invite_later.empty()) {
        const std::string key = nearby.invite_later;
        nearby.invite_later.clear();
        for (const auto& i : nearby.invites) {
            if (i.key == key) {
                nearby_show_card();
            }
        }
    }
    if (!nearby.request_later.empty()) {
        const std::string key = nearby.request_later;
        nearby.request_later.clear();
        const auto* f = nearby::find_found(nearby.status, key);
        if (f && f->state == 'i') {
            nearby_request_arrived(key, false);
        }
    }
    if (nearby.waved_while_away.empty()) {
        return;
    }
    const std::string first = nearby_name(nearby.waved_while_away.front());
    const size_t more = nearby.waved_while_away.size() - 1;
    toast(more == 0 ? first + " waved while you played" : "Friends waved while you played", toast::Severity::Info);
    nearby.waved_while_away.clear();
}

void App::nearby_wave(const std::string& key) {
    if (!nearby_helper.running() || !nearby::find(nearby.status, key)) {
        return;
    }
    nearby_helper.write_line("WAVE\t" + key);
    haptics.play(Haptic::Select);
    toast("You waved at " + nearby_name(key), toast::Severity::Info);
}

void App::nearby_forget(const std::string& key) {
    direct_stop();
    pocket_stop();
    auto& met = nearby.pocket.met;
    met.erase(std::remove(met.begin(), met.end(), key), met.end());
    if (nearby.album.erase(key)) {
        nearby.album_dirty = true;
        nearby_save_album();
    }
    if (nearby.fresh_stamp == key) {
        nearby.fresh_stamp.clear();
    }
    if (nearby.stamp_key == key) {
        nearby.stamp_key.clear();
    }
    if (nearby.asked.key == key) {
        nearby.asked = {};
    }
    nearby.invites.erase(std::remove_if(nearby.invites.begin(), nearby.invites.end(),
                                        [&](const nearby::Play& invite) { return invite.key == key; }),
                         nearby.invites.end());
    nearby.friends.erase(std::remove_if(nearby.friends.begin(), nearby.friends.end(),
                                        [&](const nearby::Friend& f) { return f.key == key; }),
                         nearby.friends.end());
    if (!profile_write(nearby.folder / "friends.tsv", nearby::friends_text(nearby.friends))) {
        notify("Could not save all settings. Check storage.");
    }
    if (nearby_helper.running()) {
        nearby_helper.write_line("FORGET\t" + key);
    }
    nearby.status.here.erase(std::remove_if(nearby.status.here.begin(), nearby.status.here.end(),
                                            [&](const nearby::Person& p) { return p.key == key; }),
                             nearby.status.here.end());
    dirty = true;
}

// Our game is open to join while its engine still looks for the other handheld (it keeps session/twin-waiting for
// that minute, runtime/emulators.py); only a two-console launch (Nearby's Play or Join) makes that file.
bool App::nearby_open_to_join() const {
    std::error_code ec;
    return fs::exists(o.data / "session/twin-waiting", ec);
}

// What Join matches: read from the ROM's header once. A 3DS game's update is part of it, and one no one has tried
// counts only with an engine that lets any game play together. Empty: not a game to play together.
std::string App::nearby_game_id(const Game& game) const {
    auto& ids = const_cast<App*>(this)->nearby.game_ids;
    const std::string key = game.path.string();
    auto found = ids.find(key);
    if (found == ids.end()) {
        std::string id = game.system == "3ds" ? ctr_wireless::game_id(game.path) : nearby::ds_game_id(game.path);
        if (game.system == "3ds" && !id.empty()) {
            if (!ctr_wireless::tested(id) && !engine_3ds_has("wireless-any")) {
                id.clear();
            } else if (engine_3ds_has("content")) {
                auto& self = const_cast<App&>(*this);
                const auto folder = self.library_cache.player_folder(game);
                if (ctr_content::read_choices(folder / "addons.ini").update) {
                    // One look at the card for all of its games: the friend waits while a menu asks about each.
                    const auto roots = ctr_content::roots(game.path);
                    const auto [updates, first] = self.nearby.updates.try_emplace(roots.front().string());
                    if (first) {
                        updates->second = ctr_content::newest_updates(roots, o.data / "cache/3ds-content.tsv");
                    }
                    const auto low = uint32_t(std::strtoul(id.substr(3, 8).c_str(), nullptr, 16));
                    if (const auto update = updates->second.find(low); update != updates->second.end()) {
                        id = ctr_wireless::id_text(low, update->second);
                    }
                }
            }
        }
        found = ids.emplace(key, id).first;
    }
    return found->second;
}

// Join a friend's game: they play a DS game with local wireless on, so both handhelds will find each other once
// ours starts with it on too.
bool App::nearby_can_join(const nearby::Person& p) const {
    return p.doing == "game" && p.system == "nds" && p.together && !p.game.empty() && !launching;
}

// The game a friend means, found by header whatever the file is called; null (and `other_version` when this
// handheld has the game in another version) when there is none here.
const Game* App::nearby_find_game(const std::string& id, const std::string& title, bool* other_version) {
    const bool ctr = ctr_wireless::known(id);
    const std::string code = id.substr(0, ctr ? 11 : 4); // the game; the rest is its version
    if (other_version) {
        *other_version = false;
    }
    // The same title first (one header each), then the rest of the DS games.
    for (int pass = 0; pass < 2; pass++) {
        for (const auto& g : all_games) {
            if (g.system != (ctr ? "3ds" : "nds") || (library_title(g.title) == title) != (pass == 0)) {
                continue;
            }
            const std::string mine = nearby_game_id(g);
            if (mine == id) {
                return &g;
            }
            if (other_version && mine.rfind(code, 0) == 0) {
                *other_version = true;
            }
        }
    }
    return nullptr;
}

// Starts a game in a two-console session for this launch only (runtime/emulators.py takes the ticket): the game's
// own Local wireless setting is left as it was, so the next launch plays alone.
void App::nearby_start_together(const Game& game, const std::string& friend_key) {
    if (!game_allowed(game)) {
        return notify("This game is not available on this profile");
    }
    std::error_code ec;
    fs::create_directories(o.data / "session", ec);
    const std::string ticket = "rom=" + game.path.string() + "\nat=" + std::to_string(std::time(nullptr)) + "\n" +
                               (friend_key.empty() ? std::string() : "friend=" + friend_key + "\n");
    if (!profile_write(o.data / "session/play-together.ini", ticket)) {
        return notify("Could not save DS settings.");
    }
    if (!friend_key.empty()) {
        nearby_collect(friend_key, nearby::today());
        auto card = nearby.album.find(friend_key);
        if (card != nearby.album.end()) {
            card->second.game = nearby_game_id(game);
            nearby.album_dirty = true;
            nearby_save_album();
        }
    }
    haptics.play(Haptic::Launch);
    if (cc.shade.visible()) {
        cc_close(false);
    }
    start_together = true;
    play_game(game);
    start_together = false;
}

void App::nearby_join_game(const nearby::Person& p) {
    bool other_version = false;
    const Game* same = nearby_find_game(p.game, p.title, &other_version);
    if (!same) {
        toast(other_version ? p.title + " is a different version here" : p.title + " is not in your library",
              toast::Severity::Warning);
        return;
    }
    toast("Joining " + nearby_name(p.key) + "…", toast::Severity::Info);
    nearby_start_together(*same);
}

// ---- Playing together: ask a friend to play a game, or answer them ------------------------------------------------
// Play on a friend's row lists compatible games; the one picked goes to them as an invite, and their Control Center comes
// down with it ("Ola wants to play Mario Kart DS": Not now / Play). Their Play starts the game there and answers
// yes, which starts it here: both look for each other and meet in a two-console session.
bool App::nearby_can_play(const nearby::Person& p) const {
    return direct.phase != Direct::Connected && nearby_allowed() && nearby_friend(p.key) && !launching;
}

void App::nearby_send_play(const std::string& key, const std::string& op, const std::string& game,
                           const std::string& title) {
    std::string clean = title;
    for (char& c : clean) {
        if (c == '\t' || c == '\n' || c == '\r') {
            c = ' ';
        }
    }
    if (nearby_helper.running()) {
        nearby_helper.write_line("PLAY\t" + key + "\t" + op + "\t" + game + "\t" + clean);
    }
}

void App::nearby_invite(const std::string& key) {
    if (!nearby.asked.key.empty() && nearby.asked.key == key) { // taking it back
        nearby_send_play(key, "cancel", nearby.asked.game, nearby.asked.title);
        nearby.asked = {};
        sound_intent(MenuCue::Back);
        dirty = true;
        return;
    }
    std::vector<Game> games;
    for (const auto& g : all_games) {
        if ((g.system == "nds" || g.system == "3ds") && game_allowed(g) && !nearby_game_id(g).empty()) {
            games.push_back(g);
        }
    }
    if (games.empty()) {
        return notify("No games here.");
    }
    // The 3DS games known to work come first with the DS ones; the others say so until a session with them went well
    // (the runner notes it in played.tsv).
    std::set<std::string> played;
    std::ifstream list(o.player / "nearby/played.tsv");
    for (std::string line; std::getline(list, line);) {
        played.insert(line.substr(0, 11));
    }
    const auto untried = [&](const Game& g) {
        const auto id = nearby_game_id(g);
        return g.system == "3ds" && !ctr_wireless::tested(id) && !played.count(id.substr(0, 11));
    };
    std::sort(games.begin(), games.end(), [&](const Game& a, const Game& b) {
        const bool later = untried(a), other = untried(b);
        return later != other ? other : library_title(a.title) < library_title(b.title);
    });
    // Keep the previous invitation at the top of the picker, still requiring both people's consent.
    bool again = false;
    const auto card = nearby.album.find(key);
    if (card != nearby.album.end() && !card->second.game.empty()) {
        const auto it = std::find_if(games.begin(), games.end(),
                                     [&](const Game& g) { return nearby_game_id(g) == card->second.game; });
        if (it != games.end()) {
            std::rotate(games.begin(), it, std::next(it));
            again = true;
        }
    }
    std::vector<std::string> names, notes;
    for (const auto& g : games) {
        names.push_back((again && names.empty() ? locale.text("Play again") + " · " : "") + library_title(g.title));
        notes.push_back(untried(g) ? "Not tried yet" : "");
    }
    const std::string name = nearby_name(key);
    if (cc.shade.visible()) {
        cc_close(false); // the list needs the screen
    }
    show_picker("Play with " + name, names, 0, [this, key, games, name](int n) {
        if (n < 0 || size_t(n) >= games.size()) {
            return;
        }
        if (!nearby_friend(key) || !nearby::find(nearby.status, key) || nearby_visibility() == nearby::Off) {
            return notify("Not nearby");
        }
        const Game& g = games[size_t(n)];
        if (!nearby.asked.key.empty()) {
            nearby_send_play(nearby.asked.key, "cancel", nearby.asked.game, nearby.asked.title);
        }
        nearby.asked = {key, "invite", nearby_game_id(g), library_title(g.title), s.GetTicks()};
        nearby_send_play(key, "invite", nearby.asked.game, nearby.asked.title);
        haptics.play(Haptic::Select);
        toast("Waiting for " + name + "…", toast::Severity::Info);
    });
    picker_games = games;
    picker_notes = std::move(notes);
}

void App::nearby_play_event(const nearby::Play& play_in, Uint32 now) {
    if (!nearby_friend(play_in.key) || nearby_visibility() == nearby::Off) {
        return;
    }
    nearby::Play play = play_in;
    play.at = now;
    const std::string name = nearby_name(play.key);
    const bool away = launching && launch_phase == LaunchPhase::Playing;
    if (play.op == "invite") {
        // A game we do not have: they hear so at once, and we get a word.
        bool other_version = false;
        const Game* match = nearby_find_game(play.game, play.title, &other_version);
        if (match && !game_allowed(*match)) {
            nearby_send_play(play.key, "no", play.game, play.title);
            return;
        }
        if (!match) {
            // A 3DS game that is here with another update: the answer's title, which older handhelds do not read, says
            // which, so that the friend hears it too.
            const bool update = other_version && ctr_wireless::known(play.game);
            nearby_send_play(play.key, "missing", play.game, update ? play.game.substr(0, 11) : play.title);
            if (!away) {
                toast(update          ? name + " has another version of the game. Both need the same update."
                      : other_version ? play.title + " is a different version here"
                                      : play.title + " is not in your library",
                      toast::Severity::Info);
            }
            return;
        }
        nearby.invites.erase(std::remove_if(nearby.invites.begin(), nearby.invites.end(),
                                            [&](const nearby::Play& i) { return i.key == play.key; }),
                             nearby.invites.end());
        nearby.invites.push_back(play);
        if (away) {
            nearby.invite_later = play.key;
        } else {
            nearby_show_card();
        }
    } else if (play.op == "cancel") {
        nearby.invites.erase(std::remove_if(nearby.invites.begin(), nearby.invites.end(),
                                            [&](const nearby::Play& i) { return i.key == play.key; }),
                             nearby.invites.end());
    } else if (play.key == nearby.asked.key && play.game == nearby.asked.game) {
        const nearby::Play asked = nearby.asked;
        nearby.asked = {};
        if (play.op == "yes") {
            const Game* game = nearby_find_game(asked.game, asked.title, nullptr);
            if (game && !launching) {
                toast(name + " said yes", toast::Severity::Success);
                nearby_start_together(*game, play.key);
            }
        } else if (play.op == "missing") {
            const bool update = ctr_wireless::known(asked.game) && play.title == asked.game.substr(0, 11);
            toast(name + (update ? " has another version of the game. Both need the same update."
                                 : " needs the game first"),
                  toast::Severity::Warning);
        } else {
            toast(name + " said not now", toast::Severity::Info);
        }
    }
    dirty = true;
}

// Our answer to the invite on the card.
void App::nearby_answer_invite(bool yes) {
    if (nearby.invites.empty()) {
        return;
    }
    const nearby::Play invite = nearby.invites.back();
    nearby.invites.pop_back();
    if (!yes) {
        nearby_send_play(invite.key, "no", invite.game, invite.title);
        sound_intent(MenuCue::Back);
        dirty = true;
        return;
    }
    const Game* game = nearby_find_game(invite.game, invite.title, nullptr);
    if (!game) {
        nearby_send_play(invite.key, "missing", invite.game, invite.title);
        return;
    }
    if (!nearby_friend(invite.key) || !game_allowed(*game) || launching) {
        nearby_send_play(invite.key, "no", invite.game, invite.title);
        return;
    }
    nearby_send_play(invite.key, "yes", invite.game, invite.title);
    nearby_start_together(*game, invite.key);
}

// Invites lapse after a minute: ours with a word, theirs quietly.
void App::nearby_play_tick(Uint32 now) {
    if (!nearby.asked.key.empty() && now - nearby.asked.at > 60000) {
        nearby_send_play(nearby.asked.key, "cancel", nearby.asked.game, nearby.asked.title);
        toast(nearby_name(nearby.asked.key) + " did not answer", toast::Severity::Warning);
        nearby.asked = {};
        dirty = true;
    }
    const size_t before = nearby.invites.size();
    nearby.invites.erase(std::remove_if(nearby.invites.begin(), nearby.invites.end(),
                                        [&](const nearby::Play& i) { return now - i.at > 60000; }),
                         nearby.invites.end());
    if (nearby.invites.size() != before) {
        dirty = true;
    }
}

// The card over the list: an invite to play first, then a request to be friends. 0 none, 1 invite, 2 request.
int App::nearby_card() const {
    if (nearby_visibility() == nearby::Off) {
        return 0;
    }
    if (!nearby.invites.empty()) {
        return 1;
    }
    return nearby::request(nearby.status) ? 2 : 0;
}

// Our Control Center comes down with the card in it (or a word, where it cannot).
void App::nearby_show_card() {
    nearby.pocket.confirm = false;
    nearby.stamp_key.clear();
    haptics.play(Haptic::Notify);
    if (!cc_available()) {
        if (!nearby.invites.empty()) {
            toast(nearby_name(nearby.invites.back().key) + " wants to play. Open Nearby in the Control Center.",
                  toast::Severity::Info);
        }
        return;
    }
    if (!cc.shade.visible() || cc.shade.target == 0) {
        cc_gesture_at = s.GetTicks();
        cc_open();
    }
    if (cc.sheet != cc::Sheet::Nearby) {
        cc_open_sheet(cc::Sheet::Nearby);
    }
    cc.sheet_focus = 1; // the yes
    nearby.view_at = s.GetTicks();
    dirty = true;
}

void App::nearby_join(const nearby::Person& p) {
    if (p.doing == "game") {
        return nearby_join_game(p);
    }
    if (p.doing != "chat") {
        return;
    }
    const int room = p.room;
    settings.page = Page::Library;
    open_pictochat();
    if (chat_open) {
        chat.join(room);
    }
}

// ---- Befriending, in the Control Center's Nearby sheet -----------------------------------------------------------
// Open, the sheet lists the friends here and every RG DS on this Wi-Fi with Nearby on (the helper LOOKs while it
// is open). Picking one sends it a request; on that handheld its own Nearby sheet comes down with the request in
// it. One yes there and both are friends.

// From Settings: the Control Center with the Nearby sheet in it.
void App::nearby_befriend() {
    if (!nearby_allowed()) {
        return notify("Not on this profile");
    }
    if (!cc.shade.visible() || cc.shade.target == 0) {
        cc_gesture_at = s.GetTicks();
        cc_open();
    }
    if (cc.shade.visible() && cc.sheet != cc::Sheet::Nearby) {
        cc_open_sheet(cc::Sheet::Nearby);
    }
}

void App::nearby_sheet_opened() {
    nearby.pocket.confirm = false;
    nearby.stamp_key.clear();
    nearby.view_at = s.GetTicks();
    cc.sheet_focus = nearby_card() ? 1 : nearby_list_count() ? 2 : 0;
    nearby.row_button = 0;
}

// Someone picked us: our Nearby sheet comes down with their request, or it waits for the end of the game.
void App::nearby_request_arrived(const std::string& key, bool away) {
    const auto* f = nearby::find_found(nearby.status, key);
    if (!f || f->state != 'i') {
        return;
    }
    if (away) {
        nearby.request_later = key;
        return;
    }
    if (!cc_available()) {
        haptics.play(Haptic::Notify);
        toast(f->name + " wants to be friends. Open Nearby in the Control Center to answer.", toast::Severity::Info);
        return;
    }
    nearby_show_card();
}

// The helper's list changed: a quiet tick for a newcomer while the sheet is open, and a word when someone we asked
// stopped answering (a no and a yes have their own).
void App::nearby_found_changed() {
    const auto& now_found = nearby.status.found;
    const bool open = cc.sheet == cc::Sheet::Nearby && cc.shade.visible();
    for (const auto& f : now_found) {
        if (open && !nearby::find_found_in(nearby.found_before, f.key) && f.state == '-' && preferences.menu_haptics) {
            haptics.play(Haptic::Tick);
        }
    }
    for (const auto& before : nearby.found_before) {
        if (before.state != 'a') {
            continue;
        }
        const auto* after = nearby::find_found(nearby.status, before.key);
        if (after || nearby_friend(before.key)) {
            continue;
        }
        toast(before.name + " did not answer", toast::Severity::Warning);
    }
    nearby.found_before = now_found;
    // The request card went away (answered elsewhere, taken back, or too late): the list again.
    if (open && !nearby_card() && cc.sheet_focus == 1) {
        cc.sheet_focus = nearby_list_count() ? 2 : 0;
    }
    dirty = true;
}

// Our yes: to a request, or a request of our own. The owner can grant standing permission per child.
void App::nearby_say(const std::string& key, bool yes) {
    if (!nearby_helper.running() || !nearby.status.running) {
        return;
    }
    if (yes && active_profile().restricted && !active_profile().add_friends_without_pin && !settings_unlocked &&
        !owner_pin().empty()) {
        cc_close(false);
        pin_target_page = Page::Nearby;
        pin_target_focus = 1;
        open_pin(PinPurpose::Unlock, owner_pin());
        return;
    }
    nearby_helper.write_line((yes ? "YES\t" : "NO\t") + key);
    if (yes) {
        haptics.play(Haptic::Select);
        sound_intent(MenuCue::Confirm);
    } else {
        sound_intent(MenuCue::Back);
    }
    // Shown at once; the helper's next list says the same.
    for (auto& f : nearby.status.found) {
        if (f.key == key) {
            f.state = yes ? (f.state == 'i' ? f.state : 'a') : '-';
        }
    }
    if (!yes) {
        auto& found = nearby.status.found;
        found.erase(std::remove_if(found.begin(), found.end(),
                                   [&](const nearby::Found& f) { return f.key == key && !nearby.looking; }),
                    found.end());
    }
    nearby.view_at = s.GetTicks();
    dirty = true;
}

// The rows under the header: friends here first, then the handhelds to befriend (requests have their own card).
int App::nearby_list_count() const {
    if (nearby_visibility() == nearby::Off) {
        return 0;
    }
    int n = int(nearby.status.here.size());
    for (const auto& f : nearby.status.found) {
        n += f.state != 'i';
    }
    return n;
}

const nearby::Found* App::nearby_found_row(int i) const {
    i -= int(nearby.status.here.size());
    for (const auto& f : nearby.status.found) {
        if (f.state == 'i') {
            continue;
        }
        if (i-- == 0) {
            return &f;
        }
    }
    return nullptr;
}

#include "launcher/nearby_album.hpp"

// Rows as cc_sheet_hit counts them: 0 the switch, 2 on the people (a friend's Wave is nearby_wave_hit + row); on the
// card 0 Not now, 1 Play or Befriend.
constexpr int nearby_wave_hit = 300000;

constexpr int nearby_direct = 400006;
void App::nearby_sheet_choose(int row) {
    if (direct.panel() && !direct.chat) {
        return direct_action(row);
    }
    if (row == nearby_direct) {
        if (direct.phase != Direct::Connected) {
            return direct_start(false);
        }
        if (direct.chat || pictochat_hidden()) {
            return;
        }
        // Both players can open the pad on the existing link without a second pairing.
        nearby_stop();
        nearby.looking = false;
        direct.chat = true;
        cc_close(false);
        open_pictochat();
        if (chat_open) {
            chat_join(0);
        } else {
            direct_stop();
        }
        return;
    }
    if (const int card = nearby_card()) {
        if (row != 0 && row != 1) {
            return;
        }
        if (card == 1) {
            nearby_answer_invite(row == 1);
        } else {
            nearby_say(nearby::request(nearby.status)->key, row == 1);
        }
        return;
    }
    if (row == nearby_book) {
        if (nearby.stamp_key.empty()) {
            nearby_turn_card(0);
        } else {
            nearby.stamp_key.clear();
            nearby_sheet_opened();
            cc_sheet_follow();
            sound_intent(MenuCue::Back);
            dirty = true;
        }
        return;
    }
    if (!nearby.stamp_key.empty()) {
        auto& walk = nearby.pocket;
        if (row == nearby_walk) {
            if (walk.active) {
                pocket_stop();
            } else {
                walk.confirm = !walk.confirm;
            }
            dirty = true;
            return;
        }
        if (walk.confirm) {
            if (row == nearby_begin) {
                pocket_start();
            }
            return;
        }
        if (row == nearby_prev || row == nearby_next) {
            nearby_turn_card(row == nearby_prev ? -1 : 1);
        } else if (row == nearby_play) {
            if (auto* p = nearby::find(nearby.status, nearby.stamp_key); p && nearby_can_play(*p)) {
                const auto person = *p;
                if (nearby_can_join(person) && nearby.asked.key != person.key) {
                    nearby_join_game(person);
                } else {
                    nearby_invite(person.key);
                }
            }
        }
        return;
    }
    if (row == 0) {
        if (!nearby_allowed()) {
            return notify("Not on this profile");
        }
        nearby_set_visibility(nearby_visibility() == nearby::Off ? nearby::Friends : nearby::Off);
        nearby.view_at = s.GetTicks();
        return;
    }
    const bool wave = row >= nearby_wave_hit;
    const int i = (wave ? row - nearby_wave_hit : row) - 2;
    if (i < 0 || i >= nearby_list_count()) {
        return;
    }
    if (i < int(nearby.status.here.size())) {
        const nearby::Person p = nearby.status.here[size_t(i)];
        if (wave || !nearby_can_play(p)) {
            return nearby_wave(p.key);
        }
        return nearby_can_join(p) && nearby.asked.key != p.key ? nearby_join_game(p) : nearby_invite(p.key);
    }
    const auto* f = nearby_found_row(i);
    if (!f) {
        return;
    }
    if (f->state == 'a') {
        toast(f->name + " has not answered yet", toast::Severity::Info);
        return;
    }
    nearby_say(f->key, true);
}

void App::nearby_sheet_key(int code) {
    if (direct.panel() && !direct.chat) {
        return direct_action(code);
    }
    if (code == 12 && nearby.stamp_key.empty() && !nearby_card()) {
        return nearby_sheet_choose(nearby_direct);
    }
    if (!nearby_card() && !nearby.stamp_key.empty()) {
        if (code == 12) {
            return nearby_sheet_choose(nearby_walk);
        }
        if (nearby.pocket.confirm) {
            if (code == 3 || code == 7 || code == 11) {
                nearby_sheet_choose(nearby_walk);
            } else if (code == 2 || code == 4) {
                nearby_sheet_choose(nearby_begin);
            }
            return;
        }
        if (code == 3 || code == 7 || code == 11) {
            nearby_sheet_choose(nearby_book);
        } else if (code == 0 || code == 13 || code == 1 || code == 14) {
            nearby_turn_card(code == 0 || code == 13 ? -1 : 1);
        } else if (code == 2 || code == 4) {
            nearby_sheet_choose(nearby_play);
        }
        return;
    }
    if (!nearby_card() && code == 11) {
        return nearby_sheet_choose(nearby_book);
    }
    if (code == 3 || code == 7) {
        return cc_close_sheet(); // B puts the sheet away; it never answers by itself
    }
    const bool card = nearby_card() != 0;
    const int count = nearby_list_count(), friends = int(nearby.status.here.size());
    const int i = cc.sheet_focus - 2;
    const bool two = !card && i >= 0 && i < friends && nearby_can_play(nearby.status.here[size_t(i)]);
    if (code == 2 || code == 4) {
        if (card) {
            return nearby_sheet_choose(std::clamp(cc.sheet_focus, 0, 1));
        }
        return nearby_sheet_choose(two && nearby.row_button == 1 ? nearby_wave_hit + cc.sheet_focus : cc.sheet_focus);
    }
    int f = cc.sheet_focus;
    if (card) {
        if (code == 0 || code == 13) {
            f = 0;
        } else if (code == 1 || code == 14) {
            f = 1;
        }
    } else if (two && (code == 0 || code == 1)) { // a friend's row: Play or Join, and Wave beside it
        const int b = code == 0 ? 1 : 0;
        if (b != nearby.row_button) {
            nearby.row_button = b;
            sound_intent(MenuCue::Navigate);
        }
    } else if (code == 8) {
        f = f <= 1 ? 0 : f == 2 ? 0 : f - 1;
    } else if (code == 9) {
        f = f <= 1 ? (count ? 2 : 0) : std::min(count + 1, f + 1);
    }
    if (f != cc.sheet_focus) {
        cc.sheet_focus = f;
        nearby.row_button = 0;
        cc_sheet_follow();
        sound_intent(MenuCue::Navigate);
    }
    dirty = true;
}

// A friend's row with two buttons: where they sit (the primary at the right edge, Wave left of it).
SDL_Rect App::nearby_row_button(SDL_Rect box, int ry0, int which) const {
    const int h = 32, y = ry0 + (cc_row_h - 6 - h) / 2;
    return which == 0 ? SDL_Rect{box.x + box.w - 16 - 96, y, 96, h}
                      : SDL_Rect{box.x + box.w - 16 - 96 - 10 - 84, y, 84, h};
}

int App::nearby_sheet_hit(int x, int y) {
    const SDL_Rect box = cc_list_box;
    if (!point_in(box, x, y)) {
        return -1;
    }
    if (direct.panel() && !direct.chat) {
        return y >= box.y + box.h - 62 ? (x < 320 ? 3 : 2) : (x < 320 ? 0 : 1);
    }
    if (nearby_visibility() != nearby::Off && !nearby_card() && nearby.stamp_key.empty() &&
        y < box.y + cc_list_head && x < box.x + 260) {
        return nearby_direct;
    }
    if (!nearby_card() && !nearby.stamp_key.empty()) {
        if (nearby.pocket.confirm) {
            return y < box.y + box.h - 62 ? -1 : x < box.x + box.w / 2 ? nearby_walk : nearby_begin;
        }
        if (y < box.y + 52 && x >= box.x + 178 && x < box.x + box.w - 90) {
            return nearby_walk;
        }
        if (y >= box.y + box.h - 62) {
            return x < box.x + box.w / 2 ? nearby_book : nearby_play;
        }
        if (nearby.friends.size() > 1 && y >= box.y + 55 && y <= box.y + 139) {
            return x < box.x + 74 ? nearby_prev : x >= box.x + box.w - 74 ? nearby_next : -1;
        }
        return -1;
    }
    if (!nearby_card() && y < box.y + cc_list_head && x >= box.x + box.w - 316 && x < box.x + box.w - 140 &&
        !nearby.friends.empty() && nearby_visibility() != nearby::Off) {
        return nearby_book;
    }
    if (y < box.y + cc_list_head) {
        return !nearby_card() && x >= box.x + box.w - 140 ? 0 : -1;
    }
    if (nearby_card()) {
        const int by = box.y + box.h - 56;
        if (y < by || y > by + 44) {
            return -1;
        }
        return x < box.x + box.w / 2 ? 0 : 1;
    }
    const int row = (y - box.y - cc_list_head + cc.sheet_scroll) / cc_row_h;
    if (row < 0 || row >= nearby_list_count()) {
        return -1;
    }
    if (row < int(nearby.status.here.size()) && nearby_can_play(nearby.status.here[size_t(row)])) {
        const int ry0 = box.y + cc_list_head + 4 + row * cc_row_h - cc.sheet_scroll;
        SDL_Rect rows = box;
        rows.w -= cc_rail().shown() ? 34 : 0;
        SDL_Rect wave = nearby_row_button(rows, ry0, 1);
        wave.x -= 4, wave.w += 8;
        if (x >= wave.x && x < wave.x + wave.w) {
            return nearby_wave_hit + 2 + row;
        }
    }
    return 2 + row;
}

void App::nearby_draw_sheet(SDL_Renderer* r, SDL_Rect box, bool live) {
    if (direct.panel() && !direct.chat) {
        return direct_draw(r, box);
    }
    const Uint32 now = s.GetTicks();
    const auto& st = nearby.status;
    const Color accent = theme.at("accent");
    const bool animate = preferences.animations, on = nearby_visibility() != nearby::Off;
    const bool pressing = live && cc.touch == cc::Ui::Touch::Press && pointer_down;
    const double rise = animate ? cc_ease(std::min(1.0, (now - nearby.view_at) / 240.0)) : 1;
    if (rise < 1) {
        micro_until = std::max(micro_until, now + 40);
    }
    const int lift = int(std::lround((1 - rise) * 14));
    if (!nearby_card() && !nearby.stamp_key.empty()) {
        return nearby_draw_album(r, box, live);
    }
    // The header: the symbol, the name, who sees us, and the switch.
    cc_glyph(r, CcGlyph::Nearby, box.x + 30, box.y + 30, 24, accent);
    label(r, "Nearby", box.x + 54, box.y + 9, 22, "ink", 112);
    if (on && nearby.stamp_key.empty() && !nearby_card() && (direct.phase != Direct::Connected || !pictochat_hidden())) {
        const int left = box.x + 146;
        secondary_button(r, left, box.y + 11, 122, 36, 18, pressing && cc.press == nearby_direct);
        label(r, direct.phase == Direct::Connected ? "Y  Chat" : "Y  Bluetooth", left + 10, box.y + 19, 16,
              "ink", 106);
    }
    const std::string sub = !nearby_allowed()                         ? locale.text("Not on this profile")
                            : !on                                     ? locale.text("Off")
                            : direct.phase == Direct::Connected        ? locale.text("Direct link")
                            : st.running && !st.online                ? locale.text("Not on Wi-Fi")
                            : nearby_visibility() == nearby::Everyone ? locale.text("Everyone")
                                                                      : locale.text("Friends");
    const bool book = on && !nearby.friends.empty() && !nearby_card();
    raw_label(r, sub, box.x + 54, box.y + 36, 14, "muted", on && !nearby_card() ? 90 : box.w - 204);
    if (book) {
        const int bx = box.x + box.w - 310;
        secondary_button(r, bx, box.y + 11, 164, 36, 18, pressing && cc.press == nearby_book);
        fill_round(r, bx + 10, box.y + 18, 22, 22, 11, accent);
        raw_label_colour(r, "X", bx + 21 - label_width("X", 14, false) / 2, centred_label_y("X", 14, box.y + 29), 14,
                         theme.at("on_accent"), 22);
        label(r, "Stamps", bx + 42, box.y + 18, 16, "ink", 102);
        if (!nearby.fresh_stamp.empty()) {
            fill_round(r, bx + 143, box.y + 24, 10, 10, 5, accent);
        }
    }
    const int sx = box.x + box.w - 76;
    if (live && cc.keys && cc.sheet_focus == 0) {
        round_rect(r, sx - 6, box.y + 12, 56, 40, 20, "focus");
    }
    draw_toggle(r, sx, box.y + 18, "cc-nearby", on, nearby_allowed());
    tint_rect(r, box.x + 16, box.y + cc_list_head - 4, box.w - 32, 1, theme.at("line"));
    const int cx = box.x + box.w / 2;
    // Someone asks us, to play or to be friends: their badge, what they ask, and the two answers.
    if (const int card = nearby_card()) {
        std::string key, name, who, what;
        int colour = 0;
        if (card == 1) {
            const auto& invite = nearby.invites.back();
            key = invite.key;
            name = nearby_name(key);
            const auto* p = nearby::find(nearby.status, key);
            const auto* f = nearby_friend(key);
            colour = p ? p->colour : f ? f->colour : 0;
            who = locale.text(name + " wants to play");
            what = invite.title;
        } else {
            const auto* asking = nearby::request(st);
            name = asking->name;
            colour = asking->colour;
            who = locale.text(name + " wants to be friends");
            what = locale.text("Both screens show " + asking->code);
        }
        const int ay = box.y + cc_list_head + 62 - lift;
        const Color theirs = rgds::ds_colours[size_t(std::clamp(colour, 0, 15))].rgb;
        if (animate) {
            const double t = std::fmod(now / 1600.0, 1.0);
            const int radius = 34 + int(t * 22);
            alpha_round(r, cx - radius, ay - radius, radius * 2 + 1, radius * 2 + 1, radius, theirs, int((1 - t) * 50));
            micro_until = std::max(micro_until, now + 40);
        }
        bool cover_drawn = false;
        if (card == 1) {
            // The game's cover, with their badge on its corner.
            const auto& invite = nearby.invites.back();
            if (const Game* game = nearby_find_game(invite.game, invite.title, nullptr)) {
                const fs::path cover = folder_for_game(*game) / "box.bmp";
                const SDL_Rect art{cx - 36, ay - 36, 72, 72};
                std::error_code ec;
                if (fs::exists(cover, ec) || has_local_cover(*game)) {
                    if (!media.ready(r, cover)) {
                        media.request(r, cover, false, false, game);
                    }
                    alpha_round(r, art.x + 4, art.y + art.h + 2, art.w - 8, 6, 3, shadow_colour(), 30);
                    cover_drawn = media.draw(r, cover, art, false, 255, true, control_radius);
                }
                if (cover_drawn) {
                    beam_avatar(r, art.x + art.w - 4, art.y + art.h - 6, 15, name, colour, false);
                }
            }
        }
        if (!cover_drawn) {
            beam_avatar(r, cx, ay, 34, name, colour, false);
        }
        const int what_size = card == 1 ? 20 : 15;
        raw_label(r, who, cx - std::min(box.w - 40, label_width(who, card == 1 ? 17 : 22, false)) / 2, ay + 46,
                  card == 1 ? 17 : 22, card == 1 ? "muted" : "ink", box.w - 40);
        raw_label(r, what, cx - std::min(box.w - 40, label_width(what, what_size, false)) / 2,
                  ay + (card == 1 ? 72 : 80), what_size, card == 1 ? "ink" : "muted", box.w - 40);
        const int w = (box.w - 48) / 2, y = box.y + box.h - 56;
        for (int i = 0; i < 2; i++) {
            const int x = box.x + 16 + i * (w + 16);
            if (live && cc.keys && cc.sheet_focus == i) {
                round_rect(r, x - 4, y - 4, w + 8, 48, 16, "accent");
            }
            footer_button(r, x, y, w, i ? (card == 1 ? "Play" : "Befriend") : "Not now", "", i == 1,
                          pressing && cc.press == i);
        }
        return;
    }
    SDL_Rect rows_clip{box.x, box.y + cc_list_head, box.w, box.h - cc_list_head - 4};
    s.RenderSetClipRect(r, &rows_clip);
    const int count = live ? nearby_list_count() : 0;
    if (count == 0) {
        // Nobody yet: our own badge, with soft rings going out while it looks.
        const int cy = box.y + cc_list_head + 98 - lift;
        const int colour = preferences.accent >= 0 && preferences.accent < 16 ? preferences.accent : 11;
        const bool looking = on && st.running && st.online;
        if (looking && animate) {
            for (int ring = 0; ring < 3; ring++) {
                const double t = std::fmod(now / 2800.0 + ring / 3.0, 1.0);
                const double spread = 1 - std::pow(1 - t, 2.4);
                const int glow = 28 + int(spread * 88);
                const int alpha = int(std::pow(1 - t, 1.7) * (preferences.dark ? 44 : 30));
                alpha_round(r, cx - glow, cy - glow, glow * 2 + 1, glow * 2 + 1, glow,
                            blend(accent, rgds::ds_colours[size_t(colour)].rgb, 50), alpha);
            }
            micro_until = std::max(micro_until, now + 40);
        }
        beam_avatar(r, cx, cy, 26, ds_owner_name(), colour, false);
        std::string lead, hint;
        if (!nearby_allowed()) {
            lead = locale.text("Not on this profile");
        } else if (!on) {
            lead = locale.text("Nearby is off");
            hint = locale.text("Turn it on to see friends and befriend handhelds on the same Wi-Fi.");
        } else if (!st.running) {
            lead = locale.text("Starting…");
        } else if (direct.phase == Direct::Connected) {
            lead = locale.text("Connected");
            hint = locale.text("Press Y on both handhelds to chat.");
        } else if (!st.online) {
            lead = locale.text("Not on Wi-Fi");
            hint = locale.text("Press Y on both handhelds to connect by Bluetooth.");
        } else {
            lead = locale.text("Looking for handhelds nearby…");
            hint = locale.text("Use the same Wi-Fi or press Y on both handhelds.");
        }
        const int ty = cy + 50;
        raw_label(r, lead, cx - std::min(box.w - 40, label_width(lead, 18, false)) / 2, ty, 18, "ink", box.w - 40);
        if (!hint.empty()) {
            raw_label(r, hint, cx - std::min(box.w - 40, label_width(hint, 14, false)) / 2, ty + 28, 14, "muted",
                      box.w - 40);
        }
        s.RenderSetClipRect(r, &box);
        return;
    }
    // The rows end short of the scrollbar, which shows when they do not fit.
    const auto bar = cc.sheet == cc::Sheet::Nearby ? cc_rail() : ScrollRail{};
    SDL_Rect rows = box;
    rows.w -= bar.shown() ? 34 : 0;
    const int friends = int(st.here.size());
    for (int i = 0; i < count; i++) {
        const int ry0 = box.y + cc_list_head + 4 + i * cc_row_h - cc.sheet_scroll + lift;
        if (ry0 + cc_row_h < rows_clip.y || ry0 > rows_clip.y + rows_clip.h) {
            continue;
        }
        const bool focus = live && cc.keys && cc.sheet_focus == i + 2;
        const bool down = pressing && cc.press == i + 2;
        const int cy = ry0 + (cc_row_h - 6) / 2;
        if (focus || down) {
            round_rect(r, box.x + 10, ry0, rows.w - 20, cc_row_h - 6, control_radius, focus ? "focus" : "slot");
        }
        std::string name, line, go;
        int colour = 0;
        bool buttons = false;
        if (i < friends) {
            const auto& p = st.here[size_t(i)];
            name = nearby_name(p.key);
            colour = p.colour;
            line = locale.text(nearby::doing_text(p));
            buttons = nearby_can_play(p);
            if (buttons && nearby.asked.key == p.key) {
                line = locale.text("Waiting for " + name + "…");
            } else if (nearby_can_join(p)) {
                line += " · " + locale.text("Local wireless");
            }
            go = locale.text(nearby_can_join(p) ? "Join" : "Wave");
        } else if (const auto* f = nearby_found_row(i)) {
            name = f->name;
            colour = f->colour;
            line = f->state == 'a'   ? locale.text("Waiting for a yes") + " · " + f->code
                   : f->state == 'n' ? locale.text("Said not now")
                                     : locale.text("Not friends yet");
            go = f->state == 'a' ? "" : locale.text(f->state == 'n' ? "Ask again" : "Befriend");
        }
        if (buttons) {
            // Play (or Join, or Cancel while we wait for them) at the edge, Wave beside it.
            const auto& p = st.here[size_t(i)];
            const std::string primary = nearby.asked.key == p.key ? locale.text("Cancel")
                                        : nearby_can_join(p)      ? locale.text("Join")
                                                                  : locale.text("Play");
            for (int b = 0; b < 2; b++) {
                const SDL_Rect bt = nearby_row_button(rows, ry0, b);
                const bool keyed = focus && nearby.row_button == b;
                if (keyed) {
                    round_rect(r, bt.x - 3, bt.y - 3, bt.w + 6, bt.h + 6, bt.h / 2 + 3, "accent");
                }
                const bool pushed = pressing && (b == 0 ? cc.press == i + 2 : cc.press == nearby_wave_hit + i + 2);
                if (b == 0 && nearby.asked.key != p.key) {
                    fill_round(r, bt.x, bt.y + (pushed ? 1 : 0), bt.w, bt.h, bt.h / 2, accent);
                    raw_label_colour(r, primary, bt.x + bt.w / 2 - label_width(primary, 15, false) / 2,
                                     centred_label_y(primary, 15, bt.y + bt.h / 2 + (pushed ? 1 : 0)), 15,
                                     theme.at("on_accent"), bt.w - 8);
                } else {
                    const std::string words = b == 0 ? primary : locale.text("Wave");
                    secondary_button(r, bt.x, bt.y, bt.w, bt.h, bt.h / 2, pushed);
                    raw_label(r, words, bt.x + bt.w / 2 - label_width(words, 15, false) / 2,
                              centred_label_y(words, 15, bt.y + bt.h / 2), 15, "accent", bt.w - 8);
                }
            }
            go.clear();
        }
        beam_avatar(r, box.x + 38, cy, 18, name, colour, false);
        const int room = rows.w - 66 - (buttons ? 230 : 150);
        raw_label(r, name, box.x + 66, centred_label_y(name, 18, cy - 9), 18, "ink", room);
        raw_label(r, line, box.x + 66, centred_label_y(line, 13, cy + 11), 13, "muted", room);
        if (buttons) {
        } else if (!go.empty()) {
            const int gw = label_width(go, 15, false);
            raw_label(r, go, box.x + rows.w - 48 - gw, centred_label_y(go, 15, cy), 15, "accent", gw + 4);
            cc_symbol(r, i < friends ? SettingsIcon::Heart : SettingsIcon::Chevron, box.x + rows.w - 32, cy, 14,
                      accent);
        } else {
            for (int d = 0; d < 3; d++) { // three dots taking turns while we wait
                const double phase = animate ? std::sin(now * .008 - d * .9) * .5 + .5 : .6;
                fill_round(r, box.x + rows.w - 64 + d * 12, cy - 3 - int(phase * 4), 6, 6, 3,
                           blend(theme.at("line"), accent, int(phase * 100)));
            }
            if (animate) {
                micro_until = std::max(micro_until, now + 40);
            }
        }
    }
    if (bar.shown()) {
        draw_scrollbar(r, box.x + box.w - 40, box.y + cc_list_head + 4, bar.height, bar.thumb,
                       bar.offset(cc.sheet_scroll), cc.touch == cc::Ui::Touch::Rail, false, 30);
    }
    s.RenderSetClipRect(r, &box);
}

// ---- Settings > Connectivity > Nearby ---------------------------------------------------------------------------
// Rows: Visible to, Befriend, then each friend (nearby ones first). During a befriend window: the answer, Cancel.
std::vector<std::string> App::nearby_friend_order() const {
    std::vector<std::string> keys;
    for (const auto& p : nearby.status.here) {
        if (nearby_friend(p.key)) {
            keys.push_back(p.key);
        }
    }
    for (const auto& f : nearby.friends) {
        if (std::find(keys.begin(), keys.end(), f.key) == keys.end()) {
            keys.push_back(f.key);
        }
    }
    return keys;
}

int App::nearby_rows() const {
    return 2 + int(nearby.friends.size());
}

std::vector<std::string> App::nearby_visibility_names() const {
    if (active_profile().restricted) {
        return {"Off", "Friends"};
    }
    return {"Off", "Friends", "Everyone"};
}

void App::nearby_row(SDL_Renderer* r, int y, int row) {
    const auto& s = nearby.status;
    if (row == 0) {
        const auto names = nearby_visibility_names();
        list_row(r, y, row, "Visible to",
                 nearby_allowed() ? names[size_t(std::min(nearby_visibility(), int(names.size()) - 1))]
                                  : "Not on this profile",
                 nearby_allowed());
        return;
    }
    if (row == 1) {
        list_row(r, y, row, "Befriend a handheld", "", nearby_allowed());
        return;
    }
    const auto keys = nearby_friend_order();
    if (size_t(row - 2) >= keys.size()) {
        return;
    }
    const auto* f = nearby_friend(keys[size_t(row - 2)]);
    if (!f) {
        return;
    }
    auto here = std::find_if(s.here.begin(), s.here.end(), [&](const nearby::Person& p) { return p.key == f->key; });
    const Color swatch =
        rgds::ds_colours[size_t(std::clamp(here != s.here.end() ? here->colour : f->colour, 0, 15))].rgb;
    list_row(r, y, row, here != s.here.end() && !here->name.empty() ? here->name : f->name,
             here != s.here.end() ? nearby::doing_text(*here) : "Not nearby", true, &swatch, false);
}

void App::nearby_action() {
    auto& s = nearby.status;
    if (settings.focus == 0) {
        if (!nearby_allowed()) {
            notify("Not on this profile");
            return;
        }
        show_picker("Visible to", nearby_visibility_names(), std::min(nearby_visibility(), 2),
                    [this](int n) { nearby_set_visibility(n); });
        return;
    }
    if (settings.focus == 1) {
        nearby_befriend();
        return;
    }
    const auto keys = nearby_friend_order();
    if (size_t(settings.focus - 2) >= keys.size()) {
        return;
    }
    const std::string key = keys[size_t(settings.focus - 2)];
    const nearby::Person* here = nearby::find(s, key);
    std::vector<std::string> options;
    std::vector<int> what; // 0 wave, 1 join, 2 forget
    if (here) {
        if (nearby_can_join(*here)) {
            options.push_back("Join " + here->title);
            what.push_back(1);
        } else if (nearby_can_play(*here)) {
            options.push_back("Play together");
            what.push_back(3);
        }
        options.push_back("Wave");
        what.push_back(0);
        if (here->doing == "chat") {
            options.push_back("Join in Chat");
            what.push_back(1);
        }
    }
    options.push_back("Forget this friend");
    what.push_back(2);
    show_picker(nearby_name(key), options, 0, [this, key, what](int n) {
        if (n < 0 || size_t(n) >= what.size()) {
            return;
        }
        if (what[size_t(n)] == 0) {
            nearby_wave(key);
        } else if (what[size_t(n)] == 3) {
            nearby_invite(key);
        } else if (what[size_t(n)] == 1) {
            if (const auto* p = nearby::find(nearby.status, key)) {
                const nearby::Person copy = *p;
                nearby_join(copy);
            }
        } else {
            show_picker("Forget " + nearby_name(key) + "?", {"Keep", "Forget"}, 0, [this, key](int m) {
                if (m == 1) {
                    nearby_forget(key);
                }
            });
        }
    });
}

void App::nearby_top(SDL_Renderer* r, int y) {
    const auto& s = nearby.status;
    round_rect(r, 24, y + top_card_y, 592, top_card_h, 12, "panel");
    ui_icon(r, SettingsIcon::Wifi, 320, y + 118, 48, "accent");
    centered(r, "Nearby", y + 173, 2, "ink");
    if (nearby_visibility() == nearby::Off) {
        wrapped(r,
                !nearby_allowed()
                    ? "Nearby is off on this profile. The owner can allow wireless play for it."
                    : "Nearby is off. Turn it on to see your friends' RG DS when you are on the same Wi-Fi.",
                54, y + 224, 22, 532, 4);
        return;
    }
    if (s.here.empty()) {
        wrapped(r,
                nearby.friends.empty()
                    ? "Befriend another RG DS: open Nearby in the Control Center and pick it from the list."
                : !s.online ? "Join a Wi-Fi network to see your friends nearby."
                            : "None of your friends are nearby right now.",
                54, y + 224, 22, 532, 4);
    } else {
        int row = y + 220;
        for (const auto& p : s.here) {
            if (row > y + top_card_y + top_card_h - 70) {
                break;
            }
            const Color ink = rgds::ds_colours[size_t(std::clamp(p.colour, 0, 15))].rgb;
            fill_round(r, 80, row + 4, 22, 22, 11, ink);
            label(r, p.name, 116, row, 22, "ink", 200, false);
            label(r, nearby::doing_text(p), 320, row, 22, "muted", 270);
            row += 36;
        }
    }
    if (s.others > 0) {
        centered(r, s.others == 1 ? "1 other nearby" : std::to_string(s.others) + " others nearby",
                 y + top_card_y + top_card_h - 40, 1, "muted");
    }
}

// ---- Home: one quiet line under the clock and calendar ----------------------------------------------------------
// "● Ola · playing Mario Kart DS   ● Kari · in PictoChat Room B   2 others nearby", or "Someone is in PictoChat
// Room A" when only strangers chat. Nothing at all when nobody is around.
bool App::nearby_home_row(SDL_Renderer* r, int y, Uint32 now) {
    const auto& s = nearby.status;
    if (nearby_visibility() == nearby::Off) {
        return false;
    }

    struct Bit {
        std::string text;
        int colour = -1;
        double alpha = 1;
    };

    std::vector<Bit> bits;
    if (nearby.pocket.active) {
        bits.push_back({locale.text("Pocket encounters") + "  " + nearby.pocket.clock(), preferences.accent});
    }
    if (!nearby.fresh_stamp.empty() && nearby.pocket.seen(nearby.fresh_stamp)) {
        bits.push_back(
            {locale.text("Met on this walk") + "  " + std::to_string(nearby.pocket.met.size()), preferences.accent});
    }
    const int walk_bits = int(bits.size());
    for (const auto& p : s.here) {
        if (bits.size() >= 2) {
            break;
        }
        const double age = double(now - p.arrived);
        bits.push_back({p.name + " · " + locale.text(nearby::doing_text(p)), p.colour,
                        preferences.animations ? std::clamp(age / 400.0, 0.0, 1.0) : 1.0});
    }
    const int more = int(s.here.size()) - (int(bits.size()) - walk_bits);
    if (more > 0) {
        bits.push_back({locale.text("+" + std::to_string(more) + " more"), -1});
    }
    if (s.others > 0) {
        bits.push_back(
            {locale.text(s.others == 1 ? "1 other nearby" : std::to_string(s.others) + " others nearby"), -1});
    }
    const int room = nearby::busy_room(s, chat_open ? chat.room : -1);
    if (s.here.empty() && room >= 0 && !chat_open) {
        bits.push_back({locale.text("Someone is in Chat Room " + nearby::room_letter(room)), -1});
    }
    if (bits.empty()) {
        return false;
    }
    if (world_stage()) {
        alpha_round(r, 12, y + 395, 616, 62, world().radius, theme.at("panel"), 242);
    }
    constexpr int size = 16, gap = 28, dot = 12;
    int total = 0;
    for (const auto& b : bits) {
        total += (b.colour >= 0 ? dot + 8 : 0) + label_width(b.text, size, false) + gap;
    }
    total -= gap;
    int x = 320 - std::min(total, 600) / 2;
    const int line_y = y + 410;
    // The dot sits on the middle of the capitals, the name's first letter, whatever the words below the baseline do.
    const auto caps = preferences.pixel ? std::pair<int, int>{pixel_scale(size) * 3, pixel_scale(size) * 10}
                                        : rounded.ink_bounds("H", size);
    const int dot_y = line_y + (caps.first + caps.second + 1) / 2 - dot / 2;
    for (const auto& b : bits) {
        if (x > 610) {
            break;
        }
        if (b.colour >= 0) {
            const Color ink = rgds::ds_colours[size_t(std::clamp(b.colour, 0, 15))].rgb;
            fill_round(r, x, dot_y, dot, dot, dot / 2,
                       blend(theme.at("background"), ink, int(std::lround(b.alpha * 100))));
            x += dot + 8;
        }
        const int w = std::min(label_width(b.text, size, false), 620 - x);
        raw_label_colour(
            r, b.text, x, line_y, size,
            blend(theme.at("background"), theme.at(b.colour >= 0 ? "ink" : "muted"), int(std::lround(b.alpha * 100))),
            w);
        x += w + gap;
    }
    return true;
}

bool App::nearby_animating(Uint32 now) const {
    if (!preferences.animations) {
        return false;
    }
    for (const auto& p : nearby.status.here) {
        if (now - p.arrived < 450) {
            return true;
        }
    }
    return false;
}
