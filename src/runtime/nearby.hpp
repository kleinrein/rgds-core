#pragma once
// Nearby: RG DSes on the same network noticing each other (docs/NETWORK.md#nearby), a port of runtime/nearby.py.
//
//   rgds-run nearby --folder DIR [--port 49330] [--pictochat-port 49320] [--targets host:port,...] [--bind 0.0.0.0]
//
// The same packets, crypto, files, launcher commands (stdin) and events (stdout) as the Python helper, so a handheld
// running either one befriends and sees a handheld running the other. nearby.py's docstring has the protocol; the
// comments here say only what differs or what is easy to get wrong. One poll() loop, waking four times a second like
// the Python helper's select(timeout=0.25), so idle costs next to nothing.
#include "common.hpp"
#include "nearby_crypto.hpp"

#include <arpa/inet.h>
#include <grp.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <tuple>

namespace rgds::run::nearby {

using crypto::Bytes;

inline const Bytes MAGIC = "RGNB";
constexpr int VERSION = 2; // 2: befriending by picking (LOOK/answer/YES)

enum Kind {
    PRESENCE = 1,
    PUBLIC = 2,
    BUMP = 3,
    CONFIRM = 4,
    WAVE = 5,
    NO = 6,
    PLAY = 7
};

inline const std::vector<std::string> PLAY_OPS = {"invite", "yes", "no", "missing", "cancel"};
constexpr int PORT = 49330;
constexpr int PICTOCHAT_PORT = 49320;
constexpr size_t MAX_DATAGRAM = 700;
constexpr size_t NAME_BYTES = 24, TITLE_BYTES = 64, SYSTEM_BYTES = 12, GAME_BYTES = 16;
constexpr size_t MAX_FRIENDS = 64;
constexpr double EVERY = 3.0, JITTER = 0.6, GONE_AFTER = 10.0;
constexpr double BUMP_EVERY = 1.0, LOOK_WINDOW = 60.0, ANSWER_WINDOW = 20.0, EXCHANGE_WINDOW = 45.0, BUMP_FRESH = 4.0;
constexpr size_t MAX_CANDIDATES = 16, MAX_FOUND = 8, WAVE_SEEN = 64;
constexpr double WAVE_GAP = 4.0, PLAY_GAP = 0.5;
constexpr double BUCKET_BURST = 12.0, BUCKET_RATE = 4.0;
inline const std::vector<std::string> DOING = {"home", "game", "chat", "away"};

inline Bytes byte(int v) {
    return Bytes(1, char(v));
}

inline int at(const Bytes& b, size_t i) {
    return static_cast<unsigned char>(b[i]);
}

inline std::string hex(const Bytes& b) {
    static const char* digits = "0123456789abcdef";
    std::string out;
    for (unsigned char c : b) {
        out += digits[c >> 4];
        out += digits[c & 15];
    }
    return out;
}

// bytes.fromhex: pairs of hex digits, whitespace allowed between pairs.
inline std::optional<Bytes> from_hex(const std::string& text) {
    Bytes out;
    size_t i = 0;
    auto digit = [](char c) {
        return c >= '0' && c <= '9'   ? c - '0'
               : c >= 'a' && c <= 'f' ? c - 'a' + 10
               : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                      : -1;
    };
    while (i < text.size()) {
        if (std::isspace(static_cast<unsigned char>(text[i]))) {
            i++;
            continue;
        }
        if (i + 1 >= text.size()) {
            return std::nullopt;
        }
        int hi = digit(text[i]), lo = digit(text[i + 1]);
        if (hi < 0 || lo < 0) {
            return std::nullopt;
        }
        out += char(hi * 16 + lo);
        i += 2;
    }
    return out;
}

// ---- text: Python's str semantics over UTF-8 ----------------------------------------------------------------------

using Text = std::u32string;

inline std::string encode(const Text& t) {
    std::string out;
    for (char32_t c : t) {
        if (c < 0x80) {
            out += char(c);
        } else if (c < 0x800) {
            out += char(0xc0 | (c >> 6));
            out += char(0x80 | (c & 0x3f));
        } else if (c < 0x10000) {
            out += char(0xe0 | (c >> 12));
            out += char(0x80 | ((c >> 6) & 0x3f));
            out += char(0x80 | (c & 0x3f));
        } else {
            out += char(0xf0 | (c >> 18));
            out += char(0x80 | ((c >> 12) & 0x3f));
            out += char(0x80 | ((c >> 6) & 0x3f));
            out += char(0x80 | (c & 0x3f));
        }
    }
    return out;
}

// Python's UTF-8 decoder. strict: nullopt on any error. Otherwise errors="replace": one U+FFFD per maximal invalid
// subpart, as CPython does.
inline std::optional<Text> decode(const std::string& s, bool strict) {
    Text out;
    size_t i = 0;
    while (i < s.size()) {
        unsigned char c = s[i];
        if (c < 0x80) {
            out += char32_t(c);
            i++;
            continue;
        }
        int need;
        char32_t cp;
        unsigned char lo = 0x80, hi = 0xbf;
        if (c >= 0xc2 && c <= 0xdf) {
            need = 1, cp = c & 0x1f;
        } else if (c >= 0xe0 && c <= 0xef) {
            need = 2, cp = c & 0x0f;
            if (c == 0xe0) {
                lo = 0xa0;
            }
            if (c == 0xed) {
                hi = 0x9f; // no surrogates
            }
        } else if (c >= 0xf0 && c <= 0xf4) {
            need = 3, cp = c & 0x07;
            if (c == 0xf0) {
                lo = 0x90;
            }
            if (c == 0xf4) {
                hi = 0x8f;
            }
        } else {
            if (strict) {
                return std::nullopt;
            }
            out += char32_t(0xfffd);
            i++;
            continue;
        }
        size_t j = i + 1;
        int got = 0;
        bool bad = false;
        while (got < need) {
            if (j >= s.size()) {
                bad = true;
                break;
            }
            unsigned char d = s[j];
            if (d < (got == 0 ? lo : 0x80) || d > (got == 0 ? hi : 0xbf)) {
                bad = true;
                break;
            }
            cp = (cp << 6) | (d & 0x3f);
            j++;
            got++;
        }
        if (bad) {
            if (strict) {
                return std::nullopt;
            }
            out += char32_t(0xfffd);
            i = j; // the lead byte and the continuation bytes that were valid so far
            continue;
        }
        out += cp;
        i = j;
    }
    return out;
}

inline bool control(char32_t c) {
    return c < 0x20 || c == 0x7f || (c >= 0x80 && c < 0xa0) || (c >= 0xd800 && c <= 0xdfff);
}

// str.split()'s whitespace.
inline bool space(char32_t c) {
    return (c >= 0x09 && c <= 0x0d) || (c >= 0x1c && c <= 0x20) || c == 0x85 || c == 0xa0 || c == 0x1680 ||
           (c >= 0x2000 && c <= 0x200a) || c == 0x2028 || c == 0x2029 || c == 0x202f || c == 0x205f || c == 0x3000;
}

// " ".join(text.split())
inline Text squeeze(const Text& t) {
    Text out;
    bool pending = false;
    for (char32_t c : t) {
        if (space(c)) {
            pending = !out.empty();
            continue;
        }
        if (pending) {
            out += U' ';
        }
        pending = false;
        out += c;
    }
    return out;
}

inline Text truncate(Text t, size_t limit) {
    while (encode(t).size() > limit) {
        t.pop_back();
    }
    return t;
}

// clean_text: printable, on one line, without tabs, at most `limit` UTF-8 bytes; empty if nothing is left.
inline std::string clean_text(const Text& text, size_t limit) {
    Text kept;
    for (char32_t c : text) {
        if (c == U'\t' || c == U'\n' || c == U'\r') {
            kept += U' ';
        } else if (!control(c)) {
            kept += c;
        }
    }
    return encode(truncate(squeeze(kept), limit));
}

inline std::string clean_text(const std::string& utf8, size_t limit) {
    return clean_text(*decode(utf8, false), limit);
}

// read_text: a string from a peer: valid UTF-8, printable, at most `limit` bytes. nullopt if it is not.
inline std::optional<std::string> read_text(const Bytes& raw, size_t limit) {
    if (raw.size() > limit) {
        return std::nullopt;
    }
    if (raw.empty()) {
        return std::string();
    }
    auto text = decode(raw, true);
    if (!text) {
        return std::nullopt;
    }
    for (char32_t c : *text) {
        if (control(c)) {
            return std::nullopt;
        }
    }
    return encode(squeeze(*text));
}

// str.lower() for the scripts names are written in (Latin, Greek, Cyrillic); the sort key of the FOUND list.
inline bool cased(char32_t c) {
    return (c >= U'A' && c <= U'Z') || (c >= U'a' && c <= U'z') ||
           (c >= 0xc0 && c <= 0x24f && c != 0xd7 && c != 0xf7) || (c >= 0x370 && c <= 0x3ff) ||
           (c >= 0x400 && c <= 0x4ff);
}

inline std::string lower_name(const std::string& utf8) {
    Text t = *decode(utf8, false);
    const Text original = t;
    for (size_t i = 0; i < t.size(); i++) {
        auto& c = t[i];
        // Greek capital sigma at the end of a word lowers to the final form, as str.lower() does
        if (c == 0x3a3 && i > 0 && cased(original[i - 1]) && (i + 1 >= original.size() || !cased(original[i + 1]))) {
            c = 0x3c2;
            continue;
        }
        if (c >= U'A' && c <= U'Z') {
            c += 32;
        } else if ((c >= 0xc0 && c <= 0xde && c != 0xd7) || (c >= 0x391 && c <= 0x3a9 && c != 0x3a2) ||
                   (c >= 0x410 && c <= 0x42f)) {
            c += 32;
        } else if (c >= 0x400 && c <= 0x40f) {
            c += 80;
        } else if (c == 0x178) {
            c = 0xff;
        } else if (c >= 0x100 && c <= 0x17f && c != 0x130 && c != 0x131 && c != 0x138 && c != 0x149 && c != 0x17f) {
            // Latin Extended-A pairs: even upper, odd lower, except the ranges that start on an odd code point
            bool odd_upper = (c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17e);
            if ((c % 2 == 1) == odd_upper) {
                c += 1;
            }
        }
    }
    return encode(t);
}

inline bool chars_in(const std::string& s, const char* allowed) {
    for (char c : s) {
        if (!std::strchr(allowed, c) || c == '\0') {
            return false;
        }
    }
    return true;
}

inline const char* GAME_OK = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-";
inline const char* SYSTEM_OK = "abcdefghijklmnopqrstuvwxyz0123456789_-";

inline Bytes put(const Bytes& raw) {
    return byte(int(raw.size())) + raw;
}

// take(): one length-prefixed field and the next offset; nullopt (offset unchanged) when it runs past the end.
inline std::pair<std::optional<Bytes>, size_t> take(const Bytes& data, size_t offset) {
    if (offset >= data.size()) {
        return {std::nullopt, offset};
    }
    size_t end = offset + 1 + size_t(at(data, offset));
    if (end > data.size()) {
        return {std::nullopt, offset};
    }
    return {data.substr(offset + 1, end - offset - 1), end};
}

inline Bytes S(const char* s) {
    return Bytes(s);
}

// The four digits both sides show while befriending: from both one-time keys, in an order both agree on.
inline std::string code_for(const Bytes& a, const Bytes& b) {
    const Bytes& first = std::min(a, b, [](const Bytes& x, const Bytes& y) {
        return std::lexicographical_compare(x.begin(), x.end(), y.begin(), y.end(),
                                            [](char p, char q) { return (unsigned char)p < (unsigned char)q; });
    });
    const Bytes& second = &first == &a ? b : a;
    auto m = crypto::mac(S("rgds-nearby-code"), first, second);
    uint32_t v = uint32_t(at(m, 0)) << 24 | uint32_t(at(m, 1)) << 16 | uint32_t(at(m, 2)) << 8 | uint32_t(at(m, 3));
    char buffer[8];
    std::snprintf(buffer, sizeof buffer, "%04u", v % 10000);
    return buffer;
}

inline std::string fmt_int(long long v) {
    return std::to_string(v);
}

// ---- the PictoChat hellos Nearby counts (pictochat_net.Node, its HELLO/BYE side) ----------------------------------

namespace pictochat {
inline const Bytes MAGIC = "RGPC";
constexpr int VERSION = 1, HELLO = 1, BYE = 2, CHUNK = 3, ROOMS = 4, ROOM_LIMIT = 16;
constexpr size_t MAX_DATAGRAM = 1100, NAME_BYTES = 24;
constexpr double USER_TTL = 7.0;

// printable_name: valid UTF-8, printable, trimmed and short; else nullopt.
inline std::optional<std::string> printable_name(const Bytes& raw) {
    auto text = decode(raw, true);
    if (!text) {
        return std::nullopt;
    }
    for (char32_t c : *text) {
        if (control(c)) {
            return std::nullopt;
        }
    }
    auto t = truncate(squeeze(*text), NAME_BYTES);
    if (t.empty()) {
        return std::nullopt;
    }
    return encode(t);
}

struct User {
    int room, colour;
    std::string name;
    double seen;
};

// Nearby never joins a room (room stays None), so a CHUNK never counts: only who says hello, and where.
struct Node {
    std::map<Bytes, User> users;

    int room_users(int room) const {
        int n = 0;
        for (auto& [_, u] : users) {
            n += u.room == room;
        }
        return n;
    }

    void tick(double now) {
        for (auto it = users.begin(); it != users.end();) {
            it = now - it->second.seen > USER_TTL ? users.erase(it) : std::next(it);
        }
    }

    void receive(const Bytes& data, double now) {
        if (data.size() < 15 || data.size() > MAX_DATAGRAM || data.compare(0, 4, MAGIC) != 0 ||
            at(data, 4) != VERSION) {
            return;
        }
        int kind = at(data, 5), room = at(data, 6);
        Bytes sender = data.substr(7, 8), body = data.substr(15);
        if (room >= ROOMS || (kind != HELLO && kind != BYE && kind != CHUNK)) {
            return;
        }
        if (kind == HELLO) {
            if (body.size() < 2) {
                return;
            }
            int colour = at(body, 0);
            size_t length = size_t(at(body, 1));
            auto name = body.size() == 2 + length ? printable_name(body.substr(2, length)) : std::nullopt;
            if (colour > 15 || !name) {
                return;
            }
            if (!users.count(sender) && room_users(room) >= ROOM_LIMIT) {
                return;
            }
            users[sender] = User{room, colour, *name, now};
        } else if (kind == BYE) {
            if (body.empty()) {
                users.erase(sender);
            }
        }
    }
};
} // namespace pictochat

// ---- the protocol, free of sockets --------------------------------------------------------------------------------

using Address = std::optional<std::string>; // None: not known yet (broadcast)

// A datagram due: to everyone, or aimed at one handheld (address may still be None: then everyone).
struct Out {
    Bytes packet;
    bool aimed = false;
    Address address;

    Out(Bytes p, bool a = false, Address to = {}) : packet(std::move(p)), aimed(a), address(std::move(to)) {}
};

struct Bucket {
    double tokens = BUCKET_BURST;
    std::optional<double> at;

    bool take(double now) {
        if (at) {
            tokens = std::min(BUCKET_BURST, tokens + std::max(0.0, now - *at) * BUCKET_RATE);
        }
        at = now;
        if (tokens >= 1) {
            tokens -= 1;
            return true;
        }
        return false;
    }
};

struct Friend {
    Bytes key, presence;
    int colour;
    std::string name;
    std::optional<double> seen;
    std::string doing = "home";
    int room = 0;
    std::string system, title, game;
    bool together = false;
    Address address;
    double waved_at = -100.0, played_at = -100.0;

    Friend(Bytes k, Bytes p, int c, std::string n)
        : key(std::move(k)), presence(std::move(p)), colour(c), name(std::move(n)) {}
};

struct Candidate {
    Bytes key;
    int colour;
    std::string name;
    double seen = 0;
    Address address;
    double answered_at = -100.0, sent_at = -100.0;
    bool mine = false;           // we said yes
    std::optional<Bytes> theirs; // their presence secret, once they said yes
    bool declined = false;       // they said not now
    bool is_friend = false;

    bool pending() const { return mine || theirs.has_value(); }

    Candidate(Bytes k, int c, std::string n) : key(std::move(k)), colour(c), name(std::move(n)) {}
};

struct Session {
    Bytes secret, pub;
    bool looking = false;
    double until;
    std::optional<double> last_sent;
    std::vector<std::pair<Bytes, Candidate>> candidates; // their one-time public -> Candidate, in arrival order

    explicit Session(double now) : secret(crypto::random_bytes(32)), until(now) {
        pub = crypto::agree_public(secret).value_or(Bytes());
    }

    Candidate* find(const Bytes& pub_) {
        for (auto& [p, c] : candidates) {
            if (p == pub_) {
                return &c;
            }
        }
        return nullptr;
    }

    bool pending() const {
        for (auto& [_, c] : candidates) {
            if (c.pending() && !c.is_friend) {
                return true;
            }
        }
        return false;
    }
};

struct Other {
    double seen;
    std::optional<int> colour;
    std::optional<std::string> name;
};

using Events = std::vector<std::string>;

class Node {
public:
    Bytes secret, presence, key;
    int colour = 0, visibility = 1;
    std::string name = "RG DS";
    std::string doing = "home";
    int room = 0;
    std::string system, title, game;
    bool together = false;
    std::vector<Friend> friends; // in order, like the OrderedDict
    std::map<std::string, Other> others;
    std::optional<std::string> others_said;
    std::map<std::string, Bucket> buckets;
    std::optional<double> last_presence;
    std::unique_ptr<Session> session;
    std::string found_said = "FOUND";
    std::vector<Out> outbox;
    std::vector<std::pair<Bytes, double>> waves_seen;
    pictochat::Node chat;
    std::optional<std::string> rooms_said;

    struct Stored {
        Bytes key, presence;
        int colour;
        std::string name;
    };

    Node(Bytes secret_, Bytes presence_, const std::vector<Stored>& stored = {})
        : secret(std::move(secret_)), presence(std::move(presence_)) {
        key = crypto::sign_public(secret).value_or(Bytes());
        for (auto& f : stored) {
            if (friends.size() < MAX_FRIENDS && f.key != key) {
                if (auto existing = friend_of(f.key)) {
                    *existing = Friend{f.key, f.presence, f.colour, f.name};
                } else {
                    friends.push_back(Friend{f.key, f.presence, f.colour, f.name});
                }
            }
        }
    }

    Friend* friend_of(const Bytes& k) {
        for (auto& f : friends) {
            if (f.key == k) {
                return &f;
            }
        }
        return nullptr;
    }

    // -- what we say -------------------------------------------------------------------------------------------
    void me(long long colour_, long long visibility_, const std::string& name_) {
        colour = int(std::max(0LL, std::min(15LL, colour_)));
        visibility = visibility_ == 2 ? 2 : 1;
        name = clean_text(name_, NAME_BYTES);
        if (name.empty()) {
            name = "RG DS";
        }
        last_presence.reset();
    }

    void status(const std::string& doing_, int room_, const std::string& system_, const std::string& title_,
                const std::string& game_, bool together_) {
        bool known = std::find(DOING.begin(), DOING.end(), doing_) != DOING.end();
        doing = known ? doing_ : "home";
        room = doing_ == "chat" ? room_ : 0;
        system = doing_ == "game" ? system_ : "";
        title = doing_ == "game" ? clean_text(title_, TITLE_BYTES) : "";
        game = doing_ == "game" && decode(game_, false)->size() <= GAME_BYTES && chars_in(game_, GAME_OK) ? game_ : "";
        together = together_ && !game.empty();
        last_presence.reset();
    }

    Bytes doing_index() const { return byte(int(std::find(DOING.begin(), DOING.end(), doing) - DOING.begin())); }

    Bytes signed_(const Bytes& message) const { return crypto::sign(secret, message).value_or(Bytes()); }

    Bytes record() const {
        Bytes body = key + byte(colour) + doing_index() + byte(room) + put(name) + put(system) + put(title) +
                     put(game) + byte(together ? 1 : 0);
        return body + signed_(S("rgnb-presence") + body);
    }

    Bytes header(int kind) const { return MAGIC + byte(VERSION) + byte(kind); }

    Bytes presence_packet() const {
        Bytes nonce = crypto::random_bytes(8);
        Bytes rid = crypto::mac(presence, S("rid"), nonce).substr(0, 8);
        return header(PRESENCE) + rid + nonce + crypto::seal(presence, nonce, record()).value_or(Bytes());
    }

    Bytes public_packet() const {
        Bytes body = key + byte(colour) + put(name);
        return header(PUBLIC) + body + signed_(S("rgnb-public") + body);
    }

    Bytes bump_packet(bool looking) const {
        Bytes body = byte(looking ? 1 : 0) + session->pub + key + byte(colour) + put(name);
        return header(BUMP) + body + signed_(S("rgnb-bump") + body);
    }

    std::optional<Bytes> confirm_packet(const Bytes& their_public) const {
        auto shared = crypto::agree(session->secret, their_public);
        if (!shared) {
            return std::nullopt;
        }
        const Bytes& pub = session->pub;
        Bytes inner = key + presence + byte(colour) + put(name);
        inner += signed_(S("rgnb-confirm") + their_public + pub + inner);
        Bytes nonce = crypto::random_bytes(8);
        auto sealed = crypto::seal(crypto::mac(*shared, S("rgnb-confirm"), pub), nonce, inner).value_or(Bytes());
        return header(CONFIRM) + their_public + pub + nonce + sealed;
    }

    Bytes no_packet(const Bytes& their_public) const {
        Bytes body = their_public + session->pub + key;
        return header(NO) + body + signed_(S("rgnb-no") + body);
    }

    Bytes wave_packet(const Friend& f) const {
        Bytes nonce = crypto::random_bytes(8);
        Bytes rid = crypto::mac(presence, S("rid"), nonce).substr(0, 8);
        Bytes inner = f.key.substr(0, 8);
        inner += signed_(S("rgnb-wave") + nonce + inner);
        return header(WAVE) + rid + nonce + crypto::seal(presence, nonce, inner).value_or(Bytes());
    }

    Bytes play_packet(const Friend& f, const std::string& op, const std::string& game_,
                      const std::string& title_) const {
        Bytes nonce = crypto::random_bytes(8);
        Bytes rid = crypto::mac(presence, S("rid"), nonce).substr(0, 8);
        int index = int(std::find(PLAY_OPS.begin(), PLAY_OPS.end(), op) - PLAY_OPS.begin());
        Bytes inner = f.key.substr(0, 8) + byte(index) + put(game_) + put(title_);
        inner += signed_(S("rgnb-play") + nonce + inner);
        return header(PLAY) + rid + nonce + crypto::seal(presence, nonce, inner).value_or(Bytes());
    }

    // -- befriending -------------------------------------------------------------------------------------------
    Session& session_for(double now) {
        if (!session) {
            session = std::make_unique<Session>(now);
        }
        return *session;
    }

    void look(double now) {
        auto& s = session_for(now);
        if (!s.looking) {
            s.last_sent.reset();
        }
        s.looking = true;
        s.until = std::max(s.until, now + LOOK_WINDOW);
    }

    Events stop(double now) {
        if (!session) {
            return {};
        }
        session->looking = false;
        if (!session->pending()) {
            return end_session();
        }
        session->until = std::min(session->until, now + EXCHANGE_WINDOW);
        return found_event(now);
    }

    Events end_session() {
        session.reset();
        if (found_said == "FOUND") {
            return {};
        }
        found_said = "FOUND";
        return {"FOUND"};
    }

    // The candidate with this sign key: one with a yes pending first, else the one heard last.
    std::pair<const Bytes*, Candidate*> by_key(const Bytes& k, double now) {
        if (!session) {
            return {nullptr, nullptr};
        }
        std::pair<const Bytes*, Candidate*> best{nullptr, nullptr};
        std::pair<bool, double> best_rank{false, 0};
        for (auto& [pub, c] : session->candidates) {
            if (c.key != k || c.is_friend) {
                continue;
            }
            bool pending = c.pending();
            if (!pending && now - c.seen > BUMP_FRESH) {
                continue;
            }
            std::pair<bool, double> rank{pending, c.seen};
            if (!best.second || rank > best_rank) {
                best = {&pub, &c};
                best_rank = rank;
            }
        }
        return best;
    }

    std::pair<std::vector<Out>, Events> yes(const Bytes& k, double now) {
        auto [pub, c] = by_key(k, now);
        if (!c || friend_of(k)) {
            return {};
        }
        c->mine = true;
        c->declined = false;
        c->sent_at = now;
        session->until = std::max(session->until, now + EXCHANGE_WINDOW);
        auto packet = confirm_packet(*pub);
        Events events = maybe_friend(*pub);
        auto more = found_event(now);
        events.insert(events.end(), more.begin(), more.end());
        std::vector<Out> out;
        if (packet) {
            for (int i = 0; i < 3; i++) {
                out.push_back(Out{*packet, true, c->address}); // three: they may finish on this
            }
        }
        return {out, events};
    }

    std::pair<std::vector<Out>, Events> no(const Bytes& k, double now) {
        auto [pub, c] = by_key(k, now);
        if (!c) {
            return {};
        }
        c->mine = false;
        c->theirs.reset();
        Bytes packet = no_packet(*pub);
        return {{Out{packet, true, c->address}, Out{packet, true, c->address}}, found_event(now)};
    }

    Events maybe_friend(const Bytes& pub) {
        auto c = session->find(pub);
        if (!c->mine || !c->theirs || c->is_friend) {
            return {};
        }
        c->is_friend = true;
        if (friend_of(c->key) || friends.size() >= MAX_FRIENDS) {
            return {};
        }
        friends.push_back(Friend{c->key, *c->theirs, c->colour, c->name});
        return {"FRIEND\t" + hex(c->key) + "\t" + hex(*c->theirs) + "\t" + fmt_int(c->colour) + "\t" + c->name};
    }

    // FOUND, when the list changed: while looking everyone who answered, else only requests to answer.
    Events found_event(double now) {
        struct Best {
            std::pair<bool, double> rank;
            const Bytes* pub;
            Candidate* c;
        };

        std::vector<std::pair<Bytes, Best>> best; // by sign key, in first-seen order
        if (session) {
            for (auto& entry : session->candidates) {
                const Bytes& pub = entry.first;
                Candidate& c = entry.second;
                if (c.is_friend || friend_of(c.key)) {
                    continue;
                }
                bool pending = c.pending();
                if (!pending && (now - c.seen > BUMP_FRESH || !session->looking)) {
                    continue;
                }
                std::pair<bool, double> rank{pending, c.seen};
                auto it = std::find_if(best.begin(), best.end(), [&](auto& e) { return e.first == c.key; });
                if (it == best.end()) {
                    best.push_back({c.key, Best{rank, &pub, &c}});
                } else if (rank > it->second.rank) {
                    it->second = Best{rank, &pub, &c};
                }
            }
        }

        // rows: (name.lower(), key hex, colour, code, state, name), sorted as Python sorts the tuples
        struct Row {
            std::string lowered, key;
            int colour;
            std::string code, state, name;
        };

        std::vector<Row> rows;
        for (auto& [_, b] : best) {
            auto c = b.c;
            std::string state = c->mine ? "a" : c->theirs ? "i" : c->declined ? "n" : "-";
            rows.push_back(
                Row{lower_name(c->name), hex(c->key), c->colour, code_for(*b.pub, session->pub), state, c->name});
        }
        std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) {
            return std::tie(a.lowered, a.key, a.colour, a.code, a.state, a.name) <
                   std::tie(b.lowered, b.key, b.colour, b.code, b.state, b.name);
        });
        std::string said = "FOUND";
        for (size_t i = 0; i < rows.size() && i < MAX_FOUND; i++) {
            said += "\t" + rows[i].key + "\t" + fmt_int(rows[i].colour) + "\t" + rows[i].code + "\t" + rows[i].state +
                    "\t" + rows[i].name;
        }
        if (said == found_said) {
            return {};
        }
        found_said = said;
        return {said};
    }

    std::pair<std::vector<Bytes>, Address> play(const Bytes& k, const std::string& op, const std::string& game_,
                                                const std::string& title_, double now) {
        auto f = friend_of(k);
        if (!f || std::find(PLAY_OPS.begin(), PLAY_OPS.end(), op) == PLAY_OPS.end() || now - f->played_at < PLAY_GAP) {
            return {};
        }
        if (decode(game_, false)->size() > GAME_BYTES || !chars_in(game_, GAME_OK)) {
            return {};
        }
        f->played_at = now;
        Bytes packet = play_packet(*f, op, game_, clean_text(title_, TITLE_BYTES));
        return {{packet, packet}, f->address};
    }

    std::pair<std::vector<Bytes>, Address> wave(const Bytes& k, double now) {
        auto f = friend_of(k);
        if (!f || now - f->waved_at < WAVE_GAP) {
            return {};
        }
        f->waved_at = now;
        Bytes packet = wave_packet(*f);
        return {{packet, packet}, f->address};
    }

    Events forget(const Bytes& k) {
        auto it = std::find_if(friends.begin(), friends.end(), [&](const Friend& f) { return f.key == k; });
        if (it == friends.end()) {
            return {};
        }
        friends.erase(it);
        return {"GONE\t" + hex(k)};
    }

    std::pair<std::vector<Out>, Events> tick(double now) {
        std::vector<Out> out;
        Events events;
        auto add = [&](Events more) {
            events.insert(events.end(), more.begin(), more.end());
        };
        if (!last_presence || now - *last_presence >= EVERY) {
            last_presence = now + (at(crypto::random_bytes(1), 0) / 255.0 - 0.5) * JITTER;
            out.push_back(Out{presence_packet()});
            if (visibility == 2) {
                out.push_back(Out{public_packet()});
            }
        }
        if (session) {
            if (now > session->until) {
                add(end_session());
            } else {
                auto& s = *session;
                if (s.looking && (!s.last_sent || now - *s.last_sent >= BUMP_EVERY)) {
                    s.last_sent = now;
                    out.push_back(Out{bump_packet(true)});
                }
                // Our yes again, once a second, until their answer comes.
                for (auto& [pub, c] : s.candidates) {
                    if (c.mine && !c.theirs && !c.is_friend && now - c.sent_at >= BUMP_EVERY) {
                        c.sent_at = now;
                        if (auto packet = confirm_packet(pub)) {
                            out.push_back(Out{*packet, true, c.address});
                        }
                    }
                }
                add(found_event(now));
            }
        }
        for (auto& f : friends) {
            if (f.seen && now - *f.seen > GONE_AFTER) {
                f.seen.reset();
                f.address.reset();
                events.push_back("GONE\t" + hex(f.key));
            }
        }
        for (auto it = others.begin(); it != others.end();) {
            it = now - it->second.seen > GONE_AFTER ? others.erase(it) : std::next(it);
        }
        add(others_event());
        for (auto it = buckets.begin(); it != buckets.end();) {
            it = it->second.at && now - *it->second.at > 60 ? buckets.erase(it) : std::next(it);
        }
        chat.tick(now);
        add(rooms_event());
        return {out, events};
    }

    Events others_event() {
        std::vector<std::pair<std::string, int>> named;
        for (auto& [_, o] : others) {
            if (o.name) {
                named.push_back({*o.name, *o.colour});
            }
        }
        std::sort(named.begin(), named.end());
        if (named.size() > 8) {
            named.resize(8);
        }
        std::string said = "OTHERS\t" + fmt_int((long long)others.size());
        for (auto& [n, c] : named) {
            said += "\t" + fmt_int(c) + "\t" + n;
        }
        if (others_said && said == *others_said) {
            return {};
        }
        others_said = said;
        return {said};
    }

    Events rooms_event() {
        int counts[4] = {0, 0, 0, 0};
        for (auto& [_, u] : chat.users) {
            counts[u.room]++;
        }
        std::string said = "ROOMS";
        for (int c : counts) {
            said += "\t" + fmt_int(c);
        }
        if (rooms_said && said == *rooms_said) {
            return {};
        }
        rooms_said = said;
        return {said};
    }

    // -- what we hear ------------------------------------------------------------------------------------------
    Events hear_pictochat(const Bytes& data, double now) {
        chat.receive(data, now);
        return rooms_event();
    }

    Events receive(const Bytes& data, const std::string& address, double now) {
        if (data.size() < 6 || data.size() > MAX_DATAGRAM || data.compare(0, 4, MAGIC) != 0 || at(data, 4) != VERSION) {
            return {};
        }
        if (!buckets[address].take(now)) {
            return {};
        }
        int kind = at(data, 5);
        Bytes body = data.substr(6);
        switch (kind) {
        case PRESENCE:
            return hear_presence(body, address, now);
        case PUBLIC:
            return hear_public(body, address, now);
        case BUMP:
            return hear_bump(body, address, now);
        case CONFIRM:
            return hear_confirm(body, address, now);
        case NO:
            return hear_no(body, now);
        case WAVE:
            return hear_wave(body, now);
        case PLAY:
            return hear_play(body, now);
        }
        return {};
    }

    Friend* resolve(const Bytes& rid, const Bytes& nonce) {
        for (auto& f : friends) {
            if (crypto::mac(f.presence, S("rid"), nonce).substr(0, 8) == rid) {
                return &f;
            }
        }
        return nullptr;
    }

    Events hear_presence(const Bytes& body, const std::string& address, double now) {
        if (body.size() < 16 + 16) {
            return {};
        }
        Bytes rid = body.substr(0, 8), nonce = body.substr(8, 8), sealed = body.substr(16);
        if (rid == crypto::mac(presence, S("rid"), nonce).substr(0, 8)) {
            return {}; // our own
        }
        auto f = resolve(rid, nonce);
        if (!f) {
            other(address, now);
            return {};
        }
        auto record = crypto::unseal(f->presence, nonce, sealed);
        if (!record || record->size() < 32 + 3 + 3 + 64) {
            return {};
        }
        Bytes signed_body = record->substr(0, record->size() - 64), signature = record->substr(record->size() - 64);
        if (signed_body.substr(0, 32) != f->key ||
            !crypto::verify(f->key, signature, S("rgnb-presence") + signed_body)) {
            return {};
        }
        const Bytes& b = signed_body;
        int colour_ = at(b, 32), doing_ = at(b, 33), room_ = at(b, 34);
        auto [name_, p] = take(b, 35);
        auto [system_, p2] = take(b, p);
        auto [title_, p3] = take(b, p2);
        size_t pos = p3;
        std::optional<Bytes> game_ = Bytes();
        int together_ = 0;
        if (title_ && pos < b.size()) { // the game and the together flag (absent from older helpers)
            auto [g, p4] = take(b, pos);
            game_ = g;
            pos = p4;
            together_ = game_ && pos < b.size() ? at(b, pos) : 2;
            pos += 1;
        }
        if (!title_ || !game_ || together_ > 1 || pos != b.size() || colour_ > 15 || doing_ >= int(DOING.size()) ||
            room_ > 3) {
            return {};
        }
        auto game_text = read_text(*game_, GAME_BYTES);
        if (!game_text || !chars_in(*game_text, GAME_OK)) {
            return {};
        }
        // name_/system_ are present: take() succeeded before title_ could
        auto n = read_text(name_.value_or(Bytes()), NAME_BYTES),
             sys = read_text(system_.value_or(Bytes()), SYSTEM_BYTES), t = read_text(*title_, TITLE_BYTES);
        if (!n || !sys || !t || !chars_in(*sys, SYSTEM_OK)) {
            return {};
        }
        others.erase(address);
        const std::string& doing_s = DOING[size_t(doing_)];
        int shown_room = doing_s == "chat" ? room_ : 0;
        std::string shown_name = n->empty() ? f->name : *n;
        bool arrived = !f->seen;
        bool same = f->colour == colour_ && f->doing == doing_s && f->room == shown_room && f->system == *sys &&
                    f->title == *t && f->name == shown_name && f->game == *game_text && f->together == bool(together_);
        f->seen = now;
        f->address = address;
        f->colour = colour_;
        f->doing = doing_s;
        f->room = shown_room;
        f->system = *sys;
        f->title = *t;
        f->name = shown_name;
        f->game = *game_text;
        f->together = together_;
        if (!arrived && same) {
            return {};
        }
        return {"HERE\t" + hex(f->key) + "\t" + fmt_int(colour_) + "\t" + doing_s + "\t" + fmt_int(shown_room) + "\t" +
                *sys + "\t" + shown_name + "\t" + *t + "\t" + *game_text + "\t" + fmt_int(together_ ? 1 : 0)};
    }

    void other(const std::string& address, double now, std::optional<int> colour_ = {},
               std::optional<std::string> name_ = {}) {
        auto it = others.find(address);
        if (it == others.end()) {
            if (others.size() >= 64) {
                return;
            }
            it = others.emplace(address, Other{now, {}, {}}).first;
        }
        it->second.seen = now;
        if (name_) {
            it->second.colour = colour_;
            it->second.name = name_;
        }
    }

    Events hear_public(const Bytes& body, const std::string& address, double now) {
        if (body.size() < 32 + 2 + 64) {
            return {};
        }
        Bytes signed_body = body.substr(0, body.size() - 64), signature = body.substr(body.size() - 64);
        Bytes k = signed_body.substr(0, 32);
        int colour_ = at(signed_body, 32);
        auto [name_, p] = take(signed_body, 33);
        if (!name_ || p != signed_body.size() || colour_ > 15 || k == key) {
            return {};
        }
        if (friend_of(k)) {
            return {}; // a friend's sealed presence says more
        }
        auto n = read_text(*name_, NAME_BYTES);
        if (!n || n->empty() || !crypto::verify(k, signature, S("rgnb-public") + signed_body)) {
            return {};
        }
        other(address, now, colour_, n);
        return others_event();
    }

    Events hear_bump(const Bytes& body, const std::string& address, double now) {
        if (body.size() < 1 + 32 + 32 + 2 + 64) {
            return {};
        }
        Bytes signed_body = body.substr(0, body.size() - 64), signature = body.substr(body.size() - 64);
        int looking = at(signed_body, 0);
        Bytes pub = signed_body.substr(1, 32), k = signed_body.substr(33, 32);
        int colour_ = at(signed_body, 65);
        auto [name_, p] = take(signed_body, 66);
        if (looking > 1 || !name_ || p != signed_body.size() || colour_ > 15 || k == key) {
            return {};
        }
        if (friend_of(k)) {
            return {}; // already friends
        }
        if (session && pub == session->pub) {
            return {};
        }
        // An answer counts only while we look (or for someone a yes is pending with).
        if (!looking && (!session || (!session->looking && !session->find(pub)))) {
            return {};
        }
        auto n = read_text(*name_, NAME_BYTES);
        if (!n || n->empty() || !crypto::verify(k, signature, S("rgnb-bump") + signed_body)) {
            return {};
        }
        if (!session) {
            session_for(now);
            session->until = now + ANSWER_WINDOW;
        }
        auto& s = *session;
        Candidate* c = s.find(pub);
        if (!c) {
            if (s.candidates.size() >= MAX_CANDIDATES) {
                // the stale one heard longest ago (the first of equals), unless every one has a yes going
                auto stale = s.candidates.end();
                for (auto it = s.candidates.begin(); it != s.candidates.end(); ++it) {
                    auto& o = it->second;
                    if (o.mine || o.theirs || o.is_friend) {
                        continue;
                    }
                    if (stale == s.candidates.end() || o.seen < stale->second.seen) {
                        stale = it;
                    }
                }
                if (stale == s.candidates.end()) {
                    return {};
                }
                s.candidates.erase(stale);
            }
            s.candidates.push_back({pub, Candidate{k, colour_, *n}});
            c = &s.candidates.back().second;
        }
        c->seen = now;
        c->address = address;
        c->colour = colour_;
        c->name = *n;
        if (looking) {
            s.until = std::max(s.until, now + ANSWER_WINDOW);
            if (!s.looking && now - c->answered_at >= BUMP_EVERY / 2) {
                c->answered_at = now;
                outbox.push_back(Out{bump_packet(false), true, address}); // "here I am", straight back
            }
        }
        return found_event(now);
    }

    Events hear_confirm(const Bytes& body, const std::string& address, double now) {
        if (!session || body.size() < 32 + 32 + 8 + 16) {
            return {};
        }
        auto& s = *session;
        Bytes to = body.substr(0, 32), their_public = body.substr(32, 32), nonce = body.substr(64, 8),
              sealed = body.substr(72);
        Candidate* c = s.find(their_public);
        if (to != s.pub || !c) {
            return {};
        }
        auto shared = crypto::agree(s.secret, their_public);
        if (!shared) {
            return {};
        }
        auto inner = crypto::unseal(crypto::mac(*shared, S("rgnb-confirm"), their_public), nonce, sealed);
        if (!inner || inner->size() < 32 + 32 + 2 + 64) {
            return {};
        }
        Bytes signed_body = inner->substr(0, inner->size() - 64), signature = inner->substr(inner->size() - 64);
        Bytes k = signed_body.substr(0, 32), presence_of = signed_body.substr(32, 32);
        int colour_ = at(signed_body, 64);
        auto [name_, p] = take(signed_body, 65);
        if (!name_ || p != signed_body.size() || colour_ > 15 || k != c->key) {
            return {};
        }
        if (!crypto::verify(k, signature, S("rgnb-confirm") + to + their_public + signed_body)) {
            return {};
        }
        c->address = address;
        c->seen = now;
        if (c->is_friend) {
            // They are still waiting: our yes did not reach them. Say it again.
            if (c->mine && now - c->sent_at >= BUMP_EVERY / 2) {
                c->sent_at = now;
                if (auto packet = confirm_packet(their_public)) {
                    outbox.push_back(Out{*packet, true, address});
                }
            }
            return {};
        }
        bool first = !c->theirs;
        c->theirs = presence_of;
        c->declined = false;
        s.until = std::max(s.until, now + EXCHANGE_WINDOW);
        Events events = maybe_friend(their_public);
        if (events.empty() && first && !c->mine) {
            // The list with their request first, so the launcher has it when ASKED comes.
            Events out = found_event(now);
            out.push_back("ASKED\t" + hex(k) + "\t" + fmt_int(c->colour) + "\t" + code_for(their_public, s.pub) + "\t" +
                          c->name);
            return out;
        }
        auto more = found_event(now);
        events.insert(events.end(), more.begin(), more.end());
        return events;
    }

    Events hear_no(const Bytes& body, double now) {
        if (!session || body.size() != 32 + 32 + 32 + 64) {
            return {};
        }
        Bytes signed_body = body.substr(0, 96), signature = body.substr(96);
        Bytes to = signed_body.substr(0, 32), their_public = signed_body.substr(32, 32), k = signed_body.substr(64, 32);
        Candidate* c = session->find(their_public);
        if (to != session->pub || !c || c->key != k || c->is_friend) {
            return {};
        }
        if (!crypto::verify(k, signature, S("rgnb-no") + signed_body)) {
            return {};
        }
        bool waiting = c->mine;
        c->mine = false;
        c->theirs.reset();
        c->declined = true;
        Events events;
        if (waiting) {
            events.push_back("DECLINED\t" + hex(k));
        }
        auto more = found_event(now);
        events.insert(events.end(), more.begin(), more.end());
        return events;
    }

    bool seen_wave(const Bytes& nonce) const {
        for (auto& [n, _] : waves_seen) {
            if (n == nonce) {
                return true;
            }
        }
        return false;
    }

    void remember_wave(const Bytes& nonce, double now) {
        waves_seen.push_back({nonce, now});
        while (waves_seen.size() > WAVE_SEEN) {
            waves_seen.erase(waves_seen.begin());
        }
    }

    Events hear_play(const Bytes& body, double now) {
        if (body.size() < 16 + 16) {
            return {};
        }
        Bytes rid = body.substr(0, 8), nonce = body.substr(8, 8), sealed = body.substr(16);
        if (seen_wave(nonce)) {
            return {};
        }
        auto f = resolve(rid, nonce);
        if (!f) {
            return {};
        }
        auto inner = crypto::unseal(f->presence, nonce, sealed);
        if (!inner || inner->size() < 8 + 1 + 2 + 64 || inner->substr(0, 8) != key.substr(0, 8)) {
            return {};
        }
        Bytes signed_body = inner->substr(0, inner->size() - 64), signature = inner->substr(inner->size() - 64);
        int op = at(signed_body, 8);
        if (op >= int(PLAY_OPS.size())) {
            return {};
        }
        auto [game_, p] = take(signed_body, 9);
        auto [title_, p2] = take(signed_body, p);
        if (!title_ || p2 != signed_body.size()) {
            return {};
        }
        if (!crypto::verify(f->key, signature, S("rgnb-play") + nonce + signed_body)) {
            return {};
        }
        // game_ is there: title_ was read after it
        auto g = read_text(game_.value_or(Bytes()), GAME_BYTES), t = read_text(*title_, TITLE_BYTES);
        if (!g || !t || !chars_in(*g, GAME_OK)) {
            return {};
        }
        remember_wave(nonce, now); // each message once, though it comes twice
        return {"PLAY\t" + hex(f->key) + "\t" + PLAY_OPS[size_t(op)] + "\t" + *g + "\t" + *t};
    }

    Events hear_wave(const Bytes& body, double now) {
        if (body.size() < 16 + 16) {
            return {};
        }
        Bytes rid = body.substr(0, 8), nonce = body.substr(8, 8), sealed = body.substr(16);
        if (seen_wave(nonce)) {
            return {};
        }
        auto f = resolve(rid, nonce);
        if (!f) {
            return {};
        }
        auto inner = crypto::unseal(f->presence, nonce, sealed);
        if (!inner || inner->size() != 8 + 64 || inner->substr(0, 8) != key.substr(0, 8)) {
            return {};
        }
        if (!crypto::verify(f->key, inner->substr(8), S("rgnb-wave") + nonce + inner->substr(0, 8))) {
            return {};
        }
        remember_wave(nonce, now);
        return {"WAVED\t" + hex(f->key)};
    }
};

// ---- files --------------------------------------------------------------------------------------------------------

// (sign secret, presence secret), made and written on the first start.
inline std::pair<Bytes, Bytes> load_key(const fs::path& folder) {
    auto path = folder / "key";
    {
        int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
        if (fd >= 0) {
            char raw[65];
            size_t got = 0;
            while (got < sizeof raw) {
                auto n = ::read(fd, raw + got, sizeof raw - got);
                if (n <= 0) {
                    break;
                }
                got += size_t(n);
            }
            ::close(fd);
            if (got == 64) {
                return {Bytes(raw, 32), Bytes(raw + 32, 32)};
            }
        }
    }
    Bytes raw = crypto::random_bytes(64);
    make_dirs(folder);
    auto pending = path.string() + ".pending";
    int fd = ::open(pending.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) {
        throw_errno(pending);
    }
    bool ok = ::write(fd, raw.data(), raw.size()) == ssize_t(raw.size());
    ::fsync(fd);
    ::close(fd);
    if (!ok) {
        throw_errno(pending);
    }
    replace_file(pending, path);
    return {raw.substr(0, 32), raw.substr(32)};
}

// str.splitlines(): every line boundary Python knows.
inline std::vector<Text> split_text_lines(const Text& t) {
    std::vector<Text> lines;
    Text line;
    for (size_t i = 0; i < t.size(); i++) {
        char32_t c = t[i];
        if (c == U'\n' || c == U'\r' || c == 0x0b || c == 0x0c || c == 0x1c || c == 0x1d || c == 0x1e || c == 0x85 ||
            c == 0x2028 || c == 0x2029) {
            lines.push_back(line);
            line.clear();
            if (c == U'\r' && i + 1 < t.size() && t[i + 1] == U'\n') {
                i++;
            }
        } else {
            line += c;
        }
    }
    if (!line.empty()) {
        lines.push_back(line);
    }
    return lines;
}

inline std::vector<Node::Stored> load_friends(const fs::path& folder) {
    std::vector<Node::Stored> found;
    int fd = ::open((folder / "friends.tsv").c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return found;
    }
    std::string raw;
    char buffer[65536];
    // read(1 << 20) characters; the file is far smaller in practice, so read up to that many bytes and decode
    while (raw.size() < (1u << 22)) {
        auto n = ::read(fd, buffer, sizeof buffer);
        if (n <= 0) {
            break;
        }
        raw.append(buffer, size_t(n));
    }
    ::close(fd);
    Text text = *decode(raw, false);
    if (text.size() > (1u << 20)) {
        text.resize(1u << 20);
    }
    for (auto& line : split_text_lines(text)) {
        std::vector<Text> parts{Text()};
        for (char32_t c : line) {
            if (c == U'\t') {
                parts.emplace_back();
            } else {
                parts.back() += c;
            }
        }
        if (parts.size() < 5) {
            continue;
        }
        auto key = from_hex(encode(parts[0])), presence = from_hex(encode(parts[1]));
        auto colour = parse_int(encode(parts[2]));
        if (!key || !presence || !colour) {
            continue;
        }
        auto name = read_text(encode(parts[4]), NAME_BYTES);
        if (key->size() == 32 && presence->size() == 32 && *colour >= 0 && *colour <= 15 && name) {
            found.push_back(Node::Stored{*key, *presence, int(*colour), name->empty() ? "RG DS" : *name});
        }
    }
    if (found.size() > MAX_FRIENDS) {
        found.resize(MAX_FRIENDS);
    }
    return found;
}

// ---- the launcher's commands --------------------------------------------------------------------------------------

struct Command {
    std::string head;
    long long colour = 0, visibility = 0;
    std::string text; // ME name, STATUS doing
    int room = 0;
    std::string system, title, game; // STATUS
    bool together = false;
    Bytes key;      // PLAY, WAVE, FORGET, YES, NO
    std::string op; // PLAY
};

// parse_command: one line as Python reads it (text already decoded, with U+FFFD for bad bytes).
inline std::optional<Command> parse_command(const std::string& line) {
    auto parts = split(line, '\t');
    const std::string& head = parts[0];
    Command c;
    c.head = head;
    if (head == "ME" && parts.size() == 4) {
        auto colour = parse_int(parts[1]), visibility = parse_int(parts[2]);
        if (!colour || !visibility) {
            return std::nullopt;
        }
        c.colour = *colour;
        c.visibility = *visibility;
        c.text = parts[3];
        return c;
    }
    if (head == "STATUS" && parts.size() >= 2) {
        if ((parts[1] == "home" || parts[1] == "away") && parts.size() == 2) {
            c.text = parts[1];
            return c;
        }
        if (parts[1] == "chat" && parts.size() == 3) {
            auto room = parse_int(parts[2]);
            if (!room) {
                return std::nullopt;
            }
            if (*room < 0 || *room > 3) {
                return std::nullopt;
            }
            c.text = "chat";
            c.room = int(*room);
            return c;
        }
        if (parts[1] == "game" && (parts.size() == 4 || parts.size() == 6)) {
            Text sys = *decode(parts[2], false);
            if (sys.size() > SYSTEM_BYTES) {
                sys.resize(SYSTEM_BYTES);
            }
            for (auto& ch : sys) {
                if (ch >= U'A' && ch <= U'Z') {
                    ch += 32;
                }
            }
            std::string system = encode(sys);
            c.text = "game";
            c.system = chars_in(system, SYSTEM_OK) ? system : "";
            c.title = parts[3];
            c.game = parts.size() == 6 ? parts[4] : "";
            c.together = parts.size() == 6 && parts[5] == "1";
            return c;
        }
        return std::nullopt;
    }
    if ((head == "LOOK" || head == "STOP" || head == "QUIT") && parts.size() == 1) {
        return c;
    }
    if (head == "PLAY" && parts.size() == 5 &&
        std::find(PLAY_OPS.begin(), PLAY_OPS.end(), parts[2]) != PLAY_OPS.end()) {
        auto key = from_hex(parts[1]);
        if (!key || key->size() != 32) {
            return std::nullopt;
        }
        c.key = *key;
        c.op = parts[2];
        c.game = parts[3];
        c.title = parts[4];
        return c;
    }
    if ((head == "WAVE" || head == "FORGET" || head == "YES" || head == "NO") && parts.size() == 2) {
        auto key = from_hex(parts[1]);
        if (!key || key->size() != 32) {
            return std::nullopt;
        }
        c.key = *key;
        return c;
    }
    return std::nullopt;
}

// ---- the network --------------------------------------------------------------------------------------------------

// pictochat_net.interface_broadcasts: (ip, directed broadcast) for each non-loopback IPv4 interface.
inline std::vector<std::pair<std::string, std::string>> interface_broadcasts() {
    std::vector<std::pair<std::string, std::string>> found;
#ifdef __linux__
    // As Python asks: interfaces in index order, the kernel's own address and broadcast per interface. getifaddrs
    // differs on both counts: its order is not the index order, and for an interface with no broadcast address (RG DS
    // OS's usb0 gadget network) it hands back an address, so the USB network was announced instead of the Wi-Fi.
    int probe = ::socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (probe < 0) {
        return found;
    }
    struct if_nameindex* names = ::if_nameindex();
    for (auto* n = names; n && n->if_index; n++) {
        if (std::string(n->if_name) == "lo") {
            continue;
        }
        struct ifreq request{};
        std::strncpy(request.ifr_name, n->if_name, IFNAMSIZ - 1);
        if (::ioctl(probe, SIOCGIFADDR, &request) < 0) {
            continue;
        }
        char ip[INET_ADDRSTRLEN], broadcast[INET_ADDRSTRLEN];
        ::inet_ntop(AF_INET, &reinterpret_cast<sockaddr_in*>(&request.ifr_addr)->sin_addr, ip, sizeof ip);
        if (::ioctl(probe, SIOCGIFBRDADDR, &request) < 0) {
            continue;
        }
        ::inet_ntop(AF_INET, &reinterpret_cast<sockaddr_in*>(&request.ifr_broadaddr)->sin_addr, broadcast,
                    sizeof broadcast);
        if (starts_with(ip, "169.254.") || std::string(broadcast) == "0.0.0.0") {
            continue;
        }
        found.emplace_back(ip, broadcast);
    }
    if (names) {
        ::if_freenameindex(names);
    }
    ::close(probe);
    return found;
#endif
    struct ifaddrs* list = nullptr;
    if (::getifaddrs(&list) != 0) {
        return found;
    }
    for (auto* i = list; i; i = i->ifa_next) {
        if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET || std::string(i->ifa_name) == "lo") {
            continue;
        }
        if (!(i->ifa_flags & IFF_BROADCAST) || !i->ifa_broadaddr) {
            continue;
        }
        char ip[INET_ADDRSTRLEN], broadcast[INET_ADDRSTRLEN];
        ::inet_ntop(AF_INET, &reinterpret_cast<sockaddr_in*>(i->ifa_addr)->sin_addr, ip, sizeof ip);
        ::inet_ntop(AF_INET, &reinterpret_cast<sockaddr_in*>(i->ifa_broadaddr)->sin_addr, broadcast, sizeof broadcast);
        if (starts_with(ip, "169.254.") || std::string(broadcast) == "0.0.0.0") {
            continue;
        }
        found.emplace_back(ip, broadcast);
    }
    ::freeifaddrs(list);
    return found;
}

// pictochat_net.drop_privileges: this helper reads strangers' packets, so it gives root up once its sockets are bound.
inline void drop_privileges() {
    if (::geteuid() != 0) {
        return;
    }
    if (::setgroups(0, nullptr) != 0 || ::setgid(65534) != 0 || ::setuid(65534) != 0) {
        std::cerr << "pictochat_net: cannot drop root: " << std::strerror(errno) << std::endl;
        std::exit(1);
    }
    if (::geteuid() == 0 || ::getegid() == 0) {
        std::exit(1);
    }
}

inline int bind_udp(const std::string& address, int port) {
    int fd = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        throw_errno("socket");
    }
    int one = 1;
    ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
#ifdef SO_REUSEPORT
    ::setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &one, sizeof one);
#endif
    ::setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &one, sizeof one);
    sockaddr_in where{};
    where.sin_family = AF_INET;
    where.sin_port = htons(uint16_t(port));
    if (::inet_pton(AF_INET, address.c_str(), &where.sin_addr) != 1) {
        ::close(fd);
        throw OsError(EINVAL, "bad address: " + address);
    }
    if (::bind(fd, reinterpret_cast<sockaddr*>(&where), sizeof where) != 0) {
        int code = errno;
        ::close(fd);
        throw_errno(address + ":" + std::to_string(port), code);
    }
    ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) | O_NONBLOCK);
    ::fcntl(fd, F_SETFD, FD_CLOEXEC);
    return fd;
}

inline std::optional<sockaddr_in> resolve_ipv4(const std::string& host, int port) {
    addrinfo hints{}, *result = nullptr;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    if (::getaddrinfo(host.c_str(), nullptr, &hints, &result) != 0 || !result) {
        return std::nullopt;
    }
    sockaddr_in where = *reinterpret_cast<sockaddr_in*>(result->ai_addr);
    ::freeaddrinfo(result);
    where.sin_port = htons(uint16_t(port));
    return where;
}

inline void say(const std::string& line) {
    std::string out = line + "\n";
    size_t done = 0;
    while (done < out.size()) {
        auto n = ::write(1, out.data() + done, out.size() - done);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            std::_Exit(0); // BrokenPipeError: the launcher is gone
        }
        done += size_t(n);
    }
}

[[noreturn]] inline void usage(const std::string& message) {
    std::cerr
        << "usage: nearby.py [-h] --folder FOLDER [--port PORT] [--pictochat-port PICTOCHAT_PORT] [--targets TARGETS]"
           " [--bind BIND]\nnearby.py: error: "
        << message << std::endl;
    std::exit(2);
}

// argv[0] is the program, argv[1] "nearby", then nearby.py's own arguments.
inline int main(int argc, char** argv) {
    std::string folder, targets_arg, bind = "0.0.0.0";
    int port = PORT, chat_port = PICTOCHAT_PORT;
    bool have_folder = false, direct = false;
    for (int i = 2; i < argc; i++) {
        std::string arg = argv[i];
        auto value = [&](const std::string& name) -> std::string {
            auto eq = arg.find('=');
            if (eq != std::string::npos) {
                return arg.substr(eq + 1);
            }
            if (i + 1 >= argc) {
                usage("argument " + name + ": expected one argument");
            }
            return argv[++i];
        };
        auto is = [&](const char* name) {
            return arg == name || starts_with(arg, std::string(name) + "=");
        };
        auto number = [&](const std::string& name) {
            auto v = parse_int(value(name));
            if (!v) {
                usage("argument " + name + ": invalid int value");
            }
            return int(*v);
        };
        if (is("--folder")) {
            folder = value("--folder");
            have_folder = true;
        } else if (is("--port")) {
            port = number("--port");
        } else if (is("--pictochat-port")) {
            chat_port = number("--pictochat-port");
        } else if (is("--targets")) {
            targets_arg = value("--targets");
        } else if (arg == "--direct") {
            direct = true;
        } else if (is("--bind")) {
            bind = value("--bind");
        } else {
            usage("unrecognized arguments: " + arg);
        }
    }
    if (!have_folder) {
        usage("the following arguments are required: --folder");
    }
    ::signal(SIGPIPE, SIG_IGN);
    ::signal(SIGINT, [](int) { std::_Exit(0); }); // KeyboardInterrupt: exit 0
    if (!crypto::available()) {
        say("FAILED\tno libcrypto");
        return 1;
    }
    crypto::random_bytes(0); // the random source opens before root goes
    auto [secret, presence] = load_key(folder);
    Node node(secret, presence, load_friends(folder));

    // --targets host:port,...: unicast to those instead of broadcasting (testing)
    struct Target {
        std::string text;
        sockaddr_in where;
    };

    std::vector<Target> targets;
    for (auto& t : split(targets_arg, ',')) {
        if (t.empty()) {
            continue;
        }
        auto colon = t.rfind(':');
        auto p = colon == std::string::npos ? std::nullopt : parse_int(t.substr(colon + 1));
        if (!p) {
            std::cerr << "nearby: bad target " << t << std::endl;
            return 1;
        }
        auto where = resolve_ipv4(t.substr(0, colon), int(*p));
        if (!where) {
            std::cerr << "nearby: cannot resolve " << t << std::endl;
            return 1;
        }
        targets.push_back(Target{t, *where});
    }
    int sock;
    try {
        sock = bind_udp(bind, port);
    } catch (const OsError& error) {
        std::cerr << "nearby: " << error.what() << std::endl;
        return 1;
    }
    if (direct) {
        if (targets.size() != 1 || bind == "0.0.0.0") {
            usage("direct link needs one peer and a local address");
        }
#ifdef SO_BINDTODEVICE
        if (bind != "127.0.0.1" && ::setsockopt(sock, SOL_SOCKET, SO_BINDTODEVICE, "wlan0", 6) != 0) {
            return 1;
        }
#endif
    }
    int chat = -1;
    if (chat_port && !direct) {
        try {
            chat = bind_udp(bind, chat_port);
        } catch (const OsError&) {
            chat = -1; // PictoChat counts are a nicety
        }
    }
    drop_privileges();
    ::fcntl(0, F_SETFL, ::fcntl(0, F_GETFL) | O_NONBLOCK);

    std::vector<std::pair<std::string, std::string>> addresses;
    double scanned = -10.0;
    std::optional<std::string> online;
    std::string stdin_buffer;

    auto send_to = [&](const Bytes& packet, const sockaddr_in& where) {
        ::sendto(sock, packet.data(), packet.size(), 0, reinterpret_cast<const sockaddr*>(&where), sizeof where);
    };
    std::function<void(const std::vector<Out>&)> broadcast;
    auto unicast = [&](const std::vector<Bytes>& packets, const Address& address) {
        if (!address || !targets.empty()) {
            std::vector<Out> plain;
            for (auto& p : packets) {
                plain.push_back(Out{p});
            }
            broadcast(plain);
            return;
        }
        sockaddr_in where{};
        where.sin_family = AF_INET;
        where.sin_port = htons(uint16_t(port));
        if (::inet_pton(AF_INET, address->c_str(), &where.sin_addr) != 1) {
            return;
        }
        for (auto& p : packets) {
            send_to(p, where);
        }
    };
    broadcast = [&](const std::vector<Out>& packets) {
        for (auto& out : packets) {
            if (out.aimed) { // (datagram, address): to that handheld alone
                unicast({out.packet}, out.address);
                continue;
            }
            if (!targets.empty()) {
                for (auto& t : targets) {
                    send_to(out.packet, t.where);
                }
                continue;
            }
            std::vector<std::string> hosts;
            for (auto& [_ip, b] : addresses) {
                hosts.push_back(b);
            }
            if (!addresses.empty()) {
                hosts.push_back("255.255.255.255");
            }
            for (auto& host : hosts) {
                sockaddr_in where{};
                where.sin_family = AF_INET;
                where.sin_port = htons(uint16_t(port));
                if (::inet_pton(AF_INET, host.c_str(), &where.sin_addr) == 1) {
                    send_to(out.packet, where);
                }
            }
        }
    };
    auto say_all = [](const Events& events) {
        for (auto& e : events) {
            say(e);
        }
    };

    say("READY\t" + hex(node.key));
    bool running = true;
    while (running) {
        double now = monotonic();
        if (targets.empty() && now - scanned >= 3) {
            scanned = now;
            addresses = interface_broadcasts();
            std::optional<std::string> state;
            if (!addresses.empty()) {
                state = addresses[0].first;
            }
            if (state != online) {
                online = state;
                say(state ? "ONLINE\t" + *state : "OFFLINE");
            }
        }
        if (!targets.empty() && !online) {
            online = direct ? bind : "test";
            say("ONLINE\t" + *online);
        }
        auto [out, events] = node.tick(now);
        if (online) {
            broadcast(out);
        }
        say_all(events);

        std::vector<pollfd> fds = {{sock, POLLIN, 0}};
        if (chat >= 0) {
            fds.push_back({chat, POLLIN, 0});
        }
        fds.push_back({0, POLLIN, 0});
        int ready = ::poll(fds.data(), nfds_t(fds.size()), 250);
        if (ready <= 0) {
            continue;
        }
        for (auto& p : fds) {
            if (!(p.revents & (POLLIN | POLLHUP | POLLERR))) {
                continue;
            }
            if (p.fd != 0) {
                for (int n = 0; n < 64; n++) {
                    char data[2048];
                    sockaddr_in from{};
                    socklen_t size = sizeof from;
                    auto got = ::recvfrom(p.fd, data, sizeof data, 0, reinterpret_cast<sockaddr*>(&from), &size);
                    if (got < 0) {
                        break;
                    }
                    if (direct && (from.sin_addr.s_addr != targets.front().where.sin_addr.s_addr ||
                                   from.sin_port != targets.front().where.sin_port)) {
                        continue;
                    }
                    double at_ = monotonic();
                    Bytes datagram(data, size_t(got));
                    Events heard;
                    if (p.fd == chat) {
                        heard = node.hear_pictochat(datagram, at_);
                    } else {
                        char ip[INET_ADDRSTRLEN];
                        ::inet_ntop(AF_INET, &from.sin_addr, ip, sizeof ip);
                        std::string address = targets.empty()
                                                  ? std::string(ip)
                                                  : std::string(ip) + ":" + std::to_string(ntohs(from.sin_port));
                        heard = node.receive(datagram, address, at_);
                    }
                    say_all(heard);
                    if (!node.outbox.empty() && online) {
                        broadcast(node.outbox);
                    }
                    node.outbox.clear();
                }
                continue;
            }
            char chunk[65536];
            auto got = ::read(0, chunk, sizeof chunk);
            if (got < 0) {
                continue; // EAGAIN / EINTR
            }
            if (got == 0) {
                running = false;
                break;
            }
            // decoded per read with errors="replace", as the Python helper decodes each chunk
            stdin_buffer += encode(*decode(std::string(chunk, size_t(got)), false));
            if (stdin_buffer.size() > 65536 && stdin_buffer.find('\n') == std::string::npos) {
                stdin_buffer.clear();
            }
            size_t newline;
            while ((newline = stdin_buffer.find('\n')) != std::string::npos) {
                std::string line = stdin_buffer.substr(0, newline);
                stdin_buffer.erase(0, newline + 1);
                auto command = parse_command(line);
                if (!command) {
                    continue;
                }
                double t = monotonic();
                const auto& head = command->head;
                if (head == "ME") {
                    node.me(command->colour, command->visibility, command->text);
                } else if (head == "STATUS") {
                    node.status(command->text, command->room, command->system, command->title, command->game,
                                command->together);
                } else if (head == "LOOK") {
                    node.look(t);
                } else if (head == "STOP") {
                    say_all(node.stop(t));
                } else if (head == "YES" || head == "NO") {
                    auto [packets, heard] = head == "YES" ? node.yes(command->key, t) : node.no(command->key, t);
                    broadcast(packets);
                    say_all(heard);
                } else if (head == "PLAY") {
                    auto [packets, address] = node.play(command->key, command->op, command->game, command->title, t);
                    if (!packets.empty()) {
                        unicast(packets, address);
                    }
                } else if (head == "WAVE") {
                    auto [packets, address] = node.wave(command->key, t);
                    if (!packets.empty()) {
                        unicast(packets, address);
                    }
                } else if (head == "FORGET") {
                    say_all(node.forget(command->key));
                } else {
                    running = false;
                }
            }
        }
    }
    return 0;
}

} // namespace rgds::run::nearby
