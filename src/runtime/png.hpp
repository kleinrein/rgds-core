#pragma once
// Pictures for rgds-run: runtime/screenshots.py's Picture, BMP and PNG code (docs/CPP_RUNTIME_PLAN.md, phase 4).
// SDL's 24/32-bit BMPs in, our 24-bit top-down BMPs and 8-bit RGB PNGs out; nearest-neighbour scaling so a game's
// pixels stay sharp. zlib is loaded when first needed (the build links none), as plan_util.hpp's ZIP reader does;
// with the same zlib and level the PNGs come out byte for byte as Python's zlib.compress writes them.
#include "common.hpp"
#include "plan_util.hpp"

#include <dlfcn.h>

namespace rgds::run::png {

constexpr int MAX_SIDE = 2560;
constexpr long long BUDGET = 16LL * 1024 * 1024;

// screenshots.Picture: packed RGB rows, top row first.
struct Picture {
    int width = 0, height = 0;
    std::string rgb;
    Picture() = default;

    Picture(int w, int h, std::string pixels) : width(w), height(h), rgb(std::move(pixels)) {
        if (rgb.size() != size_t(w) * size_t(h) * 3) {
            throw LaunchError("Picture size mismatch");
        }
    }

    const char* row(int y) const { return rgb.data() + size_t(y) * size_t(width) * 3; }

    Picture crop(int x, int y, int w, int h) const {
        std::string out;
        out.reserve(size_t(w) * size_t(h) * 3);
        for (int r = y; r < y + h; r++) {
            out.append(rgb, (size_t(r) * width + x) * 3, size_t(w) * 3);
        }
        return Picture(w, h, std::move(out));
    }
};

// ---- zlib (compress2 for PNGs; inflate through plan_util's loader) -----------------------------------------------

struct ZlibCompress {
    using Compress2 = int (*)(unsigned char*, unsigned long*, const unsigned char*, unsigned long, int);
    using Bound = unsigned long (*)(unsigned long);
    using Crc = unsigned long (*)(unsigned long, const unsigned char*, unsigned int);
    Compress2 compress2 = nullptr;
    Bound bound = nullptr;
    Crc crc32 = nullptr;

    ZlibCompress() {
        for (auto name : {"libz.so.1", "libz.so", "libz.1.dylib", "libz.dylib", "/usr/lib/libz.1.dylib"}) {
            void* handle = ::dlopen(name, RTLD_NOW | RTLD_LOCAL);
            if (!handle) {
                continue;
            }
            compress2 = reinterpret_cast<Compress2>(::dlsym(handle, "compress2"));
            bound = reinterpret_cast<Bound>(::dlsym(handle, "compressBound"));
            crc32 = reinterpret_cast<Crc>(::dlsym(handle, "crc32"));
            if (compress2 && bound && crc32) {
                return;
            }
            compress2 = nullptr;
        }
    }

    static const ZlibCompress& get() {
        static ZlibCompress z;
        return z;
    }

    bool ok() const { return compress2 != nullptr; }
};

// zlib.compress(data, level); throws Unsupported without a zlib (the Python script answers then).
inline std::string zlib_compress(const std::string& data, int level) {
    auto& z = ZlibCompress::get();
    if (!z.ok()) {
        throw Unsupported("no zlib to write a PNG");
    }
    unsigned long size = z.bound(data.size());
    std::string out(size, '\0');
    int r = z.compress2(reinterpret_cast<unsigned char*>(out.data()), &size,
                        reinterpret_cast<const unsigned char*>(data.data()), data.size(), level);
    if (r != 0) {
        throw LaunchError("Error " + std::to_string(r) + " while compressing data");
    }
    out.resize(size);
    return out;
}

// zlib.decompress(data): a whole zlib stream, any size out.
inline std::string zlib_decompress(const std::string& data) {
    auto& z = Zlib::get();
    if (!z.ok()) {
        throw Unsupported("no zlib to read a PNG");
    }
    Zlib::Stream s{};
    s.next_in = reinterpret_cast<const unsigned char*>(data.data());
    s.avail_in = unsigned(data.size());
    if (z.init(&s, 15, z.version(), int(sizeof(Zlib::Stream))) != 0) {
        throw LaunchError("Error while decompressing data");
    }
    std::string out;
    char buffer[1 << 16];
    int r = 0;
    do {
        s.next_out = reinterpret_cast<unsigned char*>(buffer);
        s.avail_out = sizeof buffer;
        r = z.inflate(&s, 0);
        if (r != 0 && r != 1) {
            std::string message = s.msg ? s.msg : "invalid data";
            z.end(&s);
            throw LaunchError("Error " + std::to_string(r) + " while decompressing data: " + message);
        }
        out.append(buffer, sizeof buffer - s.avail_out);
        if (r == 0 && s.avail_in == 0 && s.avail_out != 0) {
            z.end(&s);
            throw LaunchError("Error -5 while decompressing data: incomplete or truncated stream");
        }
    } while (r != 1);
    z.end(&s);
    return out;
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

inline void put32be(std::string& out, uint32_t v) {
    for (int i = 3; i >= 0; i--) {
        out += char((v >> (8 * i)) & 0xff);
    }
}

inline uint32_t be32(const std::string& d, size_t at) {
    return uint32_t(uint8_t(d[at])) << 24 | uint32_t(uint8_t(d[at + 1])) << 16 | uint32_t(uint8_t(d[at + 2])) << 8 |
           uint32_t(uint8_t(d[at + 3]));
}

// screenshots.read_bmp: SDL's uncompressed 24/32-bit BMP (what the bridge and the launcher capture write).
inline Picture read_bmp(const fs::path& path) {
    struct stat st{};
    if (::stat(path.c_str(), &st) != 0) {
        throw_errno(path.string());
    }
    if (st.st_size > BUDGET) {
        throw LaunchError("Capture exceeds budget");
    }
    auto data = read_file(path);
    if (!data) {
        throw_errno(path.string());
    }
    auto& d = *data;
    if (d.size() < 54 || d.compare(0, 2, "BM") != 0) {
        throw LaunchError("Invalid capture");
    }
    uint32_t offset = le32(d, 10), header = le32(d, 14);
    int32_t width = int32_t(le32(d, 18)), height = int32_t(le32(d, 22));
    uint16_t planes = le16(d, 26), bits = le16(d, 28);
    uint32_t compression = le32(d, 30);
    if (header < 40 || planes != 1 || (bits != 24 && bits != 32) || (compression != 0 && compression != 3) ||
        !(0 < width && width <= MAX_SIDE && 0 < std::abs((long long)height) &&
          std::abs((long long)height) <= MAX_SIDE)) {
        throw LaunchError("Unsupported capture");
    }
    int order[3] = {2, 1, 0}; // BGR(A) in the file
    if (compression == 3) {
        if (bits != 32 || d.size() < 66) {
            throw LaunchError("Unsupported capture masks");
        }
        for (int c = 0; c < 3; c++) {
            uint32_t mask = le32(d, 54 + 4 * size_t(c));
            int shift = mask == 0xff ? 0 : mask == 0xff00 ? 1 : mask == 0xff0000 ? 2 : mask == 0xff000000u ? 3 : -1;
            if (shift < 0) {
                throw LaunchError("Unsupported capture masks");
            }
            order[c] = shift;
        }
    }
    int h = int(std::abs((long long)height)), step = bits / 8;
    size_t stride = (size_t(width) * step + 3) & ~size_t(3);
    if (offset < 14 + header || d.size() < offset + stride * size_t(h)) {
        throw LaunchError("Truncated capture");
    }
    std::string rgb(size_t(width) * h * 3, '\0');
    for (int y = 0; y < h; y++) {
        size_t row = offset + size_t(height < 0 ? y : h - 1 - y) * stride;
        char* target = rgb.data() + size_t(y) * width * 3;
        for (int x = 0; x < width; x++) {
            for (int c = 0; c < 3; c++) {
                target[x * 3 + c] = d[row + size_t(x) * step + order[c]];
            }
        }
    }
    return Picture(width, h, std::move(rgb));
}

// screenshots.atomic_write: .<name>.pending beside it, then replaced.
inline void atomic_write(const fs::path& path, const std::string& data) {
    auto pending = path.parent_path() / ("." + path.filename().string() + ".pending");
    write_then_replace(pending, path, data);
}

// screenshots.write_bmp: 24-bit, top-down (negative height), 2835 px/m.
inline std::string bmp_bytes(const Picture& p) {
    size_t stride = (size_t(p.width) * 3 + 3) & ~size_t(3);
    std::string body;
    body.reserve(stride * p.height);
    for (int y = 0; y < p.height; y++) {
        const char* row = p.row(y);
        for (int x = 0; x < p.width; x++) {
            body += row[x * 3 + 2];
            body += row[x * 3 + 1];
            body += row[x * 3];
        }
        body.append(stride - size_t(p.width) * 3, '\0');
    }
    std::string out = "BM";
    put32(out, uint32_t(54 + body.size()));
    put16(out, 0);
    put16(out, 0);
    put32(out, 54);
    put32(out, 40);
    put32(out, uint32_t(p.width));
    put32(out, uint32_t(-p.height));
    put16(out, 1);
    put16(out, 24);
    put32(out, 0);
    put32(out, uint32_t(body.size()));
    put32(out, 2835);
    put32(out, 2835);
    put32(out, 0);
    put32(out, 0);
    return out + body;
}

inline void write_bmp(const fs::path& path, const Picture& p) {
    atomic_write(path, bmp_bytes(p));
}

// ---- PNG ---------------------------------------------------------------------------------------------------------

inline std::string png_chunk(const std::string& kind, const std::string& payload) {
    std::string out;
    put32be(out, uint32_t(payload.size()));
    auto body = kind + payload;
    out += body;
    put32be(out, crc32_update(0, reinterpret_cast<const unsigned char*>(body.data()), body.size()));
    return out;
}

// screenshots.encode_png: filter none on every row, zlib at `level`.
inline std::string encode_png(const Picture& p, int level = 6) {
    std::string raw;
    raw.reserve((size_t(p.width) * 3 + 1) * p.height);
    for (int y = 0; y < p.height; y++) {
        raw += '\0';
        raw.append(p.row(y), size_t(p.width) * 3);
    }
    std::string header;
    put32be(header, uint32_t(p.width));
    put32be(header, uint32_t(p.height));
    header += std::string("\x08\x02\x00\x00\x00", 5);
    return std::string("\x89PNG\r\n\x1a\n", 8) + png_chunk("IHDR", header) +
           png_chunk("IDAT", zlib_compress(raw, level)) + png_chunk("IEND", "");
}

// screenshots.decode_png: our own PNGs only (8-bit RGB or RGBA, not interlaced).
inline Picture decode_png(const std::string& data) {
    if (data.size() < 8 || data.compare(0, 8, std::string("\x89PNG\r\n\x1a\n", 8)) != 0) {
        throw LaunchError("Not a PNG");
    }
    size_t at = 8;
    std::string idat;
    bool have_header = false;
    uint32_t width = 0, height = 0;
    int depth = 0, colour = 0, interlace = 0;
    while (at + 8 <= data.size()) {
        uint32_t length = be32(data, at);
        auto kind = data.substr(at + 4, 4);
        auto payload = data.substr(std::min(data.size(), at + 8), length);
        at += 12 + size_t(length);
        if (kind == "IHDR") {
            if (payload.size() != 13) {
                throw LaunchError("unpack requires a buffer of 13 bytes");
            }
            width = be32(payload, 0);
            height = be32(payload, 4);
            depth = uint8_t(payload[8]);
            colour = uint8_t(payload[9]);
            interlace = uint8_t(payload[12]);
            have_header = true;
        } else if (kind == "IDAT") {
            idat += payload;
        } else if (kind == "IEND") {
            break;
        }
    }
    if (!have_header) {
        throw LaunchError("PNG without a header");
    }
    if (depth != 8 || (colour != 2 && colour != 6) || interlace || !(0 < width && width <= MAX_SIDE) ||
        !(0 < height && height <= MAX_SIDE)) {
        throw LaunchError("Unsupported PNG");
    }
    int step = colour == 2 ? 3 : 4;
    auto raw = zlib_decompress(idat);
    size_t stride = size_t(width) * step;
    if (raw.size() < (stride + 1) * height) {
        throw LaunchError("Truncated PNG");
    }
    std::vector<uint8_t> previous(stride, 0), line(stride);
    std::string rgb;
    rgb.reserve(size_t(width) * height * 3);
    for (uint32_t y = 0; y < height; y++) {
        int kind = uint8_t(raw[y * (stride + 1)]);
        std::memcpy(line.data(), raw.data() + y * (stride + 1) + 1, stride);
        if (kind == 1) {
            for (size_t x = size_t(step); x < stride; x++) {
                line[x] = uint8_t(line[x] + line[x - step]);
            }
        } else if (kind == 2) {
            for (size_t x = 0; x < stride; x++) {
                line[x] = uint8_t(line[x] + previous[x]);
            }
        } else if (kind == 3) {
            for (size_t x = 0; x < stride; x++) {
                int left = x >= size_t(step) ? line[x - step] : 0;
                line[x] = uint8_t(line[x] + (left + previous[x]) / 2);
            }
        } else if (kind == 4) {
            for (size_t x = 0; x < stride; x++) {
                int a = x >= size_t(step) ? line[x - step] : 0, b = previous[x],
                    c = x >= size_t(step) ? previous[x - step] : 0;
                int p = a + b - c, pa = std::abs(p - a), pb = std::abs(p - b), pc = std::abs(p - c);
                line[x] = uint8_t(line[x] + (pa <= pb && pa <= pc ? a : pb <= pc ? b : c));
            }
        } else if (kind) {
            throw LaunchError("Bad PNG filter");
        }
        previous = line;
        for (uint32_t x = 0; x < width; x++) {
            for (int c = 0; c < 3; c++) {
                rgb += char(line[size_t(x) * step + c]);
            }
        }
    }
    return Picture(int(width), int(height), std::move(rgb));
}

// ---- geometry ----------------------------------------------------------------------------------------------------

// screenshots.scale: nearest neighbour; source column x*w//width, row y*h//height (what Python's strided copies pick).
inline Picture scale(const Picture& p, int width, int height) {
    auto columns = std::vector<size_t>(static_cast<size_t>(width));
    for (int x = 0; x < width; x++) {
        columns[size_t(x)] = size_t((long long)x * p.width / width) * 3;
    }
    std::string out;
    out.reserve(size_t(width) * height * 3);
    std::string line;
    int last = -1;
    for (int y = 0; y < height; y++) {
        int source = int((long long)y * p.height / height);
        if (source != last) {
            last = source;
            line.assign(size_t(width) * 3, '\0');
            const char* row = p.row(source);
            for (int x = 0; x < width; x++) {
                for (int c = 0; c < 3; c++) {
                    line[size_t(x) * 3 + c] = row[columns[size_t(x)] + c];
                }
            }
        }
        out += line;
    }
    return Picture(width, height, std::move(out));
}

// screenshots.stack: upper screen above the lower one, the narrower centred on black.
inline Picture stack(const Picture& top, const Picture& bottom) {
    int width = std::max(top.width, bottom.width);
    std::string out;
    for (auto* p : {&top, &bottom}) {
        int left = (width - p->width) / 2;
        for (int y = 0; y < p->height; y++) {
            out.append(size_t(left) * 3, '\0');
            out.append(p->row(y), size_t(p->width) * 3);
            out.append(size_t(width - p->width - left) * 3, '\0');
        }
    }
    return Picture(width, top.height + bottom.height, std::move(out));
}

// screenshots.split_combined: one window across both panels (side by side or stacked) into (top, bottom).
inline std::pair<Picture, std::optional<Picture>> split_combined(const Picture& p) {
    if (p.width >= p.height * 2) {
        int half = p.width / 2;
        return {p.crop(0, 0, half, p.height), p.crop(half, 0, half, p.height)};
    }
    if (p.height >= p.width * 3 / 2) {
        int half = p.height / 2;
        return {p.crop(0, 0, p.width, half), p.crop(0, half, p.width, half)};
    }
    return {p, std::nullopt};
}

// screenshots.fit
inline Picture fit(const Picture& p, int width, int height) {
    if (p.width <= width && p.height <= height) {
        return p;
    }
    double ratio = std::min(double(width) / p.width, double(height) / p.height);
    return scale(p, std::max(1, int(p.width * ratio)), std::max(1, int(p.height * ratio)));
}

} // namespace rgds::run::png
