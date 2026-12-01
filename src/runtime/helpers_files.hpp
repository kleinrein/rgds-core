#pragma once
// rgds-run files: runtime/files.py, the file manager's hands. Ported: copy, move, delete (to the trash), rename,
// mkdir, empty-trash, and peek for text files and zips. Extracting a zip and peeking at a picture (both need a
// decoder this binary does not carry) run files.py.
#include "common.hpp"

#include <set>
#include <time.h>

namespace rgds::run::helpers::files {

struct Refused : std::runtime_error {
    bool confirm;

    explicit Refused(const std::string& message, bool confirm_ = false)
        : std::runtime_error(message), confirm(confirm_) {}
};

// OSError: files.py shows its strerror.
struct OsFail : std::runtime_error {
    explicit OsFail(int code) : std::runtime_error(std::strerror(code)) {}

    explicit OsFail(const std::string& text) : std::runtime_error(text) {}
};

[[noreturn]] inline void fail_errno() {
    throw OsFail(errno);
}

inline const std::string ILLEGAL = "\\/:*?\"<>|";
inline const std::vector<std::string> SAVE_SUFFIXES = {".sav", ".srm", ".dss", ".dsv", ".eep",   ".fla", ".sra", ".mcr",
                                                       ".mcd", ".vmu", ".bcr", ".rtc", ".state", ".st0", ".st1", ".st2",
                                                       ".st3", ".st4", ".st5", ".st6", ".st7",   ".st8", ".st9"};
constexpr int TRASH_DAYS = 30;
constexpr size_t CHUNK = 1 << 20;
inline const std::vector<std::string> TEXTS = {".txt", ".md",  ".ini", ".cfg", ".json", ".xml", ".cue",  ".m3u", ".gdi",
                                               ".nfo", ".log", ".csv", ".tsv", ".sh",   ".yml", ".yaml", ".toml"};

inline bool contains(const std::vector<std::string>& list, const std::string& v) {
    return std::find(list.begin(), list.end(), v) != list.end();
}

// PurePath.name and .suffix on Python's normalised text
inline std::string name_of(const fs::path& p) {
    auto t = path_text(p);
    if (t == "/" || t == ".") {
        return "";
    }
    auto at = t.rfind('/');
    return at == std::string::npos ? t : t.substr(at + 1);
}

inline std::string suffix_of(const std::string& name) {
    auto i = name.rfind('.');
    if (i == std::string::npos || i == 0 || i == name.size() - 1) {
        return "";
    }
    return name.substr(i);
}

inline std::string stem_of(const std::string& name) {
    auto s = suffix_of(name);
    return name.substr(0, name.size() - s.size());
}

inline fs::path parent_of(const fs::path& p) {
    auto t = path_text(p);
    auto at = t.rfind('/');
    if (at == std::string::npos) {
        return ".";
    }
    if (at == 0) {
        return "/";
    }
    return t.substr(0, at);
}

inline bool exists_follow(const fs::path& p) {
    struct stat st{};
    return ::stat(p.c_str(), &st) == 0;
}

// files.human
inline std::string human(double count, bool whole = true) {
    const char* units[] = {"bytes", "KB", "MB", "GB", "TB"};
    for (int u = 0; u < 5; u++) {
        if (count < 1024 || u == 4) {
            if (u == 0) {
                if (whole) {
                    return std::to_string((long long)count) + " bytes";
                }
                return python_float(count) + " bytes";
            }
            return fixed1(count) + " " + units[u];
        }
        count /= 1024;
        whole = false;
    }
    return "";
}

class Status {
public:
    std::optional<fs::path> path;
    OrderedMap fields;
    double written = 0;

    Status(std::optional<fs::path> p, const std::string& task) : path(std::move(p)) {
        fields.items = {{"state", "busy"}, {"task", task},  {"done", "0"},    {"total", "0"},
                        {"current", ""},   {"message", ""}, {"confirm", "0"}, {"result", ""}};
    }

    long long done() const { return parse_int(fields.get("done")).value_or(0); }

    void publish(const OrderedFields& values, bool force = false) {
        for (auto& [k, v] : values) {
            fields.set(k, v);
        }
        if (!path) {
            return;
        }
        auto now = monotonic();
        if (force || now - written >= 0.2) {
            written = now;
            write_fields(*path, fields.items, false);
        }
    }
};

// files.check_name
inline std::string check_name(const std::string& raw) {
    auto name = strip(raw);
    if (name.empty() || name == "." || name == "..") {
        throw Refused("Type a name.");
    }
    std::set<unsigned char> bad;
    for (unsigned char c : name) {
        if (ILLEGAL.find(char(c)) != std::string::npos || c < 32) {
            bad.insert(c);
        }
    }
    if (!bad.empty()) {
        std::vector<std::string> shown;
        for (auto c : bad) {
            if (c >= 32) {
                shown.push_back(c == ' ' ? "space" : std::string(1, char(c)));
            }
        }
        if (!shown.empty()) {
            throw Refused("A name cannot have " + join(shown, " ") + " in it.");
        }
        throw Refused("A name cannot have control characters.");
    }
    if (ends_with(name, ".")) {
        throw Refused("A name cannot end with a dot.");
    }
    if (name.size() > 255) {
        throw Refused("That name is too long.");
    }
    return name;
}

inline bool is_inside(const fs::path& path, const fs::path& folder) {
    return is_relative_to(resolve(path), resolve(folder));
}

inline fs::path trash_root(const fs::path& data) {
    return device_root(data) / "trash";
}

// Path.rglob('*'): every entry below, without following links to folders.
inline void walk(const fs::path& folder, const std::function<bool(const fs::path&)>& visit) {
    DIR* d = ::opendir(folder.c_str());
    if (!d) {
        return;
    }
    std::vector<std::string> names;
    while (auto* e = ::readdir(d)) {
        std::string n = e->d_name;
        if (n != "." && n != "..") {
            names.push_back(n);
        }
    }
    ::closedir(d);
    for (auto& n : names) {
        auto p = folder / n;
        if (!visit(p)) {
            return;
        }
        struct stat st{};
        if (::lstat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) {
            walk(p, visit);
        }
    }
}

inline std::string sensitive(const fs::path& path, const fs::path& data) {
    if (is_inside(path, trash_root(data))) {
        return "";
    }
    if (is_inside(path, device_root(data))) {
        return "This is in the RG DS system folder, where saves and settings live.";
    }
    if (is_file(path) && contains(SAVE_SUFFIXES, lower(suffix_of(name_of(path))))) {
        return "This is a save file.";
    }
    if (is_dir(path)) {
        bool found = false;
        walk(path, [&](const fs::path& inner) {
            found = contains(SAVE_SUFFIXES, lower(suffix_of(inner.filename().string())));
            return !found;
        });
        if (found) {
            return "This folder has saves in it.";
        }
    }
    return "";
}

inline void guard(const std::vector<fs::path>& paths, const fs::path& data, bool confirmed, const std::string& verb) {
    if (confirmed) {
        return;
    }
    for (auto& path : paths) {
        auto why = sensitive(path, data);
        if (!why.empty()) {
            throw Refused(why + " " + verb + " it anyway?", true);
        }
    }
}

inline fs::path free_name(const fs::path& folder, const std::string& name) {
    auto target = folder / name;
    if (!exists_follow(target)) {
        return target;
    }
    std::string stem = name, suffix;
    if (!is_dir(target) && !suffix_of(name).empty()) {
        suffix = suffix_of(name);
        stem = stem_of(name);
    }
    for (int number = 2; number < 10000; number++) {
        auto candidate = folder / (stem + " (" + std::to_string(number) + ")" + suffix);
        if (!exists_follow(candidate)) {
            return candidate;
        }
    }
    throw Refused("There are too many copies of " + name + " already.");
}

inline unsigned long long size_of_path(const fs::path& path) {
    struct stat st{};
    if (is_file(path)) {
        if (::stat(path.c_str(), &st) != 0) {
            fail_errno();
        }
        return (unsigned long long)st.st_size;
    }
    unsigned long long total = 0;
    walk(path, [&](const fs::path& p) {
        struct stat s{};
        if (::stat(p.c_str(), &s) == 0 && S_ISREG(s.st_mode)) {
            total += (unsigned long long)s.st_size;
        }
        return true;
    });
    return total;
}

inline void remove_tree(const fs::path& path) {
    std::error_code ec;
    if (is_link(path)) {
        throw OsFail("Cannot call rmtree on a symbolic link");
    }
    fs::remove_all(path, ec);
    if (ec) {
        throw OsFail(ec.value());
    }
}

inline void remove_any(const fs::path& path) {
    if (is_dir(path)) {
        remove_tree(path);
    } else if (::unlink(path.c_str()) != 0) {
        fail_errno();
    }
}

inline void copy_file(const fs::path& source, const fs::path& target, Status& status) {
    auto pending = target.parent_path() / (target.filename().string() + ".part");
    int in = ::open(source.c_str(), O_RDONLY);
    if (in < 0) {
        fail_errno();
    }
    int out = ::open(pending.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (out < 0) {
        int code = errno;
        ::close(in);
        throw OsFail(code);
    }
    std::vector<char> block(CHUNK);
    while (true) {
        auto n = ::read(in, block.data(), block.size());
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n < 0) {
            int code = errno;
            ::close(in);
            ::close(out);
            throw OsFail(code);
        }
        if (n == 0) {
            break;
        }
        size_t done = 0;
        while (done < size_t(n)) {
            auto w = ::write(out, block.data() + done, size_t(n) - done);
            if (w < 0 && errno == EINTR) {
                continue;
            }
            if (w < 0) {
                int code = errno;
                ::close(in);
                ::close(out);
                throw OsFail(code);
            }
            done += size_t(w);
        }
        status.publish({{"done", std::to_string(status.done() + n)}});
    }
    ::close(in);
    ::fsync(out);
    ::close(out);
    if (::rename(pending.c_str(), target.c_str()) != 0) {
        fail_errno();
    }
    struct stat st{};
    if (::stat(source.c_str(), &st) == 0) { // shutil.copystat, best effort
        struct timespec times[2];
#ifdef __APPLE__
        times[0] = st.st_atimespec;
        times[1] = st.st_mtimespec;
#else
        times[0] = st.st_atim;
        times[1] = st.st_mtim;
#endif
        ::utimensat(AT_FDCWD, target.c_str(), times, 0);
        ::chmod(target.c_str(), st.st_mode & 07777);
    }
}

inline void copy_tree(const fs::path& source, const fs::path& target, Status& status) {
    if (is_dir(source)) {
        if (::mkdir(target.c_str(), 0777) != 0) {
            fail_errno();
        }
        std::vector<std::string> names;
        if (DIR* d = ::opendir(source.c_str())) {
            while (auto* e = ::readdir(d)) {
                std::string n = e->d_name;
                if (n != "." && n != "..") {
                    names.push_back(n);
                }
            }
            ::closedir(d);
        } else {
            fail_errno();
        }
        std::sort(names.begin(), names.end());
        for (auto& n : names) {
            copy_tree(source / n, target / n, status);
        }
    } else {
        status.publish({{"current", source.filename().string()}});
        copy_file(source, target, status);
    }
}

inline unsigned long long free_bytes(const fs::path& folder) {
    struct statvfs st{};
    if (::statvfs(folder.c_str(), &st) != 0) {
        fail_errno();
    }
    return (unsigned long long)st.f_bavail * st.f_frsize;
}

inline std::vector<fs::path> transfer(const std::vector<fs::path>& sources, const fs::path& folder,
                                      const fs::path& data, bool move, bool confirmed, Status& status) {
    if (!is_dir(folder)) {
        throw Refused("That folder is not there any more.");
    }
    for (auto& source : sources) {
        if (!exists_follow(source)) {
            throw Refused(name_of(source) + " is not there any more.");
        }
        if (is_dir(source) && is_inside(folder, source)) {
            throw Refused(name_of(source) + " cannot go inside itself.");
        }
    }
    if (move) {
        guard(sources, data, confirmed, "Move");
    }
    unsigned long long total = 0;
    for (auto& s : sources) {
        total += size_of_path(s);
    }
    auto free = free_bytes(folder);
    bool same_disk = move;
    if (move) {
        struct stat f{};
        if (::stat(folder.c_str(), &f) != 0) {
            fail_errno();
        }
        for (auto& s : sources) {
            struct stat st{};
            if (::stat(s.c_str(), &st) != 0) {
                fail_errno();
            }
            if (st.st_dev != f.st_dev) {
                same_disk = false;
            }
        }
    }
    if (!same_disk && total > free) {
        throw Refused("Not enough space: this needs " + human(double(total)) + ", " + human(double(free)) +
                      " is free.");
    }
    status.publish({{"total", std::to_string(total)}}, true);
    std::vector<fs::path> placed;
    for (auto& source : sources) {
        if (move && resolve(parent_of(source)) == resolve(folder)) {
            placed.push_back(source);
            continue;
        }
        auto target = free_name(folder, name_of(source));
        if (same_disk) {
            if (::rename(source.c_str(), target.c_str()) != 0) {
                fail_errno();
            }
            status.publish({{"done", std::to_string(status.done() + (long long)size_of_path(target))}});
        } else {
            copy_tree(source, target, status);
            if (move) {
                remove_any(source);
            }
        }
        placed.push_back(target);
    }
    return placed;
}

inline int purge_trash(const fs::path& data, int days = TRASH_DAYS) {
    auto root = trash_root(data);
    if (!is_dir(root)) {
        return 0;
    }
    double now = wall_time();
    int removed = 0;
    std::vector<std::string> names;
    if (DIR* d = ::opendir(root.c_str())) {
        while (auto* e = ::readdir(d)) {
            std::string n = e->d_name;
            if (n != "." && n != "..") {
                names.push_back(n);
            }
        }
        ::closedir(d);
    } else {
        fail_errno();
    }
    for (auto& n : names) {
        auto batch = root / n;
        struct stat st{};
        if (::stat(batch.c_str(), &st) != 0) {
            continue;
        }
        bool old = now - mtime_seconds(batch) > days * 86400.0;
        if (days == 0 || old) {
            if (is_dir(batch)) {
                if (!is_link(batch)) {
                    std::error_code ec;
                    fs::remove_all(batch, ec); // ignore_errors=True
                }
            } else {
                ::unlink(batch.c_str());
            }
            removed++;
        }
    }
    return removed;
}

inline void remove_trashed(const fs::path& path) {
    if (is_dir(path)) {
        remove_tree(path);
    } else if (::unlink(path.c_str()) != 0) {
        fail_errno();
    }
}

inline long long delete_paths(const std::vector<fs::path>& paths, const fs::path& data, bool confirmed,
                              Status& status) {
    for (auto& path : paths) {
        if (!exists_follow(path) && !is_link(path)) {
            throw Refused(name_of(path) + " is not there any more.");
        }
    }
    guard(paths, data, confirmed, "Delete");
    purge_trash(data);
    char stamp[32];
    time_t now = ::time(nullptr);
    struct tm local{};
    ::localtime_r(&now, &local);
    std::strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &local);
    auto batch = trash_root(data) / stamp;
    status.publish({{"total", std::to_string(paths.size())}}, true);
    long long count = 0;
    for (auto& path : paths) {
        count++;
        if (is_inside(path, trash_root(data))) {
            remove_trashed(path);
        } else {
            make_dirs(batch);
            auto target = free_name(batch, name_of(path));
            if (::rename(path.c_str(), target.c_str()) != 0) {
                remove_trashed(path); // another card: it goes now
            } else {
                std::ofstream index(batch / ".from.tsv", std::ios::app | std::ios::binary);
                index << target.filename().string() << '\t' << path_text(path) << '\n';
            }
        }
        status.publish({{"done", std::to_string(count)}, {"current", name_of(path)}});
    }
    return (long long)paths.size();
}

inline fs::path rename_path(fs::path path, const std::string& raw, const fs::path& data, bool confirmed) {
    auto name = check_name(raw);
    if (!exists_follow(path)) {
        throw Refused(name_of(path) + " is not there any more.");
    }
    if (name == name_of(path)) {
        return path;
    }
    auto target = parent_of(path) / name;
    if (exists_follow(target) && lower(name) != lower(name_of(path))) {
        throw Refused("There is already something called " + name + " here.");
    }
    guard({path}, data, confirmed, "Rename");
    if (lower(name) == lower(name_of(path))) {
        // exFAT ignores case: go through a temporary name so "zelda.gba" can become "Zelda.gba".
        auto step = free_name(parent_of(path), ".rename-" + name);
        if (::rename(path.c_str(), step.c_str()) != 0) {
            fail_errno();
        }
        path = step;
    }
    if (::rename(path.c_str(), target.c_str()) != 0) {
        fail_errno();
    }
    return target;
}

inline fs::path make_folder(const fs::path& parent, const std::string& raw) {
    auto name = check_name(raw);
    auto target = parent / name;
    if (exists_follow(target)) {
        throw Refused("There is already something called " + name + " here.");
    }
    if (::mkdir(target.c_str(), 0777) != 0) {
        fail_errno();
    }
    return target;
}

// ---- peek ---------------------------------------------------------------------------------------------------------

// str.splitlines on decoded text: \n \r \r\n \v \f \x1c \x1d \x1e \x85
inline std::vector<std::string> python_splitlines(const std::string& t) {
    std::vector<std::string> lines;
    std::string line;
    size_t i = 0;
    bool open = false;
    while (i < t.size()) {
        unsigned char c = static_cast<unsigned char>(t[i]);
        size_t len = 0;
        if (c == '\n' || c == '\v' || c == '\f' || c == 0x1c || c == 0x1d || c == 0x1e) {
            len = 1;
        } else if (c == '\r') {
            len = (i + 1 < t.size() && t[i + 1] == '\n') ? 2 : 1;
        } else if (c == 0xc2 && i + 1 < t.size() && static_cast<unsigned char>(t[i + 1]) == 0x85) {
            len = 2;
        } else if (c == 0xe2 && i + 2 < t.size() && static_cast<unsigned char>(t[i + 1]) == 0x80 &&
                   (static_cast<unsigned char>(t[i + 2]) == 0xa8 || static_cast<unsigned char>(t[i + 2]) == 0xa9)) {
            len = 3;
        }
        if (len) {
            lines.push_back(line);
            line.clear();
            open = false;
            i += len;
        } else {
            line += t[i++];
            open = true;
        }
    }
    if (open) {
        lines.push_back(line);
    }
    return lines;
}

// The first n code points of UTF-8 text.
inline std::string first_chars(const std::string& s, size_t n) {
    size_t i = 0, count = 0;
    while (i < s.size() && count < n) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        i += c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : 4;
        count++;
    }
    return s.substr(0, std::min(i, s.size()));
}

inline std::string cp437(const std::string& bytes) {
    static const uint16_t high[128] = {
        0x00c7, 0x00fc, 0x00e9, 0x00e2, 0x00e4, 0x00e0, 0x00e5, 0x00e7, 0x00ea, 0x00eb, 0x00e8, 0x00ef, 0x00ee,
        0x00ec, 0x00c4, 0x00c5, 0x00c9, 0x00e6, 0x00c6, 0x00f4, 0x00f6, 0x00f2, 0x00fb, 0x00f9, 0x00ff, 0x00d6,
        0x00dc, 0x00a2, 0x00a3, 0x00a5, 0x20a7, 0x0192, 0x00e1, 0x00ed, 0x00f3, 0x00fa, 0x00f1, 0x00d1, 0x00aa,
        0x00ba, 0x00bf, 0x2310, 0x00ac, 0x00bd, 0x00bc, 0x00a1, 0x00ab, 0x00bb, 0x2591, 0x2592, 0x2593, 0x2502,
        0x2524, 0x2561, 0x2562, 0x2556, 0x2555, 0x2563, 0x2551, 0x2557, 0x255d, 0x255c, 0x255b, 0x2510, 0x2514,
        0x2534, 0x252c, 0x251c, 0x2500, 0x253c, 0x255e, 0x255f, 0x255a, 0x2554, 0x2569, 0x2566, 0x2560, 0x2550,
        0x256c, 0x2567, 0x2568, 0x2564, 0x2565, 0x2559, 0x2558, 0x2552, 0x2553, 0x256b, 0x256a, 0x2518, 0x250c,
        0x2588, 0x2584, 0x258c, 0x2590, 0x2580, 0x03b1, 0x00df, 0x0393, 0x03c0, 0x03a3, 0x03c3, 0x00b5, 0x03c4,
        0x03a6, 0x0398, 0x03a9, 0x03b4, 0x221e, 0x03c6, 0x03b5, 0x2229, 0x2261, 0x00b1, 0x2265, 0x2264, 0x2320,
        0x2321, 0x00f7, 0x2248, 0x00b0, 0x2219, 0x00b7, 0x221a, 0x207f, 0x00b2, 0x25a0, 0x00a0};
    std::string out;
    for (unsigned char c : bytes) {
        uint32_t cp = c < 0x80 ? c : high[c - 0x80];
        if (cp < 0x80) {
            out += char(cp);
        } else if (cp < 0x800) {
            out += char(0xc0 | (cp >> 6));
            out += char(0x80 | (cp & 0x3f));
        } else {
            out += char(0xe0 | (cp >> 12));
            out += char(0x80 | ((cp >> 6) & 0x3f));
            out += char(0x80 | (cp & 0x3f));
        }
    }
    return out;
}

struct ZipEntry {
    std::string name;
    unsigned long long size = 0;
};

// The central directory, as zipfile.ZipFile reads it (names, uncompressed sizes; zip64 aware). Throws on a bad zip.
inline std::vector<ZipEntry> zip_listing(const fs::path& path) {
    auto content = read_file(path);
    if (!content) {
        throw std::runtime_error("unreadable");
    }
    const std::string& z = *content;
    auto u16 = [&](size_t o) {
        return uint32_t(uint8_t(z.at(o))) | uint32_t(uint8_t(z.at(o + 1))) << 8;
    };
    auto u32 = [&](size_t o) {
        return u16(o) | u16(o + 2) << 16;
    };
    auto u64 = [&](size_t o) {
        return uint64_t(u32(o)) | uint64_t(u32(o + 4)) << 32;
    };
    if (z.size() < 22) {
        throw std::runtime_error("not a zip");
    }
    size_t end = std::string::npos;
    for (size_t i = z.size() - 22 + 1; i-- > 0 && z.size() - i <= 22 + 65535;) {
        if (z.compare(i, 4, "PK\x05\x06") == 0) {
            end = i;
            break;
        }
    }
    if (end == std::string::npos) {
        throw std::runtime_error("not a zip");
    }
    uint64_t count = u16(end + 10), dir_size = u32(end + 12), dir_offset = u32(end + 16);
    // zip64 end-of-central-directory locator just before
    if (end >= 20 && z.compare(end - 20, 4, "PK\x06\x07") == 0) {
        uint64_t record = u64(end - 20 + 8);
        if (record + 56 <= z.size() && z.compare(record, 4, "PK\x06\x06") == 0) {
            count = u64(record + 32);
            dir_size = u64(record + 40);
            dir_offset = u64(record + 48);
            end = record;
        }
    }
    // zipfile allows data before the archive (self-extractors): the directory sits right before its end record
    uint64_t concat = end - dir_size - dir_offset;
    size_t at = size_t(dir_offset + concat);
    std::vector<ZipEntry> entries;
    while (at + 46 <= end) {
        if (z.compare(at, 4, "PK\x01\x02") != 0) {
            throw std::runtime_error("bad directory");
        }
        uint32_t flags = u16(at + 8);
        uint64_t size = u32(at + 24);
        uint32_t name_len = u16(at + 28), extra_len = u16(at + 30), comment_len = u16(at + 32);
        std::string raw = z.substr(at + 46, name_len);
        std::string extra = z.substr(at + 46 + name_len, extra_len);
        if (size == 0xffffffffu) {
            for (size_t e = 0; e + 4 <= extra.size();) {
                uint32_t id = uint32_t(uint8_t(extra[e])) | uint32_t(uint8_t(extra[e + 1])) << 8;
                uint32_t len = uint32_t(uint8_t(extra[e + 2])) | uint32_t(uint8_t(extra[e + 3])) << 8;
                if (id == 1 && len >= 8) {
                    size = 0;
                    for (int b = 7; b >= 0; b--) {
                        size = size << 8 | uint8_t(extra[e + 4 + b]);
                    }
                    break;
                }
                e += 4 + len;
            }
        }
        if ((flags & 0x800) && !valid_utf8(raw)) {
            throw std::runtime_error("bad name"); // strict utf-8, as zipfile
        }
        std::string name = (flags & 0x800) ? raw : cp437(raw);
        auto nul = name.find('\0');
        if (nul != std::string::npos) {
            name = name.substr(0, nul);
        }
        entries.push_back({name, size});
        at += 46 + name_len + extra_len + comment_len;
    }
    (void)count;
    return entries;
}

inline void peek(const fs::path& path, const fs::path& out) {
    std::vector<std::string> lines;
    auto suffix = lower(suffix_of(name_of(path)));
    try {
        if (suffix == ".zip") {
            std::vector<ZipEntry> names;
            for (auto& e : zip_listing(path)) {
                if (!ends_with(e.name, "/") && !starts_with(e.name, "__MACOSX/")) {
                    names.push_back(e);
                }
            }
            unsigned long long total = 0;
            for (auto& e : names) {
                total += e.size;
            }
            lines.push_back(std::to_string(names.size()) + " files, " + human(double(total)) + " unpacked");
            for (size_t i = 0; i < names.size() && i < 11; i++) {
                lines.push_back(names[i].name + "  " + human(double(names[i].size)));
            }
        } else if (contains(TEXTS, suffix)) {
            std::ifstream in(path, std::ios::binary);
            if (!in) {
                throw std::runtime_error("unreadable");
            }
            std::string head(2048, '\0');
            in.read(head.data(), 2048);
            head.resize(size_t(in.gcount()));
            if (head.find('\0') == std::string::npos) {
                auto all = python_splitlines(device::utf8_replace(head));
                lines.assign(all.begin(), all.begin() + std::min<size_t>(12, all.size()));
            }
        }
    } catch (const std::exception&) {
        lines.clear(); // a file that does not decode just has no preview
    }
    make_dirs(out.parent_path().empty() ? fs::path(".") : out.parent_path());
    auto bitmap = fs::path(out).replace_extension(".bmp");
    ::unlink(bitmap.c_str());
    auto text = fs::path(out).replace_extension(".txt");
    auto pending = text.parent_path() / (text.filename().string() + ".pending");
    // The first line names the file, whole, so the launcher can tell a stale preview from the one it asked for.
    std::string content = path_text(path) + "\n";
    for (auto& line : lines) {
        content += first_chars(line, 120) + "\n";
    }
    write_then_replace(pending, text, content);
}

inline int main(int argc, char** argv) {
    std::optional<fs::path> data, status_path;
    bool confirmed = false;
    int i = 2;
    auto take = [&](std::string& arg, const std::string& name) -> std::optional<std::string> {
        if (starts_with(arg, name + "=")) {
            return arg.substr(name.size() + 1);
        }
        if (arg == name && i + 1 < argc) {
            return std::string(argv[++i]);
        }
        return std::nullopt;
    };
    std::string command;
    for (; i < argc; i++) {
        std::string arg = argv[i];
        if (arg == "--data" || starts_with(arg, "--data=")) {
            auto v = take(arg, "--data");
            if (!v) {
                throw Fallback("--data");
            }
            data = *v;
        } else if (arg == "--status" || starts_with(arg, "--status=")) {
            auto v = take(arg, "--status");
            if (!v) {
                throw Fallback("--status");
            }
            status_path = *v;
        } else if (arg == "--confirmed") {
            confirmed = true;
        } else if (!starts_with(arg, "-")) {
            command = arg;
            i++;
            break;
        } else {
            throw Fallback(arg);
        }
    }
    if (!data || command.empty()) {
        throw Fallback("usage");
    }
    // the command's own arguments
    std::vector<std::string> positional;
    std::optional<std::string> to, out;
    for (; i < argc; i++) {
        std::string arg = argv[i];
        if (arg == "--to" || starts_with(arg, "--to=")) {
            auto v = take(arg, "--to");
            if (!v) {
                throw Fallback("--to");
            }
            to = *v;
        } else if (arg == "--out" || starts_with(arg, "--out=")) {
            auto v = take(arg, "--out");
            if (!v) {
                throw Fallback("--out");
            }
            out = *v;
        } else if (arg == "--") {
            for (i++; i < argc; i++) {
                positional.push_back(argv[i]);
            }
        } else if (starts_with(arg, "-") && arg.size() > 1) {
            throw Fallback(arg);
        } else {
            positional.push_back(arg);
        }
    }
    auto paths = [&]() {
        std::vector<fs::path> list;
        for (auto& p : positional) {
            list.emplace_back(path_text(p));
        }
        return list;
    };
    bool transfer_command = command == "copy" || command == "move";
    if (transfer_command) {
        if (positional.empty() || !to || out) {
            throw Fallback("usage");
        }
    } else if (command == "delete") {
        if (positional.empty() || to || out) {
            throw Fallback("usage");
        }
    } else if (command == "rename" || command == "mkdir") {
        if (positional.size() != 2 || to || out) {
            throw Fallback("usage");
        }
    } else if (command == "empty-trash") {
        if (!positional.empty() || to || out) {
            throw Fallback("usage");
        }
    } else if (command == "peek") {
        if (positional.size() != 1 || !out || to) {
            throw Fallback("usage");
        }
        auto suffix = lower(suffix_of(name_of(positional[0])));
        if (suffix == ".png" || suffix == ".bmp") {
            throw Fallback("picture");
        }
        peek(path_text(positional[0]), path_text(*out));
        return 0;
    } else {
        throw Fallback("command " + command); // extract, or something new
    }
    fs::path data_path = path_text(*data);
    Status status(status_path ? std::optional<fs::path>(path_text(*status_path)) : std::nullopt, command);
    status.publish({}, true);
    std::string result;
    try {
        if (transfer_command) {
            auto placed = transfer(paths(), path_text(*to), data_path, command == "move", confirmed, status);
            result = placed.empty() ? "" : path_text(placed[0]);
        } else if (command == "delete") {
            delete_paths(paths(), data_path, confirmed, status);
        } else if (command == "rename") {
            result = path_text(rename_path(path_text(positional[0]), positional[1], data_path, confirmed));
        } else if (command == "mkdir") {
            result = path_text(make_folder(path_text(positional[0]), positional[1]));
        } else {
            purge_trash(data_path, 0);
        }
    } catch (const Refused& refused) {
        status.publish({{"state", refused.confirm ? "confirm" : "error"},
                        {"message", refused.what()},
                        {"confirm", refused.confirm ? "1" : "0"}},
                       true);
        return refused.confirm ? 3 : 1;
    } catch (const OsFail& error) {
        status.publish({{"state", "error"}, {"message", std::string("That did not work: ") + error.what() + "."}},
                       true);
        return 1;
    } catch (const OsError& error) {
        status.publish(
            {{"state", "error"}, {"message", std::string("That did not work: ") + std::strerror(error.code) + "."}},
            true);
        return 1;
    }
    status.publish({{"state", "done"}, {"done", status.fields.get("total")}, {"result", result}}, true);
    return 0;
}

} // namespace rgds::run::helpers::files
