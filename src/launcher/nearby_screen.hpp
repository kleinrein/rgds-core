#pragma once
// Nearby in the launcher: the helper's life (runtime/nearby.py, one per profile, always on unless the profile
// says Off), the Home row on the upper screen, Settings > Connectivity > Nearby, Wave, Join and the befriend
// window. The state without SDL is nearby.hpp; docs/NEARBY_PLAN.md has the whole story.
// Members of App in main.cpp; included once, right after the class.

fs::path App::nearby_helper_script() const {
    if (!o.app.empty()) return o.app / "runtime/nearby.py";
    std::error_code ec;
    return fs::weakly_canonical(o.executable.parent_path() / "../../runtime/nearby.py", ec);
}

// Kid and Little kid profiles follow their wireless permission; nothing runs without a profile folder (tests,
// previews, the in-game menu, which is a second launcher beside the first).
bool App::nearby_allowed() const {
    // A preview runs it only for tests that give it a peer (RGDS_NEARBY_ARGS="--targets ... --bind ...").
    if (o.player.empty() || o.game_menu || o.probe || (o.preview && !std::getenv("RGDS_NEARBY_ARGS"))) return false;
    const Profile& p = active_profile();
    return !p.restricted || p.allow_wireless;
}

int App::nearby_visibility() const {
    if (!nearby_allowed()) return nearby::Off;
    const int v = nearby.visibility;
    return active_profile().restricted ? std::min(v, int(nearby::Friends)) : v; // a Kid is never shown to strangers
}

void App::nearby_set_visibility(int visibility) {
    visibility = std::clamp(visibility, 0, 2);
    if (active_profile().restricted) visibility = std::min(visibility, int(nearby::Friends));
    if (visibility == nearby.visibility) return;
    nearby.visibility = visibility;
    if (!profile_write(nearby.folder / "settings.ini", "visibility=" + std::to_string(visibility) + "\n"))
        notify("Could not save all settings. Check storage.");
    nearby.said_me.clear();
    emit_sound(visibility ? MenuCue::Enable : MenuCue::Disable);
    dirty = true;
}

// What we tell friends we are doing: the game while one runs, the PictoChat room we are in, else Home.
std::string App::nearby_status_line() const {
    if (launching && launch_phase == LaunchPhase::Playing && model.selected < model.games.size()) {
        const auto& game = model.games[model.selected];
        return "STATUS\tgame\t" + game.system + "\t" + library_title(game.title);
    }
    if (chat_open && chat.view == pictochat::View::Room) return "STATUS\tchat\t" + std::to_string(chat.room);
    return "STATUS\thome";
}

std::string App::nearby_me_line() const {
    // The DS name and colour PictoChat uses, so a friend sees the same handheld in both.
    pictochat::Chat profile;
    profile.load_profile(o.player / "pictochat.ini", preferences.accent);
    std::string name = profile.name;
    for (char& c : name)
        if (c == '\t' || c == '\n' || c == '\r') c = ' ';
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

void App::nearby_sync(Uint32 now) {
    // The profile's folder: a switch of profile is a new identity, friends and visibility.
    const fs::path folder = o.player.empty() ? fs::path() : o.player / "nearby";
    if (folder != nearby.folder) {
        nearby_stop();
        nearby.folder = folder;
        nearby.visibility = folder.empty() ? nearby::Off : nearby::read_visibility(folder / "settings.ini");
        nearby.friends = folder.empty() ? std::vector<nearby::Friend>{} : nearby::read_friends(folder / "friends.tsv");
        nearby.starts = 0;
    }
    const bool want = nearby_visibility() != nearby::Off;
    if (!want) {
        if (nearby_helper.running()) {
            nearby_stop();
            dirty = true;
        }
        return;
    }
    if (!nearby_helper.running()) {
        if (nearby.starts >= 3 && now - nearby.rested_at < 60000) return; // it keeps ending: rest a minute
        if (now - nearby.started_at < 2000 && nearby.started_at) return;
        std::error_code ec;
        fs::create_directories(nearby.folder, ec);
        nearby.started_at = now;
        std::vector<std::string> args = {"--folder", nearby.folder.string()};
        if (const char* more = std::getenv("RGDS_NEARBY_ARGS")) {
            std::istringstream words(more);
            for (std::string word; words >> word;) args.push_back(word);
        }
        if (!nearby_helper.start(nearby_helper_script(), args)) return;
        nearby.said_me.clear();
        nearby.said_status.clear();
    }
    if (now - nearby.polled_at >= 100 || !nearby.polled_at) {
        nearby.polled_at = now;
        for (const auto& line : nearby_helper.poll()) nearby_handle(line, now);
    }
    if (!nearby_helper.running()) return;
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
    for (const auto& f : nearby.friends)
        if (f.key == key) return &f;
    return nullptr;
}

std::string App::nearby_name(const std::string& key) const {
    for (const auto& p : nearby.status.here)
        if (p.key == key && !p.name.empty()) return p.name;
    const auto* f = nearby_friend(key);
    return f ? f->name : std::string("RG DS");
}

void App::nearby_handle(const std::string& line, Uint32 now) {
    nearby::Friend made;
    const bool was_running = nearby.status.running;
    const std::string event = nearby::apply(nearby.status, line, now, &made);
    if (line == "EXIT") {
        nearby.starts = now - nearby.started_at < 10000 ? nearby.starts + 1 : 0;
        if (nearby.starts >= 3) nearby.rested_at = now;
        nearby.said_me.clear();
        nearby.said_status.clear();
        if (was_running) dirty = true;
        return;
    }
    if (line.rfind("READY", 0) == 0) nearby.starts = 0;
    const bool away = launching && launch_phase == LaunchPhase::Playing;
    if (event.rfind("arrived ", 0) == 0) {
        if (!away && preferences.menu_haptics) haptics.play(Haptic::Tick);
    } else if (event.rfind("waved ", 0) == 0) {
        const std::string key = event.substr(6);
        if (away) {
            if (nearby.waved_while_away.size() < 8) nearby.waved_while_away.push_back(key);
        } else {
            haptics.play(Haptic::Notify);
            toast(nearby_name(key) + " waved", toast::Severity::Info);
        }
    } else if (event == "friend") {
        if (!nearby_friend(made.key) && nearby.friends.size() < 64) {
            made.since = nearby::today();
            nearby.friends.push_back(made);
            if (!profile_write(nearby.folder / "friends.tsv", nearby::friends_text(nearby.friends)))
                notify("Could not save all settings. Check storage.");
        }
        haptics.play(Haptic::Favourite);
        emit_sound(MenuCue::Enable);
        toast("You and " + made.name + " are friends now", toast::Severity::Success);
    }
    dirty = true;
}

// Back from a game: the waves that came in meanwhile, as one notice.
void App::nearby_back_home() {
    if (nearby.waved_while_away.empty()) return;
    const std::string first = nearby_name(nearby.waved_while_away.front());
    const size_t more = nearby.waved_while_away.size() - 1;
    toast(more == 0 ? first + " waved while you played"
                    : "Friends waved while you played",
          toast::Severity::Info);
    nearby.waved_while_away.clear();
}

void App::nearby_wave(const std::string& key) {
    if (!nearby_helper.running() || !nearby::find(nearby.status, key)) return;
    nearby_helper.write_line("WAVE\t" + key);
    haptics.play(Haptic::Select);
    toast("You waved at " + nearby_name(key), toast::Severity::Info);
}

void App::nearby_forget(const std::string& key) {
    nearby.friends.erase(std::remove_if(nearby.friends.begin(), nearby.friends.end(),
                                        [&](const nearby::Friend& f) { return f.key == key; }),
                         nearby.friends.end());
    if (!profile_write(nearby.folder / "friends.tsv", nearby::friends_text(nearby.friends)))
        notify("Could not save all settings. Check storage.");
    if (nearby_helper.running()) nearby_helper.write_line("FORGET\t" + key);
    nearby.status.here.erase(std::remove_if(nearby.status.here.begin(), nearby.status.here.end(),
                                            [&](const nearby::Person& p) { return p.key == key; }),
                             nearby.status.here.end());
    dirty = true;
}

void App::nearby_join(const nearby::Person& p) {
    if (p.doing != "chat") return;
    const int room = p.room;
    settings.page = Page::Library;
    open_pictochat();
    if (chat_open) chat.join(room);
}

void App::nearby_befriend() {
    if (!nearby_helper.running()) {
        notify(nearby_visibility() == nearby::Off ? "Turn Nearby on first." : "Nearby is starting. Try again.");
        return;
    }
    // A Kid profile makes friends only with the owner's OK.
    if (active_profile().restricted && !settings_unlocked && !owner_pin().empty()) {
        pin_target_page = Page::Nearby;
        pin_target_focus = settings.focus;
        open_pin(PinPurpose::Unlock, owner_pin());
        return;
    }
    nearby_helper.write_line("BEFRIEND");
    nearby.status.bump = nearby::Bump::Looking;
    settings.focus = 0;
    dirty = true;
}

// ---- Settings > Connectivity > Nearby ---------------------------------------------------------------------------
// Rows: Visible to, Befriend, then each friend (nearby ones first). During a befriend window: the answer, Cancel.
std::vector<std::string> App::nearby_friend_order() const {
    std::vector<std::string> keys;
    for (const auto& p : nearby.status.here)
        if (nearby_friend(p.key)) keys.push_back(p.key);
    for (const auto& f : nearby.friends)
        if (std::find(keys.begin(), keys.end(), f.key) == keys.end()) keys.push_back(f.key);
    return keys;
}

int App::nearby_rows() const {
    if (nearby.status.bump != nearby::Bump::None) return 2;
    return 2 + int(nearby.friends.size());
}

std::vector<std::string> App::nearby_visibility_names() const {
    if (active_profile().restricted) return {"Off", "Friends"};
    return {"Off", "Friends", "Everyone"};
}

void App::nearby_row(SDL_Renderer* r, int y, int row) {
    const auto& s = nearby.status;
    if (s.bump != nearby::Bump::None) {
        if (row == 0) {
            list_row(r, y, row,
                     s.bump == nearby::Bump::Found     ? "Befriend " + s.bump_name
                     : s.bump == nearby::Bump::Waiting ? "Waiting for " + s.bump_name
                     : s.bump == nearby::Bump::Many    ? "More than one handheld"
                                                       : "Looking for another RG DS",
                     s.bump == nearby::Bump::Found ? s.bump_code : "", s.bump == nearby::Bump::Found);
        } else list_row(r, y, row, "Cancel", "");
        return;
    }
    if (row == 0) {
        const auto names = nearby_visibility_names();
        list_row(r, y, row, "Visible to",
                 nearby_allowed() ? names[size_t(std::min(nearby_visibility(), int(names.size()) - 1))] : "Not on this profile",
                 nearby_allowed());
        return;
    }
    if (row == 1) {
        list_row(r, y, row, "Befriend a handheld", "", nearby_visibility() != nearby::Off);
        return;
    }
    const auto keys = nearby_friend_order();
    if (size_t(row - 2) >= keys.size()) return;
    const auto* f = nearby_friend(keys[size_t(row - 2)]);
    if (!f) return;
    auto here = std::find_if(s.here.begin(), s.here.end(), [&](const nearby::Person& p) { return p.key == f->key; });
    const Color swatch = rgds::ds_colours[size_t(std::clamp(here != s.here.end() ? here->colour : f->colour, 0, 15))].rgb;
    list_row(r, y, row, here != s.here.end() && !here->name.empty() ? here->name : f->name,
             here != s.here.end() ? nearby::doing_text(*here) : "Not nearby", true, &swatch, false);
}

void App::nearby_action() {
    auto& s = nearby.status;
    if (s.bump != nearby::Bump::None) {
        if (settings.focus == 0 && s.bump == nearby::Bump::Found) {
            nearby_helper.write_line("ACCEPT");
            s.bump = nearby::Bump::Waiting;
            emit_sound(MenuCue::Enable);
        } else if (settings.focus == 1) {
            nearby_helper.write_line("CANCEL");
            s.bump = nearby::Bump::None;
            settings.focus = 1;
        }
        dirty = true;
        return;
    }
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
    if (size_t(settings.focus - 2) >= keys.size()) return;
    const std::string key = keys[size_t(settings.focus - 2)];
    const nearby::Person* here = nearby::find(s, key);
    std::vector<std::string> options;
    std::vector<int> what; // 0 wave, 1 join, 2 forget
    if (here) {
        options.push_back("Wave");
        what.push_back(0);
        if (here->doing == "chat") {
            options.push_back("Join in PictoChat");
            what.push_back(1);
        }
    }
    options.push_back("Forget this friend");
    what.push_back(2);
    show_picker(nearby_name(key), options, 0, [this, key, what](int n) {
        if (n < 0 || size_t(n) >= what.size()) return;
        if (what[size_t(n)] == 0) nearby_wave(key);
        else if (what[size_t(n)] == 1) {
            if (const auto* p = nearby::find(nearby.status, key)) {
                const nearby::Person copy = *p;
                nearby_join(copy);
            }
        } else
            show_picker("Forget " + nearby_name(key) + "?", {"Keep", "Forget"}, 0, [this, key](int m) {
                if (m == 1) nearby_forget(key);
            });
    });
}

void App::nearby_top(SDL_Renderer* r, int y) {
    const auto& s = nearby.status;
    round_rect(r, 24, y + top_card_y, 592, top_card_h, 12, "panel");
    ui_icon(r, SettingsIcon::Wifi, 320, y + 118, 48, "accent");
    centered(r, "Nearby", y + 173, 2, "ink");
    if (s.bump == nearby::Bump::Found || s.bump == nearby::Bump::Waiting) {
        centered(r, s.bump == nearby::Bump::Found ? "Check that both screens show the same code"
                                                  : "Waiting for the other handheld to say yes",
                 y + 214, 1, "muted");
        const Color ink = rgds::ds_colours[size_t(std::clamp(s.bump_colour, 0, 15))].rgb;
        const int w = label_width(s.bump_code, 44, false);
        raw_label_colour(r, s.bump_code, 320 - w / 2, y + 248, 44, ink, 300);
        centered(r, s.bump_name, y + 312, 1, "ink");
        return;
    }
    if (s.bump == nearby::Bump::Looking || s.bump == nearby::Bump::Many) {
        wrapped(r,
                s.bump == nearby::Bump::Many
                    ? "More than one handheld is befriending at once. Cancel, then try again with just the two of you."
                    : "Press Befriend a handheld on the other RG DS too. Both need to be on the same Wi-Fi.",
                54, y + 224, 22, 532, 4);
        return;
    }
    if (nearby_visibility() == nearby::Off) {
        wrapped(r,
                !nearby_allowed() ? "Nearby is off on this profile. The owner can allow wireless play for it."
                                  : "Nearby is off. Turn it on to see your friends' RG DS when you are on the same Wi-Fi.",
                54, y + 224, 22, 532, 4);
        return;
    }
    if (s.here.empty()) {
        wrapped(r,
                nearby.friends.empty()
                    ? "Befriend another RG DS: both press Befriend a handheld while on the same Wi-Fi, then check the code."
                    : !s.online ? "Join a Wi-Fi network to see your friends nearby."
                                : "None of your friends are nearby right now.",
                54, y + 224, 22, 532, 4);
    } else {
        int row = y + 220;
        for (const auto& p : s.here) {
            if (row > y + top_card_y + top_card_h - 70) break;
            const Color ink = rgds::ds_colours[size_t(std::clamp(p.colour, 0, 15))].rgb;
            fill_round(r, 80, row + 4, 22, 22, 11, ink);
            label(r, p.name, 116, row, 22, "ink", 200, false);
            label(r, nearby::doing_text(p), 320, row, 22, "muted", 270);
            row += 36;
        }
    }
    if (s.others > 0)
        centered(r, s.others == 1 ? "1 other nearby" : std::to_string(s.others) + " others nearby",
                 y + top_card_y + top_card_h - 40, 1, "muted");
}

// ---- Home: one quiet line under the clock and calendar ----------------------------------------------------------
// "● Ola · playing Mario Kart DS   ● Kari · in PictoChat Room B   2 others nearby", or "Someone is in PictoChat
// Room A" when only strangers chat. Nothing at all when nobody is around.
void App::nearby_home_row(SDL_Renderer* r, int y, Uint32 now) {
    const auto& s = nearby.status;
    if (!s.running || nearby_visibility() == nearby::Off) return;
    struct Bit {
        std::string text;
        int colour = -1;
        double alpha = 1;
    };
    std::vector<Bit> bits;
    for (const auto& p : s.here) {
        if (bits.size() >= 2) break;
        const double age = double(now - p.arrived);
        bits.push_back({p.name + " · " + locale.text(nearby::doing_text(p)), p.colour,
                        preferences.animations ? std::clamp(age / 400.0, 0.0, 1.0) : 1.0});
    }
    const int more = int(s.here.size()) - int(bits.size());
    if (more > 0) bits.push_back({locale.text("+" + std::to_string(more) + " more"), -1});
    if (s.others > 0)
        bits.push_back({locale.text(s.others == 1 ? "1 other nearby" : std::to_string(s.others) + " others nearby"), -1});
    const int room = nearby::busy_room(s, chat_open ? chat.room : -1);
    if (s.here.empty() && room >= 0 && !chat_open)
        bits.push_back({locale.text("Someone is in PictoChat Room " + nearby::room_letter(room)), -1});
    if (bits.empty()) return;
    constexpr int size = 16, gap = 28, dot = 12;
    int total = 0;
    for (const auto& b : bits) total += (b.colour >= 0 ? dot + 8 : 0) + label_width(b.text, size, false) + gap;
    total -= gap;
    int x = 320 - std::min(total, 600) / 2;
    const int line_y = y + 410;
    for (const auto& b : bits) {
        if (x > 610) break;
        if (b.colour >= 0) {
            const Color ink = rgds::ds_colours[size_t(std::clamp(b.colour, 0, 15))].rgb;
            fill_round(r, x, line_y + 3, dot, dot, dot / 2, blend(theme.at("background"), ink, int(std::lround(b.alpha * 100))));
            x += dot + 8;
        }
        const int w = std::min(label_width(b.text, size, false), 620 - x);
        raw_label_colour(r, b.text, x, line_y, size,
                         blend(theme.at("background"), theme.at(b.colour >= 0 ? "ink" : "muted"), int(std::lround(b.alpha * 100))),
                         w);
        x += w + gap;
    }
}

bool App::nearby_animating(Uint32 now) const {
    if (!preferences.animations) return false;
    for (const auto& p : nearby.status.here)
        if (now - p.arrived < 450) return true;
    return false;
}
