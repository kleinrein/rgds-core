#version 450
// The lean path's resolve: the four samples of a pixel into the 3D layer
// record the compositor reads (RGB666 in bits 0-21, 5-bit alpha in 24-28),
// with the DS's fog applied first, per sample by the sample's depth (the DS
// fogs the finished pixel once, after blending; the polygon's fog bit rides
// in bit 0 of the sample's alpha byte). Colour is the mean of the drawn
// samples only, so an edge over an undrawn rear plane is not tinted by the
// clear colour; alpha is the coverage-weighted mean, so such an edge pixel
// carries its coverage for the compositor.
#extension GL_GOOGLE_include_directive : require
#define DS_GLSL 1
#include "vk_layout.h"
layout(std430, binding = 3) readonly buffer Post { GpuPost ps; };
layout(push_constant) uniform PC { GpuFrame f; } pc;
// DS_SAMPLES=1: the same resolve over single-sample attachments (video.aa off).
#if DS_SAMPLES == 1
layout(input_attachment_index = 0, set = 1, binding = 0) uniform subpassInput ms_col;
layout(input_attachment_index = 1, set = 1, binding = 1) uniform subpassInput ms_depth;
layout(input_attachment_index = 2, set = 1, binding = 2) uniform subpassInput ms_fog;
#define NSAMPLES 1
#define LOAD(a, s) subpassLoad(a)
#else
layout(input_attachment_index = 0, set = 1, binding = 0) uniform subpassInputMS ms_col;
layout(input_attachment_index = 1, set = 1, binding = 1) uniform subpassInputMS ms_depth;
layout(input_attachment_index = 2, set = 1, binding = 2) uniform subpassInputMS ms_fog;
#define NSAMPLES 4
#define LOAD(a, s) subpassLoad(a, s)
#endif
#ifdef DS_STORE_OUT
// RG DS: the word goes straight into the frame slot's CPU-readable buffer,
// row-major at the internal resolution (no record image, no copy).
layout(std430, set = 0, binding = 4) writeonly buffer Out { uint out_words[]; };
#define EMIT(w) { out_words[uint(gl_FragCoord.y) * pc.f.scale + uint(gl_FragCoord.x)] = (w); return; }
#else
layout(location = 0) out uint o_word;
#define EMIT(w) { o_word = (w); return; }
#endif
uint decode_alpha(uint ab) { return ab < 4u ? 0u : min(31u, (ab + 4u) / 8u - 1u); }   // (a + 1) * 8
uint c15_to_18(uint c, uint shift) { uint v = ((shift == 0u ? (c << 1) : (c >> shift)) & 0x3Eu); return v != 0u ? v + 1u : v; }
uint fog_density(uint z) {
  uint scaled = ((max(z, ps.fog_offset) - ps.fog_offset) >> 2) << ps.fog_shift;
  uint u = min(scaled, 32u << 17);
  uint id = u >> 17;
  uint frac = u & 0x1FFFFu;
#if NSAMPLES == 1
  // Signed slope in the low half, density at the left endpoint in bits
  // 17..24. Use unsigned arithmetic to preserve descending segments.
  uint pair = ps.density[id];
  uint d = ((pair & 0xFFFE0000u) + uint(bitfieldExtract(int(pair), 0, 16)) * frac) >> 17;
#else
  uint first = ps.density[id];
  uint d = ((first << 17) + (ps.density[id + 1u] - first) * frac) >> 17;
#endif
  return d >= 127u ? 128u : d;
}
#if DS_SAMPLES == 1
void main() {
  uint raw = packUnorm4x8(LOAD(ms_col, 0));
  uint ab = raw >> 24;
  if (ab == 0u) EMIT(0u);
  uint a = decode_alpha(ab);
  uint rgb = raw & 0xFFFFFFu;
  if ((pc.f.dispcnt & 128u) != 0u && LOAD(ms_fog, 0).r > 0.5) {
    float dz = LOAD(ms_depth, 0).r;
    uint z = (pc.f.flags & DS_FF_WBUFFER) != 0u ? uint(clamp(1.0 / max(dz, 5.96e-8), 0.0, 16777215.0)) : uint(clamp(dz * 16777215.0, 0.0, 16777215.0));
    uint d = fog_density(z);
    // Two independent 16-bit lanes. Each weighted sum is at most 63 * 128,
    // so no carry reaches the adjacent channel. The attachment holds RGB666.

    uint ga = ((rgb >> 8) & 255u) | (a << 16);
    uint gf = ps.fog_ga;
    uint m = 128u - d;
    ga = (gf * d + ga * m) >> 7;
    a = ga >> 16;
    if ((pc.f.dispcnt & 64u) == 0u) {
      uint rb = rgb & 0xFF00FFu;
      uint rf = ps.fog_rb;
      rb = (rf * d + rb * m) >> 7;
      rgb = (rb & 0xFF00FFu) | ((ga & 255u) << 8);
    }
  }
  EMIT(rgb | (a << 24));
}
#else
void main() {
  bool wbuf = (pc.f.flags & DS_FF_WBUFFER) != 0u;
  bool fog_on = (pc.f.dispcnt & 128u) != 0u, fog_colour = (pc.f.dispcnt & 64u) == 0u;
  uint fc = ps.fog_color;
  uint fr = c15_to_18(fc, 0u), fg = c15_to_18(fc, 4u), fb = c15_to_18(fc, 9u), fa = (fc >> 16) & 0x1Fu;
  uvec3 acc = uvec3(0u);
  uint asum = 0u, n = 0u;
  for (int s = 0; s < NSAMPLES; ++s) {
    vec4 c = LOAD(ms_col, s);
    uint ab = uint(round(c.a * 255.0));
    if (ab == 0u) continue;
    uvec3 rgb = uvec3(round(c.rgb * 255.0));
    uint a5 = decode_alpha(ab);
    if (fog_on && LOAD(ms_fog, s).r > 0.5) {
      float dz = LOAD(ms_depth, s).r;
      uint z = wbuf ? uint(clamp(1.0 / max(dz, 5.96e-8), 0.0, 16777215.0)) : uint(clamp(dz * 16777215.0, 0.0, 16777215.0));
      uint d = fog_density(z);
      if (fog_colour) rgb = (uvec3(fr, fg, fb) * d + rgb * (128u - d)) >> 7;
      a5 = (fa * d + a5 * (128u - d)) >> 7;
    }
    acc += rgb; asum += a5; ++n;
  }
  if (n == 0u) EMIT(0u);
  uvec3 m = (acc + n / 2u) / n;
  uint r = min(m.r, 63u), g = min(m.g, 63u), b = min(m.b, 63u);
  uint a5 = min((asum + uint(NSAMPLES / 2)) / uint(NSAMPLES), 31u);
  EMIT(r | (g << 8) | (b << 16) | (a5 << 24));
}

#endif
