#pragma once
// rgds-run artwork: runtime/scraper.py's `index` (DS banner icons and titles for the library), which the launcher runs
// after every boot and library scan. Python spent most of a second importing the scraper's network stack before it
// looked at a file; on a library already indexed there is nothing to do but stat each game.
//
// Done here: loose DS files (.nds .dsi .srl, and DSiWare .cia), library.index_banner byte for byte (icon.bmp and
// banner.ini). A .zip that needs indexing hands the whole run to scraper.py before anything is written (its member
// reader stays Python's), and so does every other scraper command (status, scrape, login, logout).
#include "common.hpp"
#include "plan_options.hpp"

namespace rgds::run::helpers::artwork {

// PurePosixPath ordering: by parts
inline std::vector<std::string> path_parts(const fs::path& p) {
    std::vector<std::string> parts;
    for (const auto& part : p) {
        parts.push_back(part.string());
    }
    return parts;
}

// scraper.games: every game file under the roots (rglob, symlinked folders not entered, symlinks not taken), resolved,
// once each, sorted.
inline std::vector<fs::path> games(const std::vector<fs::path>& roots) {
    std::set<std::string> seen;
    std::vector<fs::path> found;
    for (auto& root : roots) {
        if (!is_dir(root)) {
            continue;
        }
        std::error_code ec;
        fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
        for (; !ec && it != end; it.increment(ec)) {
            const auto& path = it->path();
            std::error_code link_ec;
            if (fs::is_symlink(fs::symlink_status(path, link_ec)) || !is_file(path)) {
                continue;
            }
            static const std::vector<std::string> suffixes = {".nds", ".dsi", ".srl", ".cia", ".zip", ".7z"};
            if (!contains(suffixes, py_suffix_lower(path))) {
                continue;
            }
            auto real = resolve(path);
            if (seen.insert(real.string()).second) {
                found.push_back(real);
            }
        }
    }
    std::sort(found.begin(), found.end(),
              [](const fs::path& a, const fs::path& b) { return path_parts(a) < path_parts(b); });
    return found;
}

inline void utf8(std::string& out, uint32_t c) {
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

// bytes.decode("utf-16le", errors="replace"), an even number of bytes
inline std::string utf16le(const std::string& bytes) {
    std::string out;
    for (size_t i = 0; i + 1 < bytes.size(); i += 2) {
        uint32_t unit = uint8_t(bytes[i]) | uint32_t(uint8_t(bytes[i + 1])) << 8;
        if (unit >= 0xd800 && unit < 0xdc00 && i + 3 < bytes.size()) {
            uint32_t low = uint8_t(bytes[i + 2]) | uint32_t(uint8_t(bytes[i + 3])) << 8;
            if (low >= 0xdc00 && low < 0xe000) {
                utf8(out, 0x10000 + ((unit - 0xd800) << 10) + (low - 0xdc00));
                i += 2;
                continue;
            }
        }
        utf8(out, unit >= 0xd800 && unit < 0xe000 ? 0xfffd : unit);
    }
    return out;
}

// bytes.decode("ascii", errors="replace")
inline std::string ascii(const std::string& bytes) {
    std::string out;
    for (unsigned char c : bytes) {
        utf8(out, c < 0x80 ? c : 0xfffd);
    }
    return out;
}

// library.banner_data: the 0x440-byte banner and the game code, or nullopt (no DS game, unreadable, no banner).
struct Banner {
    std::string bytes, code;
};

inline std::optional<Banner> banner_data(const fs::path& rom) {
    try {
        auto srl = open_srl(rom);
        if (!srl) {
            return std::nullopt;
        }
        auto header = srl->read(srl->offset, 0x6c);
        if (header.size() != 0x6c) {
            return std::nullopt;
        }
        Banner banner;
        banner.code = ascii(header.substr(12, 4));
        uint64_t offset = le(header, 0x68, 4);
        if (offset < 0x200 || offset > 16 * 1024 * 1024 || offset + 0x440 > srl->length) {
            return std::nullopt;
        }
        banner.bytes = srl->read(srl->offset + offset, 0x440);
        if (banner.bytes.size() != 0x440) {
            return std::nullopt;
        }
        return banner;
    } catch (const DsiwareUnreadable&) {
        return std::nullopt;
    } catch (const OsError&) {
        return std::nullopt;
    }
}

inline void put16(std::string& s, uint32_t v) {
    s += char(v & 0xff);
    s += char((v >> 8) & 0xff);
}

inline void put32(std::string& s, uint32_t v) {
    put16(s, v & 0xffff);
    put16(s, v >> 16);
}

// The 32x32 icon as library.index_banner writes it: a top-down 32-bit BMP with a V4 header.
inline std::string icon_bmp(const std::string& banner) {
    uint16_t palette[16];
    for (int i = 0; i < 16; i++) {
        palette[i] = uint16_t(le(banner, 0x220 + i * 2, 2));
    }
    std::string pixels;
    pixels.reserve(32 * 32 * 4);
    for (int y = 0; y < 32; y++) {
        for (int x = 0; x < 32; x++) {
            size_t tile = size_t(y / 8) * 4 + x / 8;
            uint8_t byte = uint8_t(banner[0x20 + tile * 32 + (y % 8) * 4 + (x % 8) / 2]);
            int index = x % 2 ? byte >> 4 : byte & 15;
            uint16_t rgb = palette[index];
            pixels += char(((rgb >> 10) & 31) * 255 / 31);
            pixels += char(((rgb >> 5) & 31) * 255 / 31);
            pixels += char((rgb & 31) * 255 / 31);
            pixels += char(index ? 255 : 0);
        }
    }
    std::string out = "BM";
    put32(out, uint32_t(14 + 108 + pixels.size()));
    put16(out, 0);
    put16(out, 0);
    put32(out, 14 + 108);
    put32(out, 108);
    put32(out, 32);
    put32(out, uint32_t(-32));
    put16(out, 1);
    put16(out, 32);
    put32(out, 3);
    put32(out, uint32_t(pixels.size()));
    put32(out, 2835);
    put32(out, 2835);
    put32(out, 0);
    put32(out, 0);
    for (uint32_t mask : {0xff0000u, 0xff00u, 0xffu, 0xff000000u, 0x73524742u}) {
        put32(out, mask);
    }
    out += std::string(48, '\0');
    return out + pixels;
}

inline std::string stamp_of(const fs::path& rom) {
    struct stat st{};
    if (::stat(rom.c_str(), &st) != 0) {
        throw_errno(rom.string());
    }
    return std::to_string(mtime_ns(rom)) + ":" + std::to_string((long long)st.st_size);
}

// The index: Fallback (nothing written) when a game needs Python's .zip reader or cannot be looked at.
inline int index(const fs::path& data, const std::vector<fs::path>& roots) {
    struct Work {
        fs::path rom, item;
        std::string stamp;
    };

    std::vector<Work> work;
    for (auto& rom : games(roots)) {
        Work w{rom, data / "library" / game_key(rom), {}};
        try {
            w.stamp = stamp_of(rom);
        } catch (const OsError&) {
            throw Fallback("stat " + rom.string());
        }
        auto indexed = read_fields(w.item / "banner.ini");
        auto stamp = indexed.find("stamp");
        if (stamp != indexed.end() && stamp->second == w.stamp) {
            continue;
        }
        auto suffix = py_suffix_lower(rom);
        if (suffix == ".zip") {
            throw Fallback("a .zip to index");
        }
        if (suffix == ".7z") {
            continue; // dsiware.open_srl has no game in it: banner_data is None, nothing is written
        }
        work.push_back(std::move(w));
    }
    for (auto& w : work) {
        if (cancelled_flag()) {
            return 130;
        }
        try {
            auto banner = banner_data(w.rom);
            if (!banner) {
                continue;
            }
            make_dirs(w.item);
            auto pending = w.item / "icon.pending.bmp";
            {
                std::ofstream out(pending, std::ios::binary | std::ios::trunc);
                auto bmp = icon_bmp(banner->bytes);
                out.write(bmp.data(), std::streamsize(bmp.size()));
                if (!out.flush()) {
                    throw_errno(pending.string());
                }
            }
            if (::rename(pending.c_str(), (w.item / "icon.bmp").c_str()) != 0) {
                throw_errno(pending.string());
            }
            auto title = utf16le(banner->bytes.substr(0x340, 0x100));
            title = title.substr(0, title.find('\0'));
            for (auto& c : title) {
                if (c == '\n') {
                    c = ' ';
                }
            }
            write_fields(w.item / "banner.ini",
                         OrderedFields{{"title", title}, {"stamp", w.stamp}, {"code", banner->code}, {"compat", "1"}});
        } catch (const OsError& error) {
            std::cerr << "artwork index: " << error.what() << std::endl;
            return 1;
        }
    }
    return cancelled_flag() ? 130 : 0;
}

// scraper.py's arguments; only `index` is answered here.
inline int main(int argc, char** argv) {
    std::string action;
    std::optional<fs::path> data;
    std::vector<fs::path> roots;
    static const std::vector<std::string> providers = {"auto", "gametdb", "libretro", "screenscraper"};
    for (int i = 2; i < argc; i++) {
        std::string arg = argv[i];
        auto value = [&]() -> std::string {
            if (i + 1 >= argc) {
                throw Fallback(arg + " needs a value");
            }
            return argv[++i];
        };
        if (arg == "--data") {
            data = value();
        } else if (arg == "--rom-dir") {
            roots.emplace_back(value());
        } else if (arg == "--provider") {
            if (!contains(providers, value())) {
                throw Fallback("provider");
            }
        } else if (arg == "--private-dir" || arg == "--system-dir" || arg == "--rom" || arg == "--extras") {
            value();
        } else if (arg == "--stdin" || arg == "--force") {
        } else if (!starts_with(arg, "-") && action.empty()) {
            action = arg;
        } else {
            throw Fallback("argument " + arg);
        }
    }
    if (action != "index" || !data) {
        throw Fallback("scraper " + action);
    }
    ::signal(SIGTERM, on_cancel);
    ::signal(SIGINT, on_cancel);
    return index(*data, roots);
}

} // namespace rgds::run::helpers::artwork
