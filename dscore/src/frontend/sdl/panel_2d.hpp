// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "core/gpu/rgds_filter2d.hpp"
#include "core/gpu/rgds_hd2d_rules.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <vector>

namespace rgds {

// The 640x480 picture PanelHD draws on, nearest from the 1024x768 composition.
inline void shrink_1024(const uint32_t* src, uint32_t* dst) {
  for (int y = 0; y < 480; ++y) {
    const uint32_t* row = src + size_t((2 * y + 1) * 8 / 10) * 1024;
    for (int x = 0; x < 640; ++x) {
      dst[y * 640 + x] = row[(2 * x + 1) * 8 / 10];
    }
  }
}

// Which native lines differ from the last frame drawn, so a still second screen (a map, a menu) is not filtered again.
// Each panel's own: the picture it was drawn into must be the same one, with nothing else writing there.
class LineChanges {
public:
  void reset() { last_.clear(); }

  // `planes` pictures of 256x192 one after the other. True for a line whose own pixels changed.
  bool compare(const uint32_t* src, int planes, int key) {
    const size_t n = size_t(planes) * 256 * 192;
    const bool fresh = last_.size() != n || key != key_;
    key_ = key;
    last_.resize(n);
    bool any = false;
    for (int y = 0; y < 192; ++y) {
      bool differs = fresh;
      for (int p = 0; p < planes; ++p) {
        const size_t at = (size_t(p) * 192 + size_t(y)) * 256;
        if (fresh || std::memcmp(&last_[at], src + at, 1024)) {
          std::memcpy(&last_[at], src + at, 1024);
          differs = true;
        }
      }
      changed_[y] = differs;
      any |= differs;
    }
    return any;
  }

  // Whether any of lines a..b changed.
  bool span(int a, int b) const {
    for (int y = std::max(a, 0); y <= std::min(b, 191); ++y) {
      if (changed_[y]) {
        return true;
      }
    }
    return false;
  }

private:
  std::vector<uint32_t> last_;
  std::array<bool, 192> changed_{};
  int key_ = -1;
};

// Native-only panels never went through engine A's enhanced scanline compositor.
inline void filter_native(const uint32_t* src, uint32_t* dst, Filter2D mode, int half = 5,
                          const LineChanges* seen = nullptr) {
  const size_t pitch = size_t(128 * half);
  auto line = [&](int y) {
    return src + 256 * std::clamp(y, 0, 191);
  };
  for (int y = 0; y < 192; ++y) {
    if (seen && !seen->span(y - 2, y + 1)) {
      continue;
    }
    const int first = y * half / 2;
    filter2d_rows(unsigned(half), mode, line(y - 2), line(y - 1), line(y), line(y + 1), unsigned(y), unsigned(first),
                  unsigned((y + 1) * half / 2), dst + size_t(first) * pitch, pitch);
  }
}

// HD 2D on a direct present, where no fragment shader runs: the reconstruction of src/platform/hd2d_shader.hpp for the
// 640x480 composition grid, from the same Hd2DRules planes.
//
// A pixel without rules is copied. For the others every weight comes from a table: 5x5 output pixels cover 2x2 native
// ones, so an output pixel sits at one of five places in its native pixel along each axis.
class PanelHD {
public:
  static constexpr int out_w = 640, out_h = 480;

  explicit PanelHD(bool soft) {
    for (int phase = 0; phase < 5; ++phase) {
      const float at = place(phase);
      blend_[phase] = uint16_t(std::lround(std::abs(at - .5f) * 256.f));
    }
    for (int code = 0; code < codes; ++code) {
      const auto g = Hd2DRules::wedge(unsigned(code));
      for (int along = 0; along < 5; ++along) {
        for (int deep = 0; deep < 5; ++deep) {
          for (int far = 0; far < 2; ++far) {
            const float v = far ? 1.f - place(deep) : place(deep);
            cover_[far][code][along][deep] =
                uint16_t(std::lround(cover(g, place(along), v, 256.f / out_w, soft ? 1.5f : 1.f) * 256.f));
          }
        }
      }
    }
  }

  // Where output pixel `phase` of five has its centre in its native pixel.
  static float place(int phase) { return float((2 * phase + 1) % 5) * .2f; }

  // The share of an output pixel `size` native pixels wide that the wedge covers, at `u` along its side from the left
  // or top end and `v` into the pixel. hd_wedge() in hd2d_shader.hpp is the same.
  static float cover(const Hd2DRules::Wedge& g, float u, float v, float size, float soft) {
    if (!g.any) {
      return 0.f;
    }
    if (g.from_far) {
      u = 1.f - u;
    }
    const float slope = .5f / g.half, high = .5f - (float(g.step) + u) * slope;
    const float d = (high - v) / std::sqrt(1.f + slope * slope);
    return std::clamp(d / (size * soft) + .5f, 0.f, 1.f);
  }

  // `native`: 256x192 0xAARRGGBB. `enhanced`: the 640x480 composition with the 3D in it, or null. `rules`: both planes.
  // `seen_native`/`seen_rules`: what `out` was last drawn from without 3D; lines whose neighbourhood is the same stay.
  void draw(const uint32_t* native, const uint32_t* enhanced, const uint32_t* rules, uint32_t* out,
            const LineChanges* seen_native = nullptr, const LineChanges* seen_rules = nullptr) const {
    std::array<uint8_t, 256> cols;
    int listed = -1, count = 0;
    for (int y = 0; y < out_h; ++y) {
      const int row = (2 * y + 1) / 5, b = y % 5;
      if (seen_native && !seen_native->span(row - 1, row + 1) && !seen_rules->span(row - 1, row + 1)) {
        continue;
      }
      const uint32_t* line = rules + row * 256;
      const uint32_t* src = native + row * 256;
      uint32_t* dst = out + y * out_w;
      const uint32_t* deep = enhanced ? enhanced + y * out_w : nullptr;
      // The columns that are not a plain copy: a rule, or 2D's own pixel in front of the 3D.
      if (listed != row) {
        listed = row;
        count = 0;
        const uint32_t look = 0xff0000ffu | (deep ? 16u << 16 : 0u);
        for (int col = 0; col < 256; ++col) {
          cols[size_t(count)] = uint8_t(col);
          count += (line[col] & look) != 0;
        }
      }
      if (deep) {
        std::memcpy(dst, deep, out_w * sizeof(uint32_t));
      } else {
        for (int k = 0; k < 128; ++k) {
          uint32_t* five = dst + 5 * k;
          five[0] = five[1] = src[2 * k];
          five[2] = five[3] = five[4] = src[2 * k + 1];
        }
      }
      for (int i = 0; i < count; ++i) {
        const int col = cols[size_t(i)];
        const uint32_t rule = line[col];
        const int first = 5 * col / 2, last = 5 * (col + 1) / 2;
        const bool own = rule & (16u << 16);
        if (!(rule & 0xff0000ffu)) {
          for (int x = first; x < last; ++x) {
            dst[x] = src[col];
          }
          continue;
        }
        for (int x = first; x < last; ++x) {
          dst[x] = pixel(native, rules, row, col, x % 5, b, own || !deep ? src[col] : deep[x], deep ? deep[x] : 0, rule,
                         own, deep != nullptr);
        }
      }
    }
  }

private:
  static constexpr int codes = 146;
  uint16_t blend_[5]{}, cover_[2][codes][5][5]{}; // cover_[1]: for the bottom and right sides;

  uint32_t pixel(const uint32_t* native, const uint32_t* rules, int row, int col, int a, int b, uint32_t base,
                 uint32_t deep, uint32_t rule, bool own, bool has_deep) const {
    const uint32_t* at = native + row * 256 + col;
    uint32_t c[3];
    lin(base, c);
    if (const unsigned mask = rule >> 24) {
      const bool right = place_right_[a], low = place_right_[b];
      const int dx = right ? 1 : -1, dy = low ? 256 : -256;
      uint32_t h[3], v[3], d[3];
      lin(mask & (right ? 1 : 4) ? at[dx] : base, h);
      lin(mask & (low ? 2 : 8) ? at[dy] : base, v);
      lin(mask & (low ? (right ? 16 : 32) : (right ? 64 : 128)) ? at[dx + dy] : base, d);
      const uint32_t wx = blend_[a], wy = blend_[b];
      for (int i = 0; i < 3; ++i) {
        const uint32_t top = (c[i] * (256 - wx) + h[i] * wx) >> 8, low_row = (v[i] * (256 - wx) + d[i] * wx) >> 8;
        c[i] = (top * (256 - wy) + low_row * wy) >> 8;
      }
    }
    if (rule & 1) {
      const uint32_t w = rules[Hd2DRules::plane + size_t(row) * 256 + size_t(col)];
      const uint32_t k[4] = {cover_[0][w & 255][a][b], cover_[1][(w >> 8) & 255][a][b],
                             cover_[0][(w >> 16) & 255][b][a], cover_[1][w >> 24][b][a]};
      int side = 0;
      for (int i = 1; i < 4; ++i) {
        side = k[i] > k[side] ? i : side;
      }
      if (k[side]) {
        static constexpr int to[4] = {-256, 256, -1, 1};
        const bool theirs = rules[row * 256 + col + to[side]] & (16u << 16);
        uint32_t n[3];
        lin(theirs || !has_deep ? at[to[side]] : own ? deep : base, n);
        for (int i = 0; i < 3; ++i) {
          c[i] = (c[i] * (256 - k[side]) + n[i] * k[side]) >> 8;
        }
      }
    }
    return 0xff000000u | root(c[2]) << 16 | root(c[1]) << 8 | root(c[0]);
  }

  static constexpr bool place_right_[5] = {false, true, false, false, true};

  // Blends are in linear light, as gamma 2.
  static void lin(uint32_t p, uint32_t (&c)[3]) {
    for (int i = 0; i < 3; ++i) {
      const uint32_t v = (p >> (8 * i)) & 255;
      c[i] = v * v;
    }
  }

  static uint32_t root(uint32_t v) {
    static const auto table = [] {
      std::array<uint8_t, 65536> t{};
      for (size_t i = 0; i < t.size(); ++i) {
        t[i] = uint8_t(std::lround(std::sqrt(double(i))));
      }
      return t;
    }();
    return table[std::min<uint32_t>(v, 65535)];
  }
};
} // namespace rgds
