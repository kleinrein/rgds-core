// SPDX-License-Identifier: GPL-3.0-or-later
// Flipbook's exports, with no library: an animated GIF89a (LZW written here) and an indexed PNG frame sheet
// (deflate with fixed Huffman codes and a small LZ77 matcher, so long runs of paper come out small).
#pragma once
#include <algorithm>
#include <array>
#include <iterator>
#include <cstdint>
#include <string>
#include <vector>

namespace fb {

// ---------------------------------------------------------------------------------------------------------------
// GIF89a.

namespace gif_detail {

struct Bits {
    std::vector<uint8_t>& out;
    std::vector<uint8_t> block; // data sub-blocks of up to 255 bytes
    uint32_t acc = 0;
    int n = 0;

    explicit Bits(std::vector<uint8_t>& o) : out(o) {}

    void put(uint32_t code, int size) {
        acc |= code << n;
        n += size;
        while (n >= 8) {
            byte(uint8_t(acc));
            acc >>= 8;
            n -= 8;
        }
    }

    void byte(uint8_t b) {
        block.push_back(b);
        if (block.size() == 255) {
            flush_block();
        }
    }

    void flush_block() {
        if (block.empty()) {
            return;
        }
        out.push_back(uint8_t(block.size()));
        out.insert(out.end(), block.begin(), block.end());
        block.clear();
    }

    void finish() {
        if (n > 0) {
            byte(uint8_t(acc));
        }
        acc = 0;
        n = 0;
        flush_block();
        out.push_back(0); // block terminator
    }
};

// The image data of one frame: `pixels` are indexes below 1 << min_size.
inline void lzw(std::vector<uint8_t>& out, const std::vector<uint8_t>& pixels, int min_size) {
    const uint32_t clear = 1u << min_size, eoi = clear + 1;
    const int alphabet = 1 << min_size;
    out.push_back(uint8_t(min_size));
    Bits bits(out);
    // next[code * alphabet + byte]: the code for code's string plus byte, 0 when there is none yet.
    std::vector<uint16_t> next(size_t(4096) * alphabet, 0);
    int size = min_size + 1;
    uint32_t top = eoi; // the newest code in the table
    bits.put(clear, size);
    int32_t cur = -1;
    for (uint8_t p : pixels) {
        if (cur < 0) {
            cur = p;
            continue;
        }
        const size_t slot = size_t(cur) * alphabet + p;
        if (next[slot]) {
            cur = next[slot];
            continue;
        }
        bits.put(uint32_t(cur), size);
        next[slot] = uint16_t(++top);
        if (top >= (1u << size)) {
            size++;
        }
        if (top == 4095) {
            bits.put(clear, size);
            std::fill(next.begin(), next.end(), 0);
            size = min_size + 1;
            top = eoi;
        }
        cur = p;
    }
    if (cur >= 0) {
        bits.put(uint32_t(cur), size);
    }
    bits.put(eoi, size);
    bits.finish();
}

inline void u16(std::vector<uint8_t>& out, int v) {
    out.push_back(uint8_t(v));
    out.push_back(uint8_t(v >> 8));
}

} // namespace gif_detail

// The GIF written a frame at a time (an export streams to the card instead of holding the film): header(), then
// frame() for each picture, then trailer(); each returns the bytes to append.
class GifStream {
public:
    GifStream(int w, int h, const std::vector<uint32_t>& colours) : w_(w), h_(h) {
        while ((1 << bits_) < int(colours.size()) && bits_ < 8) {
            bits_++;
        }
        colours_ = colours;
    }

    std::vector<uint8_t> header() const {
        using namespace gif_detail;
        std::vector<uint8_t> out = {'G', 'I', 'F', '8', '9', 'a'};
        u16(out, w_);
        u16(out, h_);
        out.push_back(uint8_t(0x80 | ((bits_ - 1) << 4) | (bits_ - 1))); // a global table of 2^bits colours
        out.push_back(0);                                                // background: index 0
        out.push_back(0);                                                // square pixels
        for (int i = 0; i < (1 << bits_); i++) {
            const uint32_t c = i < int(colours_.size()) ? colours_[size_t(i)] : 0;
            out.push_back(uint8_t(c >> 16));
            out.push_back(uint8_t(c >> 8));
            out.push_back(uint8_t(c));
        }
        // Loop for ever (NETSCAPE2.0, count 0).
        const uint8_t loop[] = {0x21, 0xFF, 0x0B, 'N', 'E',  'T',  'S', 'C', 'A', 'P',
                                'E',  '2',  '.',  '0', 0x03, 0x01, 0,   0,   0};
        out.insert(out.end(), std::begin(loop), std::end(loop));
        return out;
    }

    // One picture (w x h indexes), shown `delay_cs` hundredths of a second.
    std::vector<uint8_t> frame(const std::vector<uint8_t>& pixels, int delay_cs) const {
        using namespace gif_detail;
        std::vector<uint8_t> out;
        // Graphic control: disposal 1 (leave in place, each frame covers the whole picture anyway), the delay.
        out.insert(out.end(), {0x21, 0xF9, 0x04, 0x04});
        u16(out, delay_cs);
        out.push_back(0);
        out.push_back(0);
        out.push_back(0x2C); // image descriptor: the whole canvas, no local table, not interlaced
        u16(out, 0);
        u16(out, 0);
        u16(out, w_);
        u16(out, h_);
        out.push_back(0);
        lzw(out, pixels, bits_);
        return out;
    }

    static std::vector<uint8_t> trailer() { return {0x3B}; }

private:
    int w_, h_, bits_ = 2;
    std::vector<uint32_t> colours_;
};

// GIF delays are whole hundredths: frame i's delay, so that the film keeps `fps` on the whole (12 fps alternates
// 8 and 9 hundredths rather than running at 12.5).
inline int gif_delay(int i, int fps) {
    const auto at = [fps](int n) {
        return int((n * 100L + fps / 2) / fps);
    };
    return std::max(2, at(i + 1) - at(i));
}

// An endless loop of `frames` (w x h indexes into `colours`, at most 256 colours) at `fps`.
inline std::vector<uint8_t> encode_gif(const std::vector<std::vector<uint8_t>>& frames, int w, int h,
                                       const std::vector<uint32_t>& colours, int fps) {
    GifStream gif(w, h, colours);
    std::vector<uint8_t> out = gif.header();
    for (size_t i = 0; i < frames.size(); i++) {
        const auto f = gif.frame(frames[i], gif_delay(int(i), fps));
        out.insert(out.end(), f.begin(), f.end());
    }
    out.push_back(0x3B);
    return out;
}

// ---------------------------------------------------------------------------------------------------------------
// PNG (8-bit indexed).

namespace png_detail {

inline uint32_t crc(const uint8_t* p, size_t n, uint32_t c = 0) {
    static std::array<uint32_t, 256> table = [] {
        std::array<uint32_t, 256> t{};
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t v = i;
            for (int k = 0; k < 8; k++) {
                v = v & 1 ? 0xEDB88320u ^ (v >> 1) : v >> 1;
            }
            t[i] = v;
        }
        return t;
    }();
    c = ~c;
    for (size_t i = 0; i < n; i++) {
        c = table[(c ^ p[i]) & 0xFF] ^ (c >> 8);
    }
    return ~c;
}

struct BitOut {
    std::vector<uint8_t> out;
    uint32_t acc = 0;
    int n = 0;

    void put(uint32_t v, int count) { // LSB first
        acc |= v << n;
        n += count;
        while (n >= 8) {
            out.push_back(uint8_t(acc));
            acc >>= 8;
            n -= 8;
        }
    }

    void huff(uint32_t code, int len) { // Huffman codes go most significant bit first
        uint32_t r = 0;
        for (int i = 0; i < len; i++) {
            r |= ((code >> i) & 1) << (len - 1 - i);
        }
        put(r, len);
    }

    void finish() {
        if (n > 0) {
            out.push_back(uint8_t(acc));
        }
        acc = 0;
        n = 0;
    }
};

inline void literal(BitOut& b, int v) {
    if (v < 144) {
        b.huff(0x30 + v, 8);
    } else if (v < 256) {
        b.huff(0x190 + v - 144, 9);
    } else if (v < 280) {
        b.huff(v - 256, 7);
    } else {
        b.huff(0xC0 + v - 280, 8);
    }
}

inline void match(BitOut& b, int len, int dist) {
    static const int lbase[] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    static const int lextra[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static const int dbase[] = {1,   2,   3,   4,   5,   7,    9,    13,   17,   25,   33,   49,   65,    97,    129,
                                193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    static const int dextra[] = {0, 0, 0, 0, 1, 1, 2, 2,  3,  3,  4,  4,  5,  5,  6,
                                 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
    int li = 28;
    while (lbase[li] > len) {
        li--;
    }
    literal(b, 257 + li);
    if (lextra[li]) {
        b.put(uint32_t(len - lbase[li]), lextra[li]);
    }
    int di = 29;
    while (dbase[di] > dist) {
        di--;
    }
    b.huff(uint32_t(di), 5);
    if (dextra[di]) {
        b.put(uint32_t(dist - dbase[di]), dextra[di]);
    }
}

// zlib stream: one final block with the fixed codes, greedy LZ77 over a 32 KiB window.
inline std::vector<uint8_t> zlib(const std::vector<uint8_t>& data) {
    BitOut b;
    b.out = {0x78, 0x01};
    b.put(1, 1); // final
    b.put(1, 2); // fixed Huffman
    constexpr int hash_bits = 15, window = 32768, max_len = 258, chain = 24;
    // The chains keep the window only (a ring), so a long sheet costs no more memory than a short one.
    std::vector<int32_t> head(1 << hash_bits, -1), prev(window, -1);
    auto hash = [&](size_t i) {
        return ((uint32_t(data[i]) << 10) ^ (uint32_t(data[i + 1]) << 5) ^ data[i + 2]) & ((1u << hash_bits) - 1);
    };
    auto insert = [&](size_t i) {
        if (i + 2 >= data.size()) {
            return;
        }
        const uint32_t h = hash(i);
        prev[i & (window - 1)] = head[h];
        head[h] = int32_t(i);
    };
    size_t i = 0;
    while (i < data.size()) {
        int best = 0, best_dist = 0;
        if (i + 2 < data.size()) {
            int32_t cand = head[hash(i)];
            for (int k = 0; k < chain && cand >= 0 && int(i - size_t(cand)) <= window; k++) {
                const size_t c = size_t(cand);
                int len = 0;
                const int limit = int(std::min<size_t>(max_len, data.size() - i));
                while (len < limit && data[c + size_t(len)] == data[i + size_t(len)]) {
                    len++;
                }
                if (len > best) {
                    best = len, best_dist = int(i - c);
                }
                if (len == limit) {
                    break;
                }
                const int32_t older = prev[c & (window - 1)];
                cand = older < cand ? older : -1; // an entry overwritten by a newer position ends the chain
            }
        }
        if (best >= 3) {
            match(b, best, best_dist);
            for (int k = 0; k < best; k++) {
                insert(i + size_t(k));
            }
            i += size_t(best);
        } else {
            literal(b, data[i]);
            insert(i);
            i++;
        }
    }
    literal(b, 256);
    b.finish();
    uint32_t s1 = 1, s2 = 0;
    for (uint8_t v : data) {
        s1 = (s1 + v) % 65521;
        s2 = (s2 + s1) % 65521;
    }
    const uint32_t adler = (s2 << 16) | s1;
    for (int k = 3; k >= 0; k--) {
        b.out.push_back(uint8_t(adler >> (8 * k)));
    }
    return b.out;
}

inline void be32(std::vector<uint8_t>& out, uint32_t v) {
    for (int k = 3; k >= 0; k--) {
        out.push_back(uint8_t(v >> (8 * k)));
    }
}

inline void chunk(std::vector<uint8_t>& out, const char* kind, const std::vector<uint8_t>& data) {
    be32(out, uint32_t(data.size()));
    const size_t start = out.size();
    out.insert(out.end(), kind, kind + 4);
    out.insert(out.end(), data.begin(), data.end());
    be32(out, crc(out.data() + start, out.size() - start));
}

} // namespace png_detail

// An 8-bit indexed PNG of w x h indexes into `colours`.
inline std::vector<uint8_t> encode_png(const std::vector<uint8_t>& index, int w, int h,
                                       const std::vector<uint32_t>& colours) {
    using namespace png_detail;
    std::vector<uint8_t> out = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    std::vector<uint8_t> ihdr;
    be32(ihdr, uint32_t(w));
    be32(ihdr, uint32_t(h));
    ihdr.insert(ihdr.end(), {8, 3, 0, 0, 0});
    chunk(out, "IHDR", ihdr);
    std::vector<uint8_t> plte;
    for (uint32_t c : colours) {
        plte.insert(plte.end(), {uint8_t(c >> 16), uint8_t(c >> 8), uint8_t(c)});
    }
    chunk(out, "PLTE", plte);
    std::vector<uint8_t> raw;
    raw.reserve(size_t(h) * (size_t(w) + 1));
    for (int y = 0; y < h; y++) {
        raw.push_back(0);
        raw.insert(raw.end(), index.begin() + long(size_t(y) * w), index.begin() + long(size_t(y + 1) * w));
    }
    chunk(out, "IDAT", zlib(raw));
    chunk(out, "IEND", {});
    return out;
}

// An 8-bit RGB PNG (0xRRGGBB pixels): the Album's reader takes truecolour only.
inline std::vector<uint8_t> encode_png_rgb(const std::vector<uint32_t>& rgb, int w, int h) {
    using namespace png_detail;
    std::vector<uint8_t> out = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    std::vector<uint8_t> ihdr;
    be32(ihdr, uint32_t(w));
    be32(ihdr, uint32_t(h));
    ihdr.insert(ihdr.end(), {8, 2, 0, 0, 0});
    chunk(out, "IHDR", ihdr);
    std::vector<uint8_t> raw;
    raw.reserve(size_t(h) * (size_t(w) * 3 + 1));
    for (int y = 0; y < h; y++) {
        raw.push_back(0);
        for (int x = 0; x < w; x++) {
            const uint32_t c = rgb[size_t(y) * size_t(w) + size_t(x)];
            raw.insert(raw.end(), {uint8_t(c >> 16), uint8_t(c >> 8), uint8_t(c)});
        }
    }
    chunk(out, "IDAT", zlib(raw));
    chunk(out, "IEND", {});
    return out;
}

// A 24-bit top-down BMP (0xRRGGBB pixels), as runtime/screenshots.py writes the Album's thumbnails.
inline std::vector<uint8_t> encode_bmp(const std::vector<uint32_t>& rgb, int w, int h) {
    const int stride = (w * 3 + 3) & ~3;
    const uint32_t body = uint32_t(stride) * uint32_t(h);
    std::vector<uint8_t> out;
    auto u16 = [&](uint32_t v) {
        out.insert(out.end(), {uint8_t(v), uint8_t(v >> 8)});
    };
    auto u32 = [&](uint32_t v) {
        out.insert(out.end(), {uint8_t(v), uint8_t(v >> 8), uint8_t(v >> 16), uint8_t(v >> 24)});
    };
    out.insert(out.end(), {'B', 'M'});
    u32(54 + body);
    u32(0);
    u32(54);
    u32(40);
    u32(uint32_t(w));
    u32(uint32_t(-h)); // negative: rows top first
    u16(1);
    u16(24);
    u32(0);
    u32(body);
    u32(2835);
    u32(2835);
    u32(0);
    u32(0);
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            const uint32_t c = rgb[size_t(y) * size_t(w) + size_t(x)];
            out.insert(out.end(), {uint8_t(c), uint8_t(c >> 8), uint8_t(c >> 16)});
        }
        for (int k = w * 3; k < stride; k++) {
            out.push_back(0);
        }
    }
    return out;
}

} // namespace fb
