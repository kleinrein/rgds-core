#pragma once
// Beam's state in the launcher, without SDL (tests/beam_test.cpp): what runtime/beam.py says in session/beam.ini,
// read into one struct, the words for sizes, speeds and time left, and which view of the Control Center's Beam
// sheet shows. The drawing, keys and touches are beam_screen.hpp; docs/BEAM.md has the whole story.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace beam {

struct Peer {
    std::string id, name;
    int colour = 0;
    bool plus = false, busy = false, near = false;
};

// The helper's state file, read.
struct Status {
    bool alive = false, visible = false, starting = false; // starting: its radio is coming up
    int visible_left = 0;
    std::string me, serial;
    std::vector<Peer> peers;
    // A send or a receive under way: job is knocking (waiting for an answer), asked (someone wants to send us
    // something), declined, linking (the two radios meeting) or moving.
    std::string job, role, peer, peer_id, title, system, title_now, system_now, cover;
    int count = 0, game = 0, skipped = 0, eta = -1, since = 0, peer_colour = 0;
    bool peer_plus = false;
    uint64_t total = 0, done = 0, rate = 0;
    // How the last one ended: done, failed, declined, cancelled or withdrawn.
    std::string outcome, message, result_role, result_peer, result_serial;
    int result_count = 0, result_skipped = 0, result_music = 0, result_videos = 0, result_books = 0;
    std::string result_media; // the kinds that arrived, as "books,nds,videos"
    uint64_t result_bytes = 0;
    double result_seconds = 0;

    bool sending() const { return role == "sender"; }

    double fraction() const { return total ? std::clamp(double(done) / double(total), 0.0, 1.0) : 0.0; }
};

inline int number(const std::map<std::string, std::string>& f, const std::string& key, int fallback = 0) {
    const auto it = f.find(key);
    return it == f.end() || it->second.empty() ? fallback : std::atoi(it->second.c_str());
}

inline uint64_t big(const std::map<std::string, std::string>& f, const std::string& key) {
    const auto it = f.find(key);
    return it == f.end() ? 0 : std::strtoull(it->second.c_str(), nullptr, 10);
}

inline std::string text(const std::map<std::string, std::string>& f, const std::string& key) {
    const auto it = f.find(key);
    return it == f.end() ? std::string() : it->second;
}

inline Status parse(const std::map<std::string, std::string>& f) {
    Status s;
    s.alive = number(f, "pid") > 0;
    s.visible = s.alive && number(f, "visible") == 1;
    s.starting = s.alive && number(f, "starting") == 1;
    s.visible_left = number(f, "visible_left");
    s.me = text(f, "me");
    s.serial = text(f, "serial");
    const int peers = s.alive ? std::clamp(number(f, "peers"), 0, 12) : 0;
    for (int i = 0; i < peers; i++) {
        const std::string p = "peer_" + std::to_string(i) + "_";
        Peer peer;
        peer.id = text(f, p + "id");
        peer.name = text(f, p + "name");
        peer.colour = std::clamp(number(f, p + "colour"), 0, 15);
        peer.plus = number(f, p + "plus") == 1;
        peer.busy = number(f, p + "busy") == 1;
        peer.near = number(f, p + "near") == 1;
        if (!peer.id.empty()) {
            s.peers.push_back(peer);
        }
    }
    if (s.alive) {
        s.job = text(f, "job");
        s.role = text(f, "role");
        s.peer = text(f, "peer");
        s.peer_id = text(f, "peer_id");
        s.title = text(f, "title");
        s.system = text(f, "system");
        s.title_now = text(f, "title_now");
        s.system_now = text(f, "system_now");
        s.cover = text(f, "cover");
        s.count = number(f, "count");
        s.game = number(f, "game");
        s.skipped = number(f, "skipped");
        s.eta = number(f, "eta", -1);
        s.since = number(f, "since");
        s.peer_colour = std::clamp(number(f, "peer_colour"), 0, 15);
        s.peer_plus = number(f, "peer_plus") == 1;
        s.total = big(f, "total");
        s.done = big(f, "done");
        s.rate = big(f, "rate");
    }
    s.outcome = text(f, "result_outcome");
    s.message = text(f, "result_message");
    s.result_role = text(f, "result_role");
    s.result_peer = text(f, "result_peer");
    s.result_serial = text(f, "result_serial");
    s.result_count = number(f, "result_count");
    s.result_skipped = number(f, "result_skipped");
    s.result_music = number(f, "result_music");
    s.result_videos = number(f, "result_videos");
    s.result_books = number(f, "result_books");
    s.result_media = text(f, "result_media");
    s.result_bytes = big(f, "result_bytes");
    s.result_seconds = std::atof(text(f, "result_seconds").c_str());
    return s;
}

// A spring settling on 1 for t in [0, 1]: past it by about a tenth at a third of the way, then home.
inline double spring(double t) {
    t = std::clamp(t, 0.0, 1.0);
    return 1 - std::exp(-7 * t) * std::cos(9.5 * t);
}

// A point on the quadratic curve from a over c to b, at t.
inline void curve(double ax, double ay, double cx, double cy, double bx, double by, double t, double& x, double& y) {
    const double u = 1 - t;
    x = u * u * ax + 2 * u * t * cx + t * t * bx;
    y = u * u * ay + 2 * u * t * cy + t * t * by;
}

// A fixed random-looking number in [0, 1) for confetti piece i (the same every frame).
inline double scatter(int i, int salt) {
    const double v = std::sin(i * 12.9898 + salt * 78.233) * 43758.5453;
    return v - std::floor(v);
}

// "1.4 GB", "820 MB", "12 KB".
inline std::string size_text(uint64_t bytes) {
    static const char* units[] = {"B", "KB", "MB", "GB", "TB"};
    double value = double(bytes);
    int unit = 0;
    while (value >= 1000 && unit < 4) {
        value /= 1024;
        unit++;
    }
    char out[32];
    if (unit <= 1 || value >= 10) {
        std::snprintf(out, sizeof out, "%.0f %s", value, units[unit]);
    } else {
        std::snprintf(out, sizeof out, "%.1f %s", value, units[unit]);
    }
    return out;
}

// "5.2 MB/s"
inline std::string rate_text(uint64_t per_second) {
    if (per_second < 1024) {
        return "";
    }
    return size_text(per_second) + "/s";
}

// The time left in words a person would use: "A few seconds left", "About a minute left", "About 4 min left".
inline std::string eta_text(int seconds) {
    if (seconds < 0) {
        return "";
    }
    if (seconds < 10) {
        return "A few seconds left";
    }
    if (seconds < 50) {
        return "Less than a minute left";
    }
    if (seconds < 90) {
        return "About a minute left";
    }
    if (seconds < 3600) {
        return "About " + std::to_string((seconds + 30) / 60) + " min left";
    }
    return "About " + std::to_string((seconds + 1800) / 3600) + " h left"; // one number: the catalogs' {0}
}

// "0:42", "4:12", "1:02:09"
inline std::string clock_text(double seconds) {
    const int s = int(std::lround(std::max(0.0, seconds)));
    char out[24];
    if (s >= 3600) {
        std::snprintf(out, sizeof out, "%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60);
    } else {
        std::snprintf(out, sizeof out, "%d:%02d", s / 60, s % 60);
    }
    return out;
}

// "Golden Sun", "Golden Sun and 1 more", "Golden Sun and 3 more"
inline std::string games_text(const std::string& first, int count) {
    if (count <= 1) {
        return first;
    }
    return first + " and " + std::to_string(count - 1) + " more";
}

// The first letter of a name, for its round badge (a whole UTF-8 character, upper-cased when it is ASCII).
inline std::string initial(const std::string& name) {
    if (name.empty()) {
        return "?";
    }
    const unsigned char c = static_cast<unsigned char>(name[0]);
    size_t length = c < 0x80 ? 1 : c >> 5 == 6 ? 2 : c >> 4 == 14 ? 3 : 4;
    std::string out = name.substr(0, std::min(length, name.size()));
    if (length == 1 && out[0] >= 'a' && out[0] <= 'z') {
        out[0] = char(out[0] - 32);
    }
    return out;
}

// What the music player plays, by extension: the same list as music_extension() in src/music/library.hpp (that
// header brings the FFmpeg decoder with it, so the launcher keeps this copy; change both together).
inline bool song_extension(const std::string& extension) {
    static const std::set<std::string> known = {
        ".mp3", ".mp2", ".flac", ".ogg", ".oga",  ".opus", ".m4a", ".m4b", ".aac", ".wav", ".aif", ".aiff", ".aifc",
        ".wma", ".ape", ".wv",   ".mpc", ".tta",  ".mka",  ".ac3", ".dsf", ".dff", ".caf", ".au",  ".amr",  ".spx",
        ".mod", ".xm",  ".s3m",  ".it",  ".mptm", ".stm",  ".669", ".mtm", ".med", ".okt", ".ult", ".umx",  ".far"};
    std::string lower = extension;
    for (auto& c : lower) {
        c = char(std::tolower(static_cast<unsigned char>(c)));
    }
    return known.count(lower) > 0;
}

// The media app's films and books, by extension: the same lists as play/src/media/library.cpp (change both together).
inline bool video_extension(const std::string& extension) {
    static const std::set<std::string> known = {".mkv", ".mp4", ".m4v",  ".webm", ".avi", ".mov", ".ts",  ".m2ts",
                                                ".mts", ".mpg", ".mpeg", ".wmv",  ".flv", ".ogv", ".3gp", ".vob"};
    std::string lower = extension;
    for (auto& c : lower) {
        c = char(std::tolower(static_cast<unsigned char>(c)));
    }
    return known.count(lower) > 0;
}

inline bool book_extension(const std::string& extension) {
    static const std::set<std::string> known = {".pdf", ".epub", ".mobi", ".fb2", ".xps", ".oxps", ".cbz",
                                                ".cbr", ".cb7",  ".cbt",  ".zip", ".txt", ".svg"};
    std::string lower = extension;
    for (auto& c : lower) {
        c = char(std::tolower(static_cast<unsigned char>(c)));
    }
    return known.count(lower) > 0;
}

// What the Music tab lists: every folder with songs in it is an album (its artist the folder above, when that is not
// the music folder itself), and a song lying loose in the music folder stands alone.
struct Album {
    std::string path, title, artist;
    uint64_t bytes = 0;
    int songs = 0;
};

inline std::string lower(std::string value) {
    for (auto& c : value) {
        c = char(std::tolower(static_cast<unsigned char>(c)));
    }
    return value;
}

// The Videos tab the same way (a folder of films is a series), the Books tab with every book its own row (`each`:
// its folder above as the author).
inline std::vector<Album> albums(const std::filesystem::path& root,
                                 const std::function<bool(const std::string&)>& is_song, bool each = false) {
    namespace fs = std::filesystem;
    std::vector<Album> out;
    std::error_code ec;
    if (!fs::is_directory(root, ec)) {
        return out;
    }
    std::vector<fs::path> folders = {root};
    for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        if (it->path().filename().string().rfind('.', 0) == 0) {
            if (it->is_directory(ec)) {
                it.disable_recursion_pending();
            }
            continue;
        }
        if (it->is_directory(ec)) {
            folders.push_back(it->path());
        }
    }
    for (const auto& folder : folders) {
        Album album;
        album.path = folder.string();
        album.title = folder.filename().string();
        if (folder.parent_path() != root) {
            album.artist = folder.parent_path().filename().string();
        }
        for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
            const std::string name = it->path().filename().string();
            if (name.rfind('.', 0) == 0 || !it->is_regular_file(ec)) {
                continue;
            }
            const uint64_t size = it->file_size(ec);
            const bool song = is_song(it->path().extension().string());
            if (folder == root || each) {
                if (song) {
                    out.push_back({it->path().string(), it->path().stem().string(),
                                   folder == root ? std::string() : folder.filename().string(), size, 1});
                }
                continue;
            }
            album.bytes += size; // the cover and the lyrics travel with the songs
            if (song) {
                album.songs++;
            }
        }
        if (folder != root && album.songs > 0) {
            out.push_back(album);
        }
    }
    std::sort(out.begin(), out.end(), [](const Album& a, const Album& b) {
        const auto x = lower(a.artist.empty() ? a.title : a.artist), y = lower(b.artist.empty() ? b.title : b.artist);
        return x != y ? x < y : lower(a.title) < lower(b.title);
    });
    return out;
}

// Which face of the sheet shows. The helper's state wins over where the player went: an incoming request, a send
// waiting for its answer, games on the move, or how it ended (until it is seen).
enum class View {
    People,
    Games,
    Incoming,
    Waiting,
    Moving,
    Done,
    Failed
};

inline View view_for(const Status& s, View chosen, const std::string& acknowledged) {
    if (s.job == "asked" && s.role == "receiver") {
        return View::Incoming;
    }
    if (s.job == "knocking") {
        return View::Waiting;
    }
    if (s.job == "linking" || s.job == "moving") {
        return View::Moving;
    }
    if (!s.outcome.empty() && s.outcome != "withdrawn" && acknowledged != s.outcome + s.result_serial + s.message) {
        return s.outcome == "done" ? View::Done : View::Failed;
    }
    return chosen == View::Games ? View::Games : View::People;
}

// Everything the launcher keeps for Beam between frames.
struct Ui {
    View chosen = View::People;
    Status status;
    int child = -1;         // the helper this launcher started
    uint32_t polled_at = 0; // when session/beam.ini was last read
    uint32_t view_at = 0;   // when the current view came up (its entrance)
    View shown = View::People;
    std::string to_id, to_name; // who the games go to
    int to_colour = 0;
    bool to_plus = false;
    std::set<std::string> picked; // game paths, and album or song paths behind "music:"
    int tab = 0;                  // the picker's category: 0 games, 1 music, 2 videos, 3 books
    bool menu = false;            // the category drop-down is open
    int menu_focus = 0;
    uint32_t menu_at = 0;      // when it opened or closed (it unfolds)
    std::vector<Album> albums; // the music (kept by that name), then the videos and the books
    std::vector<Album> videos, books;
    bool albums_loaded = false;
    std::vector<size_t> order; // all_games indexes, as the games view lists them
    std::map<std::string, uint64_t> sizes;
    int focus = 0, scroll = 0;
    std::string acknowledged;                // the ending already seen (outcome + serial + message)
    std::string incoming_seen;               // the request the shade already opened itself for
    std::string library_serial;              // the helper's serial when the library last looked
    uint32_t visible_asked = 0;              // when the launcher last asked it to stay visible
    std::vector<std::string> pending;        // commands waiting for a helper that is starting
    uint32_t pending_at = 0, started_at = 0; // when the first was asked, and when a helper was last started
    int starts = 0;                          // helpers started for the commands waiting now
    // The animations' own state: when each person was first seen (their row springs in), the bubble's fill as
    // drawn (it eases toward the real fraction between polls), the bead stream's phase, and the "gulp" a finished
    // game gives the bubble.
    std::map<std::string, uint32_t> peer_seen;
    double level = 0, bead_phase = 0;
    uint32_t anim_at = 0, gulp_at = 0;
    int gulp_game = -1, peer_colour = 11;
    bool peer_plus = false;
};

} // namespace beam
