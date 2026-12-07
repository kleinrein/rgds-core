// SPDX-License-Identifier: GPL-3.0-or-later
// The terminal's characters in panel pixels: JetBrains Mono baked into fixed cells (assets/mono-<px>.rgmf, made by
// make_font.py), and the box drawing, block elements and braille drawn here so lines meet across cells at any size.
#pragma once
#include "ui/canvas.hpp"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace term {

using play::Canvas;
using play::Rgb;

class MonoFont {
public:
    int size = 0, cell_w = 0, cell_h = 0, baseline = 0;

    bool load(const std::string& path) {
        std::ifstream in(path, std::ios::binary);
        std::vector<uint8_t> d((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (d.size() < 18 || std::memcmp(d.data(), "RGMF", 4) != 0) {
            return false;
        }
        auto u16 = [&](size_t at) {
            return int(d[at] | (d[at + 1] << 8));
        };
        auto u32 = [&](size_t at) {
            return uint32_t(d[at]) | (uint32_t(d[at + 1]) << 8) | (uint32_t(d[at + 2]) << 16) |
                   (uint32_t(d[at + 3]) << 24);
        };
        if (u16(4) != 1) {
            return false;
        }
        size = u16(6);
        cell_w = u16(8);
        cell_h = u16(10);
        baseline = u16(12);
        const uint32_t count = u32(14);
        const size_t cell = size_t(cell_w) * size_t(cell_h);
        const size_t points_at = 18, pixels_at = points_at + size_t(count) * 4;
        if (cell == 0 || d.size() < pixels_at + cell * count) {
            return false;
        }
        index_.assign(0x10000, -1);
        for (uint32_t i = 0; i < count; i++) {
            uint32_t cp = u32(points_at + i * 4);
            if (cp < 0x10000) {
                index_[cp] = int32_t(i);
            }
        }
        alpha_.assign(d.begin() + long(pixels_at), d.begin() + long(pixels_at + cell * count));
        return true;
    }

    bool loaded() const { return cell_w > 0; }

    // The glyph's cell_w x cell_h alpha, or null when the font has none.
    const uint8_t* glyph(uint32_t cp) const {
        if (cp >= index_.size() || index_[cp] < 0) {
            return nullptr;
        }
        return alpha_.data() + size_t(index_[cp]) * size_t(cell_w) * size_t(cell_h);
    }

private:
    std::vector<int32_t> index_;
    std::vector<uint8_t> alpha_;
};

// ---- pixels ---------------------------------------------------------------------------------------------------------

inline void blend_px(uint32_t& dst, Rgb c, int a) {
    if (a <= 0) {
        return;
    }
    if (a >= 255) {
        dst = c.px();
        return;
    }
    const int r = dst & 0xFF, g = (dst >> 8) & 0xFF, b = (dst >> 16) & 0xFF;
    dst = uint32_t((r + ((c.r - r) * a + 127) / 255) | ((g + ((c.g - g) * a + 127) / 255) << 8) |
                   ((b + ((c.b - b) * a + 127) / 255) << 16)) |
          0xFF000000u;
}

inline void fill_px(Canvas& c, int x, int y, int w, int h, Rgb col, int a = 255) {
    const int x0 = std::max(0, x), y0 = std::max(0, y);
    const int x1 = std::min(c.pixel_w(), x + w), y1 = std::min(c.pixel_h(), y + h);
    uint32_t* p = c.data();
    const int stride = c.pixel_w();
    const uint32_t solid = col.px();
    for (int yy = y0; yy < y1; yy++) {
        uint32_t* row = p + size_t(yy) * size_t(stride);
        if (a >= 255) {
            std::fill(row + x0, row + x1, solid);
        } else {
            for (int xx = x0; xx < x1; xx++) {
                blend_px(row[xx], col, a);
            }
        }
    }
}

// An alpha mask (mw x mh) at x, y in `col`; `bold` draws it again one pixel to the right.
inline void mask_px(Canvas& c, int x, int y, const uint8_t* mask, int mw, int mh, Rgb col, bool bold) {
    uint32_t* p = c.data();
    const int stride = c.pixel_w();
    for (int my = 0; my < mh; my++) {
        const int yy = y + my;
        if (yy < 0 || yy >= c.pixel_h()) {
            continue;
        }
        uint32_t* row = p + size_t(yy) * size_t(stride);
        const uint8_t* m = mask + size_t(my) * size_t(mw);
        for (int mx = 0; mx < mw; mx++) {
            int a = m[mx];
            if (bold && mx > 0) {
                a = std::max(a, int(m[mx - 1]));
            }
            const int xx = x + mx;
            if (a && xx >= 0 && xx < c.pixel_w()) {
                blend_px(row[xx], col, a);
            }
        }
    }
}

// ---- drawn characters -----------------------------------------------------------------------------------------------

// Box drawing U+2500-257F: the weight of each arm (left, right, up, down): 0 none, 1 light, 2 heavy, 3 double.
inline const char* box_arms(uint32_t cp) {
    static const char* table[] = {
        "1100", "2200", "0011", "0022", "1100", "2200", "0011", "0022", "1100", "2200", "0011", "0022", "0101",
        "0201", "0102", "0202", "1001", "2001", "1002", "2002", "0110", "0210", "0120", "0220", "1010", "2010",
        "1020", "2020", "0111", "0211", "0121", "0112", "0122", "0221", "0212", "0222", "1011", "2011", "1021",
        "1012", "1022", "2021", "2012", "2022", "1101", "2101", "1201", "2201", "1102", "2102", "1202", "2202",
        "1110", "2110", "1210", "2210", "1120", "2120", "1220", "2220", "1111", "2111", "1211", "2211", "1121",
        "1112", "1122", "2121", "1221", "2112", "1212", "2221", "2212", "2122", "1222", "2222", "1100", "2200",
        "0011", "0022", "3300", "0033", "0301", "0103", "0303", "3001", "1003", "3003", "0310", "0130", "0330",
        "3010", "1030", "3030", "0311", "0133", "0333", "3011", "1033", "3033", "3301", "1103", "3303", "3310",
        "1130", "3330", "3311", "1133", "3333", "0101", "1001", "1010", "0110", "",     "",     "",     "1000",
        "0010", "0100", "0001", "2000", "0020", "0200", "0002", "1200", "0012", "2100", "0021"};
    if (cp < 0x2500 || cp > 0x257F) {
        return "";
    }
    return table[cp - 0x2500];
}

inline bool drawn_char(uint32_t cp) {
    return (cp >= 0x2500 && cp <= 0x259F) || (cp >= 0x2800 && cp <= 0x28FF);
}

// Draws a drawn character in the cell at x, y (w x h pixels). False when cp is not one.
inline bool draw_special(Canvas& c, int x, int y, int w, int h, uint32_t cp, Rgb col) {
    if (cp >= 0x2500 && cp <= 0x257F) {
        const char* arms = box_arms(cp);
        if (!*arms) { // the diagonals
            const bool down = cp == 0x2571 || cp == 0x2573, up = cp == 0x2572 || cp == 0x2573;
            const int t = std::max(1, w / 8);
            for (int i = 0; i < h; i++) {
                int fx = i * w / h;
                if (down) {
                    fill_px(c, x + w - 1 - fx - t / 2, y + i, t, 1, col);
                }
                if (up) {
                    fill_px(c, x + fx - t / 2, y + i, t, 1, col);
                }
            }
            return true;
        }
        const int light = std::max(1, (w + 4) / 9), heavy = std::max(light + 1, light * 2), gap = light;
        const int xm = x + w / 2, ym = y + h / 2;
        const int l = arms[0] - '0', r = arms[1] - '0', u = arms[2] - '0', d = arms[3] - '0';
        auto reach = [&](int a, int b) { // how far past the middle an arm goes to meet the crossing strokes
            int m = std::max(a, b);
            return m == 3 ? gap + light : m == 2 ? heavy - heavy / 2 : light - light / 2;
        };
        const int hr = std::max(1, reach(u, d)), vr = std::max(1, reach(l, r));
        auto horizontal = [&](int x0, int x1, int wgt) {
            if (wgt == 3) {
                fill_px(c, x0, ym - gap - light, x1 - x0, light, col);
                fill_px(c, x0, ym + gap, x1 - x0, light, col);
            } else {
                int t = wgt == 2 ? heavy : light;
                fill_px(c, x0, ym - t / 2, x1 - x0, t, col);
            }
        };
        auto vertical = [&](int y0, int y1, int wgt) {
            if (wgt == 3) {
                fill_px(c, xm - gap - light, y0, light, y1 - y0, col);
                fill_px(c, xm + gap, y0, light, y1 - y0, col);
            } else {
                int t = wgt == 2 ? heavy : light;
                fill_px(c, xm - t / 2, y0, t, y1 - y0, col);
            }
        };
        if (l) {
            horizontal(x, xm + hr, l);
        }
        if (r) {
            horizontal(xm - hr, x + w, r);
        }
        if (u) {
            vertical(y, ym + vr, u);
        }
        if (d) {
            vertical(ym - vr, y + h, d);
        }
        return true;
    }
    if (cp >= 0x2580 && cp <= 0x259F) {
        auto frac_h = [&](int eighths) {
            return (h * eighths + 4) / 8;
        };
        auto frac_w = [&](int eighths) {
            return (w * eighths + 4) / 8;
        };
        const int hw = w / 2, hh = h / 2;
        auto quads = [&](bool ul, bool ur, bool ll, bool lr) {
            if (ul) {
                fill_px(c, x, y, hw, hh, col);
            }
            if (ur) {
                fill_px(c, x + hw, y, w - hw, hh, col);
            }
            if (ll) {
                fill_px(c, x, y + hh, hw, h - hh, col);
            }
            if (lr) {
                fill_px(c, x + hw, y + hh, w - hw, h - hh, col);
            }
        };
        if (cp == 0x2580) {
            fill_px(c, x, y, w, hh, col);
        } else if (cp >= 0x2581 && cp <= 0x2588) {
            int f = frac_h(int(cp - 0x2580));
            fill_px(c, x, y + h - f, w, f, col);
        } else if (cp >= 0x2589 && cp <= 0x258F) {
            fill_px(c, x, y, frac_w(8 - int(cp - 0x2588)), h, col);
        } else if (cp == 0x2590) {
            fill_px(c, x + hw, y, w - hw, h, col);
        } else if (cp >= 0x2591 && cp <= 0x2593) {
            fill_px(c, x, y, w, h, col, int(cp - 0x2590) * 64);
        } else if (cp == 0x2594) {
            fill_px(c, x, y, w, frac_h(1), col);
        } else if (cp == 0x2595) {
            int f = frac_w(1);
            fill_px(c, x + w - f, y, f, h, col);
        } else {
            static const char* q[] = {"0010", "0001", "1000", "1011", "1001", "1110", "1101", "0100", "0110", "0111"};
            const char* s = q[cp - 0x2596];
            quads(s[0] == '1', s[1] == '1', s[2] == '1', s[3] == '1');
        }
        return true;
    }
    if (cp >= 0x2800 && cp <= 0x28FF) {
        const int bits = int(cp - 0x2800);
        static const int col_of[8] = {0, 0, 0, 1, 1, 1, 0, 1}, row_of[8] = {0, 1, 2, 0, 1, 2, 3, 3};
        const int dot = std::max(1, std::min(w / 4 + 1, h / 8 + 1));
        for (int i = 0; i < 8; i++) {
            if (bits & (1 << i)) {
                int dx = x + (w * (1 + 2 * col_of[i])) / 4 - dot / 2;
                int dy = y + (h * (1 + 2 * row_of[i])) / 8 - dot / 2;
                fill_px(c, dx, dy, dot, dot, col);
            }
        }
        return true;
    }
    return false;
}

} // namespace term
