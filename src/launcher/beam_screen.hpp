#pragma once
// Beam in the Control Center: games from this RG DS to another one nearby, with no router (docs/BEAM.md). The
// helper (runtime/beam.py) does the radios and the bytes; here are its tile's words, its sheet with the people
// nearby, the games to pick, the request that comes in, the games on their way and how it ended. The model is
// beam.hpp. Members of App in main.cpp; included once, right after control_center_screen.hpp (its layout).

#include <sys/un.h>
#include <fstream>

namespace {
constexpr int beam_head = 60, beam_row = 50;

std::string beam_lower(std::string value) {
    for (auto& c : value) c = char(std::tolower(static_cast<unsigned char>(c)));
    return value;
}

std::string beam_fill(std::string words, const std::string& name) {
    const auto at = words.find("{name}");
    if (at != std::string::npos) words.replace(at, 6, name);
    return words;
}
// Music picks sit beside game picks in one set, marked so the two never mix.
const std::string beam_music_mark = "music:";
constexpr int beam_tab_hit = 100000; // the picker's Games and Music pills, as hit codes beyond any row

// "2 games · 1 album", "3 albums", "1 game"
std::string beam_count_words(Locale& locale, int games, int albums) {
    std::string out;
    if (games) out = beam_fill(locale.text(games == 1 ? "1 game" : "{name} games"), std::to_string(games));
    if (albums)
        out += (out.empty() ? "" : " · ") +
               beam_fill(locale.text(albums == 1 ? "1 album" : "{name} albums"), std::to_string(albums));
    return out;
}
} // namespace

// ---- the helper

fs::path App::beam_run_folder() const { return o.rgds_os ? fs::path("/run/rgds/beam") : o.data / "beam"; }

fs::path App::beam_games_root() const {
    return o.rgds_os ? fs::path("/data/roms") : (o.roots.empty() ? o.data : o.roots.front());
}

bool App::beam_running() {
    if (beam.child > 0 && waitpid(beam.child, nullptr, WNOHANG) == beam.child) beam.child = -1;
    return beam.child > 0 || beam.status.alive;
}

// Starts the helper if it is not running; it leaves by itself once Beam is neither visible nor moving anything.
void App::beam_start() {
    if (beam.child > 0 && waitpid(beam.child, nullptr, WNOHANG) == 0) return;
    beam.child = -1;
    const fs::path app = o.app.empty() ? fs::current_path() : o.app;
    std::error_code ec;
    fs::create_directories(o.data / "logs", ec);
    fs::create_directories(beam_run_folder(), ec);
    const int colour = preferences.accent >= 0 && preferences.accent < 16 ? preferences.accent : 11;
    std::string name = ds_owner_name();
    if (name.empty() || name == "RG DS Core") name = "RG DS";
    std::vector<std::string> args = {"python3",
                                     "-B",
                                     (app / "runtime/beam.py").string(),
                                     "--data",
                                     o.data.string(),
                                     "--roms",
                                     beam_games_root().string(),
                                     "--name",
                                     name,
                                     "--colour",
                                     std::to_string(colour),
                                     "--run",
                                     beam_run_folder().string()};
    // Music that comes in goes to the music player's folder.
    if (!o.music_dirs.empty()) args.insert(args.end(), {"--music", o.music_dirs.front().string()});
    args.push_back("serve");
    const std::string air = (o.data / "beam-air").string();
    const pid_t child = fork();
    if (child == 0) {
        setsid(); // a transfer carries on if the menu restarts
        int log = ::open((o.data / "logs/beam.log").c_str(), O_WRONLY | O_CREAT | O_APPEND, 0600);
        if (log >= 0) {
            dup2(log, STDOUT_FILENO);
            dup2(log, STDERR_FILENO);
            ::close(log);
        }
        // The desktop preview has no radios: helpers on one computer meet through files instead.
        if (!o.rgds_os && !getenv("RGDS_BEAM_AIR")) setenv("RGDS_BEAM_AIR", air.c_str(), 1);
        std::vector<char*> argv;
        for (auto& arg : args) argv.push_back(arg.data());
        argv.push_back(nullptr);
        execvp(argv[0], argv.data());
        _exit(127);
    }
    if (child > 0) beam.child = child;
}

// One command to the helper, as a JSON datagram; false when it is not listening (yet).
bool App::beam_say(const std::string& json) {
    const fs::path path = beam_run_folder() / "beam.sock";
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    if (path.string().size() >= sizeof(address.sun_path)) return false;
    std::strncpy(address.sun_path, path.c_str(), sizeof(address.sun_path) - 1);
    const int fd = socket(AF_UNIX, SOCK_DGRAM, 0);
    if (fd < 0) return false;
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    const bool sent = sendto(fd, json.data(), json.size(), 0, reinterpret_cast<sockaddr*>(&address), sizeof(address)) ==
                      ssize_t(json.size());
    ::close(fd);
    return sent;
}

// A command for a helper that may only now be starting: it waits in a queue the poll sends on (never a frame spent
// waiting here), and gives up with a word after a few seconds.
void App::beam_command(const std::string& json) {
    if (beam.pending.empty() && beam_say(json)) return;
    if (beam.pending.empty()) beam.pending_at = s.GetTicks();
    beam.pending.push_back(json);
    beam_start();
    beam.polled_at = 0;
}

void App::beam_visible(bool on) {
    if (on) {
        beam.visible_asked = s.GetTicks();
        std::string name = ds_owner_name();
        if (name.empty() || name == "RG DS Core") name = "RG DS";
        std::ostringstream json;
        json << "{\"cmd\":\"visible\",\"minutes\":10,\"name\":" << std::quoted(name) << "}";
        beam_command(json.str());
    } else if (beam_running()) beam_say("{\"cmd\":\"hide\"}");
    beam.polled_at = 0;
    dirty = true;
}

// Run once a loop: the helper's state, what it means for the shade and the library.
void App::beam_poll(Uint32 now) {
    while (!beam.pending.empty() && beam_say(beam.pending.front())) {
        beam.pending.erase(beam.pending.begin());
        beam.polled_at = 0;
    }
    if (!beam.pending.empty() && now - beam.pending_at > 4000) {
        beam.pending.clear();
        notify("Beam did not start.", toast::Severity::Error);
    }
    const bool open = cc.sheet == cc::Sheet::Beam && cc.shade.visible();
    const bool busy = !beam.status.job.empty();
    const Uint32 every = open || busy ? 120 : 1000;
    if (!beam_running() && beam.child <= 0 && beam.status.outcome.empty() && !open) return;
    if (now - beam.polled_at < every) return;
    beam.polled_at = now;
    const auto before = beam.status;
    beam.status = beam::parse(fields(o.data / "session/beam.ini"));
    if (beam.child > 0 && waitpid(beam.child, nullptr, WNOHANG) == beam.child) beam.child = -1;
    // Open, it stays visible: asked again now and then, so it is still there ten minutes after the shade goes.
    if (open && !cc_wireless_locked() && beam.status.visible && now - beam.visible_asked > 60000) beam_visible(true);
    const auto& st = beam.status;
    // Someone wants to send us something: the shade comes down by itself with the question in it.
    if (st.job == "asked" && st.role == "receiver") {
        const std::string key = st.peer_id + "\x1f" + st.title + "\x1f" + std::to_string(st.count);
        if (key != beam.incoming_seen) {
            beam.incoming_seen = key;
            if (cc_available()) {
                if (!cc.shade.visible() || cc.shade.target == 0) {
                    cc_gesture_at = s.GetTicks(); // keeps the page drawn ahead usable
                    cc_open();
                }
                if (cc.sheet != cc::Sheet::Beam) cc_open_sheet(cc::Sheet::Beam);
                cc.sheet_focus = 1; // Accept
                haptics.play(Haptic::Open);
            } else
                notify(beam_fill(locale.text(st.system == "music" ? "{name} wants to send you music."
                                                                  : "{name} wants to send you games."),
                                 st.peer));
        }
    }
    // Games that arrived: the library looks again; music: the player does. A word if the shade is not watching.
    if (st.outcome == "done" && st.result_role == "receiver" && st.result_count > 0 &&
        st.result_serial != beam.library_serial) {
        if (!beam.library_serial.empty() || before.alive) {
            const bool games = st.result_count > st.result_music;
            if (games && !o.game_menu && !launching) rescan_games(true);
            if (st.result_music > 0) {
                beam.albums_loaded = false;
                if (music_ready && music.alive) music.send("rescan", now);
            }
            if (!open)
                notify(beam_fill(locale.text(!games                 ? "Music from {name} is in your music."
                                             : st.result_count == 1 ? "A game from {name} is in your library."
                                                                    : "Games from {name} are in your library."),
                                 st.result_peer),
                       toast::Severity::Success);
        }
        beam.library_serial = st.result_serial;
    } else if (beam.library_serial.empty() && !st.result_serial.empty()) beam.library_serial = st.result_serial;
    if (!open && before.job != st.job && st.job.empty() && st.outcome == "done" && st.result_role == "sender")
        notify(beam_fill(locale.text("Sent to {name}."), st.result_peer), toast::Severity::Success);
    if (!open && before.job == "moving" && st.job.empty() && st.outcome == "failed")
        notify(st.message, toast::Severity::Error);
    const beam::View view = beam::view_for(st, beam.chosen, beam.acknowledged);
    if (view != beam.shown) {
        if (view == beam::View::Done) haptics.play(Haptic::Save);
        else if (view == beam::View::Failed) haptics.play(Haptic::Back);
        beam.shown = view;
        beam.view_at = now;
        if (cc.sheet == cc::Sheet::Beam) {
            cc.sheet_focus = view == beam::View::Incoming ? 1 : view == beam::View::People && st.peers.size() ? 2 : 0;
            cc.sheet_scroll = 0;
        }
    }
    if (before.peers.size() != st.peers.size() || before.job != st.job || before.done != st.done ||
        before.outcome != st.outcome || before.visible != st.visible)
        dirty = true;
}

// The Control Center's tile: what Beam is doing, in a few words.
std::string App::beam_tile_state() {
    const auto& st = beam.status;
    if (cc_wireless_locked()) return locale.text("Not on this profile");
    if (st.job == "asked") return beam_fill(locale.text("From {name}"), st.peer);
    if (st.job == "knocking") return locale.text("Waiting…");
    if (st.job == "linking") return locale.text("Connecting…");
    if (st.job == "moving") return std::to_string(int(st.fraction() * 100)) + "%";
    if (!st.visible) return locale.text("Off");
    if (!st.peers.empty())
        return st.peers.size() == 1 ? st.peers[0].name
                                    : beam_fill(locale.text("{name} nearby"), std::to_string(st.peers.size()));
    return locale.text("Looking…");
}

bool App::beam_lit() { return beam.status.visible || !beam.status.job.empty(); }

void App::beam_tile_press() {
    if (cc_wireless_locked()) return notify("Not on this profile");
    if (!beam.status.job.empty()) return cc_open_sheet(cc::Sheet::Beam);
    const bool on = !beam.status.visible;
    beam_visible(on);
    sound_intent(on ? MenuCue::Enable : MenuCue::Disable);
    if (on) cc_open_sheet(cc::Sheet::Beam); // turning it on is wanting to see who is there
}

void App::beam_sheet_opened() {
    beam.chosen = beam::View::People;
    beam.view_at = s.GetTicks();
    if (!cc_wireless_locked() && beam.status.job.empty()) beam_visible(true);
    const beam::View view = beam::view_for(beam.status, beam.chosen, beam.acknowledged);
    beam.shown = view;
    cc.sheet_focus = view == beam::View::Incoming ? 1 : 0;
}

// ---- the games

// What a game takes on the card: its file, or a disc sheet's tracks beside it, or a folder game's folder.
uint64_t App::beam_game_size(const Game& game) {
    const std::string key = game.path.string();
    if (auto it = beam.sizes.find(key); it != beam.sizes.end()) return it->second;
    std::error_code ec;
    uint64_t total = 0;
    auto ext = game.path.extension().string();
    for (auto& c : ext) c = char(std::tolower(static_cast<unsigned char>(c)));
    const bool sheet = ext == ".cue" || ext == ".m3u" || ext == ".gdi" || ext == ".ccd" || ext == ".scummvm";
    const fs::path folder = game.path.parent_path();
    const std::string shelf = folder.filename().string();
    const std::string lower = beam_lower(shelf);
    const bool own_folder = sheet && !shelf.empty() && lower != "nds" && !games_folder(lower);
    if (own_folder) {
        for (fs::recursive_directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec))
            if (it->is_regular_file(ec)) total += it->file_size(ec);
    } else {
        total = fs::file_size(game.path, ec);
        if (ec) total = 0;
        if (sheet) {
            // Tracks named after the sheet beside it in a system's folder.
            const std::string stem = game.path.stem().string();
            for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec))
                if (it->path() != game.path && it->path().filename().string().rfind(stem, 0) == 0 &&
                    it->is_regular_file(ec))
                    total += it->file_size(ec);
        }
    }
    beam.sizes[key] = total;
    return total;
}

// The games view's order: by system, as the Systems page has them, then by title.
void App::beam_games_prepare() {
    beam.order.clear();
    for (size_t i = 0; i < all_games.size(); i++)
        if (!all_games[i].demo && !all_games[i].path.empty()) beam.order.push_back(i);
    auto rank = [](const std::string& id) {
        const auto& list = systems();
        for (size_t i = 0; i < list.size(); i++)
            if (id == list[i].id) return int(i);
        return int(list.size());
    };
    std::stable_sort(beam.order.begin(), beam.order.end(), [&](size_t a, size_t b) {
        const Game &x = all_games[a], &y = all_games[b];
        const int rx = rank(x.system), ry = rank(y.system);
        if (rx != ry) return rx < ry;
        return beam_lower(x.title) < beam_lower(y.title);
    });
}

uint64_t App::beam_picked_size() {
    uint64_t total = 0;
    for (size_t index : beam.order)
        if (beam.picked.count(all_games[index].path.string())) total += beam_game_size(all_games[index]);
    for (const auto& album : beam.albums)
        if (beam.picked.count(beam_music_mark + album.path)) total += album.bytes;
    return total;
}

void App::beam_choose_peer(const beam::Peer& peer) {
    if (peer.busy) return notify(beam_fill(locale.text("{name} is busy right now."), peer.name));
    beam.to_id = peer.id;
    beam.to_name = peer.name;
    beam.to_colour = peer.colour;
    beam.to_plus = peer.plus;
    beam.picked.clear();
    beam_games_prepare();
    if (!beam.albums_loaded && !o.music_dirs.empty()) {
        beam.albums = beam::albums(o.music_dirs.front(), beam::song_extension);
        beam.albums_loaded = true;
    }
    if (beam.order.empty() && !beam.albums.empty()) beam.tab = 1;
    beam.chosen = beam::View::Games;
    beam.shown = beam::View::Games;
    beam.view_at = s.GetTicks();
    cc.sheet_focus = beam_list_count() ? 2 : 0;
    cc.sheet_scroll = 0;
    sound_intent(MenuCue::Open);
}

void App::beam_send() {
    if (beam.picked.empty()) return notify(beam.tab ? "Pick an album first." : "Pick a game first.");
    std::ostringstream items;
    items << '[';
    bool first = true;
    for (size_t index : beam.order) {
        const Game& game = all_games[index];
        if (!beam.picked.count(game.path.string())) continue;
        if (!first) items << ',';
        first = false;
        items << "{\"path\":" << std::quoted(game.path.string()) << ",\"system\":" << std::quoted(game.system)
              << ",\"title\":" << std::quoted(game.title) << '}';
    }
    for (const auto& album : beam.albums) {
        if (!beam.picked.count(beam_music_mark + album.path)) continue;
        if (!first) items << ',';
        first = false;
        items << "{\"path\":" << std::quoted(album.path)
              << ",\"system\":\"music\",\"title\":" << std::quoted(album.title) << '}';
    }
    items << ']';
    const fs::path file = o.data / "session/beam-send.json";
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    {
        std::ofstream out(file, std::ios::trunc);
        out << items.str();
    }
    std::ostringstream json;
    json << "{\"cmd\":\"send\",\"to\":" << std::quoted(beam.to_id) << ",\"file\":" << std::quoted(file.string()) << '}';
    beam_command(json.str());
    beam.chosen = beam::View::People;
    beam.polled_at = 0;
    sound_intent(MenuCue::Confirm);
    haptics.play(Haptic::Launch);
}

void App::beam_toggle_pick(int row) {
    if (row < 0 || row >= beam_list_count()) return;
    const std::string key =
        beam.tab ? beam_music_mark + beam.albums[size_t(row)].path : all_games[beam.order[size_t(row)]].path.string();
    const bool on = !beam.picked.count(key);
    if (on) beam.picked.insert(key);
    else beam.picked.erase(key);
    sound_intent(on ? MenuCue::Enable : MenuCue::Disable);
    haptics.play(Haptic::Tick);
}

// ---- the sheet's keys and touches (cc_sheet_key and cc_sheet_choose hand Beam's here)

int App::beam_list_count() {
    if (beam.shown == beam::View::People) return beam.status.visible ? int(beam.status.peers.size()) : 0;
    if (beam.shown == beam::View::Games) return int(beam.tab ? beam.albums.size() : beam.order.size());
    return 0;
}

// The buttons a view has (0 and 1 are its header's, or its two buttons below).
int App::beam_buttons() const {
    switch (beam.shown) {
    case beam::View::People: return 1;   // the switch
    case beam::View::Games: return 2;    // back, Send
    case beam::View::Incoming: return 2; // No thanks, Accept
    default: return 1;                   // Cancel, or OK
    }
}

void App::beam_choose(int row) {
    const auto& st = beam.status;
    switch (beam.shown) {
    case beam::View::People:
        if (row == 0) {
            const bool on = !st.visible;
            beam_visible(on);
            sound_intent(on ? MenuCue::Enable : MenuCue::Disable);
        } else if (row >= 2 && row - 2 < int(st.peers.size())) beam_choose_peer(st.peers[size_t(row - 2)]);
        break;
    case beam::View::Games:
        if (row == 0) {
            beam.chosen = beam.shown = beam::View::People;
            beam.view_at = s.GetTicks();
            cc.sheet_focus = 0;
            cc.sheet_scroll = 0;
            sound_intent(MenuCue::Back);
        } else if (row == 1) beam_send();
        else if (row == beam_tab_hit || row == beam_tab_hit + 1) {
            const int tab = row - beam_tab_hit;
            if (tab == 1 && o.music_dirs.empty()) return notify("This handheld has no music folder.");
            if (tab != beam.tab) {
                beam.tab = tab;
                cc.sheet_focus = beam_list_count() ? 2 : 0;
                cc.sheet_scroll = 0;
                beam.view_at = s.GetTicks();
                sound_intent(MenuCue::Navigate);
                haptics.play(Haptic::Tick);
            }
        } else beam_toggle_pick(row - 2);
        break;
    case beam::View::Incoming:
        if (row == 1) {
            beam_command("{\"cmd\":\"accept\"}");
            sound_intent(MenuCue::Confirm);
            haptics.play(Haptic::Launch);
        } else if (row == 0) {
            beam_command("{\"cmd\":\"decline\"}");
            sound_intent(MenuCue::Back);
        }
        beam.polled_at = 0;
        break;
    case beam::View::Waiting:
    case beam::View::Moving:
        if (row == 0) {
            beam_say("{\"cmd\":\"cancel\"}");
            sound_intent(MenuCue::Back);
            beam.polled_at = 0;
        }
        break;
    case beam::View::Done:
    case beam::View::Failed:
        if (row == 0) {
            beam.acknowledged = st.outcome + st.result_serial + st.message;
            beam.chosen = beam.shown = beam::View::People;
            beam.view_at = s.GetTicks();
            cc.sheet_focus = st.peers.empty() ? 0 : 2;
            beam_say("{\"cmd\":\"clear\"}");
            sound_intent(MenuCue::Confirm);
        }
        break;
    }
    dirty = true;
}

void App::beam_key(int code) {
    const beam::View v = beam.shown;
    const int count = beam_list_count(), buttons = beam_buttons();
    int f = cc.sheet_focus;
    if (code == 3 || code == 7) {
        // B steps back where there is somewhere to step back to; it never answers a request by itself.
        if (v == beam::View::Games) return beam_choose(0);
        if (v == beam::View::Done || v == beam::View::Failed) return beam_choose(0);
        return cc_close_sheet();
    }
    if (code == 2 || code == 4) return beam_choose(f);
    if (code == 11 && v == beam::View::Games) return beam_choose(1);                           // X sends
    if (code == 12 && v == beam::View::Games) return beam_choose(beam_tab_hit + 1 - beam.tab); // Y: Games / Music
    if (v == beam::View::Games && (code == 13 || code == 14) && f < 2)
        return beam_choose(beam_tab_hit + (code == 14 ? 1 : 0)); // L / R on the header: the tabs
    if (v == beam::View::Games && beam.tab == 1 && (code == 13 || code == 14) && f >= 2) {
        f = std::clamp(f + (code == 14 ? 8 : -8), 2, count + 1); // a page of albums
    } else if (v == beam::View::Games && beam.tab == 0 && (code == 13 || code == 14) && f >= 2 && !beam.order.empty()) {
        // L and R jump a system back or on.
        const std::string here = all_games[beam.order[size_t(f - 2)]].system;
        int row = f - 2;
        if (code == 14) {
            while (row < count - 1 && all_games[beam.order[size_t(row)]].system == here) row++;
        } else {
            while (row > 0 && all_games[beam.order[size_t(row - 1)]].system == here) row--;
            if (row == f - 2 && row > 0) {
                const std::string before = all_games[beam.order[size_t(row - 1)]].system;
                while (row > 0 && all_games[beam.order[size_t(row - 1)]].system == before) row--;
            }
        }
        f = 2 + row;
    } else if (code == 0 || code == 13) f = f == 1 ? 0 : f;
    else if (code == 1 || code == 14) f = f == 0 && buttons > 1 ? 1 : f;
    else if (code == 8) f = f <= 1 ? f : f == 2 ? 0 : f - 1;
    else if (code == 9) f = f <= 1 ? (count ? 2 : f) : std::min(count + 1, f + 1);
    if (f != cc.sheet_focus) {
        cc.sheet_focus = f;
        cc_sheet_follow();
        sound_intent(MenuCue::Navigate);
    }
    dirty = true;
}

// The row or button under (x, y) in shade coordinates, as cc_sheet_hit counts them.
int App::beam_hit(int x, int y) {
    const SDL_Rect box = cc_list_box;
    if (!point_in(box, x, y)) return -1;
    const beam::View v = beam.shown;
    if (v == beam::View::People || v == beam::View::Games) {
        if (y < box.y + beam_head) {
            if (v == beam::View::People) return x >= box.x + box.w - 140 ? 0 : -1;
            if (x >= box.x + 290 && x < box.x + 290 + 156) return beam_tab_hit + (x >= box.x + 290 + 78 ? 1 : 0);
            if (x < box.x + 180) return 0;
            return x >= box.x + box.w - 150 ? 1 : -1;
        }
        const int row = (y - box.y - beam_head + cc.sheet_scroll) / beam_row;
        return row >= 0 && row < beam_list_count() ? 2 + row : -1;
    }
    // The views with buttons along the bottom.
    const int by = box.y + box.h - 56;
    if (y < by || y > by + 44) return -1;
    if (beam_buttons() == 2) return x < box.x + box.w / 2 ? 0 : 1;
    return 0;
}

// ---- drawing

// Beam's symbol: a dot sending two arcs out to the right.
void App::beam_glyph(SDL_Renderer* r, int cx, int cy, int size, Color ink) {
    const float k = size / 24.f;
    fill_round(r, cx - int(8 * k) - int(3 * k), cy - int(3 * k), int(6 * k), int(6 * k), int(3 * k), ink);
    // Each arc as a run of small round dots, so it stays smooth at the RG DS Plus's scale too.
    const int dot = std::max(2, int(std::lround(2.6f * k)));
    for (int arc = 0; arc < 2; arc++) {
        const float radius = (7 + arc * 6) * k;
        for (int i = -42; i <= 42; i += 6) {
            const float a = float(i) * 3.14159f / 180.f;
            const int x = int(std::lround(cx - 8 * k + std::cos(a) * radius)),
                      y = int(std::lround(cy + std::sin(a) * radius));
            fill_round(r, x - dot / 2, y - dot / 2, dot, dot, dot / 2, ink);
        }
    }
}

// A person's round badge: their DS colour and the first letter of their name.
void App::beam_avatar(SDL_Renderer* r, int cx, int cy, int radius, const std::string& name, int colour, bool plus) {
    const Color fill = rgds::ds_colours[size_t(std::clamp(colour, 0, 15))].rgb;
    alpha_round(r, cx - radius, cy - radius + 2, radius * 2, radius * 2, radius, shadow_colour(), 40);
    fill_round(r, cx - radius, cy - radius, radius * 2, radius * 2, radius, fill);
    alpha_round(r, cx - radius + 3, cy - radius + 2, radius * 2 - 6, radius - 2, radius - 3, Color{255, 255, 255}, 46);
    const Color ink = rgds::relative_luminance(fill) > .45 ? Color{20, 24, 30} : Color{255, 255, 255};
    const std::string letter = beam::initial(name);
    const int size = std::max(12, radius);
    raw_label_colour(r, letter, cx - label_width(letter, size, false) / 2, centred_label_y(letter, size, cy), size, ink,
                     radius * 2);
    if (plus) {
        // A small "+" on the badge's shoulder for an RG DS Plus.
        const int px = cx + radius * 7 / 10, py = cy - radius * 7 / 10;
        fill_round(r, px - 8, py - 8, 16, 16, 8, theme.at("panel"));
        fill_round(r, px - 6, py - 6, 12, 12, 6, theme.at("accent"));
        tint_rect(r, px - 3, py - 1, 7, 2, theme.at("on_accent"));
        tint_rect(r, px - 1, py - 3, 2, 7, theme.at("on_accent"));
    }
}

void App::beam_button(SDL_Renderer* r, SDL_Rect box, int index, const std::string& words, const std::string& badge,
                      bool primary, bool live) {
    const int buttons = beam_buttons();
    const int w = buttons == 2 ? (box.w - 48) / 2 : 220;
    const int x = buttons == 2 ? box.x + 16 + index * (w + 16) : box.x + (box.w - w) / 2;
    const int y = box.y + box.h - 56;
    const bool focus = live && cc.keys && cc.sheet_focus == index;
    const bool down = live && cc.touch == cc::Ui::Touch::Press && pointer_down && cc.press == index;
    if (focus) round_rect(r, x - 4, y - 4, w + 8, 48, 16, "accent");
    footer_button(r, x, y, w, words, badge, primary, down);
}

void App::beam_draw_sheet(SDL_Renderer* r, SDL_Rect box, bool live) {
    const Uint32 now = s.GetTicks();
    const auto& st = beam.status;
    const beam::View v = live ? beam.shown : beam::View::People;
    const Color accent = theme.at("accent"), ink = theme.at("ink"), muted = theme.at("muted");
    // Each view rises a little into place as it comes.
    const double rise = preferences.animations ? cc_ease(std::min(1.0, (now - beam.view_at) / 240.0)) : 1;
    if (rise < 1) micro_until = std::max(micro_until, now + 40);
    const int lift = int(std::lround((1 - rise) * 14));
    const bool pressing = live && cc.touch == cc::Ui::Touch::Press && pointer_down;
    const bool animate = preferences.animations;
    auto dots = [&](int x, int y, Color colour) {
        // Three dots taking turns, for anything that waits.
        for (int i = 0; i < 3; i++) {
            const double phase = animate ? std::sin(now * .008 - i * .9) * .5 + .5 : .6;
            fill_round(r, x + i * 12, y - int(phase * 4), 6, 6, 3, blend(theme.at("line"), colour, int(phase * 100)));
        }
        if (animate) micro_until = std::max(micro_until, now + 40);
    };
    if (v == beam::View::People || v == beam::View::Games) {
        const bool games = v == beam::View::Games;
        if (!games) {
            beam_glyph(r, box.x + 30, box.y + 30, 24, accent);
            label(r, "Beam", box.x + 54, box.y + 9, 22, "ink", 200);
            std::string sub;
            if (cc_wireless_locked()) sub = locale.text("Not on this profile");
            else if (!st.visible) sub = locale.text("Send games to an RG DS nearby");
            else {
                sub = beam_fill(locale.text("Others nearby see you as {name}"), st.me.empty() ? "RG DS" : st.me);
            }
            raw_label(r, sub, box.x + 54, box.y + 36, 14, "muted", box.w - 54 - 150);
            const int sx = box.x + box.w - 76;
            if (live && cc.keys && cc.sheet_focus == 0) round_rect(r, sx - 6, box.y + 12, 56, 40, 20, "focus");
            draw_toggle(r, sx, box.y + 18, "cc-beam", st.visible, !cc_wireless_locked());
        } else {
            // Back, who to, and Send.
            const bool focus_back = live && cc.keys && cc.sheet_focus == 0;
            if (focus_back) round_rect(r, box.x + 8, box.y + 10, 40, 40, 20, "focus");
            cc_symbol(r, SettingsIcon::Back, box.x + 28, box.y + 30, 18, accent);
            beam_avatar(r, box.x + 72, box.y + 30, 17, beam.to_name, beam.to_colour, beam.to_plus);
            raw_label(r, beam_fill(locale.text("To {name}"), beam.to_name), box.x + 98, box.y + 9, 20, "ink", 184);
            const int picked = int(beam.picked.size());
            int albums = 0;
            for (const auto& key : beam.picked) albums += key.rfind(beam_music_mark, 0) == 0;
            const std::string sub = picked == 0 ? locale.text("Pick what to send")
                                                : beam_count_words(locale, picked - albums, albums) + " · " +
                                                      beam::size_text(beam_picked_size());
            raw_label(r, sub, box.x + 98, box.y + 35, 14, picked ? "accent" : "muted", 184);
            // Games | Music: two pills, the chosen one filled; Y or L/R switch.
            for (int tab = 0; tab < 2; tab++) {
                const int tx = box.x + 290 + tab * 80, ty = box.y + 14, tw = 76, th = 32;
                const bool on = beam.tab == tab, down = pressing && cc.press == beam_tab_hit + tab;
                const bool none = tab == 1 && o.music_dirs.empty();
                if (on) fill_round(r, tx, ty, tw, th, th / 2, accent);
                else round_rect(r, tx, ty, tw, th, th / 2, down ? "focus" : "slot");
                const std::string word = locale.text(tab ? "Music" : "Games");
                const int ww = label_width(word, 15, false);
                raw_label_colour(r, word, tx + (tw - ww) / 2, centred_label_y(word, 15, ty + th / 2), 15,
                                 on     ? theme.at("on_accent")
                                 : none ? muted
                                        : ink,
                                 tw);
            }
            const int bw = 128, bx = box.x + box.w - bw - 14, by = box.y + 10;
            const bool focus_send = live && cc.keys && cc.sheet_focus == 1;
            if (focus_send) round_rect(r, bx - 4, by - 4, bw + 8, 48, 16, "accent");
            Color fill = picked ? accent : blend(theme.at("panel"), theme.at("background"), 40);
            footer_button(r, bx, by, bw, "Send", cc.keys ? "X" : "", picked > 0, pressing && cc.press == 1,
                          picked ? nullptr : &fill);
        }
        tint_rect(r, box.x + 16, box.y + beam_head - 4, box.w - 32, 1, theme.at("line"));
        SDL_Rect rows_clip{box.x, box.y + beam_head, box.w, box.h - beam_head - 4};
        s.RenderSetClipRect(r, &rows_clip);
        const int count = live ? beam_list_count() : 0;
        if (!games && count == 0) {
            // Nobody yet: a slow ripple out from this handheld's own badge while it looks.
            const int cx = box.x + box.w / 2, cy = box.y + beam_head + 98 - lift;
            if (st.visible && animate) {
                for (int ring = 0; ring < 3; ring++) {
                    const double t = std::fmod(now / 2400.0 + ring / 3.0, 1.0);
                    const int radius = 26 + int(t * 86);
                    const int alpha = int((1 - t) * (preferences.dark ? 70 : 55));
                    alpha_round(r, cx - radius, cy - radius, radius * 2, radius * 2, radius, accent, alpha / 3);
                    round_rect(r, cx - radius + 1, cy - radius + 1, radius * 2 - 2, radius * 2 - 2, radius - 1,
                               "panel");
                    alpha_round(r, cx - radius + 2, cy - radius + 2, radius * 2 - 4, radius * 2 - 4, radius - 2, accent,
                                alpha / 6);
                }
                micro_until = std::max(micro_until, now + 40);
            }
            const int colour = preferences.accent >= 0 && preferences.accent < 16 ? preferences.accent : 11;
            beam_avatar(r, cx, cy, 26, st.me.empty() ? ds_owner_name() : st.me, colour, false);
            const std::string lead = cc_wireless_locked() ? locale.text("Not on this profile")
                                     : !st.visible        ? locale.text("Beam is off")
                                                          : locale.text("Looking for handhelds nearby…");
            const std::string hint = cc_wireless_locked() ? ""
                                     : !st.visible
                                         ? locale.text("Turn it on to send and receive games. No Wi-Fi network needed.")
                                         : locale.text("Ask your friend to open Beam in their Control Center.");
            const int ty = cy + 50;
            raw_label(r, lead, cx - std::min(box.w - 40, label_width(lead, 18, false)) / 2, ty, 18, "ink", box.w - 40);
            if (!hint.empty())
                raw_label(r, hint, cx - std::min(box.w - 40, label_width(hint, 14, false)) / 2, ty + 28, 14, "muted",
                          box.w - 40);
        }
        if (games && count == 0) {
            const std::string none = beam.tab == 0          ? locale.text("No games in the library yet")
                                     : o.music_dirs.empty() ? locale.text("This handheld has no music folder")
                                                            : locale.text("No music yet");
            raw_label(r, none, box.x + box.w / 2 - std::min(box.w - 80, label_width(none, 18, false)) / 2,
                      box.y + beam_head + 70 - lift, 18, "muted", box.w - 80);
        }
        for (int i = 0; i < count; i++) {
            const int ry0 = box.y + beam_head + 4 + i * beam_row - cc.sheet_scroll + lift;
            if (ry0 + beam_row < rows_clip.y || ry0 > rows_clip.y + rows_clip.h) continue;
            const bool focus = live && cc.keys && cc.sheet_focus == i + 2;
            const bool down = pressing && cc.press == i + 2;
            const int cy = ry0 + (beam_row - 6) / 2;
            if (!games) {
                const auto& peer = st.peers[size_t(i)];
                if (focus || down)
                    round_rect(r, box.x + 10, ry0, box.w - 20, beam_row - 6, control_radius, focus ? "focus" : "slot");
                beam_avatar(r, box.x + 38, cy, 18, peer.name, peer.colour, peer.plus);
                raw_label(r, peer.name, box.x + 66, centred_label_y(peer.name, 18, cy - 9), 18,
                          peer.busy ? "muted" : "ink", box.w - 66 - 140);
                const std::string model = peer.plus ? "RG DS Plus" : "RG DS";
                const std::string where = peer.busy   ? locale.text("Busy")
                                          : peer.near ? locale.text("Right here")
                                                      : locale.text("Nearby");
                raw_label(r, model + " · " + where, box.x + 66, centred_label_y(model, 13, cy + 11), 13, "muted",
                          box.w - 66 - 140);
                if (!peer.busy) {
                    const std::string go = locale.text("Send games");
                    const int gw = label_width(go, 15, false);
                    raw_label(r, go, box.x + box.w - 48 - gw, centred_label_y(go, 15, cy), 15, "accent", gw + 4);
                    cc_symbol(r, SettingsIcon::Chevron, box.x + box.w - 32, cy, 14, accent);
                }
            } else if (beam.tab == 1) {
                // An album: a tick, its title and artist, how many songs and how big.
                const auto& album = beam.albums[size_t(i)];
                const bool on = beam.picked.count(beam_music_mark + album.path) > 0;
                if (focus || down)
                    round_rect(r, box.x + 10, ry0, box.w - 20, beam_row - 6, control_radius, focus ? "focus" : "slot");
                if (on) {
                    fill_round(r, box.x + 20, cy - 11, 22, 22, 11, accent);
                    check_mark(r, box.x + 31, cy, theme.at("on_accent"));
                } else {
                    round_rect(r, box.x + 20, cy - 11, 22, 22, 11, "line");
                    round_rect(r, box.x + 22, cy - 9, 18, 18, 9, focus ? "focus" : "panel");
                }
                const std::string right =
                    (album.songs == 1 ? locale.text("1 song")
                                      : beam_fill(locale.text("{name} songs"), std::to_string(album.songs))) +
                    " · " + beam::size_text(album.bytes);
                const int rw = label_width(right, 14, false);
                const int room = box.w - 54 - rw - 40;
                if (album.artist.empty())
                    raw_label(r, album.title, box.x + 54, centred_label_y(album.title, 17, cy), 17, "ink", room);
                else {
                    raw_label(r, album.title, box.x + 54, centred_label_y(album.title, 16, cy - 9), 16, "ink", room);
                    raw_label(r, album.artist, box.x + 54, centred_label_y(album.artist, 13, cy + 10), 13, "muted",
                              room);
                }
                raw_label(r, right, box.x + box.w - 22 - rw, centred_label_y(right, 14, cy), 14, "muted", rw + 4);
            } else {
                const Game& game = all_games[beam.order[size_t(i)]];
                const bool on = beam.picked.count(game.path.string()) > 0;
                // A system heading where a new system starts.
                if (focus || down)
                    round_rect(r, box.x + 10, ry0, box.w - 20, beam_row - 6, control_radius, focus ? "focus" : "slot");
                if (on) {
                    fill_round(r, box.x + 20, cy - 11, 22, 22, 11, accent);
                    check_mark(r, box.x + 31, cy, theme.at("on_accent"));
                } else {
                    round_rect(r, box.x + 20, cy - 11, 22, 22, 11, "line");
                    round_rect(r, box.x + 22, cy - 9, 18, 18, 9, focus ? "focus" : "panel");
                }
                const auto& list = systems();
                size_t sys = 0;
                while (sys < list.size() && game.system != list[sys].id) sys++;
                const std::string badge = sys < list.size() ? list[sys].badge : "";
                const std::string size = beam::size_text(beam_game_size(game));
                const int sw = label_width(size, 14, false), bw = label_width(badge, 12, false) + 14;
                raw_label(r, game.title, box.x + 54, centred_label_y(game.title, 17, cy), 17, "ink",
                          box.w - 54 - sw - bw - 44);
                raw_label(r, size, box.x + box.w - 22 - sw, centred_label_y(size, 14, cy), 14, "muted", sw + 4);
                if (!badge.empty()) {
                    const int bx = box.x + box.w - 30 - sw - bw;
                    round_rect(r, bx, cy - 11, bw, 22, 11, "slot");
                    raw_label(r, badge, bx + 7, centred_label_y(badge, 12, cy), 12, "muted", bw);
                }
            }
        }
        const int view = box.h - beam_head - 8, total = count * beam_row;
        if (total > view) {
            const int bar = std::max(30, view * view / total),
                      at = (view - bar) * cc.sheet_scroll / std::max(1, total - view);
            fill_round(r, box.x + box.w - 7, box.y + beam_head + 2 + at, 4, bar, 2, theme.at("line"));
        }
        s.RenderSetClipRect(r, &box);
        return;
    }
    const int cx = box.x + box.w / 2;
    if (v == beam::View::Incoming) {
        const int ay = box.y + 58 - lift;
        if (animate) {
            // The badge breathes while it waits for an answer.
            const double t = std::fmod(now / 1600.0, 1.0);
            const int radius = 34 + int(t * 22);
            alpha_round(r, cx - radius, ay - radius, radius * 2, radius * 2, radius,
                        rgds::ds_colours[size_t(st.peer_colour)].rgb, int((1 - t) * 50));
            micro_until = std::max(micro_until, now + 40);
        }
        beam_avatar(r, cx, ay, 34, st.peer, st.peer_colour, st.peer_plus);
        const std::string who = beam_fill(locale.text("{name} wants to send you"), st.peer);
        raw_label(r, who, cx - std::min(box.w - 40, label_width(who, 17, false)) / 2, ay + 44, 17, "muted", box.w - 40);
        const std::string what = beam::games_text(st.title, st.count);
        const int ww = std::min(box.w - 60, label_width(what, 24, false));
        raw_label(r, what, cx - ww / 2, ay + 70, 24, "ink", box.w - 60);
        // The system's tile and the size.
        const auto& list = systems();
        size_t sys = 0;
        while (sys < list.size() && st.system != list[sys].id) sys++;
        const std::string size = beam::size_text(st.total);
        const bool song = st.system == "music";
        const int sw = label_width(size, 16, false), group = (sys < list.size() || song ? 34 : 0) + sw;
        int gx = cx - group / 2;
        if (song) {
            music_glyph(r, MusicGlyph::Note, gx + 13, ay + 121, 22, accent);
            gx += 34;
        } else if (sys < list.size()) {
            system_icon(r, sys, gx, ay + 108, 26);
            gx += 34;
        }
        raw_label(r, size, gx, centred_label_y(size, 16, ay + 121), 16, "muted", sw + 4);
        beam_button(r, box, 0, "No thanks", cc.keys ? "B" : "", false, live);
        beam_button(r, box, 1, "Accept", cc.keys ? "A" : "", true, live);
        return;
    }
    if (v == beam::View::Waiting) {
        // This handheld, the other one, and the dots travelling between them.
        const int ay = box.y + 92 - lift, gap = 150;
        const int colour = preferences.accent >= 0 && preferences.accent < 16 ? preferences.accent : 11;
        beam_avatar(r, cx - gap / 2 - 10, ay, 30, st.me, colour, false);
        beam_avatar(r, cx + gap / 2 + 10, ay, 30, st.peer, beam.to_colour, beam.to_plus);
        for (int i = 0; i < 5; i++) {
            const double t = animate ? std::fmod(now / 1100.0 + i / 5.0, 1.0) : i / 5.0;
            const int x = cx - gap / 2 + 26 + int(t * (gap - 52));
            const int alpha = int(std::sin(t * 3.14159) * 255);
            alpha_round(r, x - 3, ay - 3, 6, 6, 3, accent, alpha);
        }
        if (animate) micro_until = std::max(micro_until, now + 40);
        const std::string lead = beam_fill(locale.text("Waiting for {name} to accept"), st.peer);
        const int lw = std::min(box.w - 60, label_width(lead, 20, false));
        raw_label(r, lead, cx - lw / 2 - 18, ay + 56, 20, "ink", box.w - 60);
        dots(cx + lw / 2 - 10, ay + 70, accent);
        const std::string what = beam::games_text(st.title, st.count) + " · " + beam::size_text(st.total);
        raw_label(r, what, cx - std::min(box.w - 40, label_width(what, 15, false)) / 2, ay + 92, 15, "muted",
                  box.w - 40);
        beam_button(r, box, 0, "Cancel", cc.keys ? "B" : "", false, live);
        return;
    }
    if (v == beam::View::Moving) {
        // The cover of the game on its way, its name, a bar and the speed.
        const SDL_Rect art{box.x + 26, box.y + 26 - lift, 118, 118};
        fs::path cover;
        if (st.sending()) {
            for (const auto& game : all_games)
                if (game.title == st.title_now && game.system == st.system_now) {
                    cover = folder_for_game(game) / "box.bmp";
                    break;
                }
        } else if (!st.cover.empty()) cover = st.cover;
        bool drawn = false;
        if (!cover.empty()) {
            std::error_code ec;
            if (fs::exists(cover, ec)) {
                if (!media.ready(r, cover)) media.request(r, cover);
                drawn = media.draw(r, cover, art, false, 255, true, control_radius);
            }
        }
        if (!drawn) {
            fill_round(r, art.x, art.y, art.w, art.h, control_radius, theme.at("slot"));
            if (st.system_now == "music")
                music_glyph(r, MusicGlyph::Disc, art.x + art.w / 2, art.y + art.h / 2, preferences.rich_icons ? 56 : 40,
                            accent);
            const auto& list = systems();
            size_t sys = 0;
            while (sys < list.size() && st.system_now != list[sys].id) sys++;
            if (sys < list.size()) system_icon(r, sys, art.x + art.w / 2 - 28, art.y + art.h / 2 - 28, 56);
        }
        const int tx = art.x + art.w + 22, room = box.x + box.w - 24 - tx;
        const bool linking = st.job == "linking" || (st.job == "moving" && st.done == 0);
        const std::string head = linking        ? beam_fill(locale.text("Connecting to {name}"), st.peer)
                                 : st.sending() ? beam_fill(locale.text("Sending to {name}"), st.peer)
                                                : beam_fill(locale.text("From {name}"), st.peer);
        raw_label(r, head, tx, art.y + 2, 15, "muted", room - 40);
        if (linking) dots(tx + std::min(room - 40, label_width(head, 15, false)) + 8, art.y + 12, accent);
        const std::string title = st.title_now.empty() ? st.title : st.title_now;
        raw_label(r, title, tx, art.y + 26, 22, "ink", room);
        if (st.count > 1) {
            std::string words =
                beam_fill(locale.text("{name} of {count}"), std::to_string(std::min(st.count, st.game + 1)));
            const auto at = words.find("{count}");
            if (at != std::string::npos) words.replace(at, 7, std::to_string(st.count));
            raw_label(r, words, tx, art.y + 58, 15, "muted", room);
        }
        // The bar, with a glint that runs along what is done.
        const int bx = tx, by = art.y + 86, bw = room, bh = 12;
        fill_round(r, bx, by, bw, bh, bh / 2, theme.at("slot"));
        const double f = st.fraction();
        const int fw = std::max(bh, int(std::lround(bw * f)));
        if (!linking) {
            fill_round(r, bx, by, fw, bh, bh / 2, accent);
            if (animate && fw > 30) {
                const double t = std::fmod(now / 1300.0, 1.0);
                const int gx = bx + int(t * (fw + 40)) - 40;
                SDL_Rect clip{bx, by, fw, bh};
                s.RenderSetClipRect(r, &clip);
                alpha_round(r, gx, by + 1, 40, bh - 2, (bh - 2) / 2, Color{255, 255, 255}, 70);
                s.RenderSetClipRect(r, &box);
            }
        } else if (animate) {
            // Not yet moving: a short piece sweeping back and forth.
            const double t = std::sin(now * .004) * .5 + .5;
            fill_round(r, bx + int(t * (bw - 60)), by, 60, bh, bh / 2, blend(theme.at("slot"), accent, 70));
        }
        if (animate) micro_until = std::max(micro_until, now + 40);
        const std::string amount =
            linking ? locale.text("Both handhelds are making their own link…")
                    : beam::size_text(st.done) + " " + locale.text("of") + " " + beam::size_text(st.total);
        raw_label(r, amount, bx, by + 22, 14, "muted", room);
        if (!linking) {
            std::string speed = beam::rate_text(st.rate);
            const std::string left = locale.text(beam::eta_text(st.eta));
            if (!left.empty()) speed += (speed.empty() ? "" : " · ") + left;
            raw_label(r, speed, bx, by + 42, 14, "ink", room);
            const std::string percent = std::to_string(int(f * 100)) + "%";
            const int pw = label_width(percent, 14, false);
            raw_label(r, percent, bx + bw - pw, by + 22, 14, "accent", pw + 4);
        }
        beam_button(r, box, 0, "Stop", cc.keys ? "B" : "", false, live);
        return;
    }
    // How it ended.
    const bool done = v == beam::View::Done;
    const int ay = box.y + 70 - lift;
    const double pop = animate ? std::min(1.0, (now - beam.view_at) / 320.0) : 1;
    // The mark grows past its size and settles: a small celebration.
    const double scale = pop < .7 ? cc_ease(pop / .7) * 1.12 : 1.12 - (pop - .7) / .3 * .12;
    const int radius = std::max(4, int(std::lround(34 * scale)));
    fill_round(r, cx - radius, ay - radius, radius * 2, radius * 2, radius, done ? accent : theme.at("slot"));
    if (done) {
        // A big check drawn in as a stroke of round dots, the short leg first.
        const Color mark = theme.at("on_accent");
        const double draw = animate ? std::clamp((now - beam.view_at - 120) / 260.0, 0.0, 1.0) : 1;
        const float k = radius / 34.f;
        const float ax = -13 * k, ay0 = 1 * k, bx = -4 * k, by = 10 * k, ex = 14 * k, ey = -10 * k;
        const float first = std::hypot(bx - ax, by - ay0), second = std::hypot(ex - bx, ey - by);
        const float length = float(draw) * (first + second);
        const int dot = std::max(4, int(std::lround(6 * k)));
        for (float d = 0; d <= length; d += 1.5f) {
            float x, y;
            if (d <= first) x = ax + (bx - ax) * d / first, y = ay0 + (by - ay0) * d / first;
            else x = bx + (ex - bx) * (d - first) / second, y = by + (ey - by) * (d - first) / second;
            fill_round(r, cx + int(std::lround(x)) - dot / 2, ay + int(std::lround(y)) - dot / 2, dot, dot, dot / 2,
                       mark);
        }
        if (draw < 1) micro_until = std::max(micro_until, now + 40);
    } else {
        tint_rect(r, cx - 2, ay - 16, 4, 20, ink);
        tint_rect(r, cx - 2, ay + 9, 4, 5, ink);
    }
    if (pop < 1) micro_until = std::max(micro_until, now + 40);
    std::string lead, detail;
    if (done) {
        const bool sent = st.result_role == "sender";
        const int albums = st.result_music, games_in = st.result_count - albums;
        if (st.result_count == 0) lead = locale.text("They already had all of it");
        else if (sent) lead = beam_fill(locale.text("Sent to {name}"), st.result_peer);
        else if (games_in == 0)
            lead = beam_fill(locale.text(albums == 1 ? "Music from {name} is in your music"
                                                     : "{count} albums from {name} are in your music"),
                             st.result_peer);
        else if (albums == 0)
            lead = beam_fill(locale.text(games_in == 1 ? "A game from {name} is in your library"
                                                       : "{count} games from {name} are in your library"),
                             st.result_peer);
        else lead = beam_fill(locale.text("From {name}: all in"), st.result_peer);
        const auto at = lead.find("{count}");
        if (at != std::string::npos) lead.replace(at, 7, std::to_string(albums ? albums : games_in));
        // What it was, counted: "3 games · 2 albums".
        const std::string what = beam_count_words(locale, games_in, albums);
        if (!what.empty() && st.result_count > 0) detail = what;
        if (st.result_bytes > 0) {
            detail += (detail.empty() ? "" : " · ") + beam::size_text(st.result_bytes) + " " +
                      (st.result_seconds < 1 ? locale.text("in a moment")
                                             : locale.text("in") + " " + beam::clock_text(st.result_seconds));
            if (st.result_seconds > .5)
                detail += " · " + beam::rate_text(uint64_t(double(st.result_bytes) / st.result_seconds));
        }
        if (st.result_skipped > 0)
            detail +=
                (detail.empty() ? "" : " · ") +
                beam_fill(locale.text(st.result_skipped == 1 ? "1 was there already" : "{name} were there already"),
                          std::to_string(st.result_skipped));
    } else {
        lead = st.outcome == "declined"    ? st.message
               : st.outcome == "cancelled" ? locale.text("Stopped")
                                           : locale.text("That did not work");
        if (st.outcome != "declined") detail = st.message;
    }
    raw_label(r, lead, cx - std::min(box.w - 40, label_width(lead, 21, false)) / 2, ay + 50, 21, "ink", box.w - 40);
    if (!detail.empty())
        raw_label(r, detail, cx - std::min(box.w - 40, label_width(detail, 15, false)) / 2, ay + 82, 15, "muted",
                  box.w - 40);
    beam_button(r, box, 0, "OK", cc.keys ? "A" : "", true, live);
    (void)muted;
}
