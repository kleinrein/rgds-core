#pragma once
// Nearby in the launcher, without SDL (tests/nearby_test.cpp): what runtime/nearby.py says, read into one struct,
// the friends file the launcher keeps for it, and the words for what a friend is doing. The helper process is
// pictochat::Helper; the drawing, keys and touches are nearby_screen.hpp. docs/NEARBY_PLAN.md has the whole story.
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace nearby {

namespace fs = std::filesystem;

// Who sees you: Off (no helper at all), Friends (strangers only count you), Everyone (strangers see your name
// and colour too, never what you are doing).
enum Visibility : int { Off = 0, Friends = 1, Everyone = 2 };

struct Person {
    std::string key, name, doing = "home", system, title;
    int colour = 0, room = 0;
    uint32_t arrived = 0; // when the row came in (its fade), launcher ticks
};

struct Stranger {
    int colour = 0;
    std::string name;
};

// A befriend window: looking (no other handheld yet), found (one, with its code), many (two or more at once: try
// again), waiting (we said yes, they have not yet).
enum class Bump { None, Looking, Found, Many, Waiting };

struct Status {
    bool running = false, online = false, failed = false;
    std::string me;             // our key
    std::vector<Person> here;   // friends nearby, in the order they came
    int others = 0;             // strangers nearby
    std::vector<Stranger> named; // the strangers who allow their name (visibility Everyone)
    std::array<int, 4> rooms{}; // PictoChat people per room
    Bump bump = Bump::None;
    std::string bump_key, bump_name, bump_code;
    int bump_colour = 0;
};

// One line from the helper applied to the status. What the launcher should do about it comes back as `event`:
// "arrived <key>", "waved <key>", "friend", "friends-done" (a window ended), or empty.
struct Friend {
    std::string key, presence, since, name;
    int colour = 0;
};

inline std::vector<std::string> split_tabs(const std::string& line) {
    std::vector<std::string> out;
    size_t at = 0;
    for (;;) {
        const size_t tab = line.find('\t', at);
        out.push_back(line.substr(at, tab == std::string::npos ? std::string::npos : tab - at));
        if (tab == std::string::npos) break;
        at = tab + 1;
    }
    return out;
}

inline bool hex_key(const std::string& s) {
    return s.size() == 64 && std::all_of(s.begin(), s.end(), [](char c) {
               return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
           });
}

inline int small(const std::string& s, int low, int high) {
    if (s.empty() || s.size() > 3 || !std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; }))
        return -1;
    const int v = std::atoi(s.c_str());
    return v < low || v > high ? -1 : v;
}

inline Person* find(Status& s, const std::string& key) {
    for (auto& p : s.here)
        if (p.key == key) return &p;
    return nullptr;
}

// The event lines the launcher acts on are returned; malformed lines change nothing.
inline std::string apply(Status& s, const std::string& line, uint32_t now, Friend* made = nullptr) {
    const auto f = split_tabs(line);
    const std::string& head = f[0];
    if (head == "READY" && f.size() == 2 && hex_key(f[1])) {
        s.running = true;
        s.me = f[1];
    } else if (head == "ONLINE" && f.size() == 2) s.online = true;
    else if (head == "OFFLINE" && f.size() == 1) {
        s.online = false;
        s.here.clear();
        s.others = 0;
        s.named.clear();
    } else if (head == "EXIT" || head == "FAILED") {
        const bool failed = head == "FAILED" || s.failed;
        s = Status{};
        s.failed = failed;
    } else if (head == "HERE" && f.size() == 8 && hex_key(f[1])) {
        const int colour = small(f[2], 0, 15), room = small(f[4], 0, 3);
        if (colour < 0 || room < 0) return "";
        if (f[3] != "home" && f[3] != "game" && f[3] != "chat" && f[3] != "away") return "";
        Person* p = find(s, f[1]);
        const bool arrived = p == nullptr;
        if (arrived) {
            if (s.here.size() >= 64) return "";
            s.here.push_back(Person{});
            p = &s.here.back();
            p->key = f[1];
            p->arrived = now;
        }
        p->colour = colour;
        p->doing = f[3];
        p->room = room;
        p->system = f[5];
        p->name = f[6];
        p->title = f[7];
        return arrived ? "arrived " + f[1] : "";
    } else if (head == "GONE" && f.size() == 2) {
        s.here.erase(std::remove_if(s.here.begin(), s.here.end(), [&](const Person& p) { return p.key == f[1]; }),
                     s.here.end());
    } else if (head == "OTHERS" && f.size() >= 2 && f.size() % 2 == 0) {
        const int count = small(f[1], 0, 999);
        if (count < 0) return "";
        s.others = count;
        s.named.clear();
        for (size_t i = 2; i + 1 < f.size() && s.named.size() < 8; i += 2) {
            const int colour = small(f[i], 0, 15);
            if (colour >= 0 && !f[i + 1].empty()) s.named.push_back({colour, f[i + 1]});
        }
    } else if (head == "ROOMS" && f.size() == 5) {
        for (size_t i = 0; i < 4; i++) {
            const int n = small(f[i + 1], 0, 99);
            if (n >= 0) s.rooms[i] = n;
        }
    } else if (head == "BUMP" && f.size() == 5 && hex_key(f[1]) && f[4].size() == 4) {
        const int colour = small(f[2], 0, 15);
        if (colour < 0) return "";
        if (s.bump == Bump::Waiting && s.bump_key == f[1]) return "";
        s.bump = Bump::Found;
        s.bump_key = f[1];
        s.bump_colour = colour;
        s.bump_name = f[3];
        s.bump_code = f[4];
    } else if (head == "BUMP_MANY") {
        s.bump = Bump::Many;
        s.bump_key.clear();
    } else if (head == "BUMP_END") {
        s.bump = Bump::None;
        s.bump_key.clear();
        return "friends-done";
    } else if (head == "FRIEND" && f.size() == 5 && hex_key(f[1]) && hex_key(f[2])) {
        const int colour = small(f[3], 0, 15);
        if (colour < 0 || f[4].empty()) return "";
        if (made) {
            made->key = f[1];
            made->presence = f[2];
            made->colour = colour;
            made->name = f[4];
        }
        return "friend";
    } else if (head == "WAVED" && f.size() == 2 && hex_key(f[1])) return "waved " + f[1];
    return "";
}

// ---- the friends file (the helper reads it at its start; the launcher writes it) --------------------------------
inline std::vector<Friend> read_friends(const fs::path& file) {
    std::vector<Friend> out;
    std::ifstream in(file);
    for (std::string line; std::getline(in, line) && out.size() < 64;) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const auto f = split_tabs(line);
        if (f.size() < 5 || !hex_key(f[0]) || !hex_key(f[1])) continue;
        const int colour = small(f[2], 0, 15);
        if (colour < 0) continue;
        out.push_back({f[0], f[1], f[3], f[4], colour});
    }
    return out;
}

inline std::string friends_text(const std::vector<Friend>& friends) {
    std::string text;
    for (const auto& f : friends)
        text += f.key + "\t" + f.presence + "\t" + std::to_string(f.colour) + "\t" + f.since + "\t" + f.name + "\n";
    return text;
}

inline std::string today() {
    const std::time_t now = std::time(nullptr);
    std::tm t = *std::localtime(&now);
    char out[16];
    std::strftime(out, sizeof out, "%Y-%m-%d", &t);
    return out;
}

// ---- the words ----------------------------------------------------------------------------------------------
inline std::string room_letter(int room) { return std::string(1, char('A' + std::clamp(room, 0, 3))); }

// "playing Mario Kart DS", "in PictoChat Room B", "on Home", "away": English source text that the locale's
// "{0}" patterns translate (I18N.md).
inline std::string doing_text(const Person& p) {
    if (p.doing == "game") return p.title.empty() ? "playing a game" : "playing " + p.title;
    if (p.doing == "chat") return "in PictoChat Room " + room_letter(p.room);
    if (p.doing == "away") return "away";
    return "on Home";
}

// The PictoChat room with people in it that we were not in ("someone is in Room A"), or -1.
inline int busy_room(const Status& s, int own_room) {
    for (int i = 0; i < 4; i++)
        if (i != own_room && s.rooms[size_t(i)] > 0) return i;
    return -1;
}

// What the launcher keeps between frames.
struct Ui {
    Status status;
    std::vector<Friend> friends;
    fs::path folder;         // the profile's Nearby folder the helper runs for
    int visibility = Friends; // this profile's choice (nearby/settings.ini)
    std::string said_me, said_status; // the last ME and STATUS lines sent, so a change sends a new one
    uint32_t polled_at = 0, started_at = 0, me_at = 0;
    std::string me_line; // ME, rebuilt every few seconds (it reads pictochat.ini)
    int starts = 0;           // helper starts in a row that ended at once; after three it rests a minute
    uint32_t rested_at = 0;
    std::vector<std::string> waved_while_away; // friends who waved while a game ran
};

inline int read_visibility(const fs::path& file) {
    std::ifstream in(file);
    for (std::string line; std::getline(in, line);) {
        if (line.rfind("visibility=", 0) == 0) {
            const int v = small(line.substr(11), 0, 2);
            if (v >= 0) return v;
        }
    }
    return Friends; // on, for friends only, unless the profile chose otherwise
}

} // namespace nearby
