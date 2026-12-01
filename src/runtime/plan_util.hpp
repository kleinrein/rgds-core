#pragma once
// Small pieces the launch plans need that Python's standard library gave them: pathlib's suffix and stem, SHA-256
// (hashlib), a ZIP reader (zipfile), configparser's read and write, and zoneinfo's offsets.
#include "common.hpp"

#include <array>
#include <dlfcn.h>
#include <regex>
#include <set>

#ifdef __APPLE__
#include <CommonCrypto/CommonDigest.h>
#endif

namespace rgds::run {

// ---- pathlib -----------------------------------------------------------------------------------------------------

// PurePath.name of Python's normalised text.
inline std::string py_name(const fs::path& p) {
    auto t = path_text(p);
    auto at = t.rfind('/');
    return at == std::string::npos ? t : t.substr(at + 1);
}

// PurePath.suffix (3.14: a lone trailing dot counts; a leading one does not).
inline std::string py_suffix(const fs::path& p) {
    auto name = py_name(p);
    if (name == "." || name == "..") {
        return "";
    }
    auto i = name.rfind('.');
    if (i == std::string::npos || i == 0) {
        return "";
    }
    return name.substr(i);
}

inline std::string py_suffix_lower(const fs::path& p) {
    return lower(py_suffix(p));
}

inline std::string py_stem(const fs::path& p) {
    auto name = py_name(p), suffix = py_suffix(p);
    return name.substr(0, name.size() - suffix.size());
}

inline fs::path py_parent(const fs::path& p) {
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

// str(path) as Python prints it.
inline std::string S(const fs::path& p) {
    return path_text(p);
}

// Path.parents, nearest first (for an absolute path, "/" last).
inline std::vector<fs::path> py_parents(const fs::path& p) {
    std::vector<fs::path> out;
    auto t = path_text(p);
    while (true) {
        auto parent = py_parent(t).string();
        if (parent == t) {
            break;
        }
        out.push_back(parent);
        t = parent;
    }
    return out;
}

// Path.with_name
inline fs::path with_name(const fs::path& p, const std::string& name) {
    return py_parent(p) / name;
}

// ---- SHA-256 -----------------------------------------------------------------------------------------------------

class Sha256 {
#ifdef __APPLE__
    CC_SHA256_CTX ctx{};

public:
    Sha256() { CC_SHA256_Init(&ctx); }

    void update(const void* data, size_t n) {
        const unsigned char* d = static_cast<const unsigned char*>(data);
        while (n) {
            auto chunk = (CC_LONG)std::min<size_t>(n, 1u << 30);
            CC_SHA256_Update(&ctx, d, chunk);
            d += chunk;
            n -= chunk;
        }
    }

    std::array<unsigned char, 32> digest() {
        std::array<unsigned char, 32> out{};
        CC_SHA256_Final(out.data(), &ctx);
        return out;
    }
#else
    // OpenSSL's libcrypto when the system has it (the ARMv8 SHA instructions), else a plain implementation.
    using InitFn = int (*)(void*);
    using UpdateFn = int (*)(void*, const void*, size_t);
    using FinalFn = int (*)(unsigned char*, void*);

    struct Library {
        InitFn init = nullptr;
        UpdateFn update = nullptr;
        FinalFn final = nullptr;

        Library() {
            for (auto name : {"libcrypto.so.3", "libcrypto.so.1.1", "libcrypto.so"}) {
                void* handle = ::dlopen(name, RTLD_NOW | RTLD_LOCAL);
                if (!handle) {
                    continue;
                }
                init = reinterpret_cast<InitFn>(::dlsym(handle, "SHA256_Init"));
                update = reinterpret_cast<UpdateFn>(::dlsym(handle, "SHA256_Update"));
                final = reinterpret_cast<FinalFn>(::dlsym(handle, "SHA256_Final"));
                if (init && update && final) {
                    return;
                }
                init = nullptr;
            }
        }
    };

    static const Library& library() {
        static Library l;
        return l;
    }

    alignas(16) unsigned char openssl[256]{};
    bool native = false;
    uint32_t h[8]{};
    unsigned char buffer[64]{};
    size_t used = 0;
    uint64_t length = 0;

    static uint32_t rotr(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

    void block(const unsigned char* p) {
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
            w[i] = uint32_t(p[4 * i]) << 24 | uint32_t(p[4 * i + 1]) << 16 | uint32_t(p[4 * i + 2]) << 8 | p[4 * i + 3];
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
    Sha256() {
        if (library().init && library().init(openssl)) {
            return;
        }
        native = true;
        static const uint32_t iv[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                       0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
        std::copy(iv, iv + 8, h);
    }

    void update(const void* data, size_t n) {
        if (!native) {
            library().update(openssl, data, n);
            return;
        }
        const unsigned char* p = static_cast<const unsigned char*>(data);
        length += n;
        while (n) {
            size_t take = std::min(n, 64 - used);
            std::memcpy(buffer + used, p, take);
            used += take;
            p += take;
            n -= take;
            if (used == 64) {
                block(buffer);
                used = 0;
            }
        }
    }

    std::array<unsigned char, 32> digest() {
        std::array<unsigned char, 32> out{};
        if (!native) {
            library().final(out.data(), openssl);
            return out;
        }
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
        for (int i = 0; i < 8; i++) {
            for (int j = 0; j < 4; j++) {
                out[size_t(4 * i + j)] = (unsigned char)(h[i] >> (24 - 8 * j));
            }
        }
        return out;
    }
#endif
    std::string hexdigest() {
        auto d = digest();
        static const char* hex = "0123456789abcdef";
        std::string s;
        for (auto c : d) {
            s += hex[c >> 4];
            s += hex[c & 15];
        }
        return s;
    }
};

// SHA-256 of a whole file, read in 1 MiB pieces.
inline std::string sha256_file(const fs::path& path, size_t chunk = 1 << 20) {
    int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        throw_errno(path.string());
    }
    Sha256 h;
    std::vector<char> buffer(chunk);
    while (true) {
        auto n = ::read(fd, buffer.data(), buffer.size());
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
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

// ---- CRC-32 and zlib ---------------------------------------------------------------------------------------------

inline uint32_t crc32_update(uint32_t crc, const unsigned char* p, size_t n) {
    static uint32_t table[256];
    static bool ready = false;
    if (!ready) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) {
                c = c & 1 ? 0xedb88320u ^ (c >> 1) : c >> 1;
            }
            table[i] = c;
        }
        ready = true;
    }
    crc = ~crc;
    for (size_t i = 0; i < n; i++) {
        crc = table[(crc ^ p[i]) & 0xff] ^ (crc >> 8);
    }
    return ~crc;
}

// zlib's inflate, loaded when first needed: the build links no zlib.
struct Zlib {
    struct Stream {
        const unsigned char* next_in;
        unsigned int avail_in;
        unsigned long total_in;
        unsigned char* next_out;
        unsigned int avail_out;
        unsigned long total_out;
        const char* msg;
        void* state;
        void* zalloc;
        void* zfree;
        void* opaque;
        int data_type;
        unsigned long adler;
        unsigned long reserved;
    };

    using InitFn = int (*)(Stream*, int, const char*, int);
    using InflateFn = int (*)(Stream*, int);
    using EndFn = int (*)(Stream*);
    using VersionFn = const char* (*)();
    InitFn init = nullptr;
    InflateFn inflate = nullptr;
    EndFn end = nullptr;
    VersionFn version = nullptr;

    Zlib() {
        for (auto name : {"libz.so.1", "libz.so", "libz.1.dylib", "libz.dylib", "/usr/lib/libz.1.dylib"}) {
            void* handle = ::dlopen(name, RTLD_NOW | RTLD_LOCAL);
            if (!handle) {
                continue;
            }
            init = reinterpret_cast<InitFn>(::dlsym(handle, "inflateInit2_"));
            inflate = reinterpret_cast<InflateFn>(::dlsym(handle, "inflate"));
            end = reinterpret_cast<EndFn>(::dlsym(handle, "inflateEnd"));
            version = reinterpret_cast<VersionFn>(::dlsym(handle, "zlibVersion"));
            if (init && inflate && end && version) {
                return;
            }
            init = nullptr;
        }
    }

    static const Zlib& get() {
        static Zlib z;
        return z;
    }

    bool ok() const { return init != nullptr; }
};

// ---- zipfile -----------------------------------------------------------------------------------------------------

struct BadZip : LaunchError {
    using LaunchError::LaunchError;
};

inline std::string cp437_to_utf8(const std::string& raw) {
    static const uint16_t high[128] = {
        0xC7,   0xFC,   0xE9,   0xE2,   0xE4,   0xE0,   0xE5,   0xE7,   0xEA,   0xEB,   0xE8,   0xEF,   0xEE,
        0xEC,   0xC4,   0xC5,   0xC9,   0xE6,   0xC6,   0xF4,   0xF6,   0xF2,   0xFB,   0xF9,   0xFF,   0xD6,
        0xDC,   0xA2,   0xA3,   0xA5,   0x20A7, 0x192,  0xE1,   0xED,   0xF3,   0xFA,   0xF1,   0xD1,   0xAA,
        0xBA,   0xBF,   0x2310, 0xAC,   0xBD,   0xBC,   0xA1,   0xAB,   0xBB,   0x2591, 0x2592, 0x2593, 0x2502,
        0x2524, 0x2561, 0x2562, 0x2556, 0x2555, 0x2563, 0x2551, 0x2557, 0x255D, 0x255C, 0x255B, 0x2510, 0x2514,
        0x2534, 0x252C, 0x251C, 0x2500, 0x253C, 0x255E, 0x255F, 0x255A, 0x2554, 0x2569, 0x2566, 0x2560, 0x2550,
        0x256C, 0x2567, 0x2568, 0x2564, 0x2565, 0x2559, 0x2558, 0x2552, 0x2553, 0x256B, 0x256A, 0x2518, 0x250C,
        0x2588, 0x2584, 0x258C, 0x2590, 0x2580, 0x3B1,  0xDF,   0x393,  0x3C0,  0x3A3,  0x3C3,  0xB5,   0x3C4,
        0x3A6,  0x398,  0x3A9,  0x3B4,  0x221E, 0x3C6,  0x3B5,  0x2229, 0x2261, 0xB1,   0x2265, 0x2264, 0x2320,
        0x2321, 0xF7,   0x2248, 0xB0,   0x2219, 0xB7,   0x221A, 0x207F, 0xB2,   0x25A0, 0xA0};
    std::string out;
    for (unsigned char c : raw) {
        if (c < 0x80) {
            out += char(c);
        } else {
            JsonParser::put_utf8(out, high[c - 0x80]);
        }
    }
    return out;
}

struct ZipEntry {
    std::string filename;
    uint32_t external_attr = 0, crc = 0;
    uint64_t compress_size = 0, file_size = 0, header_offset = 0;
    uint16_t method = 0, flags = 0;

    bool is_dir() const { return ends_with(filename, "/"); }
};

// zipfile.ZipFile, read only: the central directory, and a member's bytes (stored or deflated).
class ZipReader {
    int fd = -1;
    long long size = 0;

    std::string read_at(uint64_t offset, size_t n) const {
        std::string out(n, '\0');
        size_t done = 0;
        while (done < n) {
            auto r = ::pread(fd, out.data() + done, n - done, off_t(offset + done));
            if (r < 0) {
                if (errno == EINTR) {
                    continue;
                }
                throw_errno("zip read");
            }
            if (r == 0) {
                break;
            }
            done += size_t(r);
        }
        out.resize(done);
        return out;
    }

    static uint16_t u16(const std::string& s, size_t at) {
        return uint16_t(static_cast<unsigned char>(s[at]) | static_cast<unsigned char>(s[at + 1]) << 8);
    }

    static uint32_t u32(const std::string& s, size_t at) {
        return uint32_t(u16(s, at)) | uint32_t(u16(s, at + 2)) << 16;
    }

public:
    std::vector<ZipEntry> entries;

    explicit ZipReader(const fs::path& path) {
        fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
        if (fd < 0) {
            throw_errno(path.string());
        }
        struct stat st{};
        ::fstat(fd, &st);
        size = st.st_size;
        try {
            load();
        } catch (...) {
            ::close(fd);
            fd = -1;
            throw;
        }
    }

    ZipReader(const ZipReader&) = delete;
    ZipReader& operator=(const ZipReader&) = delete;

    ~ZipReader() {
        if (fd >= 0) {
            ::close(fd);
        }
    }

    int descriptor() const { return fd; }

    void load() {
        if (size < 22) {
            throw BadZip("File is not a zip file");
        }
        long long eocd = -1;
        auto tail = read_at(uint64_t(size - 22), 22);
        if (tail.size() == 22 && tail.compare(0, 4, "PK\x05\x06") == 0 && u16(tail, 20) == 0) {
            eocd = size - 22;
        } else {
            long long start = std::max(0LL, size - (1 << 16) - 22);
            auto block = read_at(uint64_t(start), size_t(size - start));
            auto at = block.rfind(std::string("PK\x05\x06", 4));
            if (at == std::string::npos || at + 22 > block.size()) {
                throw BadZip("File is not a zip file");
            }
            eocd = start + (long long)at;
        }
        auto record = read_at(uint64_t(eocd), 22);
        uint64_t count = u16(record, 10), cd_size = u32(record, 12), cd_offset = u32(record, 16);
        if (count == 0xffff || cd_size == 0xffffffff || cd_offset == 0xffffffff) {
            throw Unsupported("ZIP64 archives are left to Python");
        }
        if (eocd >= 20) {
            auto locator = read_at(uint64_t(eocd - 20), 4);
            if (locator == std::string("PK\x06\x07", 4)) {
                throw Unsupported("ZIP64 archives are left to Python");
            }
        }
        long long concat = eocd - (long long)(cd_offset + cd_size);
        if (concat < 0) {
            throw BadZip("Bad offset for central directory");
        }
        auto cd = read_at(uint64_t(concat) + cd_offset, size_t(cd_size));
        size_t at = 0;
        while (at + 46 <= cd.size()) {
            if (cd.compare(at, 4, "PK\x01\x02") != 0) {
                throw BadZip("Bad magic number for central directory");
            }
            ZipEntry e;
            e.flags = u16(cd, at + 8);
            e.method = u16(cd, at + 10);
            e.crc = u32(cd, at + 16);
            e.compress_size = u32(cd, at + 20);
            e.file_size = u32(cd, at + 24);
            size_t n = u16(cd, at + 28), m = u16(cd, at + 30), k = u16(cd, at + 32);
            e.external_attr = u32(cd, at + 38);
            e.header_offset = u32(cd, at + 42) + uint64_t(concat);
            if (at + 46 + n > cd.size()) {
                throw BadZip("Bad central directory");
            }
            std::string raw = cd.substr(at + 46, n);
            auto nul = raw.find('\0');
            if (nul != std::string::npos) {
                raw.resize(nul);
            }
            e.filename = e.flags & 0x800 ? raw : cp437_to_utf8(raw);
            if (e.compress_size == 0xffffffff || e.file_size == 0xffffffff || u32(cd, at + 42) == 0xffffffff) {
                throw Unsupported("ZIP64 members are left to Python");
            }
            entries.push_back(e);
            at += 46 + n + m + k;
        }
    }

    std::vector<std::string> namelist() const {
        std::vector<std::string> names;
        for (auto& e : entries) {
            names.push_back(e.filename);
        }
        return names;
    }

    // ZipFile.open(member) streamed to sink in pieces; checks the CRC like zipfile does.
    void extract(const ZipEntry& e, const std::function<void(const char*, size_t)>& sink) const {
        if (e.flags & 1) {
            throw Unsupported("encrypted ZIP members are left to Python");
        }
        auto local = read_at(e.header_offset, 30);
        if (local.size() < 30 || local.compare(0, 4, "PK\x03\x04") != 0) {
            throw BadZip("Bad magic number for file header");
        }
        size_t n = u16(local, 26), m = u16(local, 28);
        uint64_t data = e.header_offset + 30 + n + m;
        uint32_t crc = 0;
        uint64_t produced = 0;
        auto emit = [&](const char* p, size_t len) {
            crc = crc32_update(crc, reinterpret_cast<const unsigned char*>(p), len);
            produced += len;
            sink(p, len);
        };
        const size_t piece = 1 << 20;
        if (e.method == 0) {
            uint64_t left = e.compress_size, at = data;
            while (left) {
                auto chunk = read_at(at, size_t(std::min<uint64_t>(left, piece)));
                if (chunk.empty()) {
                    throw BadZip("Truncated file header");
                }
                emit(chunk.data(), chunk.size());
                left -= chunk.size();
                at += chunk.size();
            }
        } else if (e.method == 8) {
            auto& z = Zlib::get();
            if (!z.ok()) {
                throw Unsupported("no zlib to inflate this archive");
            }
            Zlib::Stream s{};
            if (z.init(&s, -15, z.version(), int(sizeof s)) != 0) {
                throw BadZip("Error -2 while preparing to decompress data");
            }
            std::vector<char> out(piece);
            uint64_t left = e.compress_size, at = data;
            int result = 0;
            std::string chunk;
            try {
                while (result != 1) { // Z_STREAM_END
                    if (s.avail_in == 0 && left) {
                        chunk = read_at(at, size_t(std::min<uint64_t>(left, piece)));
                        if (chunk.empty()) {
                            break;
                        }
                        left -= chunk.size();
                        at += chunk.size();
                        s.next_in = reinterpret_cast<const unsigned char*>(chunk.data());
                        s.avail_in = (unsigned int)chunk.size();
                    }
                    s.next_out = reinterpret_cast<unsigned char*>(out.data());
                    s.avail_out = (unsigned int)out.size();
                    result = z.inflate(&s, 0);
                    size_t got = out.size() - s.avail_out;
                    if (got) {
                        emit(out.data(), got);
                    }
                    if (result != 0 && result != 1) {
                        throw BadZip("Error -3 while decompressing data");
                    }
                    if (result == 0 && got == 0 && s.avail_in == 0 && left == 0) {
                        break;
                    }
                }
            } catch (...) {
                z.end(&s);
                throw;
            }
            z.end(&s);
        } else {
            throw Unsupported("ZIP compression method " + std::to_string(e.method) + " is left to Python");
        }
        if (produced != e.file_size || crc != e.crc) {
            throw BadZip("Bad CRC-32 for file '" + e.filename + "'");
        }
    }

    std::string read(const ZipEntry& e) const {
        std::string out;
        extract(e, [&](const char* p, size_t n) { out.append(p, n); });
        return out;
    }
};

// ---- configparser (ConfigParser(strict=False, interpolation=None), optionxform=str) -----------------------------

struct IniFile {
    using Section = std::vector<std::pair<std::string, std::string>>;
    Section defaults;
    std::vector<std::pair<std::string, Section>> sections;

    static void put(Section& s, const std::string& key, const std::string& value) {
        for (auto& [k, v] : s) {
            if (k == key) {
                v = value;
                return;
            }
        }
        s.emplace_back(key, value);
    }

    Section* find(const std::string& name) {
        for (auto& [n, s] : sections) {
            if (n == name) {
                return &s;
            }
        }
        return nullptr;
    }

    Section& section(const std::string& name) {
        if (auto s = find(name)) {
            return *s;
        }
        sections.emplace_back(name, Section{});
        return sections.back().second;
    }

    // ConfigParser.read_string; throws LaunchError for what configparser raises on.
    void read(const std::string& text) {
        // Sections by index (-1: DEFAULT); values as lists of lines until the end, as configparser joins them.
        struct Item {
            int section;
            std::string key;
            std::vector<std::string> lines;
        };

        std::vector<Item> items;
        int cursect = -2; // none yet
        long current = -1;
        size_t indent_level = 0;
        bool error = false;
        auto lines = split(text, '\n');
        if (!lines.empty() && lines.back().empty()) {
            lines.pop_back();
        }
        for (auto line : lines) {
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            auto stripped = strip(line);
            bool comment = starts_with(stripped, "#") || starts_with(stripped, ";");
            std::string value = comment ? "" : stripped;
            if (value.empty()) {
                // a blank line inside a value is kept (empty_lines_in_values), a comment line is not
                if (!comment && cursect != -2 && current >= 0) {
                    items[size_t(current)].lines.push_back("");
                }
                continue;
            }
            size_t cur_indent = line.find_first_not_of(" \t\n\r\f\v");
            if (cursect != -2 && current >= 0 && cur_indent > indent_level) {
                items[size_t(current)].lines.push_back(value);
                continue;
            }
            indent_level = cur_indent;
            if (value[0] == '[') {
                auto close = value.rfind(']');
                if (close != std::string::npos && close >= 2) {
                    auto name = value.substr(1, close - 1);
                    if (name == "DEFAULT") {
                        cursect = -1;
                    } else {
                        section(name);
                        for (size_t i = 0; i < sections.size(); i++) {
                            if (sections[i].first == name) {
                                cursect = int(i);
                            }
                        }
                    }
                    current = -1;
                    continue;
                }
            }
            if (cursect == -2) {
                throw LaunchError("File contains no section headers.");
            }
            auto delim = value.find_first_of("=:");
            auto key = delim == std::string::npos ? std::string() : value.substr(0, delim);
            while (!key.empty() && std::isspace(static_cast<unsigned char>(key.back()))) {
                key.pop_back();
            }
            if (key.empty()) {
                error = true;
                current = -1;
                continue;
            }
            auto val = strip(value.substr(delim + 1));
            current = -1;
            for (size_t i = 0; i < items.size(); i++) {
                if (items[i].section == cursect && items[i].key == key) {
                    items[i].lines = {val};
                    current = long(i);
                }
            }
            if (current < 0) {
                items.push_back({cursect, key, {val}});
                current = long(items.size() - 1);
            }
        }
        if (error) {
            throw LaunchError("Source contains parsing errors");
        }
        for (auto& item : items) {
            auto joined = join(item.lines, "\n");
            while (!joined.empty() && std::isspace(static_cast<unsigned char>(joined.back()))) {
                joined.pop_back();
            }
            put(item.section < 0 ? defaults : sections[size_t(item.section)].second, item.key, joined);
        }
    }

    std::string write() const {
        std::string out;
        auto one = [&](const std::string& name, const Section& s) {
            out += "[" + name + "]\n";
            for (auto& [k, v] : s) {
                std::string value;
                for (char c : v) {
                    value += c == '\n' ? std::string("\n\t") : std::string(1, c);
                }
                out += k + " = " + value + "\n";
            }
            out += "\n";
        };
        if (!defaults.empty()) {
            one("DEFAULT", defaults);
        }
        for (auto& [n, s] : sections) {
            one(n, s);
        }
        return out;
    }
};

// The updates section_config writes: sections and keys in the caller's order.
using IniUpdates = std::vector<std::pair<std::string, IniFile::Section>>;

// emulator_profiles.section_config
inline void section_config(const fs::path& path, const IniUpdates& updates) {
    IniFile config;
    if (path_exists(path)) {
        if (auto text = read_file(path)) {
            config.read(*text);
        }
    }
    for (auto& [name, values] : updates) {
        if (name == "DEFAULT") {
            throw LaunchError("Invalid section name: 'DEFAULT'");
        }
        auto& s = config.section(name);
        for (auto& [k, v] : values) {
            IniFile::put(s, k, v);
        }
    }
    auto content = config.write();
    if (is_file(path)) {
        auto current = read_text(path);
        if (current && *current == content) {
            return;
        }
    }
    make_dirs(py_parent(path));
    auto pending = with_name(path, py_name(path) + ".pending");
    try {
        write_then_replace(pending, path, content);
    } catch (...) {
        unlink_quiet(pending);
        throw;
    }
    unlink_quiet(pending);
}

// ---- zoneinfo ----------------------------------------------------------------------------------------------------

// emulators.timezone_value: the TZ for system.ini's timezone and dst (0 automatic, 1 forced on, 2 forced off).
inline std::string timezone_value(const Fields& fields) {
    auto zone = get(fields, "timezone", "Europe/Oslo");
    auto dst = get(fields, "dst");
    if ((dst != "1" && dst != "2") || zone == "UTC") {
        return zone;
    }
    // ZoneInfo(zone): a relative, normalised key naming a TZif file in the system's database; else the zone as is.
    if (zone.empty() || zone[0] == '/' || fs::path(zone).lexically_normal().string() != zone) {
        return zone;
    }
    for (auto& part : split(zone, '/')) {
        if (part.empty() || part == "." || part == "..") {
            return zone;
        }
    }
    fs::path file;
    for (auto root : {"/usr/share/zoneinfo", "/usr/lib/zoneinfo", "/usr/share/lib/zoneinfo", "/etc/zoneinfo"}) {
        auto candidate = fs::path(root) / zone;
        auto head = read_head(candidate, 4);
        if (head && is_file(candidate) && head->compare(0, 4, "TZif") == 0) {
            file = candidate;
            break;
        }
    }
    if (file.empty()) {
        return zone;
    }
    auto before = getenv_opt("TZ");
    ::setenv("TZ", file.c_str(), 1);
    ::tzset();
    time_t now = ::time(nullptr);
    struct tm local{};
    ::localtime_r(&now, &local);
    long offset = local.tm_gmtoff;
    long standard = offset;
    if (local.tm_isdst > 0) {
        bool found = false;
        for (int month : {0, 6}) {
            struct tm probe{};
            probe.tm_year = local.tm_year;
            probe.tm_mon = month;
            probe.tm_mday = 1;
            probe.tm_hour = 12;
            probe.tm_isdst = -1;
            time_t t = ::mktime(&probe);
            struct tm at{};
            ::localtime_r(&t, &at);
            if (at.tm_isdst == 0) {
                standard = at.tm_gmtoff;
                found = true;
                break;
            }
        }
        if (!found) {
            standard = offset - 3600;
        }
    }
    if (before) {
        ::setenv("TZ", before->c_str(), 1);
    } else {
        ::unsetenv("TZ");
    }
    ::tzset();
    long seconds = standard + (dst == "1" ? 3600 : 0);
    long magnitude = std::labs(seconds);
    long hours = magnitude / 3600, minutes = magnitude / 60 % 60;
    char rule[32], text[64];
    if (minutes) {
        std::snprintf(rule, sizeof rule, "%ld:%02ld", hours, minutes);
    } else {
        std::snprintf(rule, sizeof rule, "%ld", hours);
    }
    std::snprintf(text, sizeof text, "<%c%02ld%02ld>%c%s", seconds < 0 ? '-' : '+', hours, minutes,
                  seconds < 0 ? '+' : '-', rule);
    return text;
}

} // namespace rgds::run
