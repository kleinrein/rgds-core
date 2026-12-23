// SPDX-License-Identifier: GPL-3.0-or-later
// Display-only sampling for the RG DS 640x480 and RG DS Plus 1024x768 panels. Guest pixels are untouched.
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <atomic>
#include <cstdlib>

namespace rgds {
// The 3D scale: 1 to 5, or kPanelScale, 2.5x: the 640x480 panel itself, one rendered pixel to one panel pixel. Positions
// in the scaled image are worked out in half units (half_units(scale) / 2 rendered pixels a DS pixel).
constexpr unsigned kPanelScale = 25;

constexpr bool valid_scale(int scale) {
  return (scale >= 1 && scale <= 5) || scale == int(kPanelScale);
}

constexpr unsigned half_units(unsigned scale) {
  return scale == kPanelScale ? 5 : 2 * scale;
}

constexpr int scale_or_nearest(int scale) {
  return valid_scale(scale) ? scale : scale < 1 ? 1 : 5;
}

// The composed picture's half panel pixels a DS pixel: 5 for 640x480, 8 for 1024x768. Changed only by Gpu::fit_panel,
// with every composition and copy joined.
constexpr unsigned kPanelHalf640 = 5, kPanelHalf1024 = 8;
inline std::atomic<unsigned> g_panel_half{kPanelHalf640};

inline unsigned panel_half() {
  return g_panel_half.load(std::memory_order_relaxed);
}

// The RG DS Plus's 1024x768 panels take the picture whole at 4x, where a rendered pixel is a panel pixel and the copy
// costs no more than the 640x480 resolve. `heavy`: a 2D filter that does not hold 60 fps that way; nor does 5x.
// `forced`: RGDS_PANEL_WIDTH, or 0.
constexpr unsigned panel_half_for(bool plus, int forced, int scale, bool heavy) {
  if (forced) {
    return forced == 1024 ? kPanelHalf1024 : kPanelHalf640;
  }
  return plus && scale == 4 && !heavy ? kPanelHalf1024 : kPanelHalf640;
}

// Whether a panel pixel's four samples are worth averaging: from 3x, unless one rendered pixel is one panel pixel.
constexpr bool averages(unsigned scale, unsigned half) {
  return scale >= 3 && half_units(scale) != half;
}

struct SamplePlan {
  static constexpr uint16_t absent = 0xffff;

  struct Tap {
    uint16_t first, second;
  };

  std::array<std::array<Tap, 256>, 4> phase{};
  std::array<bool, 4> repeats{}; // the phase samples what the one before it does
  unsigned key = ~0u;

  // DS HOFS wraps at 512 native pixels; the second half is transparent.
  // Keeping that hole in the plan avoids a modulus and two bounds checks
  // per output sample. Most games keep the same offset across whole frames.
  void update(unsigned scale, unsigned offset, bool smooth, unsigned half = kPanelHalf640) {
    offset &= 511;
    const unsigned s2 = half_units(scale), next = s2 | (offset << 4) | (unsigned(smooth) << 13) | (half << 14);
    if (key == next) {
      return;
    }
    key = next;
    for (unsigned p = 0; p < (half + 1) / 2; ++p) {
      for (unsigned x = 0; x < 256; ++x) {
        const unsigned begin = x * half / 2, count = (x + 1) * half / 2 - begin;
        unsigned a, b;
        if (smooth) {
          const unsigned dx = begin + std::min(p, count - 1);
          a = (4 * dx + 1) * s2 / (4 * half) + offset * s2 / 2;
          b = (4 * dx + 3) * s2 / (4 * half) + offset * s2 / 2;
          if (a >= 256 * s2) {
            a -= 256 * s2;
          }
          if (b >= 256 * s2) {
            b -= 256 * s2;
          }
        } else {
          const unsigned sx = (x + offset) & 511;
          a = b = sx * s2 / 2 + std::min((s2 + 1) / 2 - 1, (2 * p + 1) * s2 / (4 * count));
        }
        phase[p][x] = {a < 128 * s2 ? uint16_t(a) : absent, b < 128 * s2 ? uint16_t(b) : absent};
      }
      repeats[p] = p && half == kPanelHalf1024 && !smooth && (2 * p + 1) * s2 / 16 == (2 * p - 1) * s2 / 16;
    }
  }
};
}
