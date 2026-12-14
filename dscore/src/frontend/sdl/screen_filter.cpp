// SPDX-License-Identifier: GPL-3.0-or-later
#include "screen_filter.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#if defined(__aarch64__) && defined(__ARM_FEATURE_FP16_VECTOR_ARITHMETIC)
#include <arm_neon.h>
#define RGDS_FILTER_NEON 1
#endif

namespace ds::sdl {
namespace {

// One filter: linear light = x*x*(in0 + in1*x) (a power near 2.2 as a polynomial), a 3x3 channel bleed, back with
// s*(out0 + s*(out1 + s*out2)) of s = sqrt(c) (the panel's own gamma), the panel's black and white, then the pattern:
// a dark line between the DS's pixels and, for some, RGB stripes inside each.
struct Params {
  float in0, in1;
  float m[3][3]; // rows: out r, g, b from linear r, g, b
  float out0, out1, out2;
  float lo[3], hi[3];
  float dark, inset, gain, stripe; // grid line level, its inset, the pattern's gain, stripe depth (0 = none)
};

// assets/shaders/ds_classic.dsd
constexpr Params kDsClassic = {0.7445f,
                               0.2604f,
                               {{0.86f, 0.11f, 0.03f}, {0.07f, 0.84f, 0.09f}, {0.04f, 0.10f, 0.86f}},
                               1.5352f,
                               -1.0538f,
                               0.5271f,
                               {0.045f, 0.05f, 0.06f},
                               {0.92f, 0.94f, 0.96f},
                               0.74f,
                               0.07f,
                               1.04f,
                               0.16f};

// assets/shaders/ds_lite.dsd. Its shader takes exact powers (2.2 in, 1/2.3 out); these polynomials are within
// 1.3/255 and 2.2/255 of them.
constexpr Params kDsLite = {0.74445f,
                            0.26049f,
                            {{0.90f, 0.08f, 0.02f}, {0.05f, 0.89f, 0.06f}, {0.03f, 0.07f, 0.90f}},
                            1.33614f,
                            -0.61653f,
                            0.28617f,
                            {0.025f, 0.03f, 0.04f},
                            {0.97f, 0.98f, 1.0f},
                            0.78f,
                            0.05f,
                            1.03f,
                            0.0f};

const Params* params(int id) {
  switch (id) {
  case 21:
    return &kDsClassic;
  case 22:
    return &kDsLite;
  default:
    return nullptr;
  }
}

float fract(float v) {
  return v - std::floor(v);
}

// GLSL's clamp((min(f, 1 - f) - inset) / w + 0.5, 0, 1): how far a pixel is from the grid line, box-filtered.
float edge(float f, float inset, float w) {
  return std::clamp((std::min(f, 1.0f - f) - inset) / w + 0.5f, 0.0f, 1.0f);
}

inline u32 filter_pixel(const Params& p, u32 px, const float m[3]) {
  float x[3] = {static_cast<float>((px >> 16) & 255) / 255.0f, static_cast<float>((px >> 8) & 255) / 255.0f,
                static_cast<float>(px & 255) / 255.0f};
  float lin[3];
  for (int c = 0; c < 3; ++c) {
    lin[c] = x[c] * x[c] * (p.in0 + p.in1 * x[c]);
  }
  u32 out = px & 0xFF000000u;
  for (int c = 0; c < 3; ++c) {
    float v = p.m[c][0] * lin[0] + p.m[c][1] * lin[1] + p.m[c][2] * lin[2];
    const float s = std::sqrt(std::max(v, 0.0f));
    v = s * (p.out0 + s * (p.out1 + s * p.out2));
    v = (p.lo[c] + v * (p.hi[c] - p.lo[c])) * m[c];
    const u32 b = static_cast<u32>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f);
    out |= b << (16 - 8 * c);
  }
  return out;
}

#if RGDS_FILTER_NEON
// The filter's constants as half-precision vectors, built once per call. Coefficients sit in lanes (multiplied by
// element) and only the addends are whole vectors, so two chains of eight pixels and these fit the 32 registers: the
// A55 is in order, and a spill to the stack and back stalls it for longer than the arithmetic takes.
struct Vk {
  float16x8_t k0, k1, k2, in0, out0, out1, floor, lo0, lo1, lo2;

  explicit Vk(const Params& p) {
    const __fp16 a[8] = {__fp16(p.m[0][0]), __fp16(p.m[0][1]), __fp16(p.m[0][2]), __fp16(p.m[1][0]),
                         __fp16(p.m[1][1]), __fp16(p.m[1][2]), __fp16(p.m[2][0]), __fp16(p.m[2][1])};
    const __fp16 b[8] = {__fp16(p.m[2][2]),
                         __fp16(p.in1),
                         __fp16(p.out2),
                         __fp16(1.0f / 255.0f),
                         __fp16(p.hi[0] - p.lo[0]),
                         __fp16(p.hi[1] - p.lo[1]),
                         __fp16(p.hi[2] - p.lo[2]),
                         __fp16(255)};
    k0 = vld1q_f16(a);
    k1 = vld1q_f16(b);
    k2 = vdupq_n_f16(0);
    in0 = vdupq_n_f16(__fp16(p.in0));
    out0 = vdupq_n_f16(__fp16(p.out0));
    out1 = vdupq_n_f16(__fp16(p.out1));
    // sqrt(c) is taken as c * rsqrt(c) (FRSQRTE, pipelined, where the A55's FSQRT is not; its 8 bits are plenty for
    // 8-bit output), floored at 2^-12 since 0 would make 0 * inf.
    floor = vdupq_n_f16(__fp16(1.0f / 4096.0f));
    lo0 = vdupq_n_f16(__fp16(p.lo[0]));
    lo1 = vdupq_n_f16(__fp16(p.lo[1]));
    lo2 = vdupq_n_f16(__fp16(p.lo[2]));
  }
};

inline float16x8_t unit8(const Vk& k, uint8x8_t v) {
  return vmulq_laneq_f16(vcvtq_f16_u16(vmovl_u8(v)), k.k1, 3);
}

// x*x*(in0 + in1*x): a power near 2.2.
inline float16x8_t linear(const Vk& k, float16x8_t x) {
  return vmulq_f16(vmulq_f16(x, x), vfmaq_laneq_f16(k.in0, x, k.k1, 1));
}

// The panel's gamma back, then its black and white: lo + span * s*(out0 + s*(out1 + s*out2)), s = sqrt(v).
template <int Span> inline float16x8_t back(const Vk& k, float16x8_t v, float16x8_t lo) {
  v = vmaxq_f16(v, k.floor);
  const float16x8_t s = vmulq_f16(v, vrsqrteq_f16(v));
  v = vmulq_f16(s, vfmaq_f16(k.out0, s, vfmaq_laneq_f16(k.out1, s, k.k1, 2)));
  return vfmaq_laneq_f16(lo, v, k.k1, Span);
}

// Eight pixels' channels to the filter's colour, unmasked, in 0..1.
inline void colour8(const Vk& k, uint8x8_t b8, uint8x8_t g8, uint8x8_t r8, float16x8_t& r, float16x8_t& g,
                    float16x8_t& b) {
  const float16x8_t lr = linear(k, unit8(k, r8)), lg = linear(k, unit8(k, g8)), lb = linear(k, unit8(k, b8));
  float16x8_t vr = vmulq_laneq_f16(lr, k.k0, 0);
  float16x8_t vg = vmulq_laneq_f16(lr, k.k0, 3);
  float16x8_t vb = vmulq_laneq_f16(lr, k.k0, 6);
  vr = vfmaq_laneq_f16(vr, lg, k.k0, 1);
  vg = vfmaq_laneq_f16(vg, lg, k.k0, 4);
  vb = vfmaq_laneq_f16(vb, lg, k.k0, 7);
  vr = vfmaq_laneq_f16(vr, lb, k.k0, 2);
  vg = vfmaq_laneq_f16(vg, lb, k.k0, 5);
  vb = vfmaq_laneq_f16(vb, lb, k.k1, 0);
  r = back<4>(k, vr, k.lo0);
  g = back<5>(k, vg, k.lo1);
  b = back<6>(k, vb, k.lo2);
}

// To bytes: v times the pattern (already x255), rounded; the conversion saturates below 0, the narrowing above 255.
inline uint8x8_t pack8(float16x8_t v, float16x8_t m255) {
  return vqmovn_u16(vcvtnq_u16_f16(vmulq_f16(v, m255)));
}

inline uint8x16_t pack16(float16x8_t v0, float16x8_t v1, float16x8_t m0, float16x8_t m1) {
  return vcombine_u8(pack8(v0, m0), pack8(v1, m1));
}
#endif

} // namespace

bool ScreenFilter::supported(int id) {
  return id == 0 || params(id) != nullptr;
}

bool ScreenFilter::select(int id) {
  if (!supported(id)) {
    return false;
  }
  selected_.store(id, std::memory_order_relaxed);
  return true;
}

void ScreenFilter::build(int id, int w, int h) {
  built_id_ = id;
  built_w_ = w;
  built_h_ = h;
  mask_rows_.clear();
  const Params& p = *params(id);
  // The shader's terms: v_texture_coordinate runs 0..1 over the view, u_target_size is the view's size.
  const float wx = std::min(256.0f / static_cast<float>(w), 1.0f), wy = std::min(192.0f / static_cast<float>(h), 1.0f);
  const float strength = std::clamp(1.0f / std::max(wx, wy) - 1.0f, 0.0f, 1.0f);
  for (int c = 0; c < 3; ++c) {
    a_[c].resize(static_cast<size_t>(w));
    b_[c].resize(static_cast<size_t>(w));
  }
  ey_.resize(static_cast<size_t>(h));
  for (int x = 0; x < w; ++x) {
    const float f = fract((static_cast<float>(x) + 0.5f) / static_cast<float>(w) * 256.0f);
    const float ex = edge(f, p.inset, wx);
    for (int c = 0; c < 3; ++c) {
      float stripe = 1.0f;
      if (p.stripe > 0.0f) {
        // Box-filtered coverage of this channel's third of the DS pixel by one panel pixel.
        static constexpr float kShift[3] = {1.0f / 3.0f, 0.0f, -1.0f / 3.0f};
        const float d = std::fabs(fract(f + kShift[c]) - 0.5f);
        const float cover = std::clamp((0.5f * (wx + 1.0f / 3.0f) - d) / wx, 0.0f, std::min(1.0f / (3.0f * wx), 1.0f));
        stripe = 1.0f + p.stripe * (3.0f * cover - 1.0f);
      }
      // mix(1, mix(dark, 1, ex * ey) * stripe * gain, strength) = a + b * ey
      const float k = strength * p.gain * stripe;
      a_[c][static_cast<size_t>(x)] = (1.0f - strength) + k * p.dark;
      b_[c][static_cast<size_t>(x)] = k * (1.0f - p.dark) * ex;
    }
  }
  for (int y = 0; y < h; ++y) {
    ey_[static_cast<size_t>(y)] =
        edge(fract((static_cast<float>(y) + 0.5f) / static_cast<float>(h) * 192.0f), p.inset, wy);
  }
#if RGDS_FILTER_NEON
  for (int c = 0; c < 3; ++c) {
    // x255: the pattern multiplies straight to bytes.
    ha_[c].resize(a_[c].size());
    hb_[c].resize(b_[c].size());
    for (size_t i = 0; i < a_[c].size(); ++i) {
      ha_[c][i] = static_cast<__fp16>(a_[c][i] * 255.0f);
      hb_[c][i] = static_cast<__fp16>(b_[c][i] * 255.0f);
    }
  }
  hey_.assign(ey_.begin(), ey_.end());
#endif
}

bool ScreenFilter::colour_row(u32* dst, const u32* src, int n) {
  const Params* pp = params(selected());
  if (!pp) {
    return false;
  }
  const Params& p = *pp;
  int x = 0;
#if RGDS_FILTER_NEON
  const Vk vk(p);
  const float16x8_t k255 = vdupq_n_f16(255);
  for (; x + 16 <= n; x += 16) {
    const uint8x16x4_t px = vld4q_u8(reinterpret_cast<const uint8_t*>(src + x));
    float16x8_t r0, g0, b0, r1, g1, b1;
    colour8(vk, vget_low_u8(px.val[0]), vget_low_u8(px.val[1]), vget_low_u8(px.val[2]), r0, g0, b0);
    colour8(vk, vget_high_u8(px.val[0]), vget_high_u8(px.val[1]), vget_high_u8(px.val[2]), r1, g1, b1);
    const uint8x16x4_t out = {
        {pack16(b0, b1, k255, k255), pack16(g0, g1, k255, k255), pack16(r0, r1, k255, k255), px.val[3]}};
    vst4q_u8(reinterpret_cast<uint8_t*>(dst + x), out);
  }
#endif
  static constexpr float kOne[3] = {1.0f, 1.0f, 1.0f};
  for (; x < n; ++x) {
    dst[x] = filter_pixel(p, src[x], kOne);
  }
  return true;
}

bool ScreenFilter::draw(u32* dst, int dpitch, const u32* src, int spitch, int x0, int y0, int w, int h, bool coloured) {
  const int id = selected();
  const Params* pp = params(id);
  if (!pp || w <= 0 || h <= 0) {
    return false;
  }
  if (id != built_id_ || w != built_w_ || h != built_h_) {
    build(id, w, h);
  }
  const Params& p = *pp;
#if RGDS_FILTER_NEON
  const Vk vk(p);
#endif
  // Each row is worked out in cached memory and then copied out whole: the panel's buffer is write-combined, where
  // the filter's interleaved 32-byte stores cost several times a plain copy's.
  row_.resize(static_cast<size_t>(w));
  for (int y = 0; y < h; ++y) {
    const u32* s = src + static_cast<size_t>(y0 + y) * spitch + x0;
    u32* const out = dst + static_cast<size_t>(y0 + y) * dpitch + x0;
    u32* d = row_.data();
    int x = 0;
    if (coloured) {
      // Plain 16-byte stores in order, as a copy makes: straight into the panel's buffer.
      mask_row(out, s, w, y);
      continue;
    }
#if RGDS_FILTER_NEON
    const float16x8_t ey = vdupq_n_f16(hey_[static_cast<size_t>(y)]);
    // Sixteen pixels a turn: two independent chains of eight for the in-order core to interleave.
    const __fp16* const ar = ha_[0].data();
    const __fp16* const ag = ha_[1].data();
    const __fp16* const ab = ha_[2].data();
    const __fp16* const br = hb_[0].data();
    const __fp16* const bg = hb_[1].data();
    const __fp16* const bb = hb_[2].data();
    for (; x + 16 <= w; x += 16) {
      // 0xAARRGGBB words: bytes B, G, R, A.
      const uint8x16x4_t px = vld4q_u8(reinterpret_cast<const uint8_t*>(s + x));
      float16x8_t r0, g0, b0, r1, g1, b1;
      colour8(vk, vget_low_u8(px.val[0]), vget_low_u8(px.val[1]), vget_low_u8(px.val[2]), r0, g0, b0);
      colour8(vk, vget_high_u8(px.val[0]), vget_high_u8(px.val[1]), vget_high_u8(px.val[2]), r1, g1, b1);
      const uint8x16_t ob = pack16(b0, b1, vfmaq_f16(vld1q_f16(ab + x), vld1q_f16(bb + x), ey),
                                   vfmaq_f16(vld1q_f16(ab + x + 8), vld1q_f16(bb + x + 8), ey));
      const uint8x16_t og = pack16(g0, g1, vfmaq_f16(vld1q_f16(ag + x), vld1q_f16(bg + x), ey),
                                   vfmaq_f16(vld1q_f16(ag + x + 8), vld1q_f16(bg + x + 8), ey));
      const uint8x16_t orr = pack16(r0, r1, vfmaq_f16(vld1q_f16(ar + x), vld1q_f16(br + x), ey),
                                    vfmaq_f16(vld1q_f16(ar + x + 8), vld1q_f16(br + x + 8), ey));
      const uint8x16x4_t out = {{ob, og, orr, px.val[3]}};
      vst4q_u8(reinterpret_cast<uint8_t*>(d + x), out);
    }
#endif
    const float e = ey_[static_cast<size_t>(y)];
    for (; x < w; ++x) {
      const float m[3] = {a_[0][static_cast<size_t>(x)] + b_[0][static_cast<size_t>(x)] * e,
                          a_[1][static_cast<size_t>(x)] + b_[1][static_cast<size_t>(x)] * e,
                          a_[2][static_cast<size_t>(x)] + b_[2][static_cast<size_t>(x)] * e};
      d[x] = filter_pixel(p, s[x], m);
    }
    std::memcpy(out, d, sizeof(u32) * static_cast<size_t>(w));
  }
  return true;
}

// The pattern alone, over a row whose colour colour_row() already made: bytes times the row's multipliers in 1/128ths
// (to within 1/256 of the pattern; it never passes 2), laid out as the pixels are (B, G, R, then 128 for A) so the row
// needs no unpacking. The pattern repeats every DS pixel, so each row's multipliers are made once per distinct row.
void ScreenFilter::mask_row(u32* d, const u32* s, int w, int y) {
  const float e = ey_[static_cast<size_t>(y)];
  const u8* m = nullptr;
  for (const MaskRow& r : mask_rows_) {
    if (r.ey == e) {
      m = r.m.data();
      break;
    }
  }
  if (!m) {
    if (mask_rows_.size() >= 16) {
      mask_rows_.erase(mask_rows_.begin());
    }
    MaskRow r;
    r.ey = e;
    r.m.resize(static_cast<size_t>(w) * 4);
    for (int x = 0; x < w; ++x) {
      for (int c = 0; c < 3; ++c) {
        const float v = a_[c][static_cast<size_t>(x)] + b_[c][static_cast<size_t>(x)] * e;
        r.m[static_cast<size_t>(x) * 4 + (2 - c)] = static_cast<u8>(std::clamp(v * 128.0f + 0.5f, 0.0f, 255.0f));
      }
      r.m[static_cast<size_t>(x) * 4 + 3] = 128;
    }
    mask_rows_.push_back(std::move(r));
    m = mask_rows_.back().m.data();
  }
  const u8* sp = reinterpret_cast<const u8*>(s);
  u8* dp = reinterpret_cast<u8*>(d);
  const size_t n = static_cast<size_t>(w) * 4;
  size_t i = 0;
#if RGDS_FILTER_NEON
  for (; i + 16 <= n; i += 16) {
    const uint8x16_t v = vld1q_u8(sp + i), k = vld1q_u8(m + i);
    vst1q_u8(dp + i, vcombine_u8(vqrshrn_n_u16(vmull_u8(vget_low_u8(v), vget_low_u8(k)), 7),
                                 vqrshrn_n_u16(vmull_high_u8(v, k), 7)));
  }
#endif
  for (; i < n; ++i) {
    dp[i] = static_cast<u8>(std::min<u32>((u32{sp[i]} * m[i] + 64) >> 7, 255));
  }
}

} // namespace ds::sdl

// RG DS: the in-game menu's screen filter, for the bridge (emulator_bridge.cpp, "shader:N" on the direct present).
// 1 when this engine draws that filter itself, from the next frame; 0 when it cannot (the renderer must).
extern "C" __attribute__((used, visibility("default"))) int rgds_set_screen_filter(int id) {
  return ds::sdl::ScreenFilter::select(id) ? 1 : 0;
}
