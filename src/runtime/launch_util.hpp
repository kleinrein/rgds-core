#pragma once
// Small pieces of the launch path that are not the run loop itself: SHA-256 (save_library.digest, save_guard's
// signatures), Python's repr of a command (engine logs), hud_theme.py, save_library.state_thumbnail/atomic_json, and
// the few dsiware.py header reads save_guard needs. Ports of the Python functions named beside each.
#include "common.hpp"

#include <array>
#include <regex>

namespace rgds::run {

// ---- SHA-256 -----------------------------------------------------------------------------------------------------

class LaunchSha256 {
    uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    unsigned char block[64];
    size_t used = 0;
    uint64_t total = 0;

    static uint32_t rotr(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

    void compress(const unsigned char* p) {
        static const uint32_t k[64] = {
            0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
            0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
            0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
            0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
            0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
            0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
            0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
            0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
        uint32_t w[64];
        for (int i = 0; i < 16; i++) {
            w[i] = uint32_t(p[i * 4]) << 24 | uint32_t(p[i * 4 + 1]) << 16 | uint32_t(p[i * 4 + 2]) << 8 | p[i * 4 + 3];
        }
        for (int i = 16; i < 64; i++) {
            uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; i++) {
            uint32_t s1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25), ch = (e & f) ^ (~e & g);
            uint32_t t1 = hh + s1 + ch + k[i] + w[i];
            uint32_t s0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22), maj = (a & b) ^ (a & c) ^ (b & c);
            uint32_t t2 = s0 + maj;
            hh = g;
            g = f;
            f = e;
            e = d + t1;
            d = c;
            c = b;
            b = a;
            a = t1 + t2;
        }
        h[0] += a;
        h[1] += b;
        h[2] += c;
        h[3] += d;
        h[4] += e;
        h[5] += f;
        h[6] += g;
        h[7] += hh;
    }

public:
    void update(const void* data, size_t size) {
        auto p = static_cast<const unsigned char*>(data);
        total += size;
        while (size) {
            size_t take = std::min(size, 64 - used);
            std::memcpy(block + used, p, take);
            used += take;
            p += take;
            size -= take;
            if (used == 64) {
                compress(block);
                used = 0;
            }
        }
    }

    void update(const std::string& s) { update(s.data(), s.size()); }

    std::string hexdigest() {
        uint64_t bits = total * 8;
        unsigned char pad = 0x80;
        update(&pad, 1);
        unsigned char zero = 0;
        while (used != 56) {
            update(&zero, 1);
        }
        unsigned char length[8];
        for (int i = 0; i < 8; i++) {
            length[i] = (unsigned char)(bits >> (56 - 8 * i));
        }
        update(length, 8);
        char out[65];
        for (int i = 0; i < 8; i++) {
            std::snprintf(out + i * 8, 9, "%08x", h[i]);
        }
        return std::string(out, 64);
    }
};

// save_library.digest: the SHA-256 of a whole file; throws OsError.
inline std::string file_digest(const fs::path& path) {
    int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        throw_errno(path.string());
    }
    LaunchSha256 h;
    std::vector<char> buffer(1 << 20);
    while (true) {
        auto n = ::read(fd, buffer.data(), buffer.size());
        if (n == 0) {
            break;
        }
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            int code = errno;
            ::close(fd);
            throw_errno(path.string(), code);
        }
        h.update(buffer.data(), size_t(n));
    }
    ::close(fd);
    return h.hexdigest();
}

// save_library.atomic_json: json.dump to a ".save-" temporary, fsync, replace, fsync the folder.
inline void atomic_json(const fs::path& path, const Json& value) {
    atomic_write(path, json_dumps(value), true, ".save-");
    fsync_dir(path.parent_path());
}

// ---- Python text -------------------------------------------------------------------------------------------------

// bytes.decode("utf-8", errors="replace"): each byte of a broken sequence becomes U+FFFD.
inline std::string utf8_replace(const std::string& s) {
    std::string out;
    size_t i = 0;
    while (i < s.size()) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        int n = c < 0x80 ? 0 : (c >= 0xc2 && c <= 0xdf) ? 1 : (c >> 4) == 14 ? 2 : (c >= 0xf0 && c <= 0xf4) ? 3 : -1;
        bool ok = n >= 0 && i + size_t(std::max(n, 0)) < s.size();
        for (int k = 1; ok && k <= n; k++) {
            if ((static_cast<unsigned char>(s[i + size_t(k)]) >> 6) != 2) {
                ok = false;
            }
        }
        if (ok) {
            out.append(s, i, size_t(n) + 1);
            i += size_t(n) + 1;
        } else {
            out += "\xef\xbf\xbd";
            i++;
        }
    }
    return out;
}

// repr(str) as Python writes it (quotes chosen the same way, escapes for control characters).
inline std::string py_repr(const std::string& s) {
    bool single = s.find('\'') != std::string::npos, dbl = s.find('"') != std::string::npos;
    char quote = single && !dbl ? '"' : '\'';
    std::string out(1, quote);
    for (unsigned char c : s) {
        if (c == static_cast<unsigned char>(quote) || c == '\\') {
            out += '\\';
            out += char(c);
        } else if (c == '\n') {
            out += "\\n";
        } else if (c == '\r') {
            out += "\\r";
        } else if (c == '\t') {
            out += "\\t";
        } else if (c < 0x20 || c == 0x7f) {
            char b[8];
            std::snprintf(b, sizeof b, "\\x%02x", c);
            out += b;
        } else {
            out += char(c);
        }
    }
    return out + quote;
}

inline std::string py_repr(const std::vector<std::string>& list) {
    std::string out = "[";
    for (size_t i = 0; i < list.size(); i++) {
        out += (i ? ", " : "") + py_repr(list[i]);
    }
    return out + "]";
}

// ---- hud_theme.py ------------------------------------------------------------------------------------------------

namespace hud {
using Rgb = std::array<int, 3>;

inline Rgb rgb(const std::string& text) {
    // int(text[i:i+2], 16): Python accepts what strtol does for two hex digits (it also takes "+f"/" f"; rare)
    Rgb c{};
    for (int i = 0; i < 3; i++) {
        if (text.size() < size_t(i * 2 + 1)) {
            throw LaunchError("colour");
        }
        auto part = strip(text.substr(size_t(i * 2), 2));
        if (part.empty()) {
            throw LaunchError("colour");
        }
        char* end = nullptr;
        long v = std::strtol(part.c_str(), &end, 16);
        if (*end) {
            throw LaunchError("colour");
        }
        c[size_t(i)] = int(v);
    }
    return c;
}

inline double luminance(const Rgb& c) {
    auto linear = [](int value) {
        double x = value / 255.0;
        return x <= 0.04045 ? x / 12.92 : std::pow((x + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * linear(c[0]) + 0.7152 * linear(c[1]) + 0.0722 * linear(c[2]);
}

inline double contrast(const Rgb& a, const Rgb& b) {
    double x = luminance(a) + 0.05, y = luminance(b) + 0.05;
    return std::max(x, y) / std::min(x, y);
}

inline Rgb mix(const Rgb& a, const Rgb& b, double amount) {
    Rgb out{};
    // round() is round-half-even, as nearbyint is in the default rounding mode
    for (size_t i = 0; i < 3; i++) {
        out[i] = int(std::nearbyint(a[i] + (b[i] - a[i]) * amount));
    }
    return out;
}
} // namespace hud

// hud_theme.hud_theme: RGDS_HUD_THEME, or nullopt for the built-in palette.
inline std::optional<std::string> hud_theme(const fs::path& app, const fs::path& player) {
    static const char* ds_colours[] = {"61829a", "ba4900", "fb0018", "fb8afb", "fb9200", "f3e300", "aafb00", "00fb00",
                                       "00a238", "49db8a", "30baf3", "0059f3", "000092", "8a00d3", "d300eb", "fb0092"};
    static const char* keys[] = {"panel", "ink", "muted", "accent", "line"};
    try {
        auto mode = get(read_fields(player / "preferences.ini"), "mode") == "dark" ? std::string("dark") : "light";
        const auto ui = read_fields(player / "ui.ini");
        auto theme = read_fields(app / "themes/default" / (mode + ".ini"));
        bool custom = false;
        const auto id = get(ui, "world");
        if (!id.empty() && id.size() <= 48 &&
            id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-_") == std::string::npos) {
            auto dir = app / "themes/worlds" / id;
            if (get(read_fields(dir / "world.ini"), "schema") == "1" && fs::is_regular_file(dir / "scene.bmp")) {
                // A world has one palette (palette.ini; light.ini in packs from before).
                auto palette =
                    read_fields(dir / (fs::is_regular_file(dir / "palette.ini") ? "palette.ini" : "light.ini"));
                if (get(palette, "schema") == "1") {
                    theme = std::move(palette);
                    custom = true;
                }
            }
        }
        std::map<std::string, hud::Rgb> colours;
        for (auto key : {"panel", "ink", "muted", "accent", "line", "background"}) {
            if (!theme.count(key)) {
                return std::nullopt;
            }
            colours[key] = hud::rgb(theme[key]);
        }
        auto index = parse_int(custom ? "-1" : get(ui, "accent", "-1"));
        if (!index) {
            return std::nullopt;
        }
        if (*index >= 0 && *index < 16) {
            hud::Rgb toward = mode == "dark" ? hud::Rgb{255, 255, 255} : hud::Rgb{0, 0, 0};
            auto accent = hud::rgb(ds_colours[*index]);
            for (int i = 0; i < 40; i++) {
                if (hud::contrast(accent, colours["background"]) >= 4.5 &&
                    hud::contrast(accent, colours["panel"]) >= 4.5) {
                    break;
                }
                accent = hud::mix(accent, toward, 0.05);
            }
            colours["accent"] = accent;
        }
        std::string out;
        for (auto key : keys) {
            char b[8];
            auto& c = colours[key];
            std::snprintf(b, sizeof b, "%02x%02x%02x", c[0], c[1], c[2]);
            out += (out.empty() ? "" : ",") + std::string(b);
        }
        return out;
    } catch (const LaunchError&) {
        return std::nullopt;
    }
}

// hud_theme.hud_words: the HUD's words in the launcher's language.
inline Env hud_words(const fs::path& app, const fs::path& player) {
    static const std::vector<std::pair<std::string, std::string>> words = {
        {"Volume", "RGDS_HUD_VOLUME"},
        {"Muted", "RGDS_HUD_MUTED"},
        {"Fast", "RGDS_HUD_FAST"},
        {"Preparing graphics\xe2\x80\xa6", "RGDS_HUD_PREPARING"},
        {"Achievement unlocked", "RGDS_HUD_ACHIEVEMENT_UNLOCKED"},
        {"RetroAchievements", "RGDS_HUD_RETROACHIEVEMENTS"},
        {"Where you left off", "RGDS_HUD_LEFT_OFF"},
        {"Welcome back", "RGDS_HUD_WELCOME_BACK"},
        {"Away for {0}", "RGDS_HUD_AWAY"},
        {"Saving your progress\xe2\x80\xa6", "RGDS_HUD_SAVING"},
        {"Returning home\xe2\x80\xa6", "RGDS_HUD_RETURNING"},
        {"Please keep your handheld on", "RGDS_HUD_KEEP_ON"},
        {"Checkpoint saved", "RGDS_HUD_CHECKPOINT_SAVED"},
        {"Checkpoint loaded", "RGDS_HUD_CHECKPOINT_LOADED"},
        {"Could not save", "RGDS_HUD_SAVE_FAILED"},
        {"Could not load", "RGDS_HUD_LOAD_FAILED"},
        {"Made with other updates or mods", "RGDS_HUD_OTHER_CONTENT"},
        {"No checkpoint yet", "RGDS_HUD_NO_CHECKPOINT"},
        {"This game keeps no checkpoints", "RGDS_HUD_OWN_SAVES"}};
    Env env;
    auto language = get(read_fields(player / "preferences.ini"), "language", "en-US");
    static const std::regex valid("[A-Za-z]{2,3}(-[A-Za-z0-9]{2,4})?");
    if (!std::regex_match(language, valid)) {
        return env;
    }
    auto prefix = lower(split(language, '-')[0]);
    if (prefix == "ja" || prefix == "zh" || prefix == "ko") {
        env["RGDS_HUD_FAMILY"] = prefix;
    }
    auto text = read_text(app / "assets/locales" / (language + ".tsv"));
    if (!text) {
        return env;
    }
    for (auto& line : split_lines(*text)) {
        auto tab = line.find('\t');
        if (tab == std::string::npos) {
            continue;
        }
        auto key = line.substr(0, tab), value = line.substr(tab + 1);
        if (value.empty()) {
            continue;
        }
        for (auto& [word, name] : words) {
            if (word == key) {
                env[name] = value;
            }
        }
    }
    return env;
}

// ---- save_library.state_thumbnail --------------------------------------------------------------------------------

// The 128x96 top-screen picture a DSCore state carries, as a 24-bit BMP; nullopt without one. Throws OsError.
inline std::optional<std::string> state_thumbnail(const fs::path& path) {
    auto content = read_head(path, 64 + 128 * 96 * 2);
    if (!content) {
        throw_errno(path.string());
    }
    const size_t size = 64 + 128 * 96 * 2;
    if (content->size() < size) {
        return std::nullopt;
    }
    auto head = content->substr(0, size);
    auto word = [&](size_t at) {
        return uint32_t(static_cast<unsigned char>(head[at])) |
               uint32_t(static_cast<unsigned char>(head[at + 1])) << 8 |
               uint32_t(static_cast<unsigned char>(head[at + 2])) << 16 |
               uint32_t(static_cast<unsigned char>(head[at + 3])) << 24;
    };
    if (head.compare(0, 4, "DSST") != 0 || head.compare(8, 4, "HEAD") != 0 || word(56) != 128 || word(60) != 96) {
        return std::nullopt;
    }
    const unsigned char* pixels = reinterpret_cast<const unsigned char*>(head.data()) + 64;
    if (std::all_of(pixels, pixels + 128 * 96 * 2, [](unsigned char b) { return b == 0; })) {
        return std::nullopt;
    }
    std::string body;
    body.reserve(128 * 96 * 3);
    for (int y = 95; y >= 0; y--) {
        for (int x = 0; x < 128; x++) {
            unsigned v = pixels[(y * 128 + x) * 2] | unsigned(pixels[(y * 128 + x) * 2 + 1]) << 8;
            unsigned r = v >> 11, g = v >> 5 & 63, b = v & 31;
            body += char((b << 3 | b >> 2) & 0xff);
            body += char((g << 2 | g >> 4) & 0xff);
            body += char((r << 3 | r >> 2) & 0xff);
        }
    }
    auto le = [](uint32_t v, int bytes) {
        std::string s;
        for (int i = 0; i < bytes; i++) {
            s += char((v >> (8 * i)) & 0xff);
        }
        return s;
    };
    std::string header = "BM" + le(uint32_t(54 + body.size()), 4) + std::string(4, '\0') + le(54, 4);
    header += le(40, 4) + le(128, 4) + le(96, 4) + le(1, 2) + le(24, 2) + std::string(4, '\0') +
              le(uint32_t(body.size()), 4) + std::string(16, '\0');
    return header + body;
}

// ---- dsiware.py (the header reads save_guard needs, loose files only: a launch hands it the resolved game) ------

namespace dsi {
inline uint32_t le32(const std::string& s, size_t at) {
    uint32_t v = 0;
    for (int i = 3; i >= 0; i--) {
        v = v << 8 | static_cast<unsigned char>(s[at + size_t(i)]);
    }
    return v;
}

inline uint32_t be32(const std::string& s, size_t at) {
    uint32_t v = 0;
    for (int i = 0; i < 4; i++) {
        v = v << 8 | static_cast<unsigned char>(s[at + size_t(i)]);
    }
    return v;
}

struct Unreadable : LaunchError {
    using LaunchError::LaunchError;
};

inline bool game_suffix(const fs::path& p) {
    auto s = suffix_lower(p);
    return s == ".nds" || s == ".dsi" || s == ".srl" || s == ".cia";
}

inline std::string read_at(std::ifstream& in, uint64_t at, size_t length) {
    in.clear();
    in.seekg(std::streamoff(at));
    std::string out(length, '\0');
    in.read(out.data(), std::streamsize(length));
    out.resize(size_t(std::max<std::streamsize>(0, in.gcount())));
    return out;
}

// dsiware.read_header for a loose file; a .zip (never handed here) reads as no game. Throws Unreadable.
inline std::optional<std::string> read_header(const fs::path& path, size_t length = 0x1000) {
    if (!game_suffix(path)) {
        return std::nullopt;
    }
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    auto size = uint64_t(std::max(0LL, size_of(path)));
    uint64_t offset = 0, span = size;
    auto head = read_at(in, 0, 0x20);
    auto align = [](uint64_t v) {
        return (v + 0x3f) & ~uint64_t(0x3f);
    };
    if (head.size() >= 0x20 && le32(head, 0) == 0x2020) {
        uint64_t tmd = align(align(align(le32(head, 0)) + le32(head, 8)) + le32(head, 12));
        uint64_t content = align(tmd + le32(head, 16));
        uint64_t len = uint64_t(le32(head, 24)) | uint64_t(le32(head, 28)) << 32;
        auto sig = read_at(in, tmd, 4);
        uint32_t signature = sig.size() == 4 ? be32(sig, 0) : 0;
        uint64_t record = signature == 0x00010001 ? tmd + 0x1e4 : tmd + 0x204 + 0x900;
        auto chunk = read_at(in, record, 0x10);
        if ((signature != 0x00010001 && signature != 0x00010004) || chunk.size() < 0x10 || content + len > size) {
            throw Unreadable("This .cia is not a DSiWare file");
        }
        if ((static_cast<unsigned char>(chunk[7]) | static_cast<unsigned char>(chunk[6]) << 8) & 1) {
            throw Unreadable("This .cia is encrypted: copy the decrypted DSiWare file instead");
        }
        uint64_t declared = uint64_t(be32(chunk, 8)) << 32 | be32(chunk, 12);
        offset = content;
        span = std::min(len, declared);
    }
    auto header = read_at(in, offset, size_t(std::min<uint64_t>(length, span)));
    if (header.size() != length) {
        return std::nullopt;
    }
    return header;
}

// dsiware.kind: "dsi", "both" or "" (a DS game).
inline std::string kind(const fs::path& path) {
    std::optional<std::string> header;
    try {
        header = read_header(path);
    } catch (const Unreadable&) {
        return "dsi";
    }
    if (!header || !(static_cast<unsigned char>((*header)[0x12]) & 2)) {
        return "";
    }
    if (le32(*header, 0x234) != 0x00030004) {
        return "";
    }
    return (static_cast<unsigned char>((*header)[0x12]) & 3) != 3 ? "both" : "dsi";
}

// dsiware.game_code: the four-letter code, or "".
inline std::string game_code(const fs::path& path) {
    std::optional<std::string> header;
    try {
        header = read_header(path, 0x200);
    } catch (const Unreadable&) {
        return "";
    }
    if (!header) {
        return "";
    }
    auto code = header->substr(12, 4);
    for (unsigned char c : code) {
        if (!(c > 32 && c < 127 && c != '/' && c != '\\')) {
            return "";
        }
    }
    return code;
}

inline std::vector<fs::path> save_files(const fs::path& saves, const std::string& code) {
    if (code.empty()) {
        return {};
    }
    return {saves / (code + ".pub"), saves / (code + ".prv")};
}
} // namespace dsi

// play_options.system_of, which the plan port provides as a plain function: this template only stands in until it
// does (a non-template function with the same arguments always wins over it), and knows nothing.
template <class = void> std::string system_of(const fs::path&) {
    return "";
}

} // namespace rgds::run
