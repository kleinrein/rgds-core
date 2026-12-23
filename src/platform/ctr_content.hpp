#pragma once
// Updates, extra content and mods of a 3DS game: what lies on the card for it, what the player switched on, and the
// text that tells the engine (and later a save point) which of it a start used. Nothing is installed or unpacked: a
// .cia is read in place, and only its header, its TMD and the first bytes of its contents.
// runtime/ctr_content.py is the twin; tests/test_ctr_content.py compares them on the same files.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace ctr_content {
enum class Kind {
    Game,
    Update,
    Extra,
    Other
};
enum class Fault {
    None,
    Encrypted,
    Broken,
    Empty,
    WrongGame
};

// One .cia: header and TMD only, the content bytes are not hashed.
struct Cia {
    std::filesystem::path path;
    Kind kind = Kind::Other;
    Fault fault = Fault::None;
    uint64_t title = 0;   // as in the TMD
    unsigned version = 0; // TMD u16: orders files, is not the version players know
    unsigned items = 0;   // contents that are present
    uint64_t size = 0;    // bytes of the file
};

struct Mod {
    std::string name;
    std::filesystem::path root;
    Fault fault = Fault::None;
    uint64_t files = 0, bytes = 0;
};

// What one start uses.
struct Set {
    std::optional<Cia> update;
    std::vector<Cia> extra; // sorted by title
    std::vector<Mod> mods;  // sorted by name, bytewise
    // the id in the text this was parsed from, or of the files when id() first asked: that reads every mod's folder
    mutable std::string recorded;

    bool empty() const { return !update && extra.empty() && mods.empty(); }

    std::string id() const { // "plain", or 16 lower-case hex digits
        if (recorded.empty()) {
            recorded = fresh_id();
        }
        return recorded;
    }

    std::string fresh_id() const; // from the files as they are now
};

// What exists for a game, whether used or not.
struct Addons {
    uint64_t title = 0;
    std::optional<Cia> update;
    std::vector<Cia> extra;
    std::vector<Mod> mods;
    std::vector<Cia> unusable; // updates and extra content of this game with a fault
};

struct Choices {
    bool update = true, extra = true;
    std::set<std::string> mods_on;
};

inline constexpr uint32_t GAME_HIGH = 0x00040000, UPDATE_HIGH = 0x0004000e, EXTRA_HIGH = 0x0004008c;
inline constexpr size_t MAX_CONTENTS = 1024, MAX_TMD = 64 * 1024, MAX_CIAS = 256, MAX_MODS = 32, MAX_FILES = 65536,
                        MAX_PATH = 1024, MAX_NAME = 120, MAX_TEXT = 64 * 1024;
inline constexpr int CIA_DEPTH = 5, MOD_DEPTH = 16;

namespace detail {
namespace fs = std::filesystem;

inline std::string bytes(std::ifstream& in, uint64_t at, size_t length) {
    std::string out(length, '\0');
    in.clear();
    in.seekg(static_cast<std::streamoff>(at));
    in.read(out.data(), static_cast<std::streamsize>(length));
    out.resize(static_cast<size_t>(std::max<std::streamsize>(0, in.gcount())));
    return out;
}

inline uint64_t le(const std::string& s, size_t at, size_t n) {
    uint64_t v = 0;
    for (size_t i = n; i-- > 0;) {
        v = v << 8 | (at + i < s.size() ? static_cast<unsigned char>(s[at + i]) : 0);
    }
    return v;
}

inline uint64_t be(const std::string& s, size_t at, size_t n) {
    uint64_t v = 0;
    for (size_t i = 0; i < n; i++) {
        v = v << 8 | (at + i < s.size() ? static_cast<unsigned char>(s[at + i]) : 0);
    }
    return v;
}

inline std::string hex(uint64_t value, bool upper = true) {
    char text[17];
    std::snprintf(text, sizeof text, upper ? "%016llX" : "%016llx", static_cast<unsigned long long>(value));
    return text;
}

inline std::optional<uint64_t> number(const std::string& text, int base = 10) {
    const char* digits = base == 16 ? "0123456789abcdefABCDEF" : "0123456789";
    if (text.empty() || text.size() > (base == 16 ? 16 : 19) || text.find_first_not_of(digits) != std::string::npos) {
        return std::nullopt;
    }
    return std::strtoull(text.c_str(), nullptr, base);
}

inline std::vector<std::string> split(const std::string& text, char separator) {
    std::vector<std::string> out;
    size_t from = 0;
    for (size_t at; (at = text.find(separator, from)) != std::string::npos; from = at + 1) {
        out.push_back(text.substr(from, at - from));
    }
    out.push_back(text.substr(from));
    return out;
}

inline std::string lower(std::string text) {
    for (auto& c : text) {
        c = c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
    }
    return text;
}

inline std::string read_all(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream out;
    out << in.rdbuf();
    return out.str();
}

inline void write_whole(const fs::path& path, const std::string& content) {
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    std::string pending = (path.parent_path() / ".pending-XXXXXX").string();
    const int fd = ::mkstemp(pending.data());
    if (fd < 0) {
        return;
    }
    size_t done = 0;
    while (done < content.size()) {
        const auto n = ::write(fd, content.data() + done, content.size() - done);
        if (n <= 0) {
            break;
        }
        done += static_cast<size_t>(n);
    }
    ::fsync(fd);
    ::close(fd);
    if (done != content.size() || ::rename(pending.c_str(), path.c_str()) != 0) {
        ::unlink(pending.c_str());
    }
}

// A line or field of the content text would end inside it.
inline bool breaks_text(const std::string& text) {
    return text.find_first_of("\t\r\n") != std::string::npos;
}

inline bool real_dir(const fs::path& path) {
    std::error_code ec;
    return fs::is_directory(fs::symlink_status(path, ec));
}

inline bool real_file(const fs::path& path) {
    std::error_code ec;
    return fs::is_regular_file(fs::symlink_status(path, ec));
}

// The names in a folder, sorted bytewise; hidden ones and links are left out.
inline std::vector<std::string> names(const fs::path& folder) {
    std::vector<std::string> out;
    std::error_code ec;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        const auto name = it->path().filename().string();
        std::error_code link;
        if (name[0] != '.' && !it->is_symlink(link)) {
            out.push_back(name);
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

inline bool file_stamp(const fs::path& path, uint64_t& size, long long& time) {
    struct stat st{};
    if (::stat(path.c_str(), &st) != 0) {
        return false;
    }
    size = static_cast<uint64_t>(st.st_size);
#ifdef __APPLE__
    time = static_cast<long long>(st.st_mtimespec.tv_sec) * 1000000000LL + st.st_mtimespec.tv_nsec;
#else
    time = static_cast<long long>(st.st_mtim.tv_sec) * 1000000000LL + st.st_mtim.tv_nsec;
#endif
    return true;
}

// Can the engine read this content? Encrypted bytes hide the NCCH mark. A clear NoCrypto bit is forgiven when the
// extended header is plainly readable: some tools decrypt a file and leave the bit as it was.
inline Fault content_fault(std::ifstream& in, uint64_t at, bool marked_encrypted) {
    const auto header = bytes(in, at, 0x200);
    if (header.size() < 0x200 || header.compare(0x100, 4, "NCCH") != 0) {
        return marked_encrypted ? Fault::Encrypted : Fault::Broken;
    }
    if (header[0x18f] & 4) {
        return Fault::None;
    }
    if (le(header, 0x180, 4)) {
        const auto extended = bytes(in, at + 0x200, 0x208);
        const auto own = le(extended, 0x200, 8);
        if (own && le(extended, 0x1c8, 8) == own) {
            return Fault::None;
        }
    }
    return Fault::Encrypted;
}

inline uint64_t align(uint64_t value) {
    return (value + 63) & ~uint64_t(63);
}

// read_cia, and where the program (content index 0) starts in the file; 0 when it is not there.
inline std::optional<Cia> scan_cia(const fs::path& path, uint64_t& program) {
    program = 0;
    std::ifstream in(path, std::ios::binary);
    const auto head = bytes(in, 0, 0x2020);
    if (head.size() < 4 || le(head, 0, 4) != 0x2020) {
        return std::nullopt;
    }
    Cia cia;
    cia.path = path;
    cia.fault = Fault::Broken;
    long long time = 0;
    file_stamp(path, cia.size, time);
    const uint64_t tmd = align(align(align(0x2020) + le(head, 8, 4)) + le(head, 12, 4));
    const uint64_t length = le(head, 16, 4);
    if (head.size() < 0x2020 || length > MAX_TMD) {
        return cia;
    }
    const auto text = bytes(in, tmd, static_cast<size_t>(length));
    const auto signature = be(text, 0, 4);
    const size_t body = signature == 0x10000 || signature == 0x10003   ? 0x240
                        : signature == 0x10001 || signature == 0x10004 ? 0x140
                        : signature == 0x10002 || signature == 0x10005 ? 0x80
                                                                       : 0;
    if (!body || text.size() < length || text.size() < body + 0xa4) {
        return cia;
    }
    cia.title = be(text, body + 0x4c, 8);
    cia.version = static_cast<unsigned>(be(text, body + 0x9c, 2));
    const auto high = static_cast<uint32_t>(cia.title >> 32);
    cia.kind = high == GAME_HIGH     ? Kind::Game
               : high == UPDATE_HIGH ? Kind::Update
               : high == EXTRA_HIGH  ? Kind::Extra
                                     : Kind::Other;
    if (cia.kind == Kind::Other) {
        cia.fault = Fault::None; // DSiWare and system titles: not for this reader
        return cia;
    }
    const auto count = static_cast<size_t>(be(text, body + 0x9e, 2));
    const size_t records = body + 0xc4 + 64 * 0x24;
    if (count > MAX_CONTENTS || text.size() < records + count * 0x30) {
        return cia;
    }
    uint64_t at = align(tmd + length);
    Fault fault = Fault::None;
    for (size_t i = 0; i < count; i++) {
        const size_t record = records + i * 0x30;
        const auto index = static_cast<size_t>(be(text, record + 4, 2));
        const auto size = be(text, record + 8, 8);
        if (!(static_cast<unsigned char>(head[0x20 + (index >> 3)]) & (0x80 >> (index & 7)))) {
            continue; // not in this file, and takes no space
        }
        if (at > cia.size || size > cia.size - at) {
            return cia; // cut short
        }
        cia.items++;
        if (!index) {
            program = at;
        }
        // of a game or an update only the program is used; the others are its manual and download play
        if (fault == Fault::None && (!index || cia.kind == Kind::Extra)) {
            fault = content_fault(in, at, be(text, record + 6, 2) & 1);
        }
        at += size;
    }
    if (breaks_text(path.string()) || path.string().size() > MAX_PATH) {
        return cia; // the content file has no way to name it
    }
    cia.fault = !cia.items ? Fault::Empty : cia.kind != Kind::Extra && !program ? Fault::Broken : fault;
    return cia;
}

inline void find_cias(const fs::path& folder, int depth, std::vector<fs::path>& out) {
    for (const auto& name : names(folder)) {
        if (out.size() >= MAX_CIAS) {
            return;
        }
        const auto path = folder / name;
        if (real_dir(path)) {
            if (depth < CIA_DEPTH && name != "Pocket Native" && !(depth == 1 && name == "mods")) {
                find_cias(path, depth + 1, out);
            }
        } else if (lower(path.extension().string()) == ".cia") {
            out.push_back(path);
        }
    }
}

using ModFiles = std::vector<std::pair<std::string, uint64_t>>;

// Every file under a mod's root with its size, sorted bytewise by relative path. Broken: over a limit.
inline Fault mod_files(const fs::path& root, const std::string& relative, int depth, ModFiles& out) {
    for (const auto& name : names(root / relative)) {
        auto inside = relative;
        inside.append(relative.empty() ? "" : "/").append(name);
        const auto path = root / inside;
        if (breaks_text(inside) || path.string().size() > MAX_PATH || depth > MOD_DEPTH || out.size() >= MAX_FILES) {
            return Fault::Broken;
        }
        if (real_dir(path)) {
            if (mod_files(root, inside, depth + 1, out) != Fault::None) {
                return Fault::Broken;
            }
        } else {
            std::error_code ec;
            const auto size = fs::file_size(path, ec);
            out.emplace_back(inside, ec ? 0 : static_cast<uint64_t>(size));
        }
    }
    if (depth == 1) {
        std::sort(out.begin(), out.end());
    }
    return Fault::None;
}

// The files that change a mod's program. The engine checks a save point against what they hold, so their size does not
// tell enough: a new version of a code.bin is often as long as the old one.
inline bool is_code(const std::string& relative) {
    auto name = lower(relative);
    name.erase(0, name.rfind("exefs/", 0) == 0 ? 6 : 0);
    return name == "code.ips" || name == "code.bps" || name == "code.bin" || name == "exheader.bin";
}

inline std::string crc32_of(const fs::path& path) {
    uint32_t table[256];
    for (uint32_t i = 0; i < 256; i++) {
        table[i] = i;
        for (int bit = 0; bit < 8; bit++) {
            table[i] = table[i] >> 1 ^ (table[i] & 1 ? 0xedb88320 : 0);
        }
    }
    uint32_t crc = ~0u;
    std::ifstream in(path, std::ios::binary);
    std::string part(1 << 16, '\0');
    while (in.read(part.data(), static_cast<std::streamsize>(part.size())), in.gcount() > 0) {
        for (std::streamsize i = 0; i < in.gcount(); i++) {
            crc = crc >> 8 ^ table[(crc ^ static_cast<unsigned char>(part[static_cast<size_t>(i)])) & 0xff];
        }
    }
    return hex(~crc).substr(8);
}

inline bool is_mod(const fs::path& folder) {
    if (real_dir(folder / "romfs")) {
        return true;
    }
    for (const char* name : {"code.ips", "code.bps", "code.bin", "exheader.bin"}) {
        if (real_file(folder / name) || real_file(folder / "exefs" / name)) {
            return true;
        }
    }
    return false;
}

inline Mod read_mod(const fs::path& folder, uint64_t title) {
    Mod mod;
    mod.name = folder.filename().string();
    mod.root = folder;
    if (breaks_text(folder.string()) || mod.name.size() > MAX_NAME) {
        mod.fault = Fault::Broken;
        return mod;
    }
    if (!is_mod(folder)) {
        const auto titles = folder / "luma/titles";
        mod.root = titles / hex(title);
        if (!is_mod(mod.root)) {
            mod.fault = real_dir(mod.root) || names(titles).empty() ? Fault::Empty : Fault::WrongGame;
            mod.root = folder;
            return mod;
        }
    }
    ModFiles files;
    mod.fault = mod_files(mod.root, "", 1, files);
    for (const auto& file : files) {
        mod.bytes += file.second;
    }
    mod.files = files.size();
    if (mod.fault == Fault::None && !mod.files) {
        mod.fault = Fault::Empty;
    }
    return mod;
}

inline constexpr const char* KINDS[] = {"game", "update", "extra", "other"};
inline constexpr const char* FAULTS[] = {"none", "encrypted", "broken", "empty", "wronggame"};

struct Remembered {
    std::string stamp; // size<TAB>mtime
    Cia cia;
};

inline std::map<std::string, Remembered> read_cache(const fs::path& file) {
    std::map<std::string, Remembered> out;
    for (const auto& line : split(read_all(file), '\n')) {
        const auto f = split(line, '\t');
        if (f.size() != 8) {
            continue;
        }
        const auto kind = std::find(std::begin(KINDS), std::end(KINDS), f[3]);
        const auto fault = std::find(std::begin(FAULTS), std::end(FAULTS), f[4]);
        const auto size = number(f[1]), title = number(f[5], 16), version = number(f[6]), items = number(f[7]);
        if (kind == std::end(KINDS) || fault == std::end(FAULTS) || !size || !title || !version || !items) {
            continue;
        }
        Cia cia;
        cia.path = f[0];
        cia.kind = static_cast<Kind>(kind - std::begin(KINDS));
        cia.fault = static_cast<Fault>(fault - std::begin(FAULTS));
        cia.title = *title;
        cia.version = static_cast<unsigned>(*version);
        cia.items = static_cast<unsigned>(*items);
        cia.size = *size;
        out[f[0]] = {f[1] + "\t" + f[2], cia};
    }
    return out;
}

inline std::string cache_text(const std::map<std::string, Remembered>& cache) {
    std::string out;
    for (const auto& [path, entry] : cache) {
        const auto& cia = entry.cia;
        out += path + "\t" + entry.stamp + "\t" + KINDS[static_cast<int>(cia.kind)] + "\t" +
               FAULTS[static_cast<int>(cia.fault)] + "\t" + hex(cia.title) + "\t" + std::to_string(cia.version) + "\t" +
               std::to_string(cia.items) + "\n";
    }
    return out;
}
} // namespace detail

// nullopt: not a CIA.
inline std::optional<Cia> read_cia(const std::filesystem::path& path) {
    uint64_t program = 0;
    return detail::scan_cia(path, program);
}

// Where a game's program starts in its file, and its length in units of 0x200 bytes; 0: none.
inline unsigned game_ncch(const std::filesystem::path& game, uint64_t& offset) {
    std::ifstream in(game, std::ios::binary);
    const auto head = detail::bytes(in, 0, 0x200);
    offset = 0;
    if (detail::le(head, 0, 4) == 0x2020) {
        detail::scan_cia(game, offset);
        if (!offset) {
            return 0;
        }
    } else if (head.size() == 0x200 && !head.compare(0x100, 4, "NCSD")) {
        offset = detail::le(head, 0x120, 4) * 0x200;
    }
    const auto header = detail::bytes(in, offset, 0x200);
    if (header.size() < 0x200 || header.compare(0x100, 4, "NCCH") != 0) {
        return 0;
    }
    return static_cast<unsigned>(detail::le(header, 0x104, 4));
}

// The title id of a .3ds, .cci, .cxi or .cia, told apart by content; 0: unknown.
inline uint64_t game_title(const std::filesystem::path& game) {
    std::ifstream in(game, std::ios::binary);
    const auto head = detail::bytes(in, 0, 0x200);
    if (detail::le(head, 0, 4) == 0x2020) {
        const auto cia = read_cia(game);
        return cia ? cia->title : 0;
    }
    if (head.size() < 0x120) {
        return 0;
    }
    // a card image's media id is its game's program id
    return !head.compare(0x100, 4, "NCSD")   ? detail::le(head, 0x108, 8)
           : !head.compare(0x100, 4, "NCCH") ? detail::le(head, 0x118, 8)
                                             : 0;
}

// Does the game ask the system for local wireless? Its extended header lists the services it may use.
inline bool game_has_wireless(const std::filesystem::path& game) {
    uint64_t offset = 0;
    if (!game_ncch(game, offset)) {
        return false;
    }
    std::ifstream in(game, std::ios::binary);
    const auto services = detail::bytes(in, offset + 0x450, 34 * 8);
    for (size_t at = 0; at + 8 <= services.size(); at += 8) {
        if (!services.compare(at, 8, "nwm::UDS")) {
            return true;
        }
    }
    return false;
}

// Where a game's updates, extra content and mods are looked for: its 3DS folder, then the handheld's own.
inline std::vector<std::filesystem::path> roots(const std::filesystem::path& game) {
    namespace fs = std::filesystem;
    const char* own = std::getenv("RGDS_3DS_CONTENT_ROOT");
    fs::path nearest = game.parent_path();
    for (auto folder = game.parent_path(); folder.has_relative_path(); folder = folder.parent_path()) {
        if (detail::lower(folder.filename().string()) == "3ds") {
            nearest = std::move(folder);
            break;
        }
    }
    const fs::path device = own && *own ? own : "/data/roms/3ds";
    std::error_code ec;
    if (fs::weakly_canonical(nearest, ec) == fs::weakly_canonical(device, ec)) {
        return {nearest};
    }
    return {nearest, device};
}

// Every .cia in these folders. cache_file: remembers what each is, so that a cold card is not read again; it may be
// deleted at any time.
inline std::vector<Cia> cias(const std::vector<std::filesystem::path>& folders,
                             const std::filesystem::path& cache_file) {
    std::vector<Cia> out;
    const auto before = detail::read_cache(cache_file);
    auto cache = before;
    for (const auto& root : folders) {
        std::vector<std::filesystem::path> files;
        detail::find_cias(root, 1, files);
        const auto below = (root / "").string();
        for (auto it = cache.begin(); it != cache.end();) {
            const bool here = !it->first.compare(0, below.size(), below);
            it = here && std::find(files.begin(), files.end(), it->first) == files.end() ? cache.erase(it) : ++it;
        }
        for (const auto& path : files) {
            uint64_t size = 0;
            long long time = 0;
            if (!detail::file_stamp(path, size, time)) {
                continue;
            }
            const auto stamp = std::to_string(size) + "\t" + std::to_string(time);
            const auto known = cache.find(path.string());
            const bool fresh = known != cache.end() && known->second.stamp == stamp;
            const auto read = fresh ? std::optional<Cia>(known->second.cia) : read_cia(path);
            if (!read) {
                continue;
            }
            const Cia& cia = *read;
            if (!fresh && !detail::breaks_text(path.string())) {
                cache.insert_or_assign(path.string(), detail::Remembered{stamp, cia});
            }
            out.push_back(cia);
        }
    }
    const auto text = detail::cache_text(cache);
    if (!cache_file.empty() && text != detail::cache_text(before)) {
        detail::write_whole(cache_file, text);
    }
    return out;
}

// The newest usable update of every game in these folders, by the low half of its title: one look for a whole library.
inline std::map<uint32_t, unsigned> newest_updates(const std::vector<std::filesystem::path>& folders,
                                                   const std::filesystem::path& cache_file) {
    std::map<uint32_t, unsigned> out;
    for (const auto& cia : cias(folders, cache_file)) {
        if (cia.kind == Kind::Update && cia.fault == Fault::None) {
            auto& version = out[static_cast<uint32_t>(cia.title)];
            version = std::max(version, cia.version);
        }
    }
    return out;
}

// only: look into these mods and leave the others out (a mod can have thousands of files).
inline Addons find(const std::filesystem::path& game, const std::filesystem::path& cache_file,
                   const std::set<std::string>* only = nullptr) {
    Addons out;
    out.title = game_title(game);
    if (!out.title) {
        return out;
    }
    const auto low = static_cast<uint32_t>(out.title);
    const auto folders = roots(game);
    std::map<uint64_t, Cia> extra;
    std::set<std::string> mod_names;
    std::vector<std::filesystem::path> mod_folders;
    for (const auto& cia : cias(folders, cache_file)) {
        const auto its_low = static_cast<uint32_t>(cia.title);
        const bool update = cia.kind == Kind::Update && its_low == low;
        if (!update && !(cia.kind == Kind::Extra && its_low >> 8 == low >> 8)) {
            continue;
        }
        if (cia.fault != Fault::None) {
            out.unusable.push_back(cia);
        } else if (update) {
            if (!out.update || cia.version > out.update->version) {
                out.update = cia;
            }
        } else if (const auto it = extra.find(cia.title); it == extra.end() || cia.version > it->second.version) {
            extra[cia.title] = cia;
        }
    }
    for (const auto& root : folders) {
        for (const auto& name : {detail::hex(out.title), game.stem().string()}) {
            for (const auto& mod : detail::names(root / "mods" / name)) {
                const auto folder = root / "mods" / name / mod;
                if (detail::real_dir(folder) && mod_names.insert(mod).second) {
                    mod_folders.push_back(folder);
                }
            }
        }
    }
    for (const auto& entry : extra) {
        out.extra.push_back(entry.second);
    }
    std::sort(mod_folders.begin(), mod_folders.end(),
              [](const auto& a, const auto& b) { return a.filename().string() < b.filename().string(); });
    if (mod_folders.size() > MAX_MODS) {
        mod_folders.resize(MAX_MODS);
    }
    for (const auto& folder : mod_folders) {
        if (!only || only->count(folder.filename().string())) {
            out.mods.push_back(detail::read_mod(folder, out.title));
        }
    }
    return out;
}

inline Choices read_choices(const std::filesystem::path& addons_ini) {
    Choices out;
    for (const auto& line : detail::split(detail::read_all(addons_ini), '\n')) {
        const auto at = line.find('=');
        if (at == std::string::npos) {
            continue;
        }
        const auto key = line.substr(0, at), value = line.substr(at + 1);
        if (key == "update") {
            out.update = value != "0";
        } else if (key == "extra") {
            out.extra = value != "0";
        } else if (!key.compare(0, 7, "mod_on_")) {
            out.mods_on.insert(value);
        }
    }
    return out;
}

// Differences only: with nothing changed there is no file.
inline void write_choices(const std::filesystem::path& addons_ini, const Choices& choices) {
    if (choices.update && choices.extra && choices.mods_on.empty()) {
        ::unlink(addons_ini.c_str());
        return;
    }
    std::string text = "schema=1\n";
    text += choices.update ? "" : "update=0\n";
    text += choices.extra ? "" : "extra=0\n";
    int number = 0;
    for (const auto& name : choices.mods_on) {
        text += "mod_on_" + std::to_string(number++) + "=" + name + "\n";
    }
    detail::write_whole(addons_ini, text);
}

inline Set choose(const Addons& addons, const Choices& choices) {
    Set out;
    if (choices.update) {
        out.update = addons.update;
    }
    if (choices.extra) {
        out.extra = addons.extra;
    }
    for (const auto& mod : addons.mods) {
        if (mod.fault == Fault::None && choices.mods_on.count(mod.name)) {
            out.mods.push_back(mod);
        }
    }
    return out;
}

// Extra content is left out: adding it must not stand between the player and a save point.
inline std::string Set::fresh_id() const {
    if (!update && mods.empty()) {
        return "plain";
    }
    uint64_t hash = 0xcbf29ce484222325;
    const auto add = [&](const std::string& text) {
        for (const unsigned char c : text) {
            hash = (hash ^ c) * 0x100000001b3;
        }
    };
    if (update) {
        add("update " + detail::hex(update->title) + " " + std::to_string(update->version) + " " +
            std::to_string(update->size) + "\n");
    }
    for (const auto& mod : mods) {
        add("mod " + mod.name + "\n");
        detail::ModFiles files;
        detail::mod_files(mod.root, "", 1, files);
        for (const auto& [name, size] : files) {
            add(name + "\t" + std::to_string(size));
            add(detail::is_code(name) ? "\t" + detail::crc32_of(mod.root / name) + "\n" : "\n");
        }
    }
    return detail::hex(hash, false);
}

// The content file the engine reads; a save point made with it carries the same bytes.
inline std::string text(const Set& set, uint64_t title) {
    std::string out = "rgds-content\t1\ntitle\t" + detail::hex(title) + "\nid\t" + set.id() + "\n";
    const auto rest = [](const Cia& cia) {
        return std::to_string(cia.version) + "\t" + std::to_string(cia.size) + "\t" + cia.path.string() + "\n";
    };
    if (set.update) {
        out += "update\t" + rest(*set.update);
    }
    for (const auto& cia : set.extra) {
        out += "extra\t" + detail::hex(cia.title) + "\t" + rest(cia);
    }
    for (const auto& mod : set.mods) {
        out += "mod\t" + mod.name + "\t" + mod.root.string() + "\n";
    }
    return out;
}

inline std::optional<Set> parse(const std::string& text, uint64_t* title) {
    if (text.size() > MAX_TEXT || text.empty() || text.back() != '\n') {
        return std::nullopt;
    }
    const auto lines = detail::split(text.substr(0, text.size() - 1), '\n');
    std::optional<uint64_t> game;
    Set out;
    if (lines[0] != "rgds-content\t1") {
        return std::nullopt;
    }
    for (size_t i = 1; i < lines.size(); i++) {
        const auto f = detail::split(lines[i], '\t');
        if (f[0] == "title" && f.size() == 2) {
            game = detail::number(f[1], 16);
        } else if (f[0] == "id" && f.size() == 2) {
            out.recorded = f[1];
        } else if ((f[0] == "update" && f.size() == 4) || (f[0] == "extra" && f.size() == 5)) {
            const bool update = f[0] == "update";
            const size_t at = update ? 1 : 2;
            const auto own = update ? game : detail::number(f[1], 16);
            const auto version = detail::number(f[at]), size = detail::number(f[at + 1]);
            if (!own || !version || !size) {
                return std::nullopt;
            }
            Cia cia;
            cia.kind = update ? Kind::Update : Kind::Extra;
            cia.title = update ? uint64_t(UPDATE_HIGH) << 32 | static_cast<uint32_t>(*own) : *own;
            cia.version = static_cast<unsigned>(*version);
            cia.size = *size;
            cia.path = f[at + 2];
            if (update) {
                out.update = cia;
            } else {
                out.extra.push_back(cia);
            }
        } else if (f[0] == "mod" && f.size() == 3) {
            Mod mod;
            mod.name = f[1];
            mod.root = f[2];
            out.mods.push_back(mod);
        } else {
            return std::nullopt;
        }
    }
    if (!game || out.recorded.empty()) {
        return std::nullopt;
    }
    if (title) {
        *title = *game;
    }
    return out;
}

// The content text at the end of a save point made with updates, extra content or mods; nullopt: made without.
inline std::optional<std::string> state_text(const std::filesystem::path& state) {
    std::ifstream in(state, std::ios::binary | std::ios::ate);
    const auto size = static_cast<long long>(in.tellg());
    if (size < 12) {
        return std::nullopt;
    }
    const auto tail = detail::bytes(in, static_cast<uint64_t>(size - 12), 12);
    const auto length = static_cast<long long>(detail::le(tail, 0, 4));
    if (tail.compare(4, 8, "T3DSCONT") != 0 || length > static_cast<long long>(MAX_TEXT) || length > size - 12) {
        return std::nullopt;
    }
    return detail::bytes(in, static_cast<uint64_t>(size - 12 - length), static_cast<size_t>(length));
}

// "plain", the id, or "unknown" for a text this version cannot read.
inline std::string state_id(const std::filesystem::path& state) {
    const auto text = state_text(state);
    if (!text) {
        return "plain";
    }
    const auto set = parse(*text, nullptr);
    return set ? set->recorded : "unknown";
}

// Every file and folder is there and is the same one.
inline bool still_there(const Set& set) {
    const auto same = [](const Cia& cia) {
        const auto now = read_cia(cia.path);
        return now && now->fault == Fault::None && now->title == cia.title && now->version == cia.version &&
               now->size == cia.size;
    };
    if ((set.update && !same(*set.update)) || !std::all_of(set.extra.begin(), set.extra.end(), same)) {
        return false;
    }
    for (const auto& mod : set.mods) {
        if (!detail::real_dir(mod.root)) {
            return false;
        }
    }
    return set.id() == set.fresh_id();
}

// Would this save point be refused by a game started with the set, or miss extra content it was made with?
inline bool differs(const std::filesystem::path& state, const Set& set) {
    if (!detail::real_file(state)) {
        return false;
    }
    const auto text = state_text(state);
    if (!text) {
        return set.id() != "plain";
    }
    const auto made = parse(*text, nullptr);
    if (!made || made->recorded != set.id()) {
        return true;
    }
    return !std::all_of(made->extra.begin(), made->extra.end(), [&](const Cia& cia) {
        return std::any_of(set.extra.begin(), set.extra.end(), [&](const Cia& own) { return own.title == cia.title; });
    });
}

// The installed 3DS engine: a copy on the data partition goes before the system's. RGDS_3DS_ENGINE names one in tests.
inline std::optional<std::filesystem::path> engine_folder() {
    const char* own = std::getenv("RGDS_3DS_ENGINE");
    const auto folders =
        own && *own ? std::vector<std::string>{own}
                    : std::vector<std::string>{"/data/rgds/engines/tanuki3ds", "/usr/share/rgds/engines/tanuki3ds"};
    for (std::filesystem::path folder : folders) {
        std::error_code ec;
        if (std::filesystem::is_regular_file(folder / "run.sh", ec)) {
            return folder;
        }
    }
    return std::nullopt;
}

// What this engine can do: a line "<feature> 1" in its features file. An older engine has no such file.
inline bool engine_has(const std::filesystem::path& engine, const std::string& feature) {
    const auto lines = detail::split(detail::read_all(engine / "features"), '\n');
    return std::find(lines.begin(), lines.end(), feature + " 1") != lines.end();
}
} // namespace ctr_content
