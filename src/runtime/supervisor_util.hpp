#pragma once
// Small pieces the supervisor needs that common.hpp does not have: an injectable clock (tests move time as the Python
// tests patch time.monotonic), Python dict-ordered field files, evdev records and ioctls, SHA-256, a ZIP name list,
// and the two BMP helpers (menu_snapshot.top_panel, save_library.state_thumbnail).
#include "common.hpp"

#include <array>
#include <deque>
#include <poll.h>
#include <set>
#ifdef __linux__
#include <linux/input.h>
#include <sys/ioctl.h>
#endif

namespace rgds::run::sup {

// ---- clocks: time.monotonic() / time.time(), replaceable by tests ------------------------------------------------

inline std::function<double()>& monotonic_source() {
    static std::function<double()> source = [] {
        return rgds::run::monotonic();
    };
    return source;
}

inline std::function<double()>& wall_source() {
    static std::function<double()> source = [] {
        return rgds::run::wall_time();
    };
    return source;
}

inline double now() {
    return monotonic_source()();
}

inline double wall() {
    return wall_source()();
}

// str(float) as Python prints it.
inline std::string pyfloat(double d) {
    return python_float(d);
}

// ---- Python dicts read from field files (insertion order, a repeated key keeps its first place) ------------------

struct Dict {
    OrderedFields items;

    const std::string* find(const std::string& key) const {
        for (auto& [k, v] : items) {
            if (k == key) {
                return &v;
            }
        }
        return nullptr;
    }

    std::string get(const std::string& key, const std::string& fallback = "") const {
        auto v = find(key);
        return v ? *v : fallback;
    }

    bool has(const std::string& key) const { return find(key) != nullptr; }

    void set(const std::string& key, const std::string& value) {
        for (auto& [k, v] : items) {
            if (k == key) {
                v = value;
                return;
            }
        }
        items.emplace_back(key, value);
    }

    void erase(const std::string& key) {
        items.erase(std::remove_if(items.begin(), items.end(), [&](auto& kv) { return kv.first == key; }), items.end());
    }
};

inline Dict read_dict(const fs::path& path) {
    Dict d;
    auto text = read_text(path);
    if (!text) {
        return d;
    }
    for (auto& line : split_lines(*text)) {
        auto at = line.find('=');
        if (at != std::string::npos) {
            d.set(line.substr(0, at), line.substr(at + 1));
        }
    }
    return d;
}

// write_fields that never throws past the caller's OSError handling: returns false on failure.
inline bool try_write_fields(const fs::path& path, const OrderedFields& fields, bool durable = true) {
    try {
        write_fields(path, fields, durable);
        return true;
    } catch (const OsError&) {
        return false;
    }
}

// Path.touch(): create if missing (no error if present).
inline void touch(const fs::path& path) {
    int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_CLOEXEC, 0666);
    if (fd < 0) {
        throw_errno(path.string());
    }
    ::close(fd);
}

inline void unlink_ok(const fs::path& path) {
    ::unlink(path.c_str());
}

inline fs::path with_suffix_text(const fs::path& path, const std::string& suffix) {
    return fs::path(path.string() + suffix);
}

// Path.with_suffix(".pending") (replaces the last suffix of the name).
inline fs::path with_suffix(const fs::path& path, const std::string& suffix) {
    auto p = path;
    return p.replace_extension(suffix);
}

// ---- evdev -------------------------------------------------------------------------------------------------------

// audio.EVENT = struct('llHHi'): the 64-bit struct input_event.
struct Event {
    int64_t sec, usec;
    uint16_t type, code;
    int32_t value;
};

constexpr size_t EVENT_SIZE = 24;

inline std::vector<Event> events(const std::string& data) {
    std::vector<Event> out;
    for (size_t at = 0; at + EVENT_SIZE <= data.size(); at += EVENT_SIZE) {
        Event e{};
        std::memcpy(&e.sec, data.data() + at, 8);
        std::memcpy(&e.usec, data.data() + at + 8, 8);
        std::memcpy(&e.type, data.data() + at + 16, 2);
        std::memcpy(&e.code, data.data() + at + 18, 2);
        std::memcpy(&e.value, data.data() + at + 20, 4);
        out.push_back(e);
    }
    return out;
}

inline std::string event_bytes(uint16_t type, uint16_t code, int32_t value) {
    std::string b(EVENT_SIZE, '\0');
    std::memcpy(&b[16], &type, 2);
    std::memcpy(&b[18], &code, 2);
    std::memcpy(&b[20], &value, 4);
    return b;
}

// os.read(fd, n): the bytes, "" at EOF; nullopt with errno set (EAGAIN = BlockingIOError).
inline std::optional<std::string> read_some(int fd, size_t n) {
    std::string buffer(n, '\0');
    ssize_t got;
    do {
        got = ::read(fd, buffer.data(), n);
    } while (got < 0 && errno == EINTR);
    if (got < 0) {
        return std::nullopt;
    }
    buffer.resize(size_t(got));
    return buffer;
}

// select.select(fds, [], [], 0): the readable ones.
inline std::vector<int> readable(const std::vector<int>& fds) {
    std::vector<int> out;
    if (fds.empty()) {
        return out;
    }
    std::vector<struct pollfd> p;
    for (int fd : fds) {
        p.push_back({fd, POLLIN, 0});
    }
    if (poll_retry(p.data(), p.size(), 0) <= 0) {
        return out;
    }
    for (auto& e : p) {
        if (e.revents & (POLLIN | POLLERR | POLLHUP)) {
            out.push_back(e.fd);
        }
    }
    return out;
}

// ioctl helpers; false when the device does not answer (always on macOS, where tests feed pipes instead).
inline bool ioctl_bytes(int fd, unsigned long request, void* buffer) {
#ifdef __linux__
    return ::ioctl(fd, request, buffer) >= 0;
#else
    (void)fd;
    (void)request;
    (void)buffer;
    errno = ENOTTY;
    return false;
#endif
}

constexpr unsigned long EVIOCGBIT_KEY_96 = 0x80604521; // EVIOCGBIT(EV_KEY, 96)
constexpr unsigned long EVIOCGNAME_128 = 0x80804506;   // EVIOCGNAME(128)
constexpr unsigned long EVIOCGKEY_96 = 0x80604518;     // EVIOCGKEY(96)
constexpr unsigned long EVIOCGSW_8 = 0x8008451b;       // EVIOCGSW(8)

inline unsigned long eviocgabs(int code) {
    return (2ul << 30) | (24ul << 16) | ((unsigned long)'E' << 8) | (0x40ul + code);
}

inline bool bit_set(const unsigned char* bits, int code) {
    return bits[code / 8] & (1 << (code % 8));
}

// sorted(Path('/dev/input').glob('event*'))
inline std::vector<fs::path> event_nodes(const fs::path& directory = "/dev/input") {
    std::vector<fs::path> nodes;
    std::error_code ec;
    for (auto& entry : fs::directory_iterator(directory, ec)) {
        if (starts_with(entry.path().filename().string(), "event")) {
            nodes.push_back(entry.path());
        }
    }
    std::sort(nodes.begin(), nodes.end());
    return nodes;
}

inline std::vector<fs::path> glob_sorted(const fs::path& folder, const std::string& prefix) {
    std::vector<fs::path> out;
    std::error_code ec;
    for (auto& entry : fs::directory_iterator(folder, ec)) {
        if (starts_with(entry.path().filename().string(), prefix)) {
            out.push_back(entry.path());
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

// ---- SHA-256 (save_library.digest) -------------------------------------------------------------------------------

class Sha256 {
    uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    unsigned char block[64];
    size_t used = 0;
    uint64_t length = 0;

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
            uint32_t t1 = hh + (rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25)) + ((e & f) ^ (~e & g)) + k[i] + w[i];
            uint32_t t2 = (rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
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
    void update(const void* data, size_t n) {
        auto p = static_cast<const unsigned char*>(data);
        length += n;
        while (n) {
            size_t take = std::min(n, 64 - used);
            std::memcpy(block + used, p, take);
            used += take;
            p += take;
            n -= take;
            if (used == 64) {
                compress(block);
                used = 0;
            }
        }
    }

    std::string hexdigest() {
        uint64_t bits = length * 8;
        unsigned char pad = 0x80;
        update(&pad, 1);
        unsigned char zero = 0;
        while (used != 56) {
            update(&zero, 1);
        }
        unsigned char len[8];
        for (int i = 0; i < 8; i++) {
            len[i] = (unsigned char)(bits >> (56 - 8 * i));
        }
        update(len, 8);
        char out[65];
        for (int i = 0; i < 8; i++) {
            std::snprintf(out + i * 8, 9, "%08x", h[i]);
        }
        return out;
    }
};

inline std::string sha256_file(const fs::path& path) {
    int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        throw_errno(path.string());
    }
    Sha256 h;
    std::vector<char> buffer(1 << 20);
    while (true) {
        auto n = ::read(fd, buffer.data(), buffer.size());
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n < 0) {
            int code = errno;
            ::close(fd);
            throw_errno(path.string(), code);
        }
        if (n == 0) {
            break;
        }
        h.update(buffer.data(), size_t(n));
    }
    ::close(fd);
    return h.hexdigest();
}

// ---- ZIP names (zipfile.ZipFile(...).namelist(), central directory only) -----------------------------------------

template <class Bytes> inline std::optional<std::vector<std::string>> zip_names_in(const Bytes& s, size_t end) {
    auto u16 = [&](size_t at) {
        return uint32_t(uint8_t(s[at])) | uint32_t(uint8_t(s[at + 1])) << 8;
    };
    auto u32 = [&](size_t at) {
        return u16(at) | u16(at + 2) << 16;
    };
    size_t count = u16(end + 10), offset = u32(end + 16);
    std::vector<std::string> names;
    for (size_t i = 0; i < count; i++) {
        if (offset + 46 > s.size() || u32(offset) != 0x02014b50) {
            return std::nullopt;
        }
        size_t n = u16(offset + 28), extra = u16(offset + 30), comment = u16(offset + 32);
        if (offset + 46 + n > s.size()) {
            return std::nullopt;
        }
        names.push_back(s.substr(offset + 46, n));
        offset += 46 + n + extra + comment;
    }
    return names;
}

inline std::optional<std::vector<std::string>> zip_names(const fs::path& path) {
    // As zipfile reads it: the end record from the last 64 KiB, then the central directory alone (an archive can be
    // hundreds of MB). Offsets below are kept relative to the whole file by reading from `base`.
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) {
        return std::nullopt;
    }
    const long long total = (long long)in.tellg();
    if (total < 22) {
        return std::nullopt;
    }
    auto read_at = [&](long long at, long long count) {
        std::string out(size_t(std::max(0LL, count)), '\0');
        in.clear();
        in.seekg(at);
        in.read(out.data(), std::streamsize(out.size()));
        out.resize(size_t(in.gcount()));
        return out;
    };
    const long long tail_at = std::max(0LL, total - 22 - 65535);
    std::string tail = read_at(tail_at, total - tail_at);
    size_t end_in_tail = std::string::npos;
    for (size_t at = tail.size() >= 22 ? tail.size() - 22 + 1 : 0; at-- > 0;) {
        if (uint8_t(tail[at]) == 0x50 && uint8_t(tail[at + 1]) == 0x4b && uint8_t(tail[at + 2]) == 0x05 &&
            uint8_t(tail[at + 3]) == 0x06) {
            end_in_tail = at;
            break;
        }
    }
    if (end_in_tail == std::string::npos) {
        return std::nullopt;
    }
    auto t16 = [&](size_t at) {
        return uint32_t(uint8_t(tail[at])) | uint32_t(uint8_t(tail[at + 1])) << 8;
    };
    const long long dir_size = t16(end_in_tail + 12) | (long long)t16(end_in_tail + 14) << 16;
    const long long dir_at = t16(end_in_tail + 16) | (long long)t16(end_in_tail + 18) << 16;
    if (dir_at + dir_size > total) {
        return std::nullopt;
    }
    // The bytes from the directory to the end record, placed at their real offsets in a sparse view.
    const long long base = dir_at;
    const std::string s = read_at(base, (tail_at + (long long)end_in_tail + 22) - base);

    struct View {
        const std::string& bytes;
        long long base;

        size_t size() const { return size_t(base) + bytes.size(); }

        // a corrupt offset before the directory reads as zero bytes, so the signature check refuses it
        char operator[](size_t at) const { return at < size_t(base) ? '\0' : bytes[at - size_t(base)]; }

        std::string substr(size_t at, size_t n) const {
            return at < size_t(base) ? "" : bytes.substr(at - size_t(base), n);
        }
    } view{s, base};

    return zip_names_in(view, (size_t)(tail_at + (long long)end_in_tail));
}

// ---- BMP ---------------------------------------------------------------------------------------------------------

inline uint32_t le32(const std::string& d, size_t at) {
    return uint32_t(uint8_t(d[at])) | uint32_t(uint8_t(d[at + 1])) << 8 | uint32_t(uint8_t(d[at + 2])) << 16 |
           uint32_t(uint8_t(d[at + 3])) << 24;
}

inline uint16_t le16(const std::string& d, size_t at) {
    return uint16_t(uint8_t(d[at]) | uint8_t(d[at + 1]) << 8);
}

inline void put32(std::string& out, uint32_t v) {
    for (int i = 0; i < 4; i++) {
        out += char((v >> (8 * i)) & 0xff);
    }
}

inline void put16(std::string& out, uint16_t v) {
    out += char(v & 0xff);
    out += char(v >> 8);
}

// menu_snapshot.top_panel: the paused game's backdrop, cropped from SDL's capture. Throws LaunchError (ValueError).
inline void top_panel(const fs::path& source, const fs::path& destination) {
    if (size_of(source) > 16 * 1024 * 1024) {
        throw LaunchError("Capture exceeds budget");
    }
    auto content = read_file(source);
    if (!content) {
        throw_errno(source.string());
    }
    const auto& data = *content;
    if (data.size() < 54 || data.compare(0, 2, "BM") != 0) {
        throw LaunchError("Invalid capture");
    }
    uint32_t offset = le32(data, 10), header = le32(data, 14);
    int32_t width = int32_t(le32(data, 18)), height = int32_t(le32(data, 22));
    uint16_t planes = le16(data, 26), bits = le16(data, 28);
    uint32_t compression = le32(data, 30);
    if (header < 40 || planes != 1 || (bits != 24 && bits != 32) || (compression != 0 && compression != 3) ||
        !(0 < width && width <= 2560) || !(0 < std::abs(height) && std::abs(height) <= 1920)) {
        throw LaunchError("Unsupported capture");
    }
    if (compression == 3 && (bits != 32 || data.size() < 66 || le32(data, 54) != 0xff0000 || le32(data, 58) != 0xff00 ||
                             le32(data, 62) != 0xff)) {
        throw LaunchError("Unsupported capture masks");
    }
    long h = std::abs(height);
    long stride = (long(width) * bits / 8 + 3) & ~3L;
    if (offset < 14 + header || long(data.size()) < long(offset) + stride * h) {
        throw LaunchError("Truncated capture");
    }
    long crop_w = width >= h * 2 ? width / 2 : width;
    long crop_h = h >= long(width) * 3 / 2 ? h / 2 : h;
    long out_w = std::min(640L, crop_w), out_h = std::min(480L, crop_h);
    long out_stride = (out_w * 3 + 3) & ~3L;
    std::string pixels(size_t(out_stride * out_h), '\0');
    long depth = bits / 8;
    for (long y = 0; y < out_h; y++) {
        long sy = y * crop_h / out_h;
        long row = offset + (height < 0 ? sy : h - 1 - sy) * stride;
        for (long x = 0; x < out_w; x++) {
            long start = row + x * crop_w / out_w * depth;
            std::memcpy(&pixels[size_t(y * out_stride + x * 3)], &data[size_t(start)], 3);
        }
    }
    std::string result = "BM";
    put32(result, uint32_t(54 + pixels.size()));
    put16(result, 0);
    put16(result, 0);
    put32(result, 54);
    put32(result, 40);
    put32(result, uint32_t(out_w));
    put32(result, uint32_t(int32_t(-out_h)));
    put16(result, 1);
    put16(result, 24);
    put32(result, 0);
    put32(result, uint32_t(pixels.size()));
    for (int i = 0; i < 4; i++) {
        put32(result, 0);
    }
    write_then_replace(with_suffix(destination, ".pending"), destination, result + pixels);
}

// save_library.state_thumbnail: the 128x96 picture a DSCore state carries, as a 24-bit BMP; nullopt without one.
inline std::optional<std::string> state_thumbnail(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw_errno(path.string());
    }
    std::string head(64 + 128 * 96 * 2, '\0');
    in.read(head.data(), std::streamsize(head.size()));
    head.resize(size_t(in.gcount()));
    if (head.size() < 64 + 128 * 96 * 2 || head.compare(0, 4, "DSST") != 0 || head.compare(8, 4, "HEAD") != 0 ||
        le32(head, 56) != 128 || le32(head, 60) != 96) {
        return std::nullopt;
    }
    const char* pixels = head.data() + 64;
    if (std::all_of(pixels, pixels + 128 * 96 * 2, [](char c) { return c == 0; })) {
        return std::nullopt;
    }
    std::string body;
    body.reserve(128 * 96 * 3);
    for (int y = 95; y >= 0; y--) {
        for (int x = 0; x < 128; x++) {
            unsigned v = uint8_t(pixels[(y * 128 + x) * 2]) | uint8_t(pixels[(y * 128 + x) * 2 + 1]) << 8;
            unsigned r = v >> 11, g = (v >> 5) & 63, b = v & 31;
            body += char(b << 3 | b >> 2);
            body += char(g << 2 | g >> 4);
            body += char(r << 3 | r >> 2);
        }
    }
    std::string header = "BM";
    put32(header, uint32_t(54 + body.size()));
    put32(header, 0);
    put32(header, 54);
    put32(header, 40);
    put32(header, 128);
    put32(header, 96);
    put16(header, 1);
    put16(header, 24);
    put32(header, 0);
    put32(header, uint32_t(body.size()));
    header += std::string(16, '\0');
    return header + body;
}

// ---- processes the supervisor holds (the engine, the menu helper) -----------------------------------------------

// What GameMenu needs of a process: subprocess.Popen's surface. Tests pass fakes.
struct Proc {
    virtual ~Proc() = default;
    virtual long pid() const = 0;
    virtual std::optional<int> poll() = 0;
    virtual std::optional<int> wait(double timeout = -1) = 0;
    virtual void send_signal(int sig) = 0;

    virtual void terminate() { send_signal(SIGTERM); }

    virtual void kill() { send_signal(SIGKILL); }
};

// A Child the runner owns, seen through Proc (not owned).
struct ChildRef : Proc {
    Child& child;

    explicit ChildRef(Child& c) : child(c) {}

    long pid() const override { return child.pid; }

    std::optional<int> poll() override { return child.poll(); }

    std::optional<int> wait(double timeout) override { return child.wait(timeout); }

    void send_signal(int sig) override { child.send_signal(sig); }
};

// A Child this object owns (the menu helper).
struct OwnedChild : Proc {
    Child child;

    explicit OwnedChild(Child&& c) : child(std::move(c)) {}

    long pid() const override { return child.pid; }

    std::optional<int> poll() override { return child.poll(); }

    std::optional<int> wait(double timeout) override { return child.wait(timeout); }

    void send_signal(int sig) override { child.send_signal(sig); }
};

// Path(p).stem
inline std::string stem_of(const fs::path& p) {
    auto t = path_text(p);
    auto name = t.substr(t.find_last_of('/') == std::string::npos ? 0 : t.find_last_of('/') + 1);
    auto dot = name.rfind('.');
    if (dot == std::string::npos || dot == 0 || dot == name.size() - 1) {
        return name;
    }
    return name.substr(0, dot);
}

inline void say(const std::string& line) {
    std::cout << line << std::endl;
}

inline void warn(const std::string& line) {
    std::cerr << line << std::endl;
}

// The runtime folder beside the release: app/runtime (where the Python jobs the supervisor still runs live).
inline std::string python_script(const fs::path& app, const std::string& name) {
    return (app / "runtime" / name).string();
}

} // namespace rgds::run::sup
