// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/canvas.hpp"

#include "launcher/pixel_text.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace play {

Rgb mix(Rgb a, Rgb b, int t) {
    t = std::clamp(t, 0, 256);
    return {uint8_t((a.r * (256 - t) + b.r * t) >> 8), uint8_t((a.g * (256 - t) + b.g * t) >> 8),
            uint8_t((a.b * (256 - t) + b.b * t) >> 8)};
}

void Canvas::blend(uint32_t& dst, Rgb c, int alpha) {
    if (alpha >= 255) {
        dst = c.px();
        return;
    }
    dst = mix(Rgb::from_px(dst), c, alpha + (alpha >> 7)).px();
}

void Canvas::fill(Rgb c) {
    std::fill(px_.begin(), px_.end(), c.px());
}

void Canvas::fill_rect(int x, int y, int w, int h, Rgb c, int alpha) {
    if (w <= 0 || h <= 0) {
        return;
    }
    if (k_ == 1) {
        fill_px(x, y, x + w, y + h, c, alpha);
    }
    // Edges at the panel pixels the layout's edges fall on: neighbouring rects meet, none overlap.
    else {
        fill_px(to_px(x), to_px(y), to_px(x + w), to_px(y + h), c, alpha);
    }
}

void Canvas::fill_px(int x0, int y0, int x1, int y1, Rgb c, int alpha) {
    x0 = std::max(0, x0), y0 = std::max(0, y0), x1 = std::min(w_, x1), y1 = std::min(h_, y1);
    for (int yy = y0; yy < y1; ++yy) {
        for (int xx = x0; xx < x1; ++xx) {
            blend(px_[static_cast<size_t>(yy) * w_ + xx], c, alpha);
        }
    }
}

void Canvas::paste(const Canvas& src, int x, int y) {
    const int dx = to_px(x), dy = to_px(y);
    for (int sy = 0; sy < src.h_; ++sy) {
        const int ty = dy + sy;
        if (ty < 0 || ty >= h_) {
            continue;
        }
        const int x0 = std::max(0, -dx), x1 = std::min(src.w_, w_ - dx);
        if (x1 > x0) {
            std::copy(src.px_.begin() + static_cast<ptrdiff_t>(sy) * src.w_ + x0,
                      src.px_.begin() + static_cast<ptrdiff_t>(sy) * src.w_ + x1,
                      px_.begin() + static_cast<ptrdiff_t>(ty) * w_ + dx + x0);
        }
    }
}

void Canvas::rounded_rect(int x, int y, int w, int h, int radius, Rgb c, int alpha) {
    if (k_ == 1) {
        return rounded_px(x, y, w, h, radius, c, alpha);
    }
    const int x0 = to_px(x), y0 = to_px(y);
    rounded_px(x0, y0, to_px(x + w) - x0, to_px(y + h) - y0, to_px(radius), c, alpha);
}

void Canvas::rounded_px(int x, int y, int w, int h, int radius, Rgb c, int alpha) {
    radius = std::min({radius, w / 2, h / 2});
    for (int yy = std::max(0, y); yy < std::min(h_, y + h); ++yy) {
        int dy = yy - y < radius ? radius - (yy - y) : (yy >= y + h - radius ? yy - (y + h - radius) + 1 : 0);
        for (int xx = std::max(0, x); xx < std::min(w_, x + w); ++xx) {
            int dx = xx - x < radius ? radius - (xx - x) : (xx >= x + w - radius ? xx - (x + w - radius) + 1 : 0);
            if (!dx && alpha >= 255) {
                // Between the corners, opaque: a plain fill (a card can be the whole panel).
                const int end = std::min(w_, x + w - radius);
                uint32_t* row = px_.data() + static_cast<size_t>(yy) * w_;
                std::fill(row + xx, row + end, c.px());
                xx = end - 1;
                continue;
            }
            int a = alpha;
            if (dx && dy) {
                double d = std::sqrt(double(dx) * dx + double(dy) * dy) - radius;
                if (d >= 0.5) {
                    continue;
                }
                if (d > -0.5) {
                    a = static_cast<int>(alpha * (0.5 - d));
                }
            }
            blend(px_[static_cast<size_t>(yy) * w_ + xx], c, a);
        }
    }
}

void Canvas::vertical_gradient(Rgb top, Rgb bottom) {
    for (int y = 0; y < h_; ++y) {
        uint32_t v = mix(top, bottom, h_ > 1 ? y * 256 / (h_ - 1) : 0).px();
        std::fill_n(px_.begin() + static_cast<size_t>(y) * w_, w_, v);
    }
}

namespace {
// One scaled row: each source pixel written `scale` times, no division per
// pixel (the A55 pays for those). Clipped to [0, w).
template <typename Put> void scaled_row(const uint32_t* src, int sw, int dx, int scale, int w, Put put) {
    int sx = 0, tx = dx;
    if (tx < 0) {
        sx = -tx / scale;
        tx += sx * scale;
    }
    for (; sx < sw && tx < w; ++sx) {
        uint32_t v = src[sx];
        for (int k = 0; k < scale; ++k, ++tx) {
            if (tx >= 0 && tx < w) {
                put(tx, v);
            }
        }
    }
}
} // namespace

// A picture's pixels nearest-scaled into the panel pixels dx, dy, dw x dh (a layout scale that is not whole).
void Canvas::blit_px(const uint32_t* src, int sw, int sh, int dx, int dy, int dw, int dh, int alpha, bool keyed,
                     uint32_t key) {
    if (sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0) {
        return;
    }
    const int x0 = std::max(0, dx), x1 = std::min(w_, dx + dw), y0 = std::max(0, dy), y1 = std::min(h_, dy + dh);
    if (x1 <= x0) {
        return;
    }
    std::vector<int> column(size_t(x1 - x0));
    for (int x = x0; x < x1; ++x) {
        column[size_t(x - x0)] = std::min(sw - 1, int(int64_t(x - dx) * sw / dw));
    }
    for (int y = y0; y < y1; ++y) {
        const uint32_t* row = src + static_cast<size_t>(std::min(sh - 1, int(int64_t(y - dy) * sh / dh))) * sw;
        uint32_t* out = px_.data() + static_cast<size_t>(y) * w_;
        for (int x = x0; x < x1; ++x) {
            const uint32_t v = row[column[size_t(x - x0)]];
            if (keyed) {
                if ((v & 0xFFFFFF) != key) {
                    out[x] = v | 0xFF000000u;
                }
            } else if (alpha >= 255) {
                out[x] = v | 0xFF000000u;
            } else {
                blend(out[x], Rgb::from_px(v), alpha);
            }
        }
    }
}

void Canvas::blit(const uint32_t* src, int sw, int sh, int dx, int dy, int scale, int alpha) {
    if (scale < 1) {
        scale = 1;
    }
    if (k_ != 1) {
        const int x0 = to_px(dx), y0 = to_px(dy);
        return blit_px(src, sw, sh, x0, y0, to_px(dx + sw * scale) - x0, to_px(dy + sh * scale) - y0, alpha, false, 0);
    }
    for (int sy = 0; sy < sh; ++sy) {
        const uint32_t* row = src + static_cast<size_t>(sy) * sw;
        for (int k = 0; k < scale; ++k) {
            int ty = dy + sy * scale + k;
            if (ty < 0 || ty >= h_) {
                continue;
            }
            uint32_t* out = px_.data() + static_cast<size_t>(ty) * w_;
            if (k > 0 && alpha >= 255 && ty > 0 && dy + sy * scale + k - 1 >= 0) {
                // the same as the row above: copy it
                int x0 = std::max(0, dx), x1 = std::min(w_, dx + sw * scale);
                if (x1 > x0) {
                    std::copy(out - w_ + x0, out - w_ + x1, out + x0);
                }
                continue;
            }
            if (alpha >= 255) {
                scaled_row(row, sw, dx, scale, w_, [&](int x, uint32_t v) { out[x] = v | 0xFF000000u; });
            } else {
                scaled_row(row, sw, dx, scale, w_, [&](int x, uint32_t v) { blend(out[x], Rgb::from_px(v), alpha); });
            }
        }
    }
}

void Canvas::blit_keyed(const uint32_t* src, int sw, int sh, int dx, int dy, int scale, uint32_t key) {
    if (scale < 1) {
        scale = 1;
    }
    if (k_ != 1) {
        const int x0 = to_px(dx), y0 = to_px(dy);
        return blit_px(src, sw, sh, x0, y0, to_px(dx + sw * scale) - x0, to_px(dy + sh * scale) - y0, 255, true, key);
    }
    for (int sy = 0; sy < sh; ++sy) {
        const uint32_t* row = src + static_cast<size_t>(sy) * sw;
        for (int k = 0; k < scale; ++k) {
            int ty = dy + sy * scale + k;
            if (ty < 0 || ty >= h_) {
                continue;
            }
            uint32_t* out = px_.data() + static_cast<size_t>(ty) * w_;
            scaled_row(row, sw, dx, scale, w_, [&](int x, uint32_t v) {
                if ((v & 0xFFFFFF) != key) {
                    out[x] = v | 0xFF000000u;
                }
            });
        }
    }
}

void Canvas::cover(const uint32_t* src, int sw, int sh, int stride, int level) {
    if (!src || sw <= 0 || sh <= 0) {
        return;
    }
    // source pixels per canvas pixel, in 16.16, the larger scale so it covers
    int64_t step = std::min((int64_t(sw) << 16) / w_, (int64_t(sh) << 16) / h_);
    int64_t x0 = ((int64_t(sw) << 16) - step * w_) / 2, y0 = ((int64_t(sh) << 16) - step * h_) / 2;
    for (int y = 0; y < h_; ++y) {
        const uint32_t* row = src + static_cast<size_t>(std::min<int64_t>(sh - 1, (y0 + step * y) >> 16)) * stride;
        uint32_t* out = px_.data() + static_cast<size_t>(y) * w_;
        int64_t sx = x0;
        for (int x = 0; x < w_; ++x, sx += step) {
            uint32_t v = row[std::min<int64_t>(sw - 1, sx >> 16)];
            out[x] = ((v & 0xFF) * level >> 8) | ((((v >> 8) & 0xFF) * level >> 8) << 8) |
                     ((((v >> 16) & 0xFF) * level >> 8) << 16) | 0xFF000000u;
        }
    }
}

void Canvas::dim(int level) {
    for (auto& v : px_) {
        Rgb c = Rgb::from_px(v);
        v = Rgb{uint8_t(c.r * level >> 8), uint8_t(c.g * level >> 8), uint8_t(c.b * level >> 8)}.px();
    }
}

std::vector<unsigned> utf8_codepoints(const std::string& s) {
    std::vector<unsigned> out;
    for (size_t i = 0; i < s.size();) {
        unsigned cp = static_cast<unsigned char>(s[i++]);
        int extra = cp < 0x80 ? 0 : (cp & 0xE0) == 0xC0 ? 1 : (cp & 0xF0) == 0xE0 ? 2 : (cp & 0xF8) == 0xF0 ? 3 : -1;
        if (extra < 0) {
            out.push_back('?');
            continue;
        }
        cp &= extra ? (0x3F >> extra) : 0x7F;
        for (int k = 0; k < extra && i < s.size(); ++k) {
            cp = (cp << 6) | (static_cast<unsigned char>(s[i++]) & 0x3F);
        }
        out.push_back(cp);
    }
    return out;
}

// The whole file in one read, then parsed from memory (it was 8 four-byte stream reads a glyph).
bool Font::read_atlas(const std::string& path, Atlas& a, int size) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) {
        return false;
    }
    const std::streamoff length = f.tellg();
    if (length < 20) {
        return false;
    }
    std::vector<unsigned char> d(static_cast<size_t>(length));
    f.seekg(0);
    if (!f.read(reinterpret_cast<char*>(d.data()), length)) {
        return false;
    }
    size_t at = 0;
    auto u32 = [&](uint32_t& v) {
        if (at + 4 > d.size()) {
            return false;
        }
        v = d[at] | (uint32_t(d[at + 1]) << 8) | (uint32_t(d[at + 2]) << 16) | (uint32_t(d[at + 3]) << 24);
        at += 4;
        return true;
    };
    if (std::memcmp(d.data(), "RGF1", 4) != 0) {
        return false;
    }
    at = 4;
    a = Atlas{};
    a.size = size;
    uint32_t w, h, asc, count;
    if (!u32(w) || !u32(h) || !u32(asc) || !u32(count) || w > 1024 || h > 16384 || count > 8192) {
        return false;
    }
    a.width = int(w);
    a.height = int(h);
    a.ascent = int(asc);
    bool ok = true;
    for (uint32_t i = 0; i < count && ok; ++i) {
        uint32_t v[8];
        for (auto& x : v) {
            ok = ok && u32(x);
        }
        if (!ok) {
            break;
        }
        Glyph g{int(v[1]), int(v[2]), int(v[3]), int(v[4]), int32_t(v[5]), int32_t(v[6]), int(v[7])};
        ok = g.x >= 0 && g.y >= 0 && g.x + g.w <= a.width && g.y + g.h <= a.height;
        a.glyphs[v[0]] = g;
    }
    const size_t pixels = static_cast<size_t>(a.width) * a.height;
    if (!ok || at + pixels > d.size()) {
        return false;
    }
    a.alpha.assign(d.begin() + long(at), d.begin() + long(at + pixels));
    return true;
}

bool Font::load(const std::string& directory, const std::string& language) {
    directory_ = directory;
    // Kana, kanji and hangul come from the CJK families, the language's own first.
    families_ = {"ja", "zh", "ko"};
    auto own = std::find(families_.begin(), families_.end(), language.substr(0, 2));
    if (own != families_.end()) {
        std::rotate(families_.begin(), own, own + 1);
    }
    // The layout's sizes, and the launcher's for a panel 1.6x as big (assets/fonts: 26, 32, 38, 45, 58). Only found
    // here: each atlas is read the first time text needs it (pick), so a panel loads its five sizes, not all ten.
    for (int size : {16, 20, 24, 26, 28, 32, 36, 38, 45, 58}) {
        std::error_code ec;
        if (std::filesystem::is_regular_file(directory + "/rounded-" + std::to_string(size) + ".rgf", ec)) {
            Atlas a;
            a.size = size;
            a.width = -1; // not read yet
            atlases_[size] = std::move(a);
        }
    }
    return loaded();
}

Font::Found Font::find(int size, unsigned cp) const {
    const Atlas* a = pick(size);
    if (!a) {
        return {};
    }
    auto it = a->glyphs.find(cp);
    if (it != a->glyphs.end()) {
        return {a, &it->second};
    }
    // The launcher's rule: a CJK family only for codepoints from U+2E80 up,
    // each loaded on the first glyph it supplies.
    if (cp >= 0x2E80 && !directory_.empty()) {
        for (const auto& family : families_) {
            const auto key = std::make_pair(family, a->size);
            auto e = extras_.find(key);
            if (e == extras_.end()) {
                // The CJK families are baked at the layout's sizes only: a bigger panel's size takes the nearest.
                Atlas x;
                bool ok = false;
                for (int s : {a->size, snap(a->size)}) {
                    if (!ok) {
                        ok = read_atlas(directory_ + "/rounded-" + family + "-" + std::to_string(s) + ".rgf", x, s);
                    }
                }
                if (!ok) {
                    x = Atlas{};
                }
                e = extras_.emplace(key, std::move(x)).first;
            }
            auto g = e->second.glyphs.find(cp);
            if (g != e->second.glyphs.end()) {
                return {&e->second, &g->second};
            }
        }
    }
    it = a->glyphs.find('?');
    return it != a->glyphs.end() ? Found{a, &it->second} : Found{};
}

namespace {
std::vector<TextMark>* text_log = nullptr;

// Pixel classic: the launcher's whole dot scales (App::pixel_scale) for each size.
int dot_scale(int size) {
    return std::max(1, (Font::snap(size) + 4) / 10);
}

struct Dot {
    int x, y, w, h;
};
} // namespace

void set_text_log(std::vector<TextMark>* log) {
    text_log = log;
}

int Font::snap(int size) {
    int best = text_sizes[0];
    for (int s : text_sizes) {
        if (std::abs(s - size) < std::abs(best - size)) {
            best = s;
        }
    }
    return best;
}

// The atlas size text of layout `size` is drawn from at `scale` panel pixels a unit: the nearest one loaded.
int Font::native(int size, float scale) const {
    const int want = scale == 1 ? snap(size) : int(std::lround(snap(size) * scale));
    int best = 0;
    for (const auto& [s, a] : atlases_) {
        if (!best || std::abs(s - want) < std::abs(best - want)) {
            best = s;
        }
    }
    return best ? best : want;
}

const Font::Atlas* Font::pick(int size) const {
    // An atlas load() only found is read here, the first time. The Font is never itself a const object (its users
    // hold it as a member and pass const references), so filling the entry from a const method is sound; text is
    // drawn on one thread.
    auto ready = [this](const Atlas* a) -> const Atlas* {
        if (!a || a->width != -1) {
            return a;
        }
        Atlas& slot = const_cast<Atlas&>(*a);
        const int at = slot.size;
        if (!read_atlas(directory_ + "/rounded-" + std::to_string(at) + ".rgf", slot, at)) {
            slot = Atlas{};
            slot.size = at; // unreadable: empty from now on (width 0), not read again
        }
        return &slot;
    };
    if (auto exact = atlases_.find(size); exact != atlases_.end()) {
        return ready(&exact->second);
    }
    auto it = atlases_.find(snap(size));
    if (it != atlases_.end()) {
        return ready(&it->second);
    }
    const Atlas* best = nullptr;
    for (const auto& [s, a] : atlases_) {
        if (!best || std::abs(s - size) < std::abs(best->size - size)) {
            best = &a;
        }
    }
    return ready(best);
}

int Font::ascent(int size) const {
    if (pixel_) {
        return 7 * dot_scale(size);
    }
    const Atlas* a = pick(native(size, scale_));
    if (!a) {
        return size * 7 / 10;
    }
    // The ink of capitals and digits: the top of 'H' above the baseline.
    auto it = a->glyphs.find('H');
    const int px = it != a->glyphs.end() ? -it->second.top : a->ascent * 7 / 10;
    return scale_ == 1 ? px : int(std::lround(px / scale_));
}

int Font::measure(const std::string& text, int size) const {
    if (pixel_) {
        int cells = 0;
        for (unsigned cp : utf8_codepoints(text)) {
            cells += rgds::pixel_wide(cp) ? 2 : 1;
        }
        return cells * 6 * dot_scale(size) - (cells ? dot_scale(size) : 0);
    }
    if (scale_ == 1) {
        return measure_rounded(text, size);
    }
    return int(std::lround(measure_rounded(text, native(size, scale_)) / scale_));
}

int Font::measure_rounded(const std::string& text, int size) const {
    int w = 0;
    for (unsigned cp : utf8_codepoints(text)) {
        if (Found f = find(size, cp); f.glyph) {
            w += f.glyph->advance;
        }
    }
    return w / 64; // advances are in 1/64 pixel
}

int Font::draw(Canvas& c, int x, int y, const std::string& text, int size, Rgb color, int alpha) const {
    if (text_log && !text.empty()) {
        TextMark m;
        m.size = snap(size);
        m.asked = size;
        m.x = x;
        m.w = measure(text, size);
        m.y = y - (pixel_ ? ascent(size) : m.size * 4 / 5);
        m.h = y + m.size / 5 - m.y;
        m.ink = color;
        m.text = text;
        long r = 0, g = 0, b = 0, n = 0;
        for (int yy = std::max(0, m.y); yy < std::min(c.h(), m.y + m.h); ++yy) {
            for (int xx = std::max(0, x); xx < std::min(c.w(), x + m.w); ++xx, ++n) {
                Rgb p = Rgb::from_px(c.at(c.to_px(xx), c.to_px(yy)));
                r += p.r, g += p.g, b += p.b;
            }
        }
        if (n) {
            m.ground = {uint8_t(r / n), uint8_t(g / n), uint8_t(b / n)};
        }
        text_log->push_back(m);
    }
    if (pixel_) {
        return draw_dots(c, x, y, text, size, color, alpha);
    }
    if (c.scale() == 1) {
        return draw_rounded(c, x, y, text, size, color, alpha);
    }
    // From the panel-sized atlas at the panel's own pixels; the advance back in layout units.
    const int advance = draw_rounded(c, c.to_px(x), c.to_px(y), text, native(size, c.scale()), color, alpha);
    return int(std::lround(advance / c.scale()));
}

// x, y and the size in the canvas's stored pixels.
int Font::draw_rounded(Canvas& c, int x, int y, const std::string& text, int size, Rgb color, int alpha) const {
    int pen = 0;
    for (unsigned cp : utf8_codepoints(text)) {
        const Found f = find(size, cp);
        if (!f.glyph) {
            continue;
        }
        const Glyph& g = *f.glyph;
        const Atlas& a = *f.atlas;
        // g.top is the glyph's offset from the baseline (negative is up); pen is in 1/64 pixel.
        const int gx = x + pen / 64 + g.left, gy = y + g.top;
        for (int yy = 0; yy < g.h; ++yy) {
            for (int xx = 0; xx < g.w; ++xx) {
                const int al = a.alpha[static_cast<size_t>(g.y + yy) * a.width + g.x + xx];
                if (al) {
                    c.put_px(gx + xx, gy + yy, color, al * alpha / 255);
                }
            }
        }
        pen += g.advance;
    }
    return pen / 64;
}

int Font::draw_dots(Canvas& c, int x, int y, const std::string& text, int size, Rgb color, int alpha) const {
    const int k = dot_scale(size);
    // pixel_text_dots takes the line box's top and adds 3 dots for the rounded font's visible top.
    rgds::pixel_text_dots<Dot>(
        text, x, y - 7 * k - 3 * k, k, 1000, [&](const Dot& r) { c.fill_rect(r.x, r.y, r.w, r.h, color, alpha); },
        [&](unsigned cp, int cell_x, int baseline_y) {
            // Kana and kanji have no dots: the rounded glyph, centred in two cells.
            std::string one = rgds::utf8_encode(cp);
            const int size = native(20, c.scale());
            const int w = measure_rounded(one, size);
            draw_rounded(c, c.to_px(cell_x + k * 6) - w / 2, c.to_px(baseline_y + k * 7), one, size, color, alpha);
        });
    return measure(text, size) + k;
}

std::string Font::fit(const std::string& text, int size, int max_width) const {
    if (measure(text, size) <= max_width) {
        return text;
    }
    auto cps = utf8_codepoints(text);
    std::string out;
    while (!cps.empty()) {
        cps.pop_back();
        out.clear();
        for (unsigned cp : cps) {
            if (cp < 0x80) {
                out += char(cp);
            } else if (cp < 0x800) {
                out += {char(0xC0 | (cp >> 6)), char(0x80 | (cp & 0x3F))};
            } else if (cp < 0x10000) {
                out += {char(0xE0 | (cp >> 12)), char(0x80 | ((cp >> 6) & 0x3F)), char(0x80 | (cp & 0x3F))};
            } else {
                out += {char(0xF0 | (cp >> 18)), char(0x80 | ((cp >> 12) & 0x3F)), char(0x80 | ((cp >> 6) & 0x3F)),
                        char(0x80 | (cp & 0x3F))};
            }
        }
        if (measure(out + "…", size) <= max_width) {
            return out + "…";
        }
    }
    return "";
}

} // namespace play
