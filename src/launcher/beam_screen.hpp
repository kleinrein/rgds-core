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
    for (auto& c : value) {
        c = char(std::tolower(static_cast<unsigned char>(c)));
    }
    return value;
}

// A sentence with one value in it, the way the catalogs translate them: "{0} games" with 3 is looked up as "3 games"
// (assets/locales, i18n.hpp patterns), so the value can sit wherever the language puts it.
std::string beam_t(const Locale& locale, const std::string& pattern, const std::string& value) {
    std::string source = pattern;
    const auto at = source.find("{0}");
    if (at != std::string::npos) {
        source.replace(at, 3, value);
    }
    return locale.text(source);
}

// The picker's categories: games, then the three kinds of media, each with its own folder on both handhelds.
constexpr const char* beam_kinds[4] = {"games", "music", "videos", "books"};
constexpr const char* beam_kind_words[4] = {"Games", "Music", "Videos", "Books"};
// Media picks sit beside game picks in one set, each behind its kind ("videos:/data/videos/…"), so they never mix.
const std::string beam_music_mark = "music:";

std::string beam_mark(int tab) {
    return std::string(beam_kinds[tab]) + ":";
}

std::vector<beam::Album>& beam_items(beam::Ui& b, int tab) {
    return tab == 1 ? b.albums : tab == 2 ? b.videos : b.books;
}

// Hit codes beyond any row: the category pill, then the drop-down's four rows, then a tap beside the drop-down.
constexpr int beam_tab_hit = 100000, beam_menu_away = beam_tab_hit + 9;
// The drop-down, in shade coordinates relative to the sheet box.
constexpr int beam_pill_x = 286, beam_pill_w = 150, beam_menu_row = 42;

// "2 games · 1 album · 3 videos"
std::string beam_count_words(Locale& locale, int games, int music, int videos = 0, int books = 0) {
    std::string out;
    auto add = [&](int count, const char* one, const char* many) {
        if (!count) {
            return;
        }
        out +=
            (out.empty() ? "" : " · ") + (count == 1 ? locale.text(one) : beam_t(locale, many, std::to_string(count)));
    };
    add(games, "1 game", "{0} games");
    add(music, "1 album", "{0} albums");
    add(videos, "1 video", "{0} videos");
    add(books, "1 book", "{0} books");
    return out;
}
} // namespace

// "Golden Sun and 2 more": the title as it is, the rest of the sentence from the catalogs.
std::string beam_more(const Locale& locale, const std::string& title, int count) {
    if (count <= 1) {
        return title;
    }
    return title + " " +
           (count == 2 ? locale.text("and 1 more") : beam_t(locale, "and {0} more", std::to_string(count - 1)));
}

// What arrived, in one sentence: "Books from Kari are in your books", or "Everything from Kari has arrived" for a mix.
std::string beam_arrived(const Locale& locale, const beam::Status& st) {
    const int media = st.result_music + st.result_videos + st.result_books, games = st.result_count - media;
    const std::string& who = st.result_peer;
    if (games > 0 && media == 0) {
        return beam_t(locale, games == 1 ? "A game from {0} is in your library" : "Games from {0} are in your library",
                      who);
    }
    if (games == 0 && media == st.result_music) {
        return beam_t(locale, "Music from {0} is in your music", who);
    }
    if (games == 0 && media == st.result_videos) {
        return beam_t(locale, "Videos from {0} are in your videos", who);
    }
    if (games == 0 && media == st.result_books) {
        return beam_t(locale, "Books from {0} are in your books", who);
    }
    return beam_t(locale, "Everything from {0} has arrived", who);
}

// ---- the helper

fs::path App::beam_run_folder() const {
    return o.rgds_os ? fs::path("/run/rgds/beam") : o.data / "beam";
}

fs::path App::beam_games_root() const {
    return o.rgds_os ? fs::path("/data/roms") : (o.roots.empty() ? o.data : o.roots.front());
}

bool App::beam_running() {
    if (beam.child > 0 && waitpid(beam.child, nullptr, WNOHANG) == beam.child) {
        beam.child = -1;
    }
    return beam.child > 0 || beam.status.alive;
}

// Asked for and not there yet: the helper is starting, or its radio is (seconds, when Bluetooth was off).
bool App::beam_starting() {
    return !beam.pending.empty() || beam.status.starting;
}

// Starts the helper if it is not running; it leaves by itself once Beam is neither visible nor moving anything.
void App::beam_start() {
    direct_stop();
    pocket_stop();
    if (beam.child > 0 && waitpid(beam.child, nullptr, WNOHANG) == 0) {
        return;
    }
    beam.child = -1;
    const fs::path app = o.app.empty() ? fs::current_path() : o.app;
    std::error_code ec;
    fs::create_directories(o.data / "logs", ec);
    fs::create_directories(beam_run_folder(), ec);
    const int colour = preferences.accent >= 0 && preferences.accent < 16 ? preferences.accent : 11;
    std::string name = ds_owner_name();
    if (name.empty() || name == "RG DS Core") {
        name = "RG DS";
    }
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
    if (!o.music_dirs.empty()) {
        args.insert(args.end(), {"--music", o.music_dirs.front().string()});
    }
    args.insert(args.end(),
                {"--videos", media_roots(false).front().string(), "--books", media_roots(true).front().string()});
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
        if (!o.rgds_os && !getenv("RGDS_BEAM_AIR")) {
            setenv("RGDS_BEAM_AIR", air.c_str(), 1);
        }
        std::vector<char*> argv;
        for (auto& arg : args) {
            argv.push_back(arg.data());
        }
        argv.push_back(nullptr);
        execvp(argv[0], argv.data());
        _exit(127);
    }
    if (child > 0) {
        beam.child = child;
    }
}

// One command to the helper, as a JSON datagram; false when it is not listening (yet).
bool App::beam_say(const std::string& json) {
    const fs::path path = beam_run_folder() / "beam.sock";
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    if (path.string().size() >= sizeof(address.sun_path)) {
        return false;
    }
    std::strncpy(address.sun_path, path.c_str(), sizeof(address.sun_path) - 1);
    const int fd = socket(AF_UNIX, SOCK_DGRAM, 0);
    if (fd < 0) {
        return false;
    }
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    const bool sent = sendto(fd, json.data(), json.size(), 0, reinterpret_cast<sockaddr*>(&address), sizeof(address)) ==
                      ssize_t(json.size());
    ::close(fd);
    return sent;
}

// A command for a helper that may only now be starting: it waits in a queue the poll sends on (never a frame spent
// waiting here), and gives up with a word after a few seconds.
void App::beam_command(const std::string& json) {
    if (beam.pending.empty() && beam_say(json)) {
        return;
    }
    if (beam.pending.empty()) {
        beam.pending_at = beam.started_at = s.GetTicks();
        beam.starts = 1;
    }
    if (std::find(beam.pending.begin(), beam.pending.end(), json) == beam.pending.end()) {
        beam.pending.push_back(json);
    }
    beam_start();
    beam.polled_at = 0;
}

void App::beam_visible(bool on) {
    if (on) {
        beam.visible_asked = s.GetTicks();
        std::string name = ds_owner_name();
        if (name.empty() || name == "RG DS Core") {
            name = "RG DS";
        }
        std::ostringstream json;
        json << "{\"cmd\":\"visible\",\"minutes\":10,\"name\":" << std::quoted(name) << "}";
        beam_command(json.str());
    } else {
        // Only the asks to be seen are taken back: a send or an accept still waiting for the helper is kept. A
        // helper still starting that is then asked for nothing leaves by itself.
        beam.pending.erase(
            std::remove_if(beam.pending.begin(), beam.pending.end(),
                           [](const std::string& c) { return c.find("\"cmd\":\"visible\"") != std::string::npos; }),
            beam.pending.end());
        if (beam_running()) {
            beam_say("{\"cmd\":\"hide\"}");
        }
    }
    beam.polled_at = 0;
    dirty = true;
}

// Run once a loop: the helper's state, what it means for the shade and the library.
void App::beam_poll(Uint32 now) {
    while (!beam.pending.empty() && beam_say(beam.pending.front())) {
        beam.pending.erase(beam.pending.begin());
        beam.polled_at = 0;
    }
    if (!beam.pending.empty()) {
        // The helper asked for may have been one on its way out (it takes a moment to put the radio away): once it
        // has gone a new one takes the commands. Only a helper that will not come up is an error.
        const bool gone = beam.child <= 0 || waitpid(beam.child, nullptr, WNOHANG) != 0;
        if (gone) {
            beam.child = -1;
        }
        if (now - beam.pending_at > 25000 || (gone && beam.starts >= 3 && now - beam.started_at > 1000)) {
            beam.pending.clear();
            notify("Beam did not start.", toast::Severity::Error);
        } else if (gone && now - beam.started_at > 500) {
            beam.started_at = now;
            beam.starts++;
            beam_start();
        }
        dirty = true;
    }
    const bool open = cc.sheet == cc::Sheet::Beam && cc.shade.visible();
    const bool busy = !beam.status.job.empty();
    const Uint32 every = open || busy ? 120 : 1000;
    // (the first look is for a helper an earlier menu left running)
    if (beam.polled_at && !beam_running() && beam.child <= 0 && beam.status.outcome.empty() && !open) {
        return;
    }
    if (beam.polled_at && now - beam.polled_at < every) {
        return;
    }
    beam.polled_at = std::max<Uint32>(1, now);
    const auto before = beam.status;
    auto said = fields(o.data / "session/beam.ini");
    std::error_code ec;
    if (!fs::exists(beam_run_folder() / "beam.sock", ec)) {
        said["pid"] = "0"; // the power went while it ran: what it wrote last is not how it is
    }
    beam.status = beam::parse(said);
    if (beam.child > 0 && waitpid(beam.child, nullptr, WNOHANG) == beam.child) {
        beam.child = -1;
    }
    // Open, it stays visible: asked again now and then, so it is still there ten minutes after the shade goes.
    if (open && !cc_wireless_locked() && beam.status.visible && now - beam.visible_asked > 60000) {
        beam_visible(true);
    }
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
                if (cc.sheet != cc::Sheet::Beam) {
                    cc_open_sheet(cc::Sheet::Beam);
                }
                cc.sheet_focus = 1; // Accept
                haptics.play(Haptic::Open);
            } else {
                notify(beam_t(locale, "{0} wants to send you something", st.peer));
            }
        }
    }
    // Games that arrived: the library looks again; music: the player does. A word if the shade is not watching.
    if (st.outcome == "done" && st.result_role == "receiver" && st.result_count > 0 &&
        st.result_serial != beam.library_serial) {
        if (!beam.library_serial.empty() || before.alive) {
            const bool games = st.result_count > st.result_music + st.result_videos + st.result_books;
            if (games && !o.game_menu && !launching) {
                rescan_games(true);
            }
            if (st.result_music > 0) {
                beam.albums_loaded = false;
                if (music_ready && music.alive) {
                    music.send("rescan", now);
                }
            }
            if (!open) {
                notify(beam_arrived(locale, st), toast::Severity::Success);
            }
        }
        beam.library_serial = st.result_serial;
    } else if (beam.library_serial.empty() && !st.result_serial.empty()) {
        beam.library_serial = st.result_serial;
    }
    if (!open && before.job != st.job && st.job.empty() && st.outcome == "done" && st.result_role == "sender") {
        notify(beam_t(locale, "Sent to {0}", st.result_peer), toast::Severity::Success);
    }
    if (!open && before.job == "moving" && st.job.empty() && st.outcome == "failed") {
        notify(locale.text(st.message), toast::Severity::Error);
    }
    const beam::View view = beam::view_for(st, beam.chosen, beam.acknowledged);
    if (view != beam.shown) {
        if (view == beam::View::Moving) { // a fresh scene: an empty bubble, no gulp yet
            beam.level = beam.bead_phase = 0;
            beam.gulp_game = -1;
            beam.gulp_at = beam.anim_at = 0;
        }
        if (view == beam::View::Done) {
            haptics.play(Haptic::Save);
        } else if (view == beam::View::Failed) {
            haptics.play(Haptic::Back);
        }
        beam.shown = view;
        beam.view_at = now;
        if (cc.sheet == cc::Sheet::Beam) {
            cc.sheet_focus = view == beam::View::Incoming ? 1 : view == beam::View::People && st.peers.size() ? 2 : 0;
            cc.sheet_scroll = 0;
        }
    }
    if (before.peers.size() != st.peers.size() || before.job != st.job || before.done != st.done ||
        before.outcome != st.outcome || before.visible != st.visible || before.starting != st.starting) {
        dirty = true;
    }
}

// The Control Center's tile: what Beam is doing, in a few words.
std::string App::beam_tile_state() {
    const auto& st = beam.status;
    if (cc_wireless_locked()) {
        return locale.text("Not on this profile");
    }
    if (st.job == "asked") {
        return beam_t(locale, "From {0}", st.peer);
    }
    if (st.job == "knocking") {
        return locale.text("Waiting…");
    }
    if (st.job == "linking") {
        return locale.text("Connecting…");
    }
    if (st.job == "moving") {
        return std::to_string(int(st.fraction() * 100)) + "%";
    }
    if (!st.visible) {
        return locale.text(beam_starting() ? "Starting…" : kid_locked() ? "Off" : "Send files");
    }
    if (!st.peers.empty()) {
        return st.peers.size() == 1 ? st.peers[0].name
                                    : beam_t(locale, "{0} handhelds nearby", std::to_string(st.peers.size()));
    }
    return locale.text("Looking…");
}

bool App::beam_lit() {
    return beam.status.visible || beam_starting() || !beam.status.job.empty();
}

void App::beam_tile_press() {
    if (cc_wireless_locked()) {
        return notify("Not on this profile");
    }
    if (!beam.status.job.empty() || beam_starting()) {
        return cc_open_sheet(cc::Sheet::Beam);
    }
    const bool on = !beam.status.visible;
    beam_visible(on);
    sound_intent(on ? MenuCue::Enable : MenuCue::Disable);
    if (on) {
        cc_open_sheet(cc::Sheet::Beam); // turning it on is wanting to see who is there
    }
}

void App::beam_sheet_opened() {
    beam.chosen = beam::View::People;
    beam.view_at = s.GetTicks();
    if (!beam.status.alive) { // how an earlier one ended is not news: only what happens from here on is
        const auto old = beam::parse(fields(o.data / "session/beam.ini"));
        beam.acknowledged = old.outcome + old.result_serial + old.message;
        beam.status.outcome.clear();
    }
    if (!cc_wireless_locked() && beam.status.job.empty()) {
        beam_visible(true);
    }
    const beam::View view = beam::view_for(beam.status, beam.chosen, beam.acknowledged);
    beam.shown = view;
    cc.sheet_focus = view == beam::View::Incoming ? 1 : 0;
}

// ---- the games

// What a game takes on the card: its file, or a disc sheet's tracks beside it, or a folder game's folder.
uint64_t App::beam_game_size(const Game& game) {
    const std::string key = game.path.string();
    if (auto it = beam.sizes.find(key); it != beam.sizes.end()) {
        return it->second;
    }
    std::error_code ec;
    uint64_t total = 0;
    auto ext = game.path.extension().string();
    for (auto& c : ext) {
        c = char(std::tolower(static_cast<unsigned char>(c)));
    }
    // (an EasyRPG game's database, RPG_RT.ldb, stands for its whole folder as a sheet does)
    const bool sheet =
        ext == ".cue" || ext == ".m3u" || ext == ".gdi" || ext == ".ccd" || ext == ".scummvm" || ext == ".ldb";
    const fs::path folder = game.path.parent_path();
    const std::string shelf = folder.filename().string();
    const std::string lower = beam_lower(shelf);
    const bool own_folder = sheet && !shelf.empty() && lower != "nds" && !games_folder(lower);
    if (own_folder) {
        for (fs::recursive_directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
            if (it->is_regular_file(ec)) {
                total += it->file_size(ec);
            }
        }
    } else {
        total = fs::file_size(game.path, ec);
        if (ec) {
            total = 0;
        }
        if (sheet) {
            // Tracks named after the sheet beside it in a system's folder.
            const std::string stem = game.path.stem().string();
            for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
                if (it->path() != game.path && it->path().filename().string().rfind(stem, 0) == 0 &&
                    it->is_regular_file(ec)) {
                    total += it->file_size(ec);
                }
            }
        }
    }
    beam.sizes[key] = total;
    return total;
}

// The games view's order: by system, as the Systems page has them, then by title.
void App::beam_games_prepare() {
    beam.order.clear();
    for (size_t i = 0; i < all_games.size(); i++) {
        if (!all_games[i].demo && !all_games[i].path.empty()) {
            beam.order.push_back(i);
        }
    }
    auto rank = [](const std::string& id) {
        const auto& list = systems();
        for (size_t i = 0; i < list.size(); i++) {
            if (id == list[i].id) {
                return int(i);
            }
        }
        return int(list.size());
    };
    std::stable_sort(beam.order.begin(), beam.order.end(), [&](size_t a, size_t b) {
        const Game &x = all_games[a], &y = all_games[b];
        const int rx = rank(x.system), ry = rank(y.system);
        if (rx != ry) {
            return rx < ry;
        }
        return beam_lower(x.title) < beam_lower(y.title);
    });
}

uint64_t App::beam_picked_size() {
    uint64_t total = 0;
    for (size_t index : beam.order) {
        if (beam.picked.count(all_games[index].path.string())) {
            total += beam_game_size(all_games[index]);
        }
    }
    for (int tab = 1; tab < 4; tab++) {
        for (const auto& item : beam_items(beam, tab)) {
            if (beam.picked.count(beam_mark(tab) + item.path)) {
                total += item.bytes;
            }
        }
    }
    return total;
}

void App::beam_choose_peer(const beam::Peer& peer) {
    if (peer.busy) {
        return notify(beam_t(locale, "{0} is busy right now", peer.name));
    }
    beam.to_id = peer.id;
    beam.to_name = peer.name;
    beam.to_colour = peer.colour;
    beam.to_plus = peer.plus;
    beam.picked.clear();
    beam_games_prepare();
    if (!beam.albums_loaded) {
        if (!o.music_dirs.empty()) {
            beam.albums = beam::albums(o.music_dirs.front(), beam::song_extension);
        }
        beam.videos = beam::albums(media_roots(false).front(), beam::video_extension);
        beam.books = beam::albums(media_roots(true).front(), beam::book_extension, true);
        beam.albums_loaded = true;
    }
    beam.menu = false;
    // Start where there is something: the games, or the first kind of media there is.
    if (beam.tab == 0 ? beam.order.empty() : beam_items(beam, beam.tab).empty()) {
        for (int tab = 0; tab < 4; tab++) {
            if (tab == 0 ? !beam.order.empty() : !beam_items(beam, tab).empty()) {
                beam.tab = tab;
                break;
            }
        }
    }
    beam.chosen = beam::View::Games;
    beam.shown = beam::View::Games;
    beam.view_at = s.GetTicks();
    cc.sheet_focus = beam_list_count() ? 2 : 0;
    cc.sheet_scroll = 0;
    sound_intent(MenuCue::Open);
}

void App::beam_send() {
    if (beam.picked.empty()) {
        return notify("Pick something to send first.");
    }
    std::ostringstream items;
    items << '[';
    bool first = true;
    for (size_t index : beam.order) {
        const Game& game = all_games[index];
        if (!beam.picked.count(game.path.string())) {
            continue;
        }
        if (!first) {
            items << ',';
        }
        first = false;
        items << "{\"path\":" << std::quoted(game.path.string()) << ",\"system\":" << std::quoted(game.system)
              << ",\"title\":" << std::quoted(game.title) << '}';
    }
    for (int tab = 1; tab < 4; tab++) {
        for (const auto& item : beam_items(beam, tab)) {
            if (!beam.picked.count(beam_mark(tab) + item.path)) {
                continue;
            }
            if (!first) {
                items << ',';
            }
            first = false;
            items << "{\"path\":" << std::quoted(item.path) << ",\"system\":\"" << beam_kinds[tab]
                  << "\",\"title\":" << std::quoted(item.title) << '}';
        }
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
    if (row < 0 || row >= beam_list_count()) {
        return;
    }
    const std::string key = beam.tab ? beam_mark(beam.tab) + beam_items(beam, beam.tab)[size_t(row)].path
                                     : all_games[beam.order[size_t(row)]].path.string();
    const bool on = !beam.picked.count(key);
    if (on) {
        beam.picked.insert(key);
    } else {
        beam.picked.erase(key);
    }
    sound_intent(on ? MenuCue::Enable : MenuCue::Disable);
    haptics.play(Haptic::Tick);
}

// ---- the sheet's keys and touches (cc_sheet_key and cc_sheet_choose hand Beam's here)

int App::beam_list_count() {
    if (beam.shown == beam::View::People) {
        return beam.status.visible ? int(beam.status.peers.size()) : 0;
    }
    if (beam.shown == beam::View::Games) {
        return int(beam.tab ? beam_items(beam, beam.tab).size() : beam.order.size());
    }
    return 0;
}

// The buttons a view has (0 and 1 are its header's, or its two buttons below).
int App::beam_buttons() const {
    switch (beam.shown) {
    case beam::View::People:
        return kid_locked() ? 1 : 2; // nearby switch and browser transfers
    case beam::View::Games:
        return 2; // back, Send
    case beam::View::Incoming:
        return 2; // No thanks, Accept
    default:
        return 1; // Cancel, or OK
    }
}

void App::beam_choose(int row) {
    const auto& st = beam.status;
    switch (beam.shown) {
    case beam::View::People:
        if (row == 0) {
            const bool on = !st.visible && !beam_starting();
            beam_visible(on);
            sound_intent(on ? MenuCue::Enable : MenuCue::Disable);
        } else if (row == 1 && !kid_locked() && st.job.empty()) {
            beam_files_open();
        } else if (row >= 2 && row - 2 < int(st.peers.size())) {
            beam_choose_peer(st.peers[size_t(row - 2)]);
        }
        break;
    case beam::View::Games:
        if (row == 0) {
            beam.chosen = beam.shown = beam::View::People;
            beam.view_at = s.GetTicks();
            cc.sheet_focus = 0;
            cc.sheet_scroll = 0;
            sound_intent(MenuCue::Back);
        } else if (row == 1) {
            beam.menu = false;
            beam_send();
        } else if (row == beam_tab_hit || row == beam_menu_away) {
            // The category pill opens the drop-down (or folds it away); a tap beside it folds it too.
            beam.menu = row == beam_tab_hit && !beam.menu;
            beam.menu_focus = beam.tab;
            beam.menu_at = s.GetTicks();
            sound_intent(beam.menu ? MenuCue::Open : MenuCue::Back);
        } else if (row > beam_tab_hit && row <= beam_tab_hit + 4) {
            const int tab = row - beam_tab_hit - 1;
            beam.menu = false;
            beam.menu_at = s.GetTicks();
            if (tab != beam.tab) {
                beam.tab = tab;
                cc.sheet_focus = beam_list_count() ? 2 : 0;
                cc.sheet_scroll = 0;
                beam.view_at = s.GetTicks();
                haptics.play(Haptic::Tick);
            }
            sound_intent(MenuCue::Confirm);
        } else if (!beam.menu) {
            beam_toggle_pick(row - 2);
        }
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
        if (v == beam::View::Games) {
            return beam_choose(0);
        }
        if (v == beam::View::Done || v == beam::View::Failed) {
            return beam_choose(0);
        }
        return cc_close_sheet();
    }
    if (v == beam::View::Games && beam.menu) {
        // The drop-down open: the D-pad walks it, A picks, B or Y folds it away.
        if (code == 8 || code == 9) {
            beam.menu_focus = std::clamp(beam.menu_focus + (code == 8 ? -1 : 1), 0, 3);
            sound_intent(MenuCue::Navigate);
        } else if (code == 2 || code == 4) {
            return beam_choose(beam_tab_hit + 1 + beam.menu_focus);
        } else if (code == 3 || code == 7 || code == 12) {
            return beam_choose(beam_menu_away);
        }
        dirty = true;
        return;
    }
    if (code == 2 || code == 4) {
        return beam_choose(f);
    }
    if (code == 11 && v == beam::View::People && buttons == 2) {
        return beam_choose(1);
    }
    if (code == 11 && v == beam::View::Games) {
        return beam_choose(1); // X sends
    }
    if (code == 12 && v == beam::View::Games) {
        return beam_choose(beam_tab_hit); // Y: the categories
    }
    if (v == beam::View::Games && (code == 13 || code == 14) && f < 2) { // L / R on the header: the next one
        return beam_choose(beam_tab_hit + 1 + (beam.tab + (code == 14 ? 1 : 3)) % 4);
    }
    if (v == beam::View::Games && beam.tab > 0 && (code == 13 || code == 14) && f >= 2) {
        f = std::clamp(f + (code == 14 ? 8 : -8), 2, count + 1); // a page of media
    } else if (v == beam::View::Games && beam.tab == 0 && (code == 13 || code == 14) && f >= 2 && !beam.order.empty()) {
        // L and R jump a system back or on.
        const std::string here = all_games[beam.order[size_t(f - 2)]].system;
        int row = f - 2;
        if (code == 14) {
            while (row < count - 1 && all_games[beam.order[size_t(row)]].system == here) {
                row++;
            }
        } else {
            while (row > 0 && all_games[beam.order[size_t(row - 1)]].system == here) {
                row--;
            }
            if (row == f - 2 && row > 0) {
                const std::string before = all_games[beam.order[size_t(row - 1)]].system;
                while (row > 0 && all_games[beam.order[size_t(row - 1)]].system == before) {
                    row--;
                }
            }
        }
        f = 2 + row;
    } else if (code == 0 || code == 13) {
        f = f == 1 ? 0 : f;
    } else if (code == 1 || code == 14) {
        f = f == 0 && buttons > 1 ? 1 : f;
    } else if (code == 8) {
        f = f <= 1 ? f : f == 2 ? 0 : f - 1;
    } else if (code == 9) {
        f = f <= 1 ? (count ? 2 : f) : std::min(count + 1, f + 1);
    }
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
    if (!point_in(box, x, y)) {
        return -1;
    }
    const beam::View v = beam.shown;
    if (v == beam::View::People || v == beam::View::Games) {
        if (y < box.y + beam_head) {
            if (v == beam::View::People) {
                if (x >= box.x + box.w - 94) {
                    return 0;
                }
                return !kid_locked() && x >= box.x + box.w - 310 ? 1 : -1;
            }
            if (x >= box.x + beam_pill_x && x < box.x + beam_pill_x + beam_pill_w) {
                return beam_tab_hit;
            }
            if (beam.menu) {
                return beam_menu_away;
            }
            if (x < box.x + 180) {
                return 0;
            }
            return x >= box.x + box.w - 150 ? 1 : -1;
        }
        if (beam.menu && v == beam::View::Games) {
            // The open drop-down, hanging under its pill.
            const SDL_Rect menu{box.x + beam_pill_x, box.y + beam_head - 6, 200, 4 * beam_menu_row + 12};
            if (!point_in(menu, x, y)) {
                return beam_menu_away;
            }
            const int row = (y - menu.y - 6) / beam_menu_row;
            return row >= 0 && row < 4 ? beam_tab_hit + 1 + row : -1;
        }
        const int row = (y - box.y - beam_head + cc.sheet_scroll) / beam_row;
        return row >= 0 && row < beam_list_count() ? 2 + row : -1;
    }
    // The views with buttons along the bottom.
    const int by = box.y + box.h - 56;
    if (y < by || y > by + 44) {
        return -1;
    }
    if (beam_buttons() == 2) {
        return x < box.x + box.w / 2 ? 0 : 1;
    }
    return 0;
}

// ---- drawing

// Beam's symbol: a dot sending two arcs out to the right.
void App::beam_glyph(SDL_Renderer* r, int cx, int cy, int size, Color ink) {
    music_glyph(r, MusicGlyph::Beam, cx, cy, size, ink);
}

// A person's round badge: their DS colour and the first letter of their name.
void App::beam_avatar(SDL_Renderer* r, int cx, int cy, int radius, const std::string& name, int colour, bool plus) {
    const Color fill = rgds::ds_colours[size_t(std::clamp(colour, 0, 15))].rgb;
    alpha_round(r, cx - radius, cy - radius + 2, radius * 2 + 1, radius * 2 + 1, radius, shadow_colour(), 40);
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
    if (focus) {
        round_rect(r, x - 4, y - 4, w + 8, 48, 16, "accent");
    }
    footer_button(r, x, y, w, words, badge, primary, down);
}

void App::beam_draw_sheet(SDL_Renderer* r, SDL_Rect box, bool live) {
    // The symbol of a picker category: a cartridge, a note, a film, a book.
    auto beam_kind_glyph = [&](SDL_Renderer* r, int tab, int cx, int cy, int size, Color ink) {
        if (tab == 0) {
            cc_symbol(r, SettingsIcon::Cartridge, cx, cy, size, ink);
        } else {
            music_glyph(r,
                        tab == 1   ? MusicGlyph::Note
                        : tab == 2 ? MusicGlyph::Film
                                   : MusicGlyph::Book,
                        cx, cy, size, ink);
        }
    };
    const Uint32 now = s.GetTicks();
    const auto& st = beam.status;
    const beam::View v = live ? beam.shown : beam::View::People;
    const Color accent = theme.at("accent"), ink = theme.at("ink"), muted = theme.at("muted");
    // Each view rises a little into place as it comes.
    const double rise = preferences.animations ? cc_ease(std::min(1.0, (now - beam.view_at) / 240.0)) : 1;
    if (rise < 1) {
        micro_until = std::max(micro_until, now + 40);
    }
    const int lift = int(std::lround((1 - rise) * 14));
    const bool pressing = live && cc.touch == cc::Ui::Touch::Press && pointer_down;
    const bool animate = preferences.animations;
    auto dots = [&](int x, int y, Color colour) {
        // Three dots taking turns, for anything that waits.
        for (int i = 0; i < 3; i++) {
            const double phase = animate ? std::sin(now * .008 - i * .9) * .5 + .5 : .6;
            fill_round(r, x + i * 12, y - int(phase * 4), 6, 6, 3, blend(theme.at("line"), colour, int(phase * 100)));
        }
        if (animate) {
            micro_until = std::max(micro_until, now + 40);
        }
    };
    if (v == beam::View::People || v == beam::View::Games) {
        const bool games = v == beam::View::Games;
        if (!games) {
            beam_glyph(r, box.x + 30, box.y + 30, 24, accent);
            label(r, "Beam", box.x + 54, box.y + 9, 22, "ink", 200);
            std::string sub;
            if (cc_wireless_locked()) {
                sub = locale.text("Not on this profile");
            } else if (!st.visible && beam_starting()) {
                sub = locale.text("Starting…");
            } else if (!st.visible) {
                sub = locale.text("Send games and more to an RG DS nearby");
            } else {
                sub = beam_t(locale, "Others nearby see you as {0}", st.me.empty() ? "RG DS" : st.me);
            }
            raw_label(r, sub, box.x + 54, box.y + 36, 14, "muted", box.w - 54 - 314);
            if (!kid_locked()) {
                const int x = box.x + box.w - 306;
                if (live && cc.keys && cc.sheet_focus == 1) {
                    round_rect(r, x - 4, box.y + 6, 214, 48, 24, "focus");
                }
                round_rect(r, x, box.y + 10, 206, 40, 20, "accent");
                raw_label(r, "X  " + locale.text("Phone or computer"), x + 16, box.y + 19, 16, "on_accent", 178);
            }
            const int sx = box.x + box.w - 76;
            if (live && cc.keys && cc.sheet_focus == 0) {
                round_rect(r, sx - 6, box.y + 12, 56, 40, 20, "focus");
            }
            draw_toggle(r, sx, box.y + 18, "cc-beam", st.visible || beam_starting(), !cc_wireless_locked());
        } else {
            // Back, who to, and Send.
            const bool focus_back = live && cc.keys && cc.sheet_focus == 0;
            if (focus_back) {
                round_rect(r, box.x + 8, box.y + 10, 40, 40, 20, "focus");
            }
            cc_symbol(r, SettingsIcon::Back, box.x + 28, box.y + 30, 18, accent);
            beam_avatar(r, box.x + 72, box.y + 30, 17, beam.to_name, beam.to_colour, beam.to_plus);
            raw_label(r, beam_t(locale, "To {0}", beam.to_name), box.x + 98, box.y + 9, 20, "ink", 184);
            const int picked = int(beam.picked.size());
            int kinds[4] = {0, 0, 0, 0};
            for (const auto& key : beam.picked) {
                int kind = 0;
                for (int tab = 1; tab < 4; tab++) {
                    if (key.rfind(beam_mark(tab), 0) == 0) {
                        kind = tab;
                    }
                }
                kinds[kind]++;
            }
            const std::string sub = picked == 0 ? locale.text("Pick what to send")
                                                : beam_count_words(locale, kinds[0], kinds[1], kinds[2], kinds[3]) +
                                                      " · " + beam::size_text(beam_picked_size());
            raw_label(r, sub, box.x + 98, box.y + 35, 14, picked ? "accent" : "muted", 184);
            // The category: one pill with its symbol and a caret; it opens the drop-down (Y, or L/R to step through).
            const SDL_Rect pill{box.x + beam_pill_x, box.y + 14, beam_pill_w, 32};
            const bool pill_down = (pressing && cc.press == beam_tab_hit) || beam.menu;
            if (live && cc.keys && cc.sheet_focus < 2 && !beam.menu) {
                key_hints(r, pill.x + pill.w / 2, box.y + 56, {{"Y", ""}}, 0, 12, 40);
            }
            round_rect(r, pill.x, pill.y, pill.w, pill.h, pill.h / 2, pill_down ? "focus" : "slot");
            beam_kind_glyph(r, beam.tab, pill.x + 20, pill.y + pill.h / 2, 16, accent);
            const std::string word = locale.text(beam_kind_words[beam.tab]);
            raw_label(r, word, pill.x + 36, centred_label_y(word, 15, pill.y + pill.h / 2), 15, "ink", pill.w - 60);
            for (int i = 0; i < 5; i++) { // the caret: a small triangle pointing down (up while open)
                tint_rect(r, pill.x + pill.w - 24 + i, pill.y + pill.h / 2 + (beam.menu ? 2 - i : i - 2), 9 - 2 * i, 1,
                          muted);
            }
            const int bw = 128, bx = box.x + box.w - bw - 14, by = box.y + 10;
            const bool focus_send = live && cc.keys && cc.sheet_focus == 1;
            if (focus_send) {
                round_rect(r, bx - 4, by - 4, bw + 8, 48, 16, "accent");
            }
            Color fill = picked ? accent : blend(theme.at("panel"), theme.at("background"), 40);
            footer_button(r, bx, by, bw, "Send", cc.keys ? "X" : "", picked > 0, pressing && cc.press == 1,
                          picked ? nullptr : &fill);
        }
        tint_rect(r, box.x + 16, box.y + beam_head - 4, box.w - 32, 1, theme.at("line"));
        SDL_Rect rows_clip{box.x, box.y + beam_head, box.w, box.h - beam_head - 4};
        s.RenderSetClipRect(r, &rows_clip);
        const int count = live ? beam_list_count() : 0;
        if (!games && count == 0) {
            // Nobody yet: this handheld's badge breathes, soft glows swell out from it and fade, and three tiny
            // dots circle it on their own orbits, as if looking around. Seven round fills a frame.
            const int cx = box.x + box.w / 2, cy = box.y + beam_head + 98 - lift;
            const int colour = preferences.accent >= 0 && preferences.accent < 16 ? preferences.accent : 11;
            const Color mine = rgds::ds_colours[size_t(colour)].rgb;
            int radius = 26;
            if ((st.visible || beam_starting()) && animate) {
                for (int ring = 0; ring < 3; ring++) {
                    const double t = std::fmod(now / 2800.0 + ring / 3.0, 1.0);
                    const double spread = 1 - std::pow(1 - t, 2.4); // quick out, slow to settle
                    const int glow = 28 + int(spread * 88);
                    const int alpha = int(std::pow(1 - t, 1.7) * (preferences.dark ? 44 : 30));
                    alpha_round(r, cx - glow, cy - glow, glow * 2 + 1, glow * 2 + 1, glow, blend(accent, mine, 50),
                                alpha);
                }
                for (int i = 0; i < 3; i++) {
                    const double a = now * (i == 1 ? -1 : 1) * (.00078 + i * .00021) + i * 2.1;
                    const double rx = 46 + i * 14, ry = rx * .74;
                    const int dot = 6 - i, x = cx + int(std::lround(std::cos(a) * rx)),
                              y = cy + int(std::lround(std::sin(a) * ry));
                    alpha_round(r, x - dot / 2, y - dot / 2, dot, dot, dot / 2, accent, 170 - i * 35);
                }
                radius = 26 + int(std::lround(std::sin(now * .0024) * 1.4));
                micro_until = std::max(micro_until, now + 40);
            }
            beam_avatar(r, cx, cy, radius, st.me.empty() ? ds_owner_name() : st.me, colour, false);
            const std::string lead = cc_wireless_locked() ? locale.text("Not on this profile")
                                     : !st.visible        ? locale.text(beam_starting() ? "Starting…" : "Beam is off")
                                                          : locale.text("Looking for handhelds nearby…");
            const std::string hint = cc_wireless_locked() || (!st.visible && beam_starting()) ? ""
                                     : !st.visible
                                         ? locale.text("Turn it on to send and receive games. No Wi-Fi network needed.")
                                         : locale.text("Ask your friend to open Beam in their Control Center.");
            const int ty = cy + 50;
            raw_label(r, lead, cx - std::min(box.w - 40, label_width(lead, 18, false)) / 2, ty, 18, "ink", box.w - 40);
            if (!hint.empty()) {
                raw_label(r, hint, cx - std::min(box.w - 40, label_width(hint, 14, false)) / 2, ty + 28, 14, "muted",
                          box.w - 40);
            }
        }
        if (games && count == 0) {
            static const char* empty[4] = {"No games in the library yet", "No music yet", "No videos yet",
                                           "No books yet"};
            const std::string none = beam.tab == 1 && o.music_dirs.empty()
                                         ? locale.text("This handheld has no music folder")
                                         : locale.text(empty[beam.tab]);
            raw_label(r, none, box.x + box.w / 2 - std::min(box.w - 80, label_width(none, 18, false)) / 2,
                      box.y + beam_head + 70 - lift, 18, "muted", box.w - 80);
        }
        const int rows_w = box.w - (count * beam_row > box.h - beam_head - 8 ? 34 : 0); // short of the scrollbar
        for (int i = 0; i < count; i++) {
            const int ry0 = box.y + beam_head + 4 + i * beam_row - cc.sheet_scroll + lift;
            if (ry0 + beam_row < rows_clip.y || ry0 > rows_clip.y + rows_clip.h) {
                continue;
            }
            const bool focus = live && cc.keys && cc.sheet_focus == i + 2;
            const bool down = pressing && cc.press == i + 2;
            const int cy = ry0 + (beam_row - 6) / 2;
            if (!games) {
                const auto& peer = st.peers[size_t(i)];
                // Someone found: their badge springs up and their row slides in (a few at once, one after another).
                auto seen = beam.peer_seen.find(peer.id);
                if (seen == beam.peer_seen.end()) {
                    seen = beam.peer_seen.emplace(peer.id, now + Uint32(70 * beam.peer_seen.size() % 280)).first;
                }
                const double age = animate ? std::max(0, int32_t(now - seen->second)) : 1e9;
                const double pop = beam::spring(age / 560.0), slide = 1 - cc_ease(age / 340.0);
                if (age < 600) {
                    micro_until = std::max(micro_until, now + 40);
                }
                const int dx = int(std::lround(slide * 26));
                if (focus || down) {
                    round_rect(r, box.x + 10, ry0, rows_w - 20, beam_row - 6, control_radius, focus ? "focus" : "slot");
                }
                const int badge = int(std::lround(18 * pop));
                if (badge >= 3) {
                    beam_avatar(r, box.x + 38, cy, badge, peer.name, peer.colour, peer.plus && pop > .9);
                }
                raw_label(r, peer.name, box.x + 66 + dx, centred_label_y(peer.name, 18, cy - 9), 18,
                          peer.busy ? "muted" : "ink", rows_w - 66 - 140);
                const std::string model = peer.plus ? "RG DS Plus" : "RG DS";
                const std::string where = peer.busy   ? locale.text("Busy")
                                          : peer.near ? locale.text("Right here")
                                                      : locale.text("Nearby");
                raw_label(r, model + " · " + where, box.x + 66 + dx, centred_label_y(model, 13, cy + 11), 13, "muted",
                          rows_w - 66 - 140);
                if (!peer.busy) {
                    const std::string go = locale.text("Send");
                    const int gw = label_width(go, 15, false);
                    raw_label(r, go, box.x + rows_w - 48 - gw + dx, centred_label_y(go, 15, cy), 15, "accent", gw + 4);
                    cc_symbol(r, SettingsIcon::Chevron, box.x + rows_w - 32 + dx, cy, 14, accent);
                }
            } else {
                // A row to pick: a tick, the thing's picture or symbol, its name (and who made it), its size.
                const int right_edge = box.x + box.w - (count * beam_row > box.h - beam_head - 8 ? 48 : 14);
                const bool media_row = beam.tab > 0;
                const beam::Album* item = media_row ? &beam_items(beam, beam.tab)[size_t(i)] : nullptr;
                const Game* game = media_row ? nullptr : &all_games[beam.order[size_t(i)]];
                const bool on =
                    beam.picked.count(media_row ? beam_mark(beam.tab) + item->path : game->path.string()) > 0;
                if (focus || down) {
                    round_rect(r, box.x + 10, ry0, right_edge - box.x - 10, beam_row - 6, control_radius,
                               focus ? "focus" : "slot");
                }
                if (on) {
                    fill_round(r, box.x + 20, cy - 11, 22, 22, 11, accent);
                    check_mark(r, box.x + 31, cy, theme.at("on_accent"));
                } else {
                    round_rect(r, box.x + 20, cy - 11, 22, 22, 11, "line");
                    round_rect(r, box.x + 22, cy - 9, 18, 18, 9, focus ? "focus" : "panel");
                }
                const SDL_Rect pic{box.x + 52, cy - 17, 34, 34};
                if (media_row) {
                    fill_round(r, pic.x, pic.y, pic.w, pic.h, 8, theme.at("slot"));
                    beam_kind_glyph(r, beam.tab, pic.x + pic.w / 2, pic.y + pic.h / 2, 18, muted);
                } else {
                    game_icon(r, *game, pic.x, pic.y, pic.w);
                }
                std::string right, title, maker;
                if (media_row) {
                    static const char* one[4] = {"", "1 song", "1 video", "1 book"};
                    static const char* many[4] = {"", "{0} songs", "{0} videos", "{0} books"};
                    right = (beam.tab == 3      ? std::string()
                             : item->songs == 1 ? locale.text(one[beam.tab]) + " · "
                                                : beam_t(locale, many[beam.tab], std::to_string(item->songs)) + " · ") +
                            beam::size_text(item->bytes);
                    title = item->title;
                    maker = item->artist;
                } else {
                    right = beam::size_text(beam_game_size(*game));
                    title = game->title;
                    const auto& list = systems();
                    size_t sys = 0;
                    while (sys < list.size() && game->system != list[sys].id) {
                        sys++;
                    }
                    maker = sys < list.size() ? list[sys].name : "";
                }
                const int rw = label_width(right, 14, false), tx = pic.x + pic.w + 12, room = right_edge - 12 - rw - tx;
                if (maker.empty()) {
                    raw_label(r, title, tx, centred_label_y(title, 17, cy), 17, "ink", room);
                } else {
                    raw_label(r, title, tx, centred_label_y(title, 16, cy - 9), 16, "ink", room);
                    raw_label(r, maker, tx, centred_label_y(maker, 13, cy + 10), 13, "muted", room);
                }
                raw_label(r, right, right_edge - 8 - rw, centred_label_y(right, 14, cy), 14, "muted", rw + 4);
            }
        }
        // The launcher's own scrollbar (as Settings and every list have it), when the rows do not fit.
        if (const auto bar = cc.sheet == cc::Sheet::Beam ? cc_rail() : ScrollRail{}; bar.shown()) {
            draw_scrollbar(r, box.x + box.w - 40, box.y + beam_head + 4, bar.height, bar.thumb,
                           bar.offset(cc.sheet_scroll), cc.touch == cc::Ui::Touch::Rail, false, 30);
        }
        s.RenderSetClipRect(r, &box);
        if (games && (beam.menu || (animate && int32_t(now - beam.menu_at) < 180))) {
            // The drop-down: unfolds from its pill, the four categories with how many each has.
            const double t = animate ? std::clamp(double(int32_t(now - beam.menu_at)) / 160.0, 0.0, 1.0) : 1;
            const double open = beam.menu ? cc_ease(t) : 1 - cc_ease(t);
            if (t < 1) {
                micro_until = std::max(micro_until, now + 30);
            }
            const int full = 4 * beam_menu_row + 12, h = std::max(1, int(std::lround(full * open)));
            const SDL_Rect menu{box.x + beam_pill_x, box.y + beam_head - 6, 200, h};
            alpha_round(r, menu.x - 2, menu.y + 4, menu.w + 4, menu.h + 6, card_radius + 2, shadow_colour(),
                        int((preferences.dark ? 90 : 40) * open));
            round_rect(r, menu.x - 1, menu.y - 1, menu.w + 2, menu.h + 2, card_radius + 1, "line");
            round_rect(r, menu.x, menu.y, menu.w, menu.h, card_radius, "panel");
            SDL_Rect inside = menu;
            s.RenderSetClipRect(r, &inside);
            for (int i = 0; i < 4; i++) {
                const int ry = menu.y + 6 + i * beam_menu_row, cy2 = ry + beam_menu_row / 2;
                const bool here = i == beam.tab, focused = cc.keys && beam.menu && beam.menu_focus == i;
                const bool pressed = pressing && cc.press == beam_tab_hit + 1 + i;
                if (focused || pressed) {
                    round_rect(r, menu.x + 6, ry, menu.w - 12, beam_menu_row - 4, control_radius,
                               focused ? "focus" : "slot");
                }
                beam_kind_glyph(r, i, menu.x + 26, cy2 - 2, 16, here ? accent : muted);
                const std::string word = locale.text(beam_kind_words[i]);
                raw_label(r, word, menu.x + 46, centred_label_y(word, 16, cy2 - 2), 16, here ? "accent" : "ink", 100);
                const std::string n = std::to_string(i == 0 ? beam.order.size() : beam_items(beam, i).size());
                const int nw = label_width(n, 14, false);
                raw_label(r, n, menu.x + menu.w - 18 - nw, centred_label_y(n, 14, cy2 - 2), 14, "muted", nw + 4);
            }
            s.RenderSetClipRect(r, &box);
        }
        return;
    }
    const int cx = box.x + box.w / 2;
    if (v == beam::View::Incoming) {
        const int ay = box.y + 58 - lift;
        if (animate) {
            // The badge breathes while it waits for an answer.
            const double t = std::fmod(now / 1600.0, 1.0);
            const int radius = 34 + int(t * 22);
            alpha_round(r, cx - radius, ay - radius, radius * 2 + 1, radius * 2 + 1, radius,
                        rgds::ds_colours[size_t(st.peer_colour)].rgb, int((1 - t) * 50));
            micro_until = std::max(micro_until, now + 40);
        }
        beam_avatar(r, cx, ay, 34, st.peer, st.peer_colour, st.peer_plus);
        const std::string who = beam_t(locale, "{0} wants to send you", st.peer);
        raw_label(r, who, cx - std::min(box.w - 40, label_width(who, 17, false)) / 2, ay + 44, 17, "muted", box.w - 40);
        const std::string what = beam_more(locale, st.title, st.count);
        const int ww = std::min(box.w - 60, label_width(what, 24, false));
        raw_label(r, what, cx - ww / 2, ay + 70, 24, "ink", box.w - 60);
        // The system's tile and the size.
        const auto& list = systems();
        size_t sys = 0;
        while (sys < list.size() && st.system != list[sys].id) {
            sys++;
        }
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
        if (animate) {
            micro_until = std::max(micro_until, now + 40);
        }
        const std::string lead = beam_t(locale, "Waiting for {0} to accept", st.peer);
        const int lw = std::min(box.w - 60, label_width(lead, 20, false));
        raw_label(r, lead, cx - lw / 2 - 18, ay + 56, 20, "ink", box.w - 60);
        dots(cx + lw / 2 - 10, ay + 70, accent);
        const std::string what = beam_more(locale, st.title, st.count) + " · " + beam::size_text(st.total);
        raw_label(r, what, cx - std::min(box.w - 40, label_width(what, 15, false)) / 2, ay + 92, 15, "muted",
                  box.w - 40);
        beam_button(r, box, 0, "Cancel", cc.keys ? "B" : "", false, live);
        return;
    }
    if (v == beam::View::Moving) {
        // The two of them side by side: the sender's badge on the left, the receiver's as a glass bubble on the
        // right that fills with liquid in their colour as the bytes arrive. Between them a stream of little pixel
        // beads flows over an arc, shading from one colour to the other, faster when the link is faster; the
        // game's cover floats over the arc. Everything is round fills and thin rects: about 120 a frame.
        const bool linking = st.job == "linking" || (st.job == "moving" && st.done == 0);
        const bool sending = st.sending();
        const int my_colour = preferences.accent >= 0 && preferences.accent < 16 ? preferences.accent : 11;
        const int their_colour = sending ? beam.to_colour : st.peer_colour;
        beam.peer_colour = their_colour;
        beam.peer_plus = sending ? beam.to_plus : st.peer_plus;
        const int left_colour = sending ? my_colour : their_colour, right_colour = sending ? their_colour : my_colour;
        const Color lc = rgds::ds_colours[size_t(left_colour)].rgb, rc = rgds::ds_colours[size_t(right_colour)].rgb;
        const std::string me = st.me.empty() ? ds_owner_name() : st.me;
        const std::string left_name = sending ? me : st.peer, right_name = sending ? st.peer : me;
        const int cy = box.y + 150 - lift, lx = box.x + 118, rx = box.x + box.w - 118, R = 46;
        // Time since the last frame, for the motions that integrate (the fill easing toward the real fraction).
        const double dt = beam.anim_at ? std::clamp(double(int32_t(now - beam.anim_at)), 0.0, 100.0) : 0;
        beam.anim_at = now;
        const double target = linking ? 0 : st.fraction();
        beam.level += (target - beam.level) * std::min(1.0, dt / 280.0);
        if (!animate) {
            beam.level = target;
        }
        // A finished game: the bubble gulps.
        if (st.game != beam.gulp_game) {
            if (beam.gulp_game >= 0 && st.game > beam.gulp_game) {
                beam.gulp_at = now;
            }
            beam.gulp_game = st.game;
        }
        const double gulp_t = double(int32_t(now - beam.gulp_at)) / 420.0;
        const double gulp = animate && beam.gulp_at && gulp_t >= 0 && gulp_t < 1 ? std::sin(gulp_t * 3.14159) : 0;
        // The arc, as a faint dotted path.
        const double ax = lx + 34, ay = cy - 4, bx = rx - R - 6, by = cy - 4, kx = (ax + bx) / 2, ky = cy - 96;
        for (int k = 1; k < 24; k++) {
            double x, y;
            beam::curve(ax, ay, kx, ky, bx, by, k / 24.0, x, y);
            alpha_round(r, int(x) - 1, int(y) - 1, 3, 3, 1, theme.at("line"), 160);
        }
        if (linking) {
            // Not moving yet: a glint sweeps back and forth along the path while the two radios meet.
            const double t = animate ? std::sin(now * .0035) * .5 + .5 : .5;
            for (int k = -2; k <= 2; k++) {
                double x, y;
                beam::curve(ax, ay, kx, ky, bx, by, std::clamp(t + k * .025, 0.0, 1.0), x, y);
                const int d = 6 - std::abs(k);
                alpha_round(r, int(x) - d / 2, int(y) - d / 2, d, d, d / 2, accent, 220 - std::abs(k) * 50);
            }
        } else {
            // The beads: a dozen, evenly spaced along the arc, a cycle every couple of seconds at the radio's
            // usual pace. Each grows in the middle of its flight and fades at both ends.
            const double pace = .3 + std::min(1.6, double(st.rate) / double(5 << 20)) * .42;
            beam.bead_phase = std::fmod(beam.bead_phase + dt / 1000.0 * (animate ? pace : 0), 1.0);
            for (int i = 0; i < 12; i++) {
                const double t = std::fmod(beam.bead_phase + i / 12.0, 1.0);
                double x, y;
                beam::curve(ax, ay, kx, ky, bx, by, t, x, y);
                const double arch = std::sin(t * 3.14159);
                const int d = 5 + int(std::lround(arch * 3));
                alpha_round(r, int(x) - d / 2, int(y) - d / 2, d, d, 2, blend(lc, rc, int(t * 100)),
                            int(std::pow(arch, .6) * 235));
            }
        }
        // The cover of the game on its way, bobbing over the top of the arc.
        fs::path cover;
        const Game* source_game = nullptr;
        if (sending) {
            for (const auto& game : all_games) {
                if (game.title == st.title_now && game.system == st.system_now) {
                    source_game = &game;
                    cover = folder_for_game(game) / "box.bmp";
                    break;
                }
            }
        } else if (!st.cover.empty()) {
            cover = st.cover;
        }
        const int bob = animate ? int(std::lround(std::sin(now * .0021) * 3)) : 0;
        const SDL_Rect art{int(kx) - 32, box.y + 18 - lift + bob, 64, 64};
        alpha_round(r, art.x + 4, art.y + art.h + 4 - bob, art.w - 8, 6, 3, shadow_colour(), 30);
        bool drawn = false;
        if (!cover.empty()) {
            std::error_code ec;
            if (fs::exists(cover, ec) || (source_game && has_local_cover(*source_game))) {
                if (!media.ready(r, cover)) {
                    media.request(r, cover, false, false, source_game);
                }
                drawn = media.draw(r, cover, art, false, 255, true, control_radius);
            }
        }
        if (!drawn) {
            fill_round(r, art.x, art.y, art.w, art.h, control_radius, theme.at("slot"));
            const std::string now_system = st.system_now.empty() ? st.system : st.system_now;
            const auto& list = systems();
            size_t sys = 0;
            while (sys < list.size() && now_system != list[sys].id) {
                sys++;
            }
            if (now_system == "music") {
                music_glyph(r, MusicGlyph::Disc, art.x + 32, art.y + 32, 30, accent);
            } else if (sys < list.size()) {
                system_icon(r, sys, art.x + 8, art.y + 8, 48);
            }
        }
        // The sender.
        beam_avatar(r, lx, cy, 32, left_name, left_colour, !sending && beam.peer_plus);
        // The receiver: a bubble of glass with the liquid rising in it, two waves sloshing over each other.
        const int RR = R + int(std::lround(gulp * 4));
        alpha_round(r, rx - RR, cy - RR + 3, RR * 2 + 1, RR * 2 + 1, RR, shadow_colour(), preferences.dark ? 70 : 28);
        fill_round(r, rx - RR, cy - RR, RR * 2, RR * 2, RR, blend(theme.at("slot"), rc, 12));
        const int inner = RR - 3;
        const double level = std::clamp(beam.level, 0.0, 1.0);
        const double swell = (animate ? 1.0 : 0.0) * (.35 + .65 * std::sqrt(std::sin(std::max(.02, level) * 3.14159)));
        const double surface = cy + inner - 2.0 * inner * level;
        const Color back = blend(rc, Color{255, 255, 255}, 38), front = rc;
        for (int x = -inner; x < inner; x += 2) {
            const double half = std::sqrt(std::max(0.0, double(inner * inner) - double((x + 1) * (x + 1))));
            const int top = int(std::ceil(cy - half)), bottom = int(std::floor(cy + half));
            const double w1 = surface + std::sin(x * .09 + now * .0031) * 3.4 * swell - 1;
            const double w2 = surface + std::sin(x * .07 - now * .0043 + 1.3) * 2.8 * swell + 1.5;
            const int y1 = std::max(top, int(std::lround(w1))), y2 = std::max(top, int(std::lround(w2)));
            if (y1 < bottom) {
                tint_rect(r, rx + x, y1, 2, bottom - y1, back);
            }
            if (y2 < bottom) {
                tint_rect(r, rx + x, y2, 2, bottom - y2, front);
            }
        }
        // Glass: a soft highlight on the upper left, and the percentage (or the person's letter while linking).
        alpha_round(r, rx - RR * 6 / 10, cy - RR * 8 / 10, RR * 7 / 10, RR * 4 / 10, RR / 5, Color{255, 255, 255},
                    preferences.dark ? 40 : 70);
        const std::string mark = linking ? beam::initial(right_name) : std::to_string(int(level * 100)) + "%";
        const int size = linking ? 26 : 19;
        const Color mark_ink =
            level > .55 ? (rgds::relative_luminance(rc) > .45 ? Color{20, 24, 30} : Color{255, 255, 255}) : ink;
        raw_label_colour(r, mark, rx - label_width(mark, size, false) / 2, centred_label_y(mark, size, cy), size,
                         mark_ink, RR * 2);
        if (animate) {
            micro_until = std::max(micro_until, now + 30);
        }
        // Who is who, under the two of them.
        const std::string you = locale.text("You");
        const std::string ln = sending ? you : left_name, rn = sending ? right_name : you;
        raw_label(r, ln, lx - std::min(160, label_width(ln, 13, false)) / 2, cy + 40, 13, "muted", 160);
        raw_label(r, rn, rx - std::min(160, label_width(rn, 13, false)) / 2, cy + RR + 8, 13, "muted", 160);
        // The words: what is on its way, how far, how fast, how long.
        const std::string title = st.title_now.empty() ? st.title : st.title_now;
        std::string heading = title;
        if (st.count > 1) {
            // "2/3": numbers only, the same in every language.
            heading = std::to_string(std::min(st.count, st.game + 1)) + "/" + std::to_string(st.count) + " · " + title;
        }
        const int ty = cy + RR + 32;
        raw_label(r, heading, box.x + box.w / 2 - std::min(box.w - 60, label_width(heading, 18, false)) / 2, ty, 18,
                  "ink", box.w - 60);
        std::string line;
        if (linking) {
            line = beam_t(locale, sending ? "Making a link to {0}…" : "Making a link with {0}…", st.peer);
        } else {
            line = beam::size_text(st.done) + " / " + beam::size_text(st.total);
            const std::string speed = beam::rate_text(st.rate), left = locale.text(beam::eta_text(st.eta));
            if (!speed.empty()) {
                line += " · " + speed;
            }
            if (!left.empty()) {
                line += " · " + left;
            }
        }
        raw_label(r, line, box.x + box.w / 2 - std::min(box.w - 60, label_width(line, 14, false)) / 2, ty + 26, 14,
                  "muted", box.w - 60);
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
    if (done && animate) {
        // A soft burst of confetti in both people's colours, falling back under its own weight.
        const double t = double(int32_t(now - beam.view_at));
        if (t < 1400) {
            const int mine = preferences.accent >= 0 && preferences.accent < 16 ? preferences.accent : 11;
            const Color colours[3] = {rgds::ds_colours[size_t(mine)].rgb,
                                      rgds::ds_colours[size_t(std::clamp(beam.peer_colour, 0, 15))].rgb, accent};
            for (int i = 0; i < 24; i++) {
                const double angle = -3.14159 / 2 + (beam::scatter(i, 1) - .5) * 2.6;
                const double speed = .16 + beam::scatter(i, 2) * .2; // px a ms
                const double x = cx + std::cos(angle) * speed * t;
                const double y = ay + std::sin(angle) * speed * t + .00042 * t * t;
                const int d = 4 + int(beam::scatter(i, 3) * 4);
                const int alpha = int(255 * std::clamp(1 - (t - 500) / 900, 0.0, 1.0));
                alpha_round(r, int(x) - d / 2, int(y) - d / 2, d, d, i % 3 == 0 ? d / 2 : 1, colours[i % 3], alpha);
            }
            micro_until = std::max(micro_until, now + 30);
        }
    }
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
            if (d <= first) {
                x = ax + (bx - ax) * d / first, y = ay0 + (by - ay0) * d / first;
            } else {
                x = bx + (ex - bx) * (d - first) / second, y = by + (ey - by) * (d - first) / second;
            }
            fill_round(r, cx + int(std::lround(x)) - dot / 2, ay + int(std::lround(y)) - dot / 2, dot, dot, dot / 2,
                       mark);
        }
        if (draw < 1) {
            micro_until = std::max(micro_until, now + 40);
        }
    } else {
        tint_rect(r, cx - 2, ay - 16, 4, 20, ink);
        tint_rect(r, cx - 2, ay + 9, 4, 5, ink);
    }
    if (pop < 1) {
        micro_until = std::max(micro_until, now + 40);
    }
    std::string lead, detail;
    if (done) {
        const bool sent = st.result_role == "sender";
        const int media = st.result_music + st.result_videos + st.result_books, games_in = st.result_count - media;
        if (st.result_count == 0) {
            lead = locale.text("They already had all of it");
        } else if (sent) {
            lead = beam_t(locale, "Sent to {0}", st.result_peer);
        } else {
            lead = beam_arrived(locale, st);
        }
        // What it was, counted ("3 games · 2 albums"), how much, how long, how fast, and what was there already.
        if (st.result_count > 0) {
            detail = beam_count_words(locale, games_in, st.result_music, st.result_videos, st.result_books);
        }
        if (st.result_bytes > 0) {
            detail += (detail.empty() ? "" : " · ") + beam::size_text(st.result_bytes) + " · " +
                      (st.result_seconds < 1 ? locale.text("Took a moment")
                                             : beam_t(locale, "Took {0}", beam::clock_text(st.result_seconds)));
            if (st.result_seconds > .5) {
                detail += " · " + beam::rate_text(uint64_t(double(st.result_bytes) / st.result_seconds));
            }
        }
        if (st.result_skipped > 0) {
            detail +=
                (detail.empty() ? "" : " · ") +
                (st.result_skipped == 1 ? locale.text("1 was there already")
                                        : beam_t(locale, "{0} were there already", std::to_string(st.result_skipped)));
        }
    } else {
        lead = st.outcome == "declined"    ? locale.text(st.message)
               : st.outcome == "cancelled" ? locale.text("Stopped")
                                           : locale.text("That did not work");
        if (st.outcome != "declined") {
            detail = locale.text(st.message);
        }
    }
    raw_label(r, lead, cx - std::min(box.w - 40, label_width(lead, 21, false)) / 2, ay + 50, 21, "ink", box.w - 40);
    if (!detail.empty()) {
        raw_label(r, detail, cx - std::min(box.w - 40, label_width(detail, 15, false)) / 2, ay + 82, 15, "muted",
                  box.w - 40);
    }
    beam_button(r, box, 0, "OK", cc.keys ? "A" : "", true, live);
    (void)muted;
}
