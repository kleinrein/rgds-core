// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "core/gpu/rgds_filter2d.hpp"
#include <algorithm>
#include <cmath>

namespace rgds {

// Native-only panels never went through engine A's enhanced scanline compositor.
inline void filter_native(const uint32_t* src, uint32_t* dst, Filter2D mode) {
  const auto& plan = Filter2DPlan::get(mode);
  auto line = [&](int y) {
    return src + 256 * std::clamp(y, 0, 191);
  };
  for (int y = 0; y < 192; ++y) {
    const int first = y * 5 / 2;
    plan.rows(line(y - 2), line(y - 1), line(y), line(y + 1), y, first, (y + 1) * 5 / 2, dst + first * 640, 640);
  }
}

// Direct scanout has no fragment shader. Resolve the same Hd2DRules as hd2d_shader.hpp
// at the 2.5x composition grid when HD is selected while a direct game is running.
class PanelHD {
  struct Sample {
    float cover[4][5]{};
    float wx, wy;
    int dx, dy, horizontal, vertical, diagonal;
  } samples[5][5];

public:
  explicit PanelHD(bool soft) {
    for (int y = 0; y < 5; ++y) {
      for (int x = 0; x < 5; ++x) {
        auto& p = samples[y][x];
        float a = ((2 * x + 1) % 5) * .2f - .5f, b = ((2 * y + 1) % 5) * .2f - .5f;
        p.wx = std::abs(a);
        p.wy = std::abs(b);
        p.dx = a > 0 ? 1 : -1;
        p.dy = b > 0 ? 256 : -256;
        p.horizontal = a > 0 ? 1 : 4;
        p.vertical = b > 0 ? 2 : 8;
        p.diagonal = b > 0 ? (a > 0 ? 16 : 32) : (a > 0 ? 64 : 128);
        for (int k = 0; k < 4; ++k) {
          const float edge = (a + b - .5f) * .70710678f;
          const float shallow = (b + .5f * a - .25f) * .89442719f;
          const float steep = (a + .5f * b - .25f) * .89442719f;
          auto weight = [&](float d) {
            return std::clamp(.5f + d / (soft ? .6f : .4f), 0.f, 1.f);
          };
          p.cover[k][1] = weight(edge);
          p.cover[k][2] = weight(std::max(edge, shallow));
          p.cover[k][3] = weight(std::max(edge, steep));
          p.cover[k][4] = weight(std::max({edge, shallow, steep}));
          std::swap(a, b);
          a = -a;
        }
      }
    }
  }

  void draw(const uint32_t* native, const uint32_t* enhanced, const uint32_t* rules, uint32_t* out) const {
    for (int y = 0; y < 480; ++y) {
      const int row = (2 * y + 1) / 5;
      for (int x = 0; x < 640; ++x) {
        const int col = (2 * x + 1) / 5, i = row * 256 + col, j = y * 640 + x;
        const uint32_t rule = rules[i];
        const bool own = rule & (16 << 16);
        const uint32_t base = own || !enhanced ? native[i] : enhanced[j];
        if (!(rule & 0xff00ffffu)) {
          out[j] = base;
          continue;
        }
        const auto& p = samples[y % 5][x % 5];
        const int dx = col + p.dx < 0 || col + p.dx >= 256 ? 0 : p.dx;
        const int dy = i + p.dy < 0 || i + p.dy >= 256 * 192 ? 0 : p.dy;
        const unsigned mask = rule >> 24;
        const auto h = mask & p.horizontal ? native[i + dx] : base;
        const auto v = mask & p.vertical ? native[i + dy] : base;
        const auto d = mask & p.diagonal ? native[i + dx + dy] : base;
        float best = 0;
        uint32_t corner = base;
        if (rule & 65535) {
          const int axes[] = {col < 255 ? 1 : 0, row ? -256 : 0, col ? -1 : 0, row < 191 ? 256 : 0};
          for (int k = 0; k < 4; ++k) {
            const float w = p.cover[k][(rule >> ((k / 2) * 8 + (k % 2 ? 0 : 3))) & 7];
            if (w <= best) {
              continue;
            }
            best = w;
            const int n = i + axes[(rule & (1 << (16 + k))) ? k : (k + 3) % 4];
            corner = rules[n] & (16 << 16) ? native[n] : enhanced && own ? enhanced[j] : base;
          }
        }
        uint32_t rgb = 0xff000000;
        for (int shift : {0, 8, 16}) {
          auto lin = [&](uint32_t c) {
            float f = (c >> shift) & 255;
            return f * f;
          };
          auto mix = [](float a, float b, float t) {
            return a + (b - a) * t;
          };
          const float c = mix(mix(lin(base), lin(h), p.wx), mix(lin(v), lin(d), p.wx), p.wy);
          rgb |= uint32_t(std::sqrt(mix(c, lin(corner), best)) + .5f) << shift;
        }
        out[j] = rgb;
      }
    }
  }
};
} // namespace rgds
