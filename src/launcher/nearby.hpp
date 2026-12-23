#pragma once
#include "../platform/ctr_wireless.hpp"
// Nearby in the launcher, without SDL (tests/nearby_test.cpp): what runtime/nearby.py says, read into one struct, the
// friends file the launcher keeps for it, and the words for what a friend is doing. The helper process is
// pictochat::Helper; the drawing, keys and touches are nearby_screen.hpp. docs/NETWORK.md#nearby has the whole story.
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace nearby {

namespace fs = std::filesystem;

// Who sees you: Off (no helper at all), Friends (strangers only count you), Everyone (strangers see your name
// and colour too, never what you are doing).
enum Visibility : int {
    Off = 0,
    Friends = 1,
    Everyone = 2
};

struct Person {
    std::string key, name, doing = "home", system, title;
    std::string game;      // what Join matches: a DS game's code and header CRC ("AMCE-1A2B"), or empty
    bool together = false; // the game runs with local wireless on: Join is possible
    int colour = 0, room = 0;
    uint32_t arrived = 0; // when the row came in (its fade), launcher ticks
};

struct Stranger {
    int colour = 0;
    std::string name;
};

// A handheld to befriend, from the helper's FOUND list: its four digits, and where the two of you are. State '-'
// nobody asked yet, 'a' we asked (waiting for their yes), 'i' they ask us, 'n' they said not now.
struct Found {
    std::string key, name, code;
    int colour = 0;
    char state = '-';
};

struct Status {
    bool running = false, online = false, failed = false;
    std::string me;              // our key
    std::vector<Person> here;    // friends nearby, in the order they came
    int others = 0;              // strangers nearby
    std::vector<Stranger> named; // the strangers who allow their name (visibility Everyone)
    std::array<int, 4> rooms{};  // PictoChat people per room
    std::vector<Found> found;    // while looking: who answered; always: who asks us, and whom we asked
};

inline const Found* find_found_in(const std::vector<Found>& list, const std::string& key) {
    for (const auto& f : list) {
        if (f.key == key) {
            return &f;
        }
    }
    return nullptr;
}

inline const Found* find_found(const Status& s, const std::string& key) {
    return find_found_in(s.found, key);
}

// The first handheld asking us to be friends, if any.
inline const Found* request(const Status& s) {
    for (const auto& f : s.found) {
        if (f.state == 'i') {
            return &f;
        }
    }
    return nullptr;
}

// One line from the helper applied to the status. What the launcher should do about it comes back as `event`:
// "arrived <key>", "waved <key>", "friend", "found", "asked <key>", "declined <key>", or empty.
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
        if (tab == std::string::npos) {
            break;
        }
        at = tab + 1;
    }
    return out;
}

inline bool hex_key(const std::string& s) {
    return s.size() == 64 &&
           std::all_of(s.begin(), s.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

inline int small(const std::string& s, int low, int high) {
    if (s.empty() || s.size() > 3 || !std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; })) {
        return -1;
    }
    const int v = std::atoi(s.c_str());
    return v < low || v > high ? -1 : v;
}

inline Person* find(Status& s, const std::string& key) {
    for (auto& p : s.here) {
        if (p.key == key) {
            return &p;
        }
    }
    return nullptr;
}

// The event lines the launcher acts on are returned; malformed lines change nothing.
inline std::string apply(Status& s, const std::string& line, uint32_t now, Friend* made = nullptr) {
    const auto f = split_tabs(line);
    const std::string& head = f[0];
    if (head == "READY" && f.size() == 2 && hex_key(f[1])) {
        s.running = true;
        s.me = f[1];
    } else if (head == "ONLINE" && f.size() == 2) {
        s.online = true;
    } else if (head == "OFFLINE" && f.size() == 1) {
        s.online = false;
        s.here.clear();
        s.others = 0;
        s.named.clear();
        s.found.clear();
    } else if (head == "EXIT" || head == "FAILED") {
        const bool failed = head == "FAILED" || s.failed;
        s = Status{};
        s.failed = failed;
    } else if (head == "HERE" && (f.size() == 8 || f.size() == 10) && hex_key(f[1])) {
        const int colour = small(f[2], 0, 15), room = small(f[4], 0, 3);
        if (colour < 0 || room < 0) {
            return "";
        }
        if (f[3] != "home" && f[3] != "game" && f[3] != "chat" && f[3] != "away") {
            return "";
        }
        Person* p = find(s, f[1]);
        const bool arrived = p == nullptr;
        if (arrived) {
            if (s.here.size() >= 64) {
                return "";
            }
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
        p->game = f.size() == 10 ? f[8] : std::string();
        p->together = f.size() == 10 && f[9] == "1" && !p->game.empty();
        return arrived ? "arrived " + f[1] : "";
    } else if (head == "GONE" && f.size() == 2) {
        s.here.erase(std::remove_if(s.here.begin(), s.here.end(), [&](const Person& p) { return p.key == f[1]; }),
                     s.here.end());
    } else if (head == "OTHERS" && f.size() >= 2 && f.size() % 2 == 0) {
        const int count = small(f[1], 0, 999);
        if (count < 0) {
            return "";
        }
        s.others = count;
        s.named.clear();
        for (size_t i = 2; i + 1 < f.size() && s.named.size() < 8; i += 2) {
            const int colour = small(f[i], 0, 15);
            if (colour >= 0 && !f[i + 1].empty()) {
                s.named.push_back({colour, f[i + 1]});
            }
        }
    } else if (head == "ROOMS" && f.size() == 5) {
        for (size_t i = 0; i < 4; i++) {
            const int n = small(f[i + 1], 0, 99);
            if (n >= 0) {
                s.rooms[i] = n;
            }
        }
    } else if (head == "FOUND" && f.size() % 5 == 1) {
        std::vector<Found> list;
        for (size_t i = 1; i + 4 < f.size() && list.size() < 8; i += 5) {
            Found one;
            one.key = f[i];
            one.colour = small(f[i + 1], 0, 15);
            one.code = f[i + 2];
            one.state = f[i + 3].size() == 1 ? f[i + 3][0] : '?';
            one.name = f[i + 4];
            const bool digits = one.code.size() == 4 && std::all_of(one.code.begin(), one.code.end(),
                                                                    [](char c) { return c >= '0' && c <= '9'; });
            if (!hex_key(one.key) || one.colour < 0 || !digits || one.name.empty() ||
                std::string("-ain").find(one.state) == std::string::npos) {
                return "";
            }
            list.push_back(one);
        }
        s.found = std::move(list);
        return "found";
    } else if (head == "FRIEND" && f.size() == 5 && hex_key(f[1]) && hex_key(f[2])) {
        const int colour = small(f[3], 0, 15);
        if (colour < 0 || f[4].empty()) {
            return "";
        }
        if (made) {
            made->key = f[1];
            made->presence = f[2];
            made->colour = colour;
            made->name = f[4];
        }
        return "friend";
    } else if (head == "WAVED" && f.size() == 2 && hex_key(f[1])) {
        return "waved " + f[1];
    } else if (head == "ASKED" && f.size() == 5 && hex_key(f[1]) && f[3].size() == 4 && !f[4].empty()) {
        return small(f[2], 0, 15) < 0 ? "" : "asked " + f[1];
    } else if (head == "DECLINED" && f.size() == 2 && hex_key(f[1])) {
        return "declined " + f[1];
    }
    return "";
}

// ---- the friends file (the helper reads it at its start; the launcher writes it) --------------------------------
inline std::vector<Friend> read_friends(const fs::path& file) {
    std::vector<Friend> out;
    std::ifstream in(file);
    for (std::string line; std::getline(in, line) && out.size() < 64;) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        const auto f = split_tabs(line);
        if (f.size() < 5 || !hex_key(f[0]) || !hex_key(f[1])) {
            continue;
        }
        const int colour = small(f[2], 0, 15);
        if (colour < 0) {
            continue;
        }
        out.push_back({f[0], f[1], f[3], f[4], colour});
    }
    return out;
}

inline std::string friends_text(const std::vector<Friend>& friends) {
    std::string text;
    for (const auto& f : friends) {
        text += f.key + "\t" + f.presence + "\t" + std::to_string(f.colour) + "\t" + f.since + "\t" + f.name + "\n";
    }
    return text;
}

inline std::string today() {
    const std::time_t now = std::time(nullptr);
    std::tm t = *std::localtime(&now);
    char out[16];
    std::strftime(out, sizeof out, "%Y-%m-%d", &t);
    return out;
}

// A local stamp book. One row per saved friend, with no activity history, names or presence secrets.
struct StampCard {
    std::string day, game; // most recent encounter and last accepted DS invitation (header ID only)
    int days = 0;
};

using Album = std::map<std::string, StampCard>;

inline bool stamp_day(const std::string& day) {
    if (day.size() != 10 || day[4] != '-' || day[7] != '-' ||
        day.substr(0, 4).find_first_not_of("0123456789") != std::string::npos) {
        return false;
    }
    const int year = std::atoi(day.c_str()), month = small(day.substr(5, 2), 1, 12);
    if (month < 1 || year < 2000) {
        return false;
    }
    const int lengths[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    const bool leap = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
    return small(day.substr(8), 1, lengths[month - 1] + (month == 2 && leap)) > 0;
}

inline bool collect(StampCard& card, const std::string& day) {
    if (!stamp_day(day) || day <= card.day) {
        return false;
    }
    card.day = day;
    card.days = std::min(99999, card.days + 1);
    return true;
}

inline std::string album_text(const Album& album) {
    std::string text;
    for (const auto& [key, card] : album) {
        text += key + "\t" + card.day + "\t" + std::to_string(card.days) + "\t" + card.game + "\n";
    }
    return text;
}

inline Album read_album(const fs::path& file, const std::vector<Friend>& friends) {
    Album album;
    std::ifstream in(file);
    for (std::string line; std::getline(in, line) && album.size() < friends.size();) {
        const auto f = split_tabs(line);
        if (f.size() != 4 || !hex_key(f[0]) || !stamp_day(f[1]) || f[2].empty() || f[2].size() > 5 ||
            f[2].find_first_not_of("0123456789") != std::string::npos || std::atoi(f[2].c_str()) == 0 ||
            std::none_of(friends.begin(), friends.end(), [&](const Friend& who) { return who.key == f[0]; })) {
            continue;
        }
        const auto& id = f[3];
        const bool game =
            ctr_wireless::known(id) ||
            (id.size() == 9 && id[4] == '-' &&
             id.substr(0, 4).find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") == std::string::npos &&
             id.substr(5).find_first_not_of("0123456789ABCDEF") == std::string::npos);
        album.emplace(f[0], StampCard{f[1], game ? id : "", std::atoi(f[2].c_str())});
    }
    return album;
}

// ---- the words ----------------------------------------------------------------------------------------------
inline std::string room_letter(int room) {
    return std::string(1, char('A' + std::clamp(room, 0, 3)));
}

// "playing Mario Kart DS", "in PictoChat Room B", "on Home", "away": English source text that the locale's
// "{0}" patterns translate (I18N.md).
inline std::string doing_text(const Person& p) {
    if (p.doing == "game") {
        return p.title.empty() ? "playing a game" : "playing " + p.title;
    }
    if (p.doing == "chat") {
        return "in Chat Room " + room_letter(p.room);
    }
    if (p.doing == "away") {
        return "away";
    }
    return "on Home";
}

// A DS game's identity for Join: its header's game code and header CRC ("AMCE-1A2B"), the same for every copy of
// one version of a game whatever the file is called. Empty when the file is no DS ROM.
inline std::string ds_game_id(const fs::path& rom) {
    std::ifstream in(rom, std::ios::binary);
    char h[0x160];
    if (!in.read(h, sizeof h)) {
        return "";
    }
    std::string id(h + 0x0C, 4);
    for (char c : id) {
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) {
            return "";
        }
    }
    const unsigned crc = unsigned(uint8_t(h[0x15E])) | unsigned(uint8_t(h[0x15F])) << 8;
    char tail[8];
    std::snprintf(tail, sizeof tail, "-%04X", crc);
    return id + tail;
}

// Playing together: a friend asks us to play a game (op "invite"), or answers us ("yes", "no", "missing" when they
// lack the game, "cancel" when they take it back).
struct Play {
    std::string key, op, game, title;
    uint32_t at = 0; // launcher ticks, when it came (or went)
};

inline bool parse_play(const std::string& line, Play& out) {
    const auto f = split_tabs(line);
    if (f.size() != 5 || f[0] != "PLAY" || !hex_key(f[1])) {
        return false;
    }
    if (f[2] != "invite" && f[2] != "yes" && f[2] != "no" && f[2] != "missing" && f[2] != "cancel") {
        return false;
    }
    if (f[3].empty() || f[3].size() > 16 || f[4].empty()) {
        return false;
    }
    out = {f[1], f[2], f[3], f[4], 0};
    return true;
}

// The PictoChat room with people in it that we were not in ("someone is in Room A"), or -1.
inline int busy_room(const Status& s, int own_room) {
    for (int i = 0; i < 4; i++) {
        if (i != own_room && s.rooms[size_t(i)] > 0) {
            return i;
        }
    }
    return -1;
}

// What the launcher keeps between frames.
struct Pocket {
    static constexpr int duration = 15 * 60;
    bool confirm = false, active = false, ready = false;
    uint32_t began = 0, polled = 0;
    int remaining = 0;
    std::vector<std::string> met; // this walk only, never written to disk

    int seconds_left(uint32_t now) const {
        const auto elapsed = std::max(0, int32_t(now - began));
        return std::max(0, duration - elapsed / 1000);
    }

    bool holds_lid(uint32_t now) const {
        return active && seconds_left(now) > 0 && (ready || int32_t(now - began) < 10000);
    }

    std::string clock() const {
        return std::to_string(remaining / 60) + (remaining % 60 < 10 ? ":0" : ":") + std::to_string(remaining % 60);
    }

    bool seen(const std::string& key) const { return std::find(met.begin(), met.end(), key) != met.end(); }
};

struct Ui {
    Pocket pocket;
    Status status;
    std::vector<Friend> friends;
    Album album;
    bool album_dirty = false;
    uint32_t checked_day = 0;
    std::string stamp_key;            // open card, stable across presence changes
    std::string fresh_stamp;          // first new stamp since opening the album
    fs::path folder;                  // the profile's Nearby folder the helper runs for
    int visibility = Friends;         // this profile's choice (nearby/settings.ini)
    std::string said_me, said_status; // the last ME and STATUS lines sent, so a change sends a new one
    uint32_t polled_at = 0, started_at = 0, me_at = 0;
    std::string me_line; // ME, rebuilt every few seconds (it reads pictochat.ini)
    int starts = 0;      // helper starts in a row that ended at once; after three it rests a minute
    uint32_t rested_at = 0;
    std::vector<std::string> waved_while_away; // friends who waved while a game ran
    // Befriending: whether the helper was told to LOOK (the Nearby sheet is open) and when, last; a request that
    // came while a game ran (shown back home); names of those we asked, for the word when no answer comes.
    bool looking = false;
    uint32_t looked_at = 0;
    std::string request_later;
    std::vector<Found> found_before;
    uint32_t view_at = 0;                        // the sheet's content last changed (it rises into place)
    std::map<std::string, std::string> game_ids; // ROM path -> nearby_game_id, read once
    std::map<std::string, std::map<uint32_t, unsigned>> updates; // 3DS folder -> each game's newest update there
    // Playing together: friends who asked us (newest last), whom we asked (key empty: nobody), a request that came
    // during a game, and which button of a friend's row has the keys (0 Play or Join, 1 Wave).
    std::vector<Play> invites;
    Play asked;
    std::string invite_later;
    int row_button = 0;
};

inline int read_visibility(const fs::path& file) {
    std::ifstream in(file);
    for (std::string line; std::getline(in, line);) {
        if (line.rfind("visibility=", 0) == 0) {
            const int v = small(line.substr(11), 0, 2);
            if (v >= 0) {
                return v;
            }
        }
    }
    return Friends; // on, for friends only, unless the profile chose otherwise
}

} // namespace nearby
