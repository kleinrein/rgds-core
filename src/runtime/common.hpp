#pragma once
// rgds-run's foundation (docs/ARCHITECTURE.md#game-runner): the small pieces every part of the runtime shares, each a
// port of the Python function named beside it so the two read and write the same files the same way while both exist.
// POSIX only (Linux on the handheld, macOS for the host tests); no SDL, no third-party libraries.
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <poll.h>
#include <signal.h>
#include <sstream>
#include <stdexcept>
#include <string>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <system_error>
#include <unistd.h>
#include <utility>
#include <variant>
#include <vector>

extern char** environ;

namespace rgds::run {
namespace fs = std::filesystem;

// ---- errors: the Python exception classes the launch path tells apart --------------------------------------------

// ValueError: a refused launch (exit 1, the message on stderr).
struct LaunchError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// profiles.ProfileError (a ValueError).
struct ProfileError : LaunchError {
    using LaunchError::LaunchError;
};

// OSError with its errno (EROFS exits 78).
struct OsError : std::runtime_error {
    int code;

    OsError(int code, const std::string& what) : std::runtime_error(what), code(code) {}
};

// Something this build of rgds-run does not do (a zip format it cannot read): the launch is refused, with words for the
// player where run_main.cpp has them.
struct Unsupported : std::runtime_error {
    using std::runtime_error::runtime_error;
};

[[noreturn]] inline void throw_errno(const std::string& what, int code = errno) {
    throw OsError(code, "[Errno " + std::to_string(code) + "] " + std::strerror(code) + ": '" + what + "'");
}

// ---- strings -----------------------------------------------------------------------------------------------------

inline bool starts_with(const std::string& s, const std::string& prefix) {
    return s.size() >= prefix.size() && s.compare(0, prefix.size(), prefix) == 0;
}

inline bool ends_with(const std::string& s, const std::string& suffix) {
    return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

// str.strip() for ASCII whitespace (what the files here hold).
inline std::string strip(const std::string& s) {
    const char* space = " \t\n\r\f\v";
    auto a = s.find_first_not_of(space);
    if (a == std::string::npos) {
        return "";
    }
    auto b = s.find_last_not_of(space);
    return s.substr(a, b - a + 1);
}

inline std::string lower(std::string s) {
    for (auto& c : s) {
        c = char(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

// str.isdigit() for ASCII (no sign, not empty).
inline bool is_digits(const std::string& s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), [](unsigned char c) { return c >= '0' && c <= '9'; });
}

// int(s) as Python reads it: optional sign, surrounding whitespace, underscores between digits not accepted here.
inline std::optional<long long> parse_int(const std::string& text) {
    auto s = strip(text);
    if (s.empty()) {
        return std::nullopt;
    }
    size_t i = 0;
    bool negative = false;
    if (s[0] == '+' || s[0] == '-') {
        negative = s[0] == '-';
        i = 1;
    }
    if (i >= s.size()) {
        return std::nullopt;
    }
    long long value = 0;
    for (; i < s.size(); i++) {
        if (s[i] < '0' || s[i] > '9') {
            return std::nullopt;
        }
        value = value * 10 + (s[i] - '0');
    }
    return negative ? -value : value;
}

inline std::optional<double> parse_float(const std::string& text) {
    auto s = strip(text);
    if (s.empty()) {
        return std::nullopt;
    }
    char* end = nullptr;
    errno = 0;
    double v = std::strtod(s.c_str(), &end);
    if (end != s.c_str() + s.size()) {
        return std::nullopt;
    }
    return v;
}

inline std::vector<std::string> split(const std::string& s, char sep) {
    std::vector<std::string> parts;
    size_t start = 0;
    while (true) {
        auto at = s.find(sep, start);
        parts.push_back(s.substr(start, at == std::string::npos ? std::string::npos : at - start));
        if (at == std::string::npos) {
            break;
        }
        start = at + 1;
    }
    return parts;
}

inline std::string join(const std::vector<std::string>& parts, const std::string& sep) {
    std::string out;
    for (size_t i = 0; i < parts.size(); i++) {
        out += (i ? sep : "") + parts[i];
    }
    return out;
}

// str.splitlines() for the separators our files use (\n, \r\n, \r).
inline std::vector<std::string> split_lines(const std::string& text) {
    std::vector<std::string> lines;
    std::string line;
    for (size_t i = 0; i < text.size(); i++) {
        char c = text[i];
        if (c == '\n' || c == '\r') {
            lines.push_back(line);
            line.clear();
            if (c == '\r' && i + 1 < text.size() && text[i + 1] == '\n') {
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

// Python's read_text() raises UnicodeError on bytes that are not UTF-8; callers treat that like a missing file.
inline bool valid_utf8(const std::string& s) {
    size_t i = 0;
    while (i < s.size()) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        int n = c < 0x80 ? 0 : (c >> 5) == 6 ? 1 : (c >> 4) == 14 ? 2 : (c >> 3) == 30 ? 3 : -1;
        if (n < 0 || (n == 1 && c < 0xc2) || i + size_t(n) >= s.size() + (n == 0 ? 1 : 0)) {
            return false;
        }
        for (int k = 1; k <= n; k++) {
            if ((static_cast<unsigned char>(s[i + k]) >> 6) != 2) {
                return false;
            }
        }
        i += size_t(n) + 1;
    }
    return true;
}

// ---- files -------------------------------------------------------------------------------------------------------

inline std::optional<std::string> read_file(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    std::ostringstream out;
    out << in.rdbuf();
    if (in.bad()) {
        return std::nullopt;
    }
    return out.str();
}

// Path.read_text(): None on OSError or UnicodeError.
inline std::optional<std::string> read_text(const fs::path& path) {
    auto content = read_file(path);
    if (!content || !valid_utf8(*content)) {
        return std::nullopt;
    }
    return content;
}

inline bool is_file(const fs::path& p) {
    struct stat st{};
    return ::stat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

inline bool is_dir(const fs::path& p) {
    struct stat st{};
    return ::stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

inline bool path_exists(const fs::path& p) {
    struct stat st{};
    return ::stat(p.c_str(), &st) == 0;
}

inline bool is_link(const fs::path& p) {
    struct stat st{};
    return ::lstat(p.c_str(), &st) == 0 && S_ISLNK(st.st_mode);
}

inline long long size_of(const fs::path& p) {
    struct stat st{};
    return ::stat(p.c_str(), &st) == 0 ? (long long)st.st_size : -1;
}

inline long long mtime_ns(const fs::path& p) {
    struct stat st{};
    if (::stat(p.c_str(), &st) != 0) {
        return -1;
    }
#ifdef __APPLE__
    return (long long)st.st_mtimespec.tv_sec * 1000000000LL + st.st_mtimespec.tv_nsec;
#else
    return (long long)st.st_mtim.tv_sec * 1000000000LL + st.st_mtim.tv_nsec;
#endif
}

inline double mtime_seconds(const fs::path& p) {
    return mtime_ns(p) / 1e9;
}

// mkdir(parents=True, exist_ok=True); throws OsError like Python.
inline void make_dirs(const fs::path& p) {
    std::error_code ec;
    fs::create_directories(p, ec);
    if (ec && !is_dir(p)) {
        throw OsError(ec.value(),
                      "[Errno " + std::to_string(ec.value()) + "] " + ec.message() + ": '" + p.string() + "'");
    }
}

inline void unlink_missing_ok(const fs::path& p) {
    if (::unlink(p.c_str()) != 0 && errno != ENOENT) {
        throw_errno(p.string());
    }
}

inline bool unlink_quiet(const fs::path& p) {
    return ::unlink(p.c_str()) == 0;
}

inline void replace_file(const fs::path& from, const fs::path& to) {
    if (::rename(from.c_str(), to.c_str()) != 0) {
        throw_errno(from.string());
    }
}

inline void fsync_dir(const fs::path& dir) {
    int fd = ::open(dir.c_str(), O_RDONLY);
    if (fd >= 0) {
        ::fsync(fd);
        ::close(fd);
    }
}

// tempfile.mkstemp(prefix=..., dir=folder) + write + optional fsync + os.replace; the pending file never stays behind.
inline void atomic_write(const fs::path& path, const std::string& content, bool durable = true,
                         const std::string& prefix = ".pending-") {
    make_dirs(path.parent_path().empty() ? fs::path(".") : path.parent_path());
    std::string templ =
        ((path.parent_path().empty() ? fs::path(".") : path.parent_path()) / (prefix + "XXXXXX")).string();
    std::vector<char> name(templ.begin(), templ.end());
    name.push_back('\0');
    int fd = ::mkstemp(name.data());
    if (fd < 0) {
        throw_errno(templ);
    }
    std::string pending(name.data());
    size_t done = 0;
    while (done < content.size()) {
        auto n = ::write(fd, content.data() + done, content.size() - done);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            int code = errno;
            ::close(fd);
            ::unlink(pending.c_str());
            throw_errno(pending, code);
        }
        done += size_t(n);
    }
    if (durable) {
        ::fsync(fd);
    }
    ::close(fd);
    if (::rename(pending.c_str(), path.c_str()) != 0) {
        int code = errno;
        ::unlink(pending.c_str());
        throw_errno(path.string(), code);
    }
}

// Path.write_text() to a fixed name then replace() (the "pending" files several Python functions use).
inline void write_then_replace(const fs::path& pending, const fs::path& target, const std::string& content) {
    {
        std::ofstream out(pending, std::ios::binary | std::ios::trunc);
        if (!out) {
            throw_errno(pending.string());
        }
        out << content;
        if (!out) {
            throw_errno(pending.string());
        }
    }
    replace_file(pending, target);
}

// shutil.copyfile
inline void copy_bytes(const fs::path& from, const fs::path& to) {
    int in = ::open(from.c_str(), O_RDONLY);
    if (in < 0) {
        throw_errno(from.string());
    }
    int out = ::open(to.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (out < 0) {
        int code = errno;
        ::close(in);
        throw_errno(to.string(), code);
    }
    std::vector<char> buffer(1 << 20);
    while (true) {
        auto n = ::read(in, buffer.data(), buffer.size());
        if (n == 0) {
            break;
        }
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            int code = errno;
            ::close(in);
            ::close(out);
            throw_errno(from.string(), code);
        }
        size_t done = 0;
        while (done < size_t(n)) {
            auto w = ::write(out, buffer.data() + done, size_t(n) - done);
            if (w < 0) {
                if (errno == EINTR) {
                    continue;
                }
                int code = errno;
                ::close(in);
                ::close(out);
                throw_errno(to.string(), code);
            }
            done += size_t(w);
        }
    }
    ::close(in);
    if (::close(out) != 0) {
        throw_errno(to.string());
    }
}

// shutil.copy2: contents, mode and times.
inline void copy_file_with_times(const fs::path& from, const fs::path& to) {
    copy_bytes(from, to);
    struct stat st{};
    if (::stat(from.c_str(), &st) == 0) {
        ::chmod(to.c_str(), st.st_mode & 07777);
        struct timespec times[2];
#ifdef __APPLE__
        times[0] = st.st_atimespec;
        times[1] = st.st_mtimespec;
#else
        times[0] = st.st_atim;
        times[1] = st.st_mtim;
#endif
        ::utimensat(AT_FDCWD, to.c_str(), times, 0);
    }
}

// Path.resolve() (strict=False): symlinks resolved as far as the path exists, the rest appended.
inline fs::path resolve(const fs::path& p) {
    std::error_code ec;
    auto absolute = p.is_absolute() ? p : fs::current_path(ec) / p;
    auto result = fs::weakly_canonical(absolute, ec);
    if (ec) {
        result = absolute.lexically_normal();
    }
    auto s = result.string();
    while (s.size() > 1 && s.back() == '/') {
        s.pop_back();
    }
    return fs::path(s);
}

// Path.resolve(strict=True)
inline fs::path resolve_strict(const fs::path& p) {
    char buffer[PATH_MAX];
    if (!::realpath(p.c_str(), buffer)) {
        throw_errno(p.string());
    }
    return fs::path(buffer);
}

// str(Path(text)): Python drops '.' parts, doubled and trailing slashes, but keeps '..'.
inline std::string path_text(const fs::path& p) {
    auto s = p.string();
    if (s.empty()) {
        return ".";
    }
    std::vector<std::string> parts;
    bool absolute = s[0] == '/';
    for (auto& part : split(s, '/')) {
        if (!part.empty() && part != ".") {
            parts.push_back(part);
        }
    }
    auto out = (absolute ? "/" : "") + join(parts, "/");
    return out.empty() ? "." : out;
}

// Path.is_relative_to (lexical, on Python's normalised text).
inline bool is_relative_to(const fs::path& path, const fs::path& base) {
    auto p = path_text(path), b = path_text(base);
    if (b == "/") {
        return !p.empty() && p[0] == '/';
    }
    return p == b || starts_with(p, b + "/");
}

inline std::string suffix_lower(const fs::path& p) {
    return lower(p.extension().string());
}

inline std::string stem(const fs::path& p) {
    return p.stem().string();
}

// ---- fields.py ---------------------------------------------------------------------------------------------------

using Fields = std::map<std::string, std::string>;

// fields.read_fields: "key=value" lines; a later key wins; {} when unreadable or not UTF-8.
inline Fields read_fields(const fs::path& path) {
    Fields fields;
    auto text = read_text(path);
    if (!text) {
        return fields;
    }
    for (auto& line : split_lines(*text)) {
        auto at = line.find('=');
        if (at != std::string::npos) {
            fields[line.substr(0, at)] = line.substr(at + 1);
        }
    }
    return fields;
}

inline std::string get(const Fields& f, const std::string& key, const std::string& fallback = "") {
    auto it = f.find(key);
    return it == f.end() ? fallback : it->second;
}

// fields.write_fields keeps the caller's order; OrderedFields does too.
using OrderedFields = std::vector<std::pair<std::string, std::string>>;

inline bool write_fields(const fs::path& path, const OrderedFields& fields, bool durable = true) {
    std::string content;
    for (auto& [key, value] : fields) {
        std::string clean = value;
        for (auto& c : clean) {
            if (c == '\n' || c == '\r') {
                c = ' ';
            }
        }
        content += key + "=" + clean + "\n";
    }
    auto current = read_text(path);
    if (current && *current == content) {
        return false;
    }
    atomic_write(path, content, durable);
    return true;
}

inline bool write_fields(const fs::path& path, const Fields& fields, bool durable = true) {
    return write_fields(path, OrderedFields(fields.begin(), fields.end()), durable);
}

// ---- JSON (enough for records, plans and small settings files) ---------------------------------------------------

struct Json {
    using Array = std::vector<Json>;
    using Object = std::vector<std::pair<std::string, Json>>; // insertion order, like a Python dict
    std::variant<std::nullptr_t, bool, long long, double, std::string, Array, Object> value = nullptr;

    Json() = default;

    Json(std::nullptr_t) {}

    Json(bool b) : value(b) {}

    Json(int i) : value((long long)i) {}

    Json(long long i) : value(i) {}

    Json(double d) : value(d) {}

    Json(const char* s) : value(std::string(s)) {}

    Json(std::string s) : value(std::move(s)) {}

    Json(Array a) : value(std::move(a)) {}

    Json(Object o) : value(std::move(o)) {}

    bool is_null() const { return std::holds_alternative<std::nullptr_t>(value); }

    bool is_bool() const { return std::holds_alternative<bool>(value); }

    bool is_int() const { return std::holds_alternative<long long>(value); }

    bool is_number() const { return is_int() || std::holds_alternative<double>(value); }

    bool is_string() const { return std::holds_alternative<std::string>(value); }

    bool is_array() const { return std::holds_alternative<Array>(value); }

    bool is_object() const { return std::holds_alternative<Object>(value); }

    const std::string& str() const { return std::get<std::string>(value); }

    long long integer() const { return is_int() ? std::get<long long>(value) : (long long)std::get<double>(value); }

    double number() const { return is_int() ? double(std::get<long long>(value)) : std::get<double>(value); }

    bool boolean() const { return std::get<bool>(value); }

    const Array& array() const { return std::get<Array>(value); }

    Array& array() { return std::get<Array>(value); }

    const Object& object() const { return std::get<Object>(value); }

    Object& object() { return std::get<Object>(value); }

    const Json* find(const std::string& key) const {
        if (!is_object()) {
            return nullptr;
        }
        for (auto& [k, v] : object()) {
            if (k == key) {
                return &v;
            }
        }
        return nullptr;
    }

    Json& operator[](const std::string& key) {
        if (!is_object()) {
            value = Object{};
        }
        for (auto& [k, v] : object()) {
            if (k == key) {
                return v;
            }
        }
        object().emplace_back(key, Json());
        return object().back().second;
    }

    std::string string_or(const std::string& key, const std::string& fallback = "") const {
        auto v = find(key);
        return v && v->is_string() ? v->str() : fallback;
    }
};

inline void json_escape(std::string& out, const std::string& s, bool ensure_ascii = true) {
    out += '"';
    for (size_t i = 0; i < s.size(); i++) {
        unsigned char c = s[i];
        switch (c) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        case '\b':
            out += "\\b";
            break;
        case '\f':
            out += "\\f";
            break;
        default:
            if (c < 0x20) {
                char buffer[8];
                std::snprintf(buffer, sizeof buffer, "\\u%04x", c);
                out += buffer;
            } else if (c >= 0x80 && ensure_ascii) {
                // decode UTF-8 to code points, as json.dumps(ensure_ascii=True) writes them
                uint32_t cp = 0;
                int n = (c >> 5) == 6 ? 1 : (c >> 4) == 14 ? 2 : (c >> 3) == 30 ? 3 : 0;
                cp = n == 1 ? c & 0x1f : n == 2 ? c & 0x0f : n == 3 ? c & 0x07 : c;
                for (int k = 0; k < n && i + 1 < s.size(); k++) {
                    cp = (cp << 6) | (static_cast<unsigned char>(s[++i]) & 0x3f);
                }
                char buffer[16];
                if (cp >= 0x10000) {
                    cp -= 0x10000;
                    std::snprintf(buffer, sizeof buffer, "\\u%04x\\u%04x", 0xd800 + (cp >> 10), 0xdc00 + (cp & 0x3ff));
                } else {
                    std::snprintf(buffer, sizeof buffer, "\\u%04x", cp);
                }
                out += buffer;
            } else {
                out += char(c);
            }
        }
    }
    out += '"';
}

inline std::string python_float(double d) {
    if (std::isnan(d)) {
        return "NaN";
    }
    if (std::isinf(d)) {
        return d > 0 ? "Infinity" : "-Infinity";
    }
    char buffer[32];
    for (int precision = 1; precision <= 17; precision++) {
        std::snprintf(buffer, sizeof buffer, "%.*g", precision, d);
        if (std::strtod(buffer, nullptr) == d) {
            break;
        }
    }
    std::string s = buffer;
    if (s.find_first_of(".eEn") == std::string::npos) {
        s += ".0";
    }
    return s;
}

// json.dumps with its default separators (", ", ": "), or compact (",", ":"); indent > 0 as json.dumps(indent=n).
inline void json_dump(std::string& out, const Json& j, bool compact = false, int indent = 0, int depth = 0) {
    const std::string item = compact ? "," : ", ", key = compact ? ":" : ": ";
    auto newline = [&](int d) {
        out += '\n';
        out.append(size_t(indent * d), ' ');
    };
    if (j.is_null()) {
        out += "null";
    } else if (j.is_bool()) {
        out += j.boolean() ? "true" : "false";
    } else if (j.is_int()) {
        out += std::to_string(j.integer());
    } else if (std::holds_alternative<double>(j.value)) {
        out += python_float(j.number());
    } else if (j.is_string()) {
        json_escape(out, j.str());
    } else if (j.is_array()) {
        if (j.array().empty()) {
            out += "[]";
            return;
        }
        out += '[';
        for (size_t i = 0; i < j.array().size(); i++) {
            if (i) {
                out += indent ? "," : item;
            }
            if (indent) {
                newline(depth + 1);
            }
            json_dump(out, j.array()[i], compact, indent, depth + 1);
        }
        if (indent) {
            newline(depth);
        }
        out += ']';
    } else {
        if (j.object().empty()) {
            out += "{}";
            return;
        }
        out += '{';
        bool first = true;
        for (auto& [k, v] : j.object()) {
            if (!first) {
                out += indent ? "," : item;
            }
            first = false;
            if (indent) {
                newline(depth + 1);
            }
            json_escape(out, k);
            out += key;
            json_dump(out, v, compact, indent, depth + 1);
        }
        if (indent) {
            newline(depth);
        }
        out += '}';
    }
}

inline std::string json_dumps(const Json& j, bool compact = false, int indent = 0) {
    std::string out;
    json_dump(out, j, compact, indent);
    return out;
}

struct JsonParser {
    const std::string& s;
    size_t i = 0;

    [[noreturn]] void fail() { throw std::invalid_argument("invalid JSON"); }

    void ws() {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) {
            i++;
        }
    }

    static void put_utf8(std::string& out, uint32_t cp) {
        if (cp < 0x80) {
            out += char(cp);
        } else if (cp < 0x800) {
            out += char(0xc0 | (cp >> 6));
            out += char(0x80 | (cp & 0x3f));
        } else if (cp < 0x10000) {
            out += char(0xe0 | (cp >> 12));
            out += char(0x80 | ((cp >> 6) & 0x3f));
            out += char(0x80 | (cp & 0x3f));
        } else {
            out += char(0xf0 | (cp >> 18));
            out += char(0x80 | ((cp >> 12) & 0x3f));
            out += char(0x80 | ((cp >> 6) & 0x3f));
            out += char(0x80 | (cp & 0x3f));
        }
    }

    uint32_t hex4() {
        if (i + 4 > s.size()) {
            fail();
        }
        uint32_t v = 0;
        for (int k = 0; k < 4; k++) {
            char c = s[i++];
            v <<= 4;
            if (c >= '0' && c <= '9') {
                v |= uint32_t(c - '0');
            } else if (c >= 'a' && c <= 'f') {
                v |= uint32_t(c - 'a' + 10);
            } else if (c >= 'A' && c <= 'F') {
                v |= uint32_t(c - 'A' + 10);
            } else {
                fail();
            }
        }
        return v;
    }

    std::string string() {
        if (s[i] != '"') {
            fail();
        }
        i++;
        std::string out;
        while (true) {
            if (i >= s.size()) {
                fail();
            }
            char c = s[i++];
            if (c == '"') {
                break;
            }
            if (c != '\\') {
                out += c;
                continue;
            }
            if (i >= s.size()) {
                fail();
            }
            char e = s[i++];
            switch (e) {
            case '"':
                out += '"';
                break;
            case '\\':
                out += '\\';
                break;
            case '/':
                out += '/';
                break;
            case 'b':
                out += '\b';
                break;
            case 'f':
                out += '\f';
                break;
            case 'n':
                out += '\n';
                break;
            case 'r':
                out += '\r';
                break;
            case 't':
                out += '\t';
                break;
            case 'u': {
                uint32_t cp = hex4();
                if (cp >= 0xd800 && cp < 0xdc00 && i + 1 < s.size() && s[i] == '\\' && s[i + 1] == 'u') {
                    i += 2;
                    uint32_t low = hex4();
                    cp = 0x10000 + ((cp - 0xd800) << 10) + (low - 0xdc00);
                }
                put_utf8(out, cp);
                break;
            }
            default:
                fail();
            }
        }
        return out;
    }

    Json value() {
        ws();
        if (i >= s.size()) {
            fail();
        }
        char c = s[i];
        if (c == '{') {
            i++;
            Json::Object o;
            ws();
            if (i < s.size() && s[i] == '}') {
                i++;
                return o;
            }
            while (true) {
                ws();
                auto k = string();
                ws();
                if (i >= s.size() || s[i++] != ':') {
                    fail();
                }
                auto v = value();
                bool replaced = false;
                for (auto& [ek, ev] : o) {
                    if (ek == k) {
                        ev = v;
                        replaced = true;
                    }
                }
                if (!replaced) {
                    o.emplace_back(k, v);
                }
                ws();
                if (i >= s.size()) {
                    fail();
                }
                if (s[i] == ',') {
                    i++;
                    continue;
                }
                if (s[i] == '}') {
                    i++;
                    return o;
                }
                fail();
            }
        }
        if (c == '[') {
            i++;
            Json::Array a;
            ws();
            if (i < s.size() && s[i] == ']') {
                i++;
                return a;
            }
            while (true) {
                a.push_back(value());
                ws();
                if (i >= s.size()) {
                    fail();
                }
                if (s[i] == ',') {
                    i++;
                    continue;
                }
                if (s[i] == ']') {
                    i++;
                    return a;
                }
                fail();
            }
        }
        if (c == '"') {
            return string();
        }
        if (s.compare(i, 4, "true") == 0) {
            i += 4;
            return true;
        }
        if (s.compare(i, 5, "false") == 0) {
            i += 5;
            return false;
        }
        if (s.compare(i, 4, "null") == 0) {
            i += 4;
            return nullptr;
        }
        size_t start = i;
        if (s[i] == '-') {
            i++;
        }
        while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) {
            i++;
        }
        bool real = false;
        if (i < s.size() && s[i] == '.') {
            real = true;
            i++;
            while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) {
                i++;
            }
        }
        if (i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
            real = true;
            i++;
            if (i < s.size() && (s[i] == '+' || s[i] == '-')) {
                i++;
            }
            while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) {
                i++;
            }
        }
        auto text = s.substr(start, i - start);
        if (text.empty() || text == "-") {
            fail();
        }
        if (real) {
            return std::strtod(text.c_str(), nullptr);
        }
        return (long long)std::strtoll(text.c_str(), nullptr, 10);
    }
};

// json.loads; throws std::invalid_argument.
inline Json json_parse(const std::string& text) {
    JsonParser p{text};
    auto v = p.value();
    p.ws();
    if (p.i != text.size()) {
        p.fail();
    }
    return v;
}

// ---- library.py --------------------------------------------------------------------------------------------------

// library.game_key: FNV-1a 64 of the resolved path's UTF-8.
inline std::string game_key(const fs::path& rom) {
    uint64_t value = 14695981039346656037ull;
    for (unsigned char c : resolve(rom).string()) {
        value ^= c;
        value *= 1099511628211ull;
    }
    char buffer[17];
    std::snprintf(buffer, sizeof buffer, "%016llx", (unsigned long long)value);
    return buffer;
}

// datetime.now(timezone.utc).isoformat(), and back to Unix seconds (datetime.fromisoformat(...).timestamp()).
inline std::string utc_iso_now() {
    struct timespec ts{};
    ::clock_gettime(CLOCK_REALTIME, &ts);
    struct tm tm{};
    ::gmtime_r(&ts.tv_sec, &tm);
    char buffer[64];
    std::snprintf(buffer, sizeof buffer, "%04d-%02d-%02dT%02d:%02d:%02d.%06ld+00:00", tm.tm_year + 1900, tm.tm_mon + 1,
                  tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec, ts.tv_nsec / 1000);
    return buffer;
}

// Accepts what isoformat() writes: YYYY-MM-DDTHH:MM:SS[.ffffff][+HH:MM|Z]. nullopt otherwise.
inline std::optional<double> iso_timestamp(const std::string& text) {
    int y, mo, d, h, mi, s;
    if (text.size() < 19 || std::sscanf(text.c_str(), "%4d-%2d-%2dT%2d:%2d:%2d", &y, &mo, &d, &h, &mi, &s) != 6) {
        return std::nullopt;
    }
    size_t i = 19;
    double fraction = 0;
    if (i < text.size() && text[i] == '.') {
        size_t start = ++i;
        while (i < text.size() && std::isdigit(static_cast<unsigned char>(text[i]))) {
            i++;
        }
        fraction = std::strtod(("0." + text.substr(start, i - start)).c_str(), nullptr);
    }
    long offset = 0;
    bool aware = false;
    if (i < text.size()) {
        if (text[i] == 'Z') {
            aware = true;
        } else if ((text[i] == '+' || text[i] == '-') && i + 6 <= text.size()) {
            int oh = std::atoi(text.substr(i + 1, 2).c_str()), om = std::atoi(text.substr(i + 4, 2).c_str());
            offset = (text[i] == '-' ? -1 : 1) * (oh * 3600 + om * 60);
            aware = true;
        } else {
            return std::nullopt;
        }
    }
    struct tm tm{};
    tm.tm_year = y - 1900;
    tm.tm_mon = mo - 1;
    tm.tm_mday = d;
    tm.tm_hour = h;
    tm.tm_min = mi;
    tm.tm_sec = s;
    time_t t;
    if (aware) {
        t = ::timegm(&tm) - offset;
    } else {
        tm.tm_isdst = -1;
        t = ::mktime(&tm);
    }
    return double(t) + fraction;
}

inline std::pair<long long, long long> playtime(const fs::path& player, const fs::path& rom) {
    auto f = read_fields(player / "library" / game_key(rom) / "stats.ini");
    auto seconds = parse_int(get(f, "seconds", "0")), sessions = parse_int(get(f, "sessions", "0"));
    if (!seconds || !sessions) {
        return {0, 0};
    }
    return {std::max(0LL, *seconds), std::max(0LL, *sessions)};
}

constexpr size_t SESSION_LIMIT = 1000;

inline void record_session(const fs::path& path, const std::string& started, long long seconds) {
    auto began = iso_timestamp(started);
    if (!began) {
        return;
    }
    std::vector<std::string> rows;
    if (auto text = read_text(path)) {
        for (auto& line : split_lines(*text)) {
            if (std::count(line.begin(), line.end(), '\t') == 1) {
                rows.push_back(line);
            }
        }
    }
    auto row = std::to_string((long long)*began) + "\t" + std::to_string(std::max(0LL, seconds));
    if (!rows.empty() && split(rows.back(), '\t')[0] == std::to_string((long long)*began)) {
        rows.back() = row;
    } else {
        rows.push_back(row);
    }
    std::string content;
    for (size_t i = rows.size() > SESSION_LIMIT ? rows.size() - SESSION_LIMIT : 0; i < rows.size(); i++) {
        content += rows[i] + "\n";
    }
    atomic_write(path, content, true);
}

// library.record_playtime; session < 0 means "no session row".
inline void record_playtime(const fs::path& player, const fs::path& rom, long long seconds, long long sessions,
                            const std::string& started, long long session = -1) {
    auto folder = player / "library" / game_key(rom);
    write_fields(folder / "stats.ini", OrderedFields{{"seconds", std::to_string(std::max(0LL, seconds))},
                                                     {"sessions", std::to_string(std::max(0LL, sessions))},
                                                     {"last_played", started}});
    if (session >= 0) {
        record_session(folder / "sessions.tsv", started, session);
    }
}

// ---- profiles.py -------------------------------------------------------------------------------------------------

inline bool profile_id(const std::string& id) {
    return id.size() >= 2 && id[0] == 'p' && is_digits(id.substr(1));
}

inline fs::path device_root(const fs::path& path) {
    auto p = fs::path(path_text(path));
    return p.parent_path().filename() == "profiles" && profile_id(p.filename().string()) ? p.parent_path().parent_path()
                                                                                         : p;
}

inline fs::path player_root(const fs::path& data) {
    auto device = device_root(data);
    auto folder = device / "profiles";
    auto content = read_file(folder / "active");
    if (!content) {
        if (errno == ENOENT || !path_exists(folder / "active")) {
            if (path_exists(folder / "index.ini")) {
                throw ProfileError("No profile is selected. No game was started and no save was touched.");
            }
            return device;
        }
        throw ProfileError("The active profile could not be read: " + std::string(std::strerror(errno)));
    }
    if (!valid_utf8(*content)) {
        throw ProfileError("The active profile could not be read: not UTF-8");
    }
    auto active = strip(*content);
    if (active == "owner") {
        return device;
    }
    if (profile_id(active) && is_dir(folder / active)) {
        return folder / active;
    }
    throw ProfileError("The active profile is missing. No game was started and no save was touched.");
}

inline bool is_owner(const fs::path& player) {
    return path_text(device_root(player)) == path_text(player);
}

// ---- records.py --------------------------------------------------------------------------------------------------

// The process's start time in clock ticks (/proc/<pid>/stat field 22), the identity a pid alone is not.
inline std::optional<std::string> process_identity(long pid) {
    auto text = read_file(fs::path("/proc") / std::to_string(pid) / "stat");
    if (!text) {
        return std::nullopt;
    }
    auto close = text->rfind(')');
    if (close == std::string::npos) {
        return std::nullopt;
    }
    std::istringstream rest(text->substr(close + 1));
    std::vector<std::string> fieldsv;
    std::string part;
    while (rest >> part) {
        fieldsv.push_back(part);
    }
    if (fieldsv.size() <= 19) {
        return std::nullopt;
    }
    return fieldsv[19];
}

inline void write_record(const fs::path& path, const Json& record) {
    atomic_write(path, json_dumps(record), true, ".record-");
    fsync_dir(path.parent_path());
}

// records.read_record: nullopt when missing; throws LaunchError when unreadable after a few tries.
inline std::optional<Json> read_record(const fs::path& path, int attempts = 5) {
    for (int attempt = 0; attempt < attempts; attempt++) {
        auto text = read_file(path);
        if (!text) {
            if (errno == ENOENT || !path_exists(path)) {
                return std::nullopt;
            }
        } else {
            try {
                auto record = json_parse(*text);
                auto pid = record.find("pid"), start = record.find("start");
                if (record.is_object() && pid && pid->is_int() && pid->integer() > 1 && start && start->is_string() &&
                    is_digits(start->str())) {
                    return record;
                }
            } catch (const std::exception&) {}
        }
        if (attempt + 1 < attempts) {
            ::usleep(50000);
        }
    }
    throw LaunchError("Unreadable activity record: " + path.string());
}

// ---- the environment and a launch plan ---------------------------------------------------------------------------

using Env = std::map<std::string, std::string>;

inline Env current_environment() {
    Env env;
    for (char** e = environ; e && *e; e++) {
        std::string entry = *e;
        auto at = entry.find('=');
        if (at != std::string::npos) {
            env[entry.substr(0, at)] = entry.substr(at + 1);
        }
    }
    return env;
}

inline std::string env_get(const Env& env, const std::string& key, const std::string& fallback = "") {
    auto it = env.find(key);
    return it == env.end() ? fallback : it->second;
}

inline bool env_has(const Env& env, const std::string& key) {
    return env.count(key) > 0;
}

inline std::optional<std::string> getenv_opt(const char* key) {
    const char* v = std::getenv(key);
    return v ? std::optional<std::string>(v) : std::nullopt;
}

// The dict emulators.launch_plan returns.
struct Plan {
    std::vector<std::string> command;
    std::string cwd;
    Env env;
    std::string display;                                       // "" (Wayland) or "kms": plan['display']
    std::map<std::string, std::optional<std::string>> wayland; // plan['wayland'] when display == "kms"
    std::vector<std::string> wayland_command;                  // plan['wayland_command']

    Json to_json(bool with_env = true) const {
        Json j;
        Json::Array c;
        for (auto& part : command) {
            c.emplace_back(part);
        }
        j["command"] = c;
        j["cwd"] = cwd;
        if (with_env) {
            Json e = Json::Object{};
            for (auto& [k, v] : env) {
                e[k] = v;
            }
            j["env"] = e;
            if (!display.empty()) {
                j["display"] = display;
                Json w = Json::Object{};
                for (auto& [k, v] : wayland) {
                    w[k] = v ? Json(*v) : Json();
                }
                j["wayland"] = w;
                Json::Array wc;
                for (auto& part : wayland_command) {
                    wc.emplace_back(part);
                }
                j["wayland_command"] = wc;
            }
        }
        return j;
    }
};

// profiles.check_plan: for anyone but the owner, nothing in a plan may point at the owner's player files.
inline void check_plan(const Plan& plan, const fs::path& data, const fs::path& player, const std::string& core) {
    static const char* owners[] = {"library",     "emulators",       "resume", "save-history", "system-defaults",
                                   "cache/disks", "preferences.ini", "ui.ini", "ds.ini",       "pictochat.ini"};
    static const char* shared[] = {"emulators/rgds-experimental/panvk.json", "emulators/rgds-experimental/cheats"};
    auto device = device_root(data);
    if (path_text(player) == path_text(device) || core == "portmaster") {
        return;
    }
    for (auto key : {"HOME", "RGDS_AUTOSTATE_FILE", "RGDS_STATE_DIR", "RGDS_STATE_SLOT"}) {
        auto value = env_get(plan.env, key);
        if (!value.empty() && !is_relative_to(value, player)) {
            throw ProfileError(std::string(key) +
                               " is outside this profile. No game was started and no save was touched.");
        }
    }
    auto check = [&](const std::string& key, const std::string& text) {
        fs::path path(text);
        if (!path.is_absolute()) {
            return;
        }
        if (is_relative_to(path, player) || !is_relative_to(path, device)) {
            return;
        }
        auto relative = fs::path(path_text(path)).lexically_relative(fs::path(path_text(device)));
        for (auto s : shared) {
            if (is_relative_to(relative, s)) {
                return;
            }
        }
        for (auto o : owners) {
            if (is_relative_to(relative, o)) {
                throw ProfileError(key + " points at the owner's files. No game was started and no save was touched.");
            }
        }
    };
    for (size_t at = 0; at < plan.command.size(); at++) {
        if (at == 0 || (plan.command[at - 1] != "--art" && plan.command[at - 1] != "--shared-cheats")) {
            check("command", plan.command[at]);
        }
    }
    check("cwd", plan.cwd);
    for (auto& [key, value] : plan.env) {
        if (key == "RGDS_CHEAT_SHARED") {
            continue; // the owner's 3DS cheat codes, only read, as --shared-cheats
        }
        for (auto& part : split(value, ':')) {
            check(key, part);
        }
    }
}

// ---- engines.py --------------------------------------------------------------------------------------------------

inline const std::vector<std::string>& CORES() {
    static const std::vector<std::string> cores = {"drastic",           "dsperate",  "nnddss",    "melonds",
                                                   "rgds-experimental", "rgds-play", "portmaster"};
    return cores;
}

inline bool retired_core(const std::string& core) {
    return core == "drastic" || core == "dsperate" || core == "nnddss" || core == "melonds";
}

inline bool dsperate_core(const std::string& core) {
    return core == "rgds-experimental";
}

inline bool known_core(const std::string& core) {
    return std::find(CORES().begin(), CORES().end(), core) != CORES().end();
}

// ---- linux_platform.py -------------------------------------------------------------------------------------------

inline bool independent() {
    return getenv_opt("RGDS_SESSION_PLATFORM").value_or("") == "independent";
}

inline bool rgds_os(const fs::path& os_release = "/etc/os-release") {
    auto text = read_file(os_release);
    if (!text) {
        return false;
    }
    for (auto& line : split_lines(*text)) {
        if (line == "ID=rgds") {
            return true;
        }
    }
    return false;
}

// ---- clocks ------------------------------------------------------------------------------------------------------

inline double monotonic() {
    struct timespec ts{};
    ::clock_gettime(CLOCK_MONOTONIC, &ts);
    return double(ts.tv_sec) + double(ts.tv_nsec) / 1e9;
}

inline long long monotonic_ns() {
    struct timespec ts{};
    ::clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

inline double wall_time() {
    struct timespec ts{};
    ::clock_gettime(CLOCK_REALTIME, &ts);
    return double(ts.tv_sec) + double(ts.tv_nsec) / 1e9;
}

inline void sleep_seconds(double s) {
    if (s <= 0) {
        return;
    }
    struct timespec ts{};
    ts.tv_sec = time_t(s);
    ts.tv_nsec = long((s - double(ts.tv_sec)) * 1e9);
    while (::nanosleep(&ts, &ts) != 0 && errno == EINTR) {}
}

// ---- a child process (what subprocess.Popen gives the runtime) ---------------------------------------------------

struct SpawnOptions {
    std::string cwd;
    const Env* env = nullptr;      // nullptr: inherit
    bool capture_stdout = false;   // stdout=PIPE, stderr=STDOUT
    std::vector<int> pass_fds;     // kept open in the child (close_fds=True otherwise, like Popen)
    std::function<void()> preexec; // runs in the child after fork, before exec
};

class Child {
public:
    pid_t pid = -1;
    int stdout_fd = -1; // the read end when captured
    std::optional<int> returncode;

    Child() = default;

    explicit Child(pid_t adopted) : pid(adopted) {}

    Child(const Child&) = delete;
    Child& operator=(const Child&) = delete;

    Child(Child&& o) noexcept { *this = std::move(o); }

    Child& operator=(Child&& o) noexcept {
        pid = o.pid;
        stdout_fd = o.stdout_fd;
        returncode = o.returncode;
        o.pid = -1;
        o.stdout_fd = -1;
        return *this;
    }

    // subprocess.Popen: throws OsError when the program cannot start (the child reports errno over a pipe).
    static Child spawn(const std::vector<std::string>& argv, const SpawnOptions& options = {}) {
        if (argv.empty()) {
            throw OsError(EINVAL, "empty command");
        }
        int report[2];
        if (::pipe(report) != 0) {
            throw_errno("pipe");
        }
        ::fcntl(report[0], F_SETFD, FD_CLOEXEC);
        ::fcntl(report[1], F_SETFD, FD_CLOEXEC);
        int out[2] = {-1, -1};
        if (options.capture_stdout && ::pipe(out) != 0) {
            throw_errno("pipe");
        }
        std::vector<std::string> envs;
        std::vector<char*> envp;
        if (options.env) {
            for (auto& [k, v] : *options.env) {
                envs.push_back(k + "=" + v);
            }
            for (auto& e : envs) {
                envp.push_back(e.data());
            }
            envp.push_back(nullptr);
        }
        std::vector<std::string> args(argv);
        std::vector<char*> cargv;
        for (auto& a : args) {
            cargv.push_back(a.data());
        }
        cargv.push_back(nullptr);
        pid_t pid = ::fork();
        if (pid < 0) {
            throw_errno("fork");
        }
        if (pid == 0) {
            auto fail = [&](int code) {
                ::write(report[1], &code, sizeof code);
                ::_exit(127);
            };
            // Default dispositions back, as Popen's restore_signals does.
            ::signal(SIGPIPE, SIG_DFL);
            ::signal(SIGTERM, SIG_DFL);
            ::signal(SIGINT, SIG_DFL);
            sigset_t none;
            sigemptyset(&none);
            ::sigprocmask(SIG_SETMASK, &none, nullptr);
            if (options.capture_stdout) {
                ::dup2(out[1], 1);
                ::dup2(out[1], 2);
                ::close(out[0]);
                ::close(out[1]);
            }
            // close_fds=True: everything above stderr goes, except pass_fds and the report pipe (CLOEXEC).
            long max = ::sysconf(_SC_OPEN_MAX);
            if (max < 0 || max > 4096) {
                max = 4096;
            }
            for (int fd = 3; fd < max; fd++) {
                if (fd == report[1]) {
                    continue;
                }
                if (std::find(options.pass_fds.begin(), options.pass_fds.end(), fd) != options.pass_fds.end()) {
                    ::fcntl(fd, F_SETFD, 0);
                    continue;
                }
                ::close(fd);
            }
            if (!options.cwd.empty() && ::chdir(options.cwd.c_str()) != 0) {
                fail(errno);
            }
            if (options.preexec) {
                options.preexec();
            }
            if (options.env) {
                ::execve(cargv[0], cargv.data(), envp.data());
                if (errno == ENOENT && std::strchr(cargv[0], '/') == nullptr) {
                    // search PATH from the child's environment, as Popen does with env=
                    std::string path = "/usr/sbin:/usr/bin:/sbin:/bin";
                    for (auto& e : envs) {
                        if (starts_with(e, "PATH=")) {
                            path = e.substr(5);
                        }
                    }
                    for (auto& dir : split(path, ':')) {
                        auto candidate = (dir.empty() ? std::string(".") : dir) + "/" + cargv[0];
                        ::execve(candidate.c_str(), cargv.data(), envp.data());
                    }
                }
            } else {
                ::execvp(cargv[0], cargv.data());
            }
            fail(errno);
        }
        ::close(report[1]);
        if (options.capture_stdout) {
            ::close(out[1]);
        }
        int code = 0;
        ssize_t n;
        do {
            n = ::read(report[0], &code, sizeof code);
        } while (n < 0 && errno == EINTR);
        ::close(report[0]);
        if (n == sizeof code) {
            int status;
            ::waitpid(pid, &status, 0);
            if (options.capture_stdout) {
                ::close(out[0]);
            }
            throw_errno(argv[0], code);
        }
        Child child(pid);
        if (options.capture_stdout) {
            child.stdout_fd = out[0];
            ::fcntl(out[0], F_SETFD, FD_CLOEXEC);
        }
        return child;
    }

    static int decode(int status) {
        if (WIFEXITED(status)) {
            return WEXITSTATUS(status);
        }
        if (WIFSIGNALED(status)) {
            return -WTERMSIG(status);
        }
        return 0;
    }

    // Popen.poll(): the return code (negative for a signal), nullopt while running.
    std::optional<int> poll() {
        if (returncode || pid <= 0) {
            return returncode;
        }
        int status = 0;
        pid_t r = ::waitpid(pid, &status, WNOHANG);
        if (r == pid) {
            returncode = decode(status);
        } else if (r < 0 && errno == ECHILD) {
            returncode = 0;
        }
        return returncode;
    }

    // Popen.wait(timeout): nullopt on timeout (TimeoutExpired).
    std::optional<int> wait(double timeout = -1) {
        if (returncode || pid <= 0) {
            return returncode;
        }
        if (timeout < 0) {
            int status = 0;
            pid_t r;
            do {
                r = ::waitpid(pid, &status, 0);
            } while (r < 0 && errno == EINTR);
            returncode = r == pid ? decode(status) : 0;
            return returncode;
        }
        double deadline = monotonic() + timeout;
        double delay = 0.0005;
        while (true) {
            if (poll()) {
                return returncode;
            }
            double left = deadline - monotonic();
            if (left <= 0) {
                return std::nullopt;
            }
            sleep_seconds(std::min({delay, left, 0.05}));
            delay *= 2;
        }
    }

    void send_signal(int sig) {
        if (pid > 0 && !poll()) {
            ::kill(pid, sig);
        }
    }

    void terminate() { send_signal(SIGTERM); }

    void kill() { send_signal(SIGKILL); }

    // terminate, wait `timeout`, then kill and wait (the pattern every caller here uses).
    void stop(double timeout = 5) {
        if (pid <= 0 || poll()) {
            return;
        }
        terminate();
        if (!wait(timeout)) {
            kill();
            wait();
        }
    }
};

// ---- small shared helpers ----------------------------------------------------------------------------------------

// fcntl.flock-held lock on a file, released on scope exit (emulators.activity_lock).
class FileLock {
    int fd = -1;

public:
    explicit FileLock(const fs::path& path) {
        make_dirs(path.parent_path());
        fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
        if (fd < 0) {
            throw_errno(path.string());
        }
        while (::flock(fd, LOCK_EX) != 0) {
            if (errno != EINTR) {
                throw_errno(path.string());
            }
        }
    }

    ~FileLock() {
        if (fd >= 0) {
            ::flock(fd, LOCK_UN);
            ::close(fd);
        }
    }

    FileLock(const FileLock&) = delete;
    FileLock& operator=(const FileLock&) = delete;
};

inline bool read_only_filesystem(const fs::path& path) {
    struct statvfs st{};
    return ::statvfs(path.c_str(), &st) == 0 && (st.f_flag & ST_RDONLY);
}

inline void log_err(const std::string& line) {
    std::cerr << line << std::endl;
}

inline void log_out(const std::string& line) {
    std::cout << line << std::endl;
}

} // namespace rgds::run

// ---- signals and worker threads (appended for the runner, phase 2) -------------------------------------------------
#include <pthread.h>

namespace rgds::run {

// The runner's SIGCHLD/SIGTERM go to its own loop (launch_impl.hpp's self-pipe). A worker thread calls this first so
// they are never delivered there, where a handler would cut a poll() or read() short with EINTR.
inline void block_runner_signals() {
    sigset_t set;
    sigemptyset(&set);
    sigaddset(&set, SIGCHLD);
    sigaddset(&set, SIGTERM);
    sigaddset(&set, SIGINT);
    ::pthread_sigmask(SIG_BLOCK, &set, nullptr);
}

// poll() that goes on after a signal, with the time already waited taken off (timeout < 0: no limit).
inline int poll_retry(struct pollfd* fds, nfds_t count, int timeout) {
    double deadline = monotonic() + timeout / 1000.0;
    while (true) {
        int n = ::poll(fds, count, timeout);
        if (n >= 0 || errno != EINTR) {
            return n;
        }
        if (timeout >= 0) {
            timeout = std::max(0, int((deadline - monotonic()) * 1000));
        }
    }
}

} // namespace rgds::run

namespace rgds::run {
// The first `count` bytes of a file (Python's open(...).read(count)): a header without reading an 8 MB engine or a
// 512 MB game. nullopt when the file cannot be opened.
inline std::optional<std::string> read_head(const fs::path& path, size_t count) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    std::string head(count, '\0');
    in.read(head.data(), std::streamsize(count));
    head.resize(size_t(in.gcount()));
    return head;
}
} // namespace rgds::run
