// SPDX-License-Identifier: GPL-3.0-or-later
// RG DS screen filters drawn by the CPU (frontend/sdl/screen_filter.cpp) against their GLSL shaders
// (assets/shaders/ds_classic.dsd, ds_lite.dsd) worked out in float here: the panel's pixels must stay within a few
// steps of what the GL pass draws, on the NEON path and the plain one alike.
#include "check.h"
#include "frontend/sdl/screen_filter.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

using ds::sdl::ScreenFilter;

namespace {

float fract(float v) {
  return v - std::floor(v);
}

// The fragment shader for panel pixel (x, y) of a w x h view whose texture holds `px` there.
uint32_t shader(int id, uint32_t px, int x, int y, int w, int h) {
  const float in[3] = {float((px >> 16) & 255) / 255.0f, float((px >> 8) & 255) / 255.0f, float(px & 255) / 255.0f};
  const float u = (float(x) + 0.5f) / float(w), v = (float(y) + 0.5f) / float(h);
  const float fx = fract(u * 256.0f), fy = fract(v * 192.0f);
  const float wx = std::min(256.0f / float(w), 1.0f), wy = std::min(192.0f / float(h), 1.0f);
  const float strength = std::clamp(1.0f / std::max(wx, wy) - 1.0f, 0.0f, 1.0f);
  float c[3], lin[3];
  float m[3] = {1, 1, 1};
  if (id == 21) {
    for (int k = 0; k < 3; ++k) {
      lin[k] = in[k] * in[k] * (0.7445f + 0.2604f * in[k]);
    }
    const float mix[3][3] = {{0.86f, 0.11f, 0.03f}, {0.07f, 0.84f, 0.09f}, {0.04f, 0.10f, 0.86f}};
    const float lo[3] = {0.045f, 0.05f, 0.06f}, hi[3] = {0.92f, 0.94f, 0.96f};
    for (int k = 0; k < 3; ++k) {
      float t = std::sqrt(std::max(mix[k][0] * lin[0] + mix[k][1] * lin[1] + mix[k][2] * lin[2], 0.0f));
      t = t * (1.5352f + t * (-1.0538f + t * 0.5271f));
      c[k] = lo[k] + t * (hi[k] - lo[k]);
    }
    const float ex = std::clamp((std::min(fx, 1 - fx) - 0.07f) / wx + 0.5f, 0.0f, 1.0f);
    const float ey = std::clamp((std::min(fy, 1 - fy) - 0.07f) / wy + 0.5f, 0.0f, 1.0f);
    const float grid = 0.74f + 0.26f * ex * ey;
    const float shift[3] = {1.0f / 3.0f, 0.0f, -1.0f / 3.0f};
    for (int k = 0; k < 3; ++k) {
      const float d = std::fabs(fract(fx + shift[k]) - 0.5f);
      const float st = std::clamp((0.5f * (wx + 1.0f / 3.0f) - d) / wx, 0.0f, std::min(1.0f / (3.0f * wx), 1.0f));
      const float stripe = 1.0f + 0.16f * (3.0f * st - 1.0f);
      m[k] = 1.0f + (grid * stripe * 1.04f - 1.0f) * strength;
    }
  } else {
    for (int k = 0; k < 3; ++k) {
      lin[k] = std::pow(in[k], 2.2f);
    }
    const float mix[3][3] = {{0.90f, 0.08f, 0.02f}, {0.05f, 0.89f, 0.06f}, {0.03f, 0.07f, 0.90f}};
    const float lo[3] = {0.025f, 0.03f, 0.04f}, hi[3] = {0.97f, 0.98f, 1.0f};
    for (int k = 0; k < 3; ++k) {
      const float t = std::pow(std::max(mix[k][0] * lin[0] + mix[k][1] * lin[1] + mix[k][2] * lin[2], 0.0f), 1 / 2.3f);
      c[k] = lo[k] + t * (hi[k] - lo[k]);
    }
    const float ex = std::clamp((std::min(fx, 1 - fx) - 0.05f) / wx + 0.5f, 0.0f, 1.0f);
    const float ey = std::clamp((std::min(fy, 1 - fy) - 0.05f) / wy + 0.5f, 0.0f, 1.0f);
    for (int k = 0; k < 3; ++k) {
      m[k] = 1.0f + ((0.78f + 0.22f * ex * ey) * 1.03f - 1.0f) * strength;
    }
  }
  uint32_t out = 0xFF000000u;
  for (int k = 0; k < 3; ++k) {
    out |= uint32_t(std::clamp(c[k] * m[k], 0.0f, 1.0f) * 255.0f + 0.5f) << (16 - 8 * k);
  }
  return out;
}

struct Diff {
  int max = 0;
  double mean = 0;
};

Diff compare(const std::vector<uint32_t>& got, const std::vector<uint32_t>& want) {
  Diff d;
  double sum = 0;
  for (size_t i = 0; i < got.size(); ++i) {
    for (int k = 0; k < 3; ++k) {
      const int a = int((got[i] >> (8 * k)) & 255), b = int((want[i] >> (8 * k)) & 255);
      d.max = std::max(d.max, std::abs(a - b));
      sum += std::abs(a - b);
    }
    CHECK((got[i] >> 24) == 0xFF);
  }
  d.mean = sum / double(got.size() * 3);
  return d;
}

std::vector<uint32_t> noise(size_t n, uint32_t seed) {
  std::vector<uint32_t> v(n);
  for (auto& p : v) {
    seed = seed * 1664525u + 1013904223u;
    p = 0xFF000000u | (seed >> 8);
  }
  return v;
}

} // namespace

int main() {
  CHECK(ScreenFilter::supported(0) && ScreenFilter::supported(21) && ScreenFilter::supported(22));
  CHECK(!ScreenFilter::supported(6) && !ScreenFilter::supported(23) && !ScreenFilter::select(6));

  // Off draws nothing: the caller copies.
  CHECK(ScreenFilter::select(0));
  {
    ScreenFilter f;
    std::vector<uint32_t> a(64 * 48, 0xFF123456u), b(64 * 48, 0);
    CHECK(!f.draw(b.data(), 64, a.data(), 64, 0, 0, 64, 48));
    CHECK(!ScreenFilter::colour_row(b.data(), a.data(), 64));
  }

  for (int id : {21, 22}) {
    CHECK(ScreenFilter::select(id));
    // The RG DS's 640x480 panel and the Plus's 1024x768, and a width that leaves a tail past the vector loop.
    for (auto [w, h] : {std::pair{640, 480}, std::pair{1024, 768}, std::pair{517, 389}}) {
      const auto src = noise(size_t(w) * h, uint32_t(id * 7 + w));
      std::vector<uint32_t> got(src.size()), want(src.size());
      ScreenFilter f;
      CHECK(f.draw(got.data(), w, src.data(), w, 0, 0, w, h));
      for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
          want[size_t(y) * w + x] = shader(id, src[size_t(y) * w + x], x, y, w, h);
        }
      }
      const Diff d = compare(got, want);
      std::printf("filter %d %dx%d: max %d, mean %.3f steps from the shader\n", id, w, h, d.max, d.mean);
      CHECK(d.max <= 6 && d.mean < 1.0);

      // A native screen: colour on its 256x192 pixels, scaled up by whole repeats here, then the pattern alone.
      if (w % 256 == 0 || w == 640) {
        std::vector<uint32_t> native = noise(256 * 192, uint32_t(id + 99)), coloured(256 * 192), big(src.size());
        for (int y = 0; y < 192; ++y) {
          CHECK(ScreenFilter::colour_row(&coloured[size_t(y) * 256], &native[size_t(y) * 256], 256));
        }
        for (int y = 0; y < h; ++y) {
          for (int x = 0; x < w; ++x) {
            const size_t s = size_t(y * 192 / h) * 256 + size_t(x * 256 / w);
            big[size_t(y) * w + x] = coloured[s];
            want[size_t(y) * w + x] = shader(id, native[s], x, y, w, h);
          }
        }
        CHECK(f.draw(got.data(), w, big.data(), w, 0, 0, w, h, true));
        const Diff n = compare(got, want);
        std::printf("filter %d %dx%d native: max %d, mean %.3f\n", id, w, h, n.max, n.mean);
        CHECK(n.max <= 7 && n.mean < 1.2);
      }
    }
  }
  ScreenFilter::select(0);
  std::printf("screen filter ok\n");
  return 0;
}
