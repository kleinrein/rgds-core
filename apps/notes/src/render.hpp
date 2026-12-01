// SPDX-License-Identifier: GPL-3.0-or-later
// Notes: drawing a page at any scale (the whole page on the top panel, the magnified writing window on the bottom,
// a thumbnail, a 1600 x 1200 PNG for export). Strokes are Catmull-Rom curves through the sampled points, drawn as
// anti-aliased round-capped segments whose width follows the pen's speed; markers go under the ink (a highlighter);
// text comes from the baked font, enlarged from the biggest atlas when the scale needs a size no atlas has.
#pragma once
#include "notebook.hpp"

#include "rgds/appkit.hpp"

#include <cstdint>
#include <fstream>
#include <map>
#include <string>
#include <vector>

namespace notes {

namespace kit = rgds::appkit;
using kit::Box;
using kit::Canvas;
using kit::Rgb;

// The paper and its inks. Dark paper for the dark theme (light ink on it); export always uses the light one.
struct Inks {
    Rgb paper, rule, margin, dot, desk;
    Rgb ink[colours];
};

inline Inks inks(bool dark) {
    Inks k;
    if (dark) {
        k.paper = {30, 35, 44};
        k.rule = {58, 70, 88};
        k.margin = {112, 62, 70};
        k.dot = {82, 96, 116};
        k.desk = {16, 20, 27};
        k.ink[0] = {236, 240, 247};
        k.ink[1] = {108, 168, 255};
        k.ink[2] = {255, 112, 112};
        k.ink[3] = {96, 212, 146};
    } else {
        k.paper = {255, 253, 247};
        k.rule = {200, 214, 232};
        k.margin = {240, 168, 168};
        k.dot = {176, 190, 208};
        k.desk = {226, 230, 236};
        k.ink[0] = {30, 34, 44};
        k.ink[1] = {34, 98, 230};
        k.ink[2] = {214, 48, 58};
        k.ink[3] = {20, 140, 84};
    }
    return k;
}

// How a page lands on a canvas: layout = (page - origin) * k + offset.
struct View {
    double ox = 0, oy = 0, k = 1;
    double dx = 0, dy = 0;

    double x(double px) const { return (px - ox) * k + dx; }

    double y(double py) const { return (py - oy) * k + dy; }
};

// ---- strokes -----------------------------------------------------------------------------------------------------

// A stroke's points smoothed: Catmull-Rom through each sample, a step every ~2 canvas units.
inline void stroke_path(const std::vector<Point>& p, const View& v, std::vector<Point>& out) {
    out.clear();
    if (p.empty()) {
        return;
    }
    out.push_back({float(v.x(p[0].x)), float(v.y(p[0].y)), float(p[0].w * v.k)});
    for (size_t i = 0; i + 1 < p.size(); i++) {
        const Point& a = p[i ? i - 1 : 0];
        const Point& b = p[i];
        const Point& c = p[i + 1];
        const Point& d = p[std::min(p.size() - 1, i + 2)];
        const double len = std::hypot(c.x - b.x, c.y - b.y) * v.k;
        const int steps = std::clamp(int(len / 2), 1, 64);
        for (int s = 1; s <= steps; s++) {
            const double t = double(s) / steps, t2 = t * t, t3 = t2 * t;
            auto cr = [&](double p0, double p1, double p2, double p3) {
                return .5 * (2 * p1 + (-p0 + p2) * t + (2 * p0 - 5 * p1 + 4 * p2 - p3) * t2 +
                             (-p0 + 3 * p1 - 3 * p2 + p3) * t3);
            };
            const double x = cr(a.x, b.x, c.x, d.x), y = cr(a.y, b.y, c.y, d.y);
            const double w = b.w + (c.w - b.w) * t;
            out.push_back({float(v.x(x)), float(v.y(y)), float(w * v.k)});
        }
    }
}

inline void draw_stroke(Canvas& c, const Item& s, const View& v, Rgb colour) {
    static thread_local std::vector<Point> path;
    stroke_path(s.pts, v, path);
    if (path.empty()) {
        return;
    }
    if (path.size() == 1) {
        const double r = std::max(.6, double(path[0].w) * (s.tool == 'm' ? .5 : .62));
        kit::line(c, path[0].x, path[0].y, path[0].x + .01, path[0].y, r * 2, colour);
        return;
    }
    for (size_t i = 1; i < path.size(); i++) {
        const auto &a = path[i - 1], &b = path[i];
        kit::line(c, a.x, a.y, b.x, b.y, std::max(.7, double(a.w + b.w) / 2), colour);
    }
}

// ---- text --------------------------------------------------------------------------------------------------------

// The text block's lines at a layout size that may have no atlas: the baked size when one is near enough, else the
// line drawn once at 36 from the panel-sized (58 px) atlas into a mask and resampled.
class TextPainter {
public:
    void draw(Canvas& c, const kit::Font& font, double x, double baseline, const std::string& s, double size, Rgb ink) {
        if (s.empty()) {
            return;
        }
        for (int baked : play::text_sizes) {
            if (std::abs(size - baked) <= baked * .06 && (c.scale() == 1 || size < 40)) {
                font.draw(c, int(std::lround(x)), int(std::lround(baseline)), s, baked, ink);
                return;
            }
        }
        if (size < 9) { // a thumbnail: a grey bar stands for the words
            const double w = font.measure(s, 20) * size / 20;
            c.fill_rect(int(x), int(baseline - size * .55), std::max(1, int(w)), std::max(1, int(size * .45)), ink,
                        110);
            return;
        }
        const Mask& m = mask(font, s);
        const double f = size / 36.0;  // layout units per mask layout unit
        const double mk = m.c.scale(); // mask pixels per mask layout unit
        const double ck = c.scale();   // canvas pixels per layout unit
        const double lx0 = x, ly0 = baseline - m.base * f;
        const int px0 = std::max(0, int(std::floor(lx0 * ck))), py0 = std::max(0, int(std::floor(ly0 * ck)));
        const int px1 = std::min(c.pixel_w(), int(std::ceil((lx0 + m.c.w() * f) * ck)));
        const int py1 = std::min(c.pixel_h(), int(std::ceil((ly0 + m.c.h() * f) * ck)));
        const double step = mk / (f * ck); // mask pixels per canvas pixel
        const int mw = m.c.pixel_w(), mh = m.c.pixel_h();
        for (int py = py0; py < py1; py++) {
            const double my = ((py + .5) / ck - ly0) * mk / f - .5;
            const int y0 = int(std::floor(my));
            const double fy = my - y0;
            if (y0 < -1 || y0 >= mh) {
                continue;
            }
            for (int px = px0; px < px1; px++) {
                const double mx = (px + .5 - lx0 * ck) * step - .5;
                const int x0 = int(std::floor(mx));
                if (x0 < -1 || x0 >= mw) {
                    continue;
                }
                const double fx = mx - x0;
                auto at = [&](int xx, int yy) -> double {
                    if (xx < 0 || yy < 0 || xx >= mw || yy >= mh) {
                        return 0;
                    }
                    return m.c.at(xx, yy) & 0xFF;
                };
                const double a = (at(x0, y0) * (1 - fx) + at(x0 + 1, y0) * fx) * (1 - fy) +
                                 (at(x0, y0 + 1) * (1 - fx) + at(x0 + 1, y0 + 1) * fx) * fy;
                // A little steeper than linear: enlarged edges stay crisp instead of going soft.
                const int alpha = int(std::clamp((a - 24) * 1.22, 0.0, 255.0));
                if (alpha >= 1) {
                    c.put_px(px, py, ink, alpha);
                }
            }
        }
    }

    // A line's width at `size` layout units.
    double width(const kit::Font& font, const std::string& s, double size) const {
        return font.measure(s, 36) * size / 36;
    }

    void clear() { cache_.clear(); }

private:
    struct Mask {
        Canvas c;
        double base = 0;
    };

    std::map<std::string, Mask> cache_;

    const Mask& mask(const kit::Font& font, const std::string& s) {
        auto it = cache_.find(s);
        if (it != cache_.end()) {
            return it->second;
        }
        if (cache_.size() > 64) {
            cache_.clear();
        }
        Mask& m = cache_[s];
        const int w = int(font.measure(s, 36) * 1.25) + 16;
        m.c.resize(w, 56, 1.6f);
        m.c.fill({0, 0, 0});
        m.base = 42;
        font.draw(m.c, 2, 42, s, 36, {255, 255, 255});
        return m;
    }
};

// ---- the page ----------------------------------------------------------------------------------------------------

struct RenderOptions {
    bool dark = false;
    const std::vector<bool>* hidden = nullptr; // items being erased
    int caret_item = -1;                       // a text block being typed: its caret is drawn
    bool caret_on = false;
    int caret_byte = 0; // where in its text the caret stands
};

inline void draw_paper(Canvas& c, Paper paper, const Inks& k, const View& v, const Box& clip) {
    c.fill_rect(clip.x, clip.y, clip.w, clip.h, k.paper);
    if (v.k < .1) { // a thumbnail: the ruling as a hint (dots would be a grey wash at this size)
        if (paper == Paper::Lined) {
            for (int y = first_line; y <= last_line; y += line_gap * 2) {
                c.fill_rect(clip.x, int(std::lround(v.y(y))), clip.w, 1, k.rule, 150);
            }
        }
        return;
    }
    const double thick = std::max(1.0, 2.2 * v.k);
    if (paper == Paper::Lined) {
        for (int y = first_line; y <= last_line; y += line_gap) {
            const double ly = v.y(y);
            if (ly < clip.y - 4 || ly > clip.y + clip.h + 4) {
                continue;
            }
            if (v.k < .5) {
                c.fill_rect(clip.x, int(std::lround(ly)), clip.w, 1, k.rule);
            } else {
                kit::line(c, clip.x, ly, clip.x + clip.w, ly, thick, k.rule);
            }
        }
        const double mx = v.x(margin_x);
        if (mx >= clip.x && mx < clip.x + clip.w) {
            if (v.k < .5) {
                c.fill_rect(int(std::lround(mx)), clip.y, 1, clip.h, k.margin);
            } else {
                kit::line(c, mx, clip.y, mx, clip.y + clip.h, thick, k.margin);
            }
        }
    } else if (paper == Paper::Dotted) {
        const int step = line_gap / 2;
        const double r = std::max(.5, 2.6 * v.k);
        const int gx0 = std::max(0, int((clip.x - v.dx) / v.k + v.ox) / step * step);
        const int gy0 = std::max(0, int((clip.y - v.dy) / v.k + v.oy) / step * step);
        for (int y = gy0; y <= page_h; y += step) {
            const double ly = v.y(y);
            if (ly > clip.y + clip.h + 2) {
                break;
            }
            if (ly < clip.y - 2) {
                continue;
            }
            for (int x = gx0; x <= page_w; x += step) {
                const double lx = v.x(x);
                if (lx > clip.x + clip.w + 2) {
                    break;
                }
                if (lx < clip.x - 2) {
                    continue;
                }
                if (v.k < .5) {
                    c.fill_rect(int(std::lround(lx)), int(std::lround(ly)), 1, 1, k.dot);
                } else {
                    kit::line(c, lx, ly, lx + .01, ly, r * 2, k.dot);
                }
            }
        }
    }
}

template <class Each> void each_visible(const Page& p, const RenderOptions& o, Each each) {
    for (size_t i = 0; i < p.items.size(); i++) {
        if (!(o.hidden && i < o.hidden->size() && (*o.hidden)[i])) {
            each(int(i), p.items[i]);
        }
    }
}

inline void draw_items(Canvas& c, const kit::Font& font, TextPainter& tp, const Page& p, const View& v,
                       const RenderOptions& o, const Box& clip) {
    const Inks k = inks(o.dark);
    // Cull to the view.
    const double px0 = (clip.x - v.dx) / v.k + v.ox, py0 = (clip.y - v.dy) / v.k + v.oy;
    const double px1 = px0 + clip.w / v.k, py1 = py0 + clip.h / v.k;
    auto visible = [&](const Item& it) {
        float x0, y0, x1, y1;
        it.bounds(x0, y0, x1, y1, [&](const std::string& s) { return tp.width(font, s, text_size); });
        return x1 >= px0 && x0 <= px1 && y1 >= py0 && y0 <= py1;
    };
    // Markers first, under the ink: a highlighter that never hides what was written.
    each_visible(p, o, [&](int, const Item& it) {
        if (it.kind == 's' && it.tool == 'm' && visible(it)) {
            draw_stroke(c, it, v, play::mix(k.paper, k.ink[it.colour], 96));
        }
    });
    each_visible(p, o, [&](int i, const Item& it) {
        if (it.kind == 's' && it.tool == 'p' && visible(it)) {
            draw_stroke(c, it, v, k.ink[it.colour]);
        }
        if (it.kind != 't') {
            return;
        }
        const auto ls = it.lines();
        if (!visible(it) && i != o.caret_item) {
            return;
        }
        for (size_t l = 0; l < ls.size(); l++) {
            tp.draw(c, font, v.x(it.x), v.y(it.y + double(l) * line_gap), ls[l], text_size * v.k, k.ink[it.colour]);
        }
        if (i == o.caret_item && o.caret_on) {
            // The caret's line and the text before it on that line.
            const std::string before = it.text.substr(0, size_t(std::clamp(o.caret_byte, 0, int(it.text.size()))));
            const size_t nl = before.rfind('\n');
            const int line = int(std::count(before.begin(), before.end(), '\n'));
            const std::string head = nl == std::string::npos ? before : before.substr(nl + 1);
            const double cx = v.x(it.x + tp.width(font, head, text_size) + 4);
            const double cy = v.y(it.y + double(line) * line_gap);
            kit::line(c, cx, cy - text_size * .78 * v.k, cx, cy + text_size * .14 * v.k, std::max(1.0, 4 * v.k),
                      k.ink[1]);
        }
    });
}

// ---- pictures ----------------------------------------------------------------------------------------------------

// `src` scaled into `at` on `dst` (nearest pixel: for pages in flight).
inline void blit_scaled(Canvas& dst, const Canvas& src, const Box& at, int alpha = 255) {
    if (at.w <= 0 || at.h <= 0) {
        return;
    }
    const int x0 = dst.to_px(at.x), y0 = dst.to_px(at.y), x1 = dst.to_px(at.x + at.w), y1 = dst.to_px(at.y + at.h);
    const int sw = src.pixel_w(), sh = src.pixel_h();
    for (int y = std::max(0, y0); y < std::min(dst.pixel_h(), y1); y++) {
        const int sy = std::min(sh - 1, (y - y0) * sh / std::max(1, y1 - y0));
        uint32_t* row = dst.data() + size_t(y) * dst.pixel_w();
        for (int x = std::max(0, x0); x < std::min(dst.pixel_w(), x1); x++) {
            const int sx = std::min(sw - 1, (x - x0) * sw / std::max(1, x1 - x0));
            if (alpha >= 255) {
                row[x] = src.at(sx, sy);
            } else {
                dst.put_px(x, y, Rgb::from_px(src.at(sx, sy)), alpha);
            }
        }
    }
}

// An RGB PNG, deflated with fixed Huffman codes: each row Sub-filtered, then runs of a repeated byte become
// distance-1 matches (paper is mostly one colour, so a page is a few hundred kilobytes, not 5.8 MB).
class PngWriter {
public:
    static bool write(const std::string& path, const Canvas& c) {
        const int w = c.pixel_w(), h = c.pixel_h();
        std::vector<uint8_t> raw;
        raw.reserve(size_t(h) * (size_t(w) * 3 + 1));
        for (int y = 0; y < h; y++) {
            raw.push_back(1); // Sub
            uint8_t prev[3] = {0, 0, 0};
            for (int x = 0; x < w; x++) {
                const uint32_t v = c.at(x, y);
                const uint8_t px[3] = {uint8_t(v), uint8_t(v >> 8), uint8_t(v >> 16)};
                for (int k = 0; k < 3; k++) {
                    raw.push_back(uint8_t(px[k] - prev[k])), prev[k] = px[k];
                }
            }
        }
        Bits b;
        b.out = {0x78, 0x01};
        b.put(1, 1); // the last block
        b.put(1, 2); // fixed Huffman
        for (size_t i = 0; i < raw.size();) {
            size_t run = 0;
            if (i > 0) {
                while (i + run < raw.size() && run < 258 && raw[i + run] == raw[i - 1]) {
                    run++;
                }
            }
            if (run >= 3) {
                b.length(int(run));
                b.put_rev(0, 5); // distance code 0: distance 1
                i += run;
            } else {
                b.literal(raw[i++]);
            }
        }
        b.literal(256);
        b.flush();
        uint32_t a = 1, s2 = 0;
        for (uint8_t v : raw) {
            a = (a + v) % 65521, s2 = (s2 + a) % 65521;
        }
        const uint32_t adler = (s2 << 16) | a;
        for (int s = 24; s >= 0; s -= 8) {
            b.out.push_back(uint8_t(adler >> s));
        }

        std::ofstream f(path + ".tmp", std::ios::binary | std::ios::trunc);
        if (!f) {
            return false;
        }
        auto be = [&](uint32_t v) {
            const char bytes[4] = {char(v >> 24), char(v >> 16), char(v >> 8), char(v)};
            f.write(bytes, 4);
        };
        auto chunk = [&](const char* type, const std::vector<uint8_t>& data) {
            be(uint32_t(data.size()));
            std::vector<uint8_t> all(type, type + 4);
            all.insert(all.end(), data.begin(), data.end());
            f.write(reinterpret_cast<const char*>(all.data()), std::streamsize(all.size()));
            be(crc(all) ^ 0xFFFFFFFFu);
        };
        f.write("\x89PNG\r\n\x1a\n", 8);
        const std::vector<uint8_t> ihdr = {uint8_t(w >> 24),
                                           uint8_t(w >> 16),
                                           uint8_t(w >> 8),
                                           uint8_t(w),
                                           uint8_t(h >> 24),
                                           uint8_t(h >> 16),
                                           uint8_t(h >> 8),
                                           uint8_t(h),
                                           8,
                                           2,
                                           0,
                                           0,
                                           0};
        chunk("IHDR", ihdr);
        chunk("IDAT", b.out);
        chunk("IEND", {});
        f.close();
        if (!f) {
            return false;
        }
        std::error_code ec;
        std::filesystem::rename(path + ".tmp", path, ec);
        return !ec;
    }

private:
    struct Bits {
        std::vector<uint8_t> out;
        uint32_t acc = 0;
        int n = 0;

        void put(uint32_t v, int bits) { // least significant bit first
            acc |= v << n;
            n += bits;
            while (n >= 8) {
                out.push_back(uint8_t(acc)), acc >>= 8, n -= 8;
            }
        }

        void put_rev(uint32_t code, int bits) { // Huffman codes go most significant bit first
            uint32_t r = 0;
            for (int i = 0; i < bits; i++) {
                r |= ((code >> i) & 1) << (bits - 1 - i);
            }
            put(r, bits);
        }

        void literal(int v) {
            if (v < 144) {
                put_rev(0x30 + v, 8);
            } else if (v < 256) {
                put_rev(0x190 + v - 144, 9);
            } else if (v < 280) {
                put_rev(v - 256, 7);
            } else {
                put_rev(0xC0 + v - 280, 8);
            }
        }

        void length(int len) {
            static const int base[29] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                         31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
            static const int extra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                                          2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
            int i = 28;
            while (base[i] > len) {
                i--;
            }
            literal(257 + i);
            if (extra[i]) {
                put(uint32_t(len - base[i]), extra[i]);
            }
        }

        void flush() {
            if (n > 0) {
                out.push_back(uint8_t(acc));
            }
            acc = 0, n = 0;
        }
    };

    static uint32_t crc(const std::vector<uint8_t>& d) {
        static uint32_t table[256];
        static bool ready = false;
        if (!ready) {
            for (uint32_t i = 0; i < 256; i++) {
                uint32_t c = i;
                for (int k = 0; k < 8; k++) {
                    c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
                }
                table[i] = c;
            }
            ready = true;
        }
        uint32_t c = 0xFFFFFFFFu;
        for (uint8_t v : d) {
            c = table[(c ^ v) & 0xFF] ^ (c >> 8);
        }
        return c;
    }
};

} // namespace notes
