// SPDX-License-Identifier: GPL-3.0-or-later
// HD 2D rules (rgds_hd2d_rules.hpp): flat art, straight edges, boxes, dots and dithers stay as drawn, a slope of any
// length becomes one line, gradients blend, 3D-owned pixels never blend, HD smooth redraws the soft stairs HD leaves
// alone, and a frame computed in bands equals one computed whole.
#include "check.h"
#include "core/gpu/rgds_hd2d_rules.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

using rgds::Hd2DRules;

static std::vector<uint32_t> rules_of(const std::vector<uint32_t>& image, const uint8_t* owner = nullptr,
                                      bool smooth = false) {
  std::vector<uint32_t> out(Hd2DRules::words, 0xDEADBEEFu);
  Hd2DRules::get(smooth).lines(image.data(), owner, 0, 192, out.data());
  return out;
}

static unsigned smooth_of(uint32_t word) {
  return word >> 24;
}

static bool owned(uint32_t word) {
  return (word >> 20) & 1;
}

static constexpr uint32_t ink = 0xFF000000u, paper = 0xFFFFFFFFu;

template <class F> static std::vector<uint32_t> draw(F inked, uint32_t on = ink, uint32_t off = paper) {
  std::vector<uint32_t> image(256 * 192);
  for (int y = 0; y < 192; ++y) {
    for (int x = 0; x < 256; ++x) {
      image[size_t(y * 256 + x)] = inked(x, y) ? on : off;
    }
  }
  return image;
}

static unsigned wedges(const std::vector<uint32_t>& rules) {
  unsigned n = 0;
  for (unsigned i = 0; i < Hd2DRules::plane; ++i) {
    CHECK((rules[i] & 1) == (rules[Hd2DRules::plane + i] != 0)); // the flag and the plane agree
    n += rules[i] & 1;
  }
  return n;
}

// How far the redrawn outline above ink pixel (x, y) lies below the pixel's top, at u along it; negative: above, from
// the wedge of the paper pixel over it.
static float outline(const std::vector<uint32_t>& rules, int x, int y, float u) {
  auto high = [u](unsigned byte) {
    const auto g = Hd2DRules::wedge(byte);
    return g.any ? .5f - (float(g.step) + (g.from_far ? 1.f - u : u)) * .5f / g.half : 0.f;
  };
  const size_t at = Hd2DRules::plane + size_t(y * 256 + x);
  const float below = high(rules[at] & 255), above = high((rules[at - 256] >> 8) & 255);
  return below > 0 ? below : above > 0 ? -above : 0.f;
}

static void drawn_shapes_stay() {
  for (uint32_t w : rules_of(std::vector<uint32_t>(Hd2DRules::plane, 0xFF336699u))) {
    CHECK(w == (1u << 20) || w == 0); // owned, nothing else
  }
  CHECK(wedges(rules_of(draw([](int x, int) { return x < 128; }))) == 0);
  CHECK(wedges(rules_of(draw([](int, int y) { return y < 90; }))) == 0);
  CHECK(wedges(rules_of(draw([](int x, int y) { return x >= 40 && x < 80 && y >= 30 && y < 60; }))) == 0);
  CHECK(wedges(rules_of(draw([](int x, int y) { return x == 100 && y == 50; }))) == 0);
  CHECK(wedges(rules_of(draw([](int x, int y) { return ((x + y) & 1) != 0; }))) == 0);
}

// One pixel down every `run`: the outline must be the straight line through it, whatever the run.
static void slopes_become_lines() {
  for (int run : {1, 2, 3, 4, 5, 7, 8, 11, 12}) {
    const auto rules = rules_of(draw([run](int x, int y) { return y >= 20 + x / run; }));
    const int last = std::min(200, 150 * run);
    float worst = 0;
    for (int x = 3 * run; x < last; ++x) {
      const int top = 20 + x / run;
      for (float u : {.1f, .5f, .9f}) {
        const float want = float(20) + (float(x) + u) / float(run) - .5f; // through the middle of every run
        worst = std::max(worst, std::abs(float(top) + outline(rules, x, top, u) - want));
      }
    }
    CHECK(worst < (run == 1 ? .41f : .01f)); // at 45 degrees the lines of both arms meet on the pixel's side
  }
}

static void diagonal_lines_join() {
  const auto rules = rules_of(draw([](int x, int y) { return x == y + 30; }));
  // The paper pixels beside each step of a one pixel diagonal both give a corner to the line.
  for (int y = 10; y < 180; ++y) {
    CHECK(rules[size_t(y * 256 + y + 31)] & 1);
    CHECK(rules[size_t(y * 256 + y + 29)] & 1);
  }
}

static void gradients_smooth() {
  std::vector<uint32_t> image(256 * 192);
  for (unsigned y = 0; y < 192; ++y) {
    for (unsigned x = 0; x < 256; ++x) {
      const uint32_t v = 64 + (x / 4) * 2; // steps of 2 levels: close neighbours
      image[y * 256 + x] = 0xFF000000u | v << 16 | v << 8 | v;
    }
  }
  const auto rules = rules_of(image);
  // A pixel on a step smooths toward its differing neighbour on that side, and has no corner.
  const uint32_t w = rules[50 * 256 + 3]; // x 3 and 4 differ by 2 levels
  CHECK((smooth_of(w) & 1) != 0);
  CHECK((w & 1) == 0);
  // 3D-owned pixels never smooth and are not smoothed toward.
  std::vector<uint8_t> owner(256 * 192, 1);
  for (unsigned y = 0; y < 192; ++y) {
    owner[y * 256 + 4] = 0;
  }
  const auto mixed = rules_of(image, owner.data());
  CHECK(!owned(mixed[50 * 256 + 4]) && smooth_of(mixed[50 * 256 + 4]) == 0);
  CHECK((smooth_of(mixed[50 * 256 + 3]) & 1) == 0);
}

static void smooth_takes_soft_stairs() {
  // Two shades 24 levels apart: shading, below HD's structural floor and above its blending distance.
  const uint32_t dark = 0xFF606060u, light = 0xFF787878u;
  const auto image = draw([](int x, int y) { return x >= y + 64; }, light, dark);
  const auto crisp = rules_of(image), smooth = rules_of(image, nullptr, true);
  CHECK(wedges(crisp) == 0);
  CHECK(wedges(smooth) > 300);
  CHECK(smooth_of(crisp[50 * 256 + 113]) == 0);
  CHECK(smooth_of(smooth[50 * 256 + 113]) != 0); // the last dark pixel of row 50 blends toward the light
}

static void outlines_of_3d_are_its_own() {
  const auto image = draw([](int x, int y) { return y >= 20 + x / 4; });
  std::vector<uint8_t> owner(256 * 192, 0);
  CHECK(wedges(rules_of(image, owner.data())) == 0);
  for (int y = 0; y < 192; ++y) {
    for (int x = 0; x < 256; ++x) {
      owner[size_t(y * 256 + x)] = y >= 20 + x / 4; // the 2D ink over 3D paper
    }
  }
  CHECK(rules_of(image, owner.data())[Hd2DRules::plane + 60 * 256 + 161] ==
        rules_of(image)[Hd2DRules::plane + 60 * 256 + 161]);
  CHECK(wedges(rules_of(image, owner.data())) > 200);
}

static void bands_equal_whole() {
  std::vector<uint32_t> image(256 * 192);
  uint32_t s = 7;
  for (auto& p : image) {
    s = s * 1664525u + 1013904223u;
    p = (s >> 28) < 3 ? 0xFF000000u | (s >> 8) : 0xFFFFFFFFu; // sparse noise on white: corners and smoothing
  }
  for (int y = 0; y < 192; ++y) { // and slopes across the bands both ways
    image[size_t(y * 256 + 20 + y / 9)] = image[size_t(y * 256 + 60 + y)] = ink;
  }
  for (bool soft : {false, true}) {
    const auto whole = rules_of(image, nullptr, soft);
    for (unsigned band : {8u, 32u}) {
      std::vector<uint32_t> banded(Hd2DRules::words, 0);
      for (unsigned l = 0; l < 192; l += band) {
        // Only the lines a band may depend on are there: the rest is another picture.
        std::vector<uint32_t> part(256 * 192, 0xFF00FF00u);
        const unsigned c0 = l >= Hd2DRules::reach ? l - Hd2DRules::reach : 0,
                       c1 = std::min(192u, l + band + Hd2DRules::reach);
        std::copy(image.begin() + c0 * 256, image.begin() + c1 * 256, part.begin() + c0 * 256);
        Hd2DRules::get(soft).lines(part.data(), nullptr, l, l + band, banded.data());
      }
      CHECK(banded == whole);
    }
  }
}

// The texture the GPU reads: colours keep all but the lowest bit of R and B, which carry the wedge and the owner.
static void packed_for_the_gpu() {
  std::vector<uint32_t> image(256 * 192), out(Hd2DRules::words);
  uint32_t s = 11;
  for (auto& p : image) {
    s = s * 1664525u + 1013904223u;
    p = 0xFF000000u | (s >> 8);
  }
  std::vector<uint8_t> owner(256 * 192);
  for (size_t i = 0; i < owner.size(); ++i) {
    owner[i] = i % 7 < 4;
  }
  const auto rules = rules_of(image, owner.data(), false);
  Hd2DRules::pack(image.data(), rules.data(), out.data());
  bool same = true;
  for (size_t i = 0; i < image.size(); ++i) {
    const uint32_t p = image[i], t = out[i];
    same &=
        (t & 0xfe) == ((p >> 16) & 0xfe) && ((t >> 8) & 255) == ((p >> 8) & 255) && ((t >> 16) & 0xfe) == (p & 0xfe);
    same &= (t & 1) == (rules[i] & 1) && ((t >> 16) & 1) == owner[i] && (t >> 24) == (rules[i] >> 24);
    same &= out[Hd2DRules::plane + i] == rules[Hd2DRules::plane + i];
  }
  CHECK(same);
}

int main() {
  packed_for_the_gpu();
  drawn_shapes_stay();
  slopes_become_lines();
  diagonal_lines_join();
  outlines_of_3d_are_its_own();
  gradients_smooth();
  smooth_takes_soft_stairs();
  bands_equal_whole();
  std::puts("hd2d rules ok");
  return 0;
}
