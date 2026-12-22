#version 450
// The lean path's one fragment stage: DS shading once per pixel (texture
// sample, colour combine, toon / highlight), the alpha test, and the colour
// out as raw 6-bit channels with the 5-bit alpha encoded so the pipeline's
// blend factors and MAX alpha reproduce the DS blend. Fog is the resolve's.
// Depth, stencil and blending are the pipeline's; nothing here reads the
// framebuffer.
//
// RG DS: the polygon's constants arrive decoded (lean.vert) and the combine
// runs in float, where every DS step is exact (integers below 2^24, scaling
// by powers of two), so the result matches the integer rules bit for bit
// with fewer instructions. This stage's ALU is what bounds the GPU at 2x.
#extension GL_GOOGLE_include_directive : require
#define DS_GLSL 1
#include "vk_layout.h"
// Textures live in a 2D atlas (RGBA8 integer texels pre-converted to the
// 6-bit channels and 5-bit alpha; optimal tiling, the texture unit's cache).
layout(binding = 2) uniform mediump usampler2D texel_atlas;
layout(std430, binding = 3) readonly buffer Post { GpuPost ps; };
layout(push_constant) uniform PC { GpuFrame f; } pc;
layout(location = 0) in mediump vec3 v_rgb;
layout(location = 1) in vec2 v_st;
layout(location = 2) flat in ivec4 v_wrap;
layout(location = 4) flat in ivec4 v_tm;
layout(location = 5) flat in vec4 v_stb;
layout(location = 6) flat in vec2 v_af;
layout(location = 7) noperspective in float v_fogn; // fog by polygon (DS_FOG), Z-buffer frames
layout(location = 8) in float v_fogp;               // ... W-buffer frames
#ifdef DS_DIRECT
// RG DS: a frame with no fog to apply has no resolve: this colour is the record the compositor reads, RGB666 with the
// 5-bit alpha as it is, and only the blend needs the alpha's factor, which comes from the second source.
layout(location = 0, index = 0) out vec4 o_col;
#ifdef DS_DUAL
layout(location = 0, index = 1) out vec4 o_blend;
#endif
#else
layout(location = 0) out vec4 o_col;
layout(location = 1) out float o_fog;   // the polygon's fog bit; blended with MIN so a pixel keeps fog only if every layer had it (the DS rule)
#endif
#if defined(DS_EARLY) || defined(DS_NODISCARD)
// Polygons whose alpha cannot fail the test (no cut-out texture): no
// discard, so the depth test runs before shading and overdraw costs nothing.
// DS_NODISCARD (RG DS, measured): translucent pass B with its discards
// replaced by a blend no-op, so early ZS runs here too; the stencil and depth
// updates then happen for those fragments as well (vk_lean.cpp chooses when).
layout(early_fragment_tests) in;
#endif
// RG DS (measured, DS_LEAN_HALFPX): the viewport sits half a pixel on, so
// plain centre interpolation already reads the DS corner sample.
layout(constant_id = 0) const bool DS_HALFPX = false;
// Mode 0 with polygon alpha 31 and binary texture alpha. Surviving pixels are opaque.
layout(constant_id = 1) const bool DS_MODULATE = false;
// Fog mixed into each polygon's colour here, so a fogged frame is a direct frame too (Lean::submit, DS_LEAN_VFOG).
layout(constant_id = 2) const bool DS_FOG = false;
layout(constant_id = 3) const bool DS_WBUF = false;
// Attributes at the pixel's centre instead of the DS's corner. Above 4x the difference is a tenth of a DS pixel.
layout(constant_id = 4) const bool DS_CENTRE = false;
// Every colour step below is a whole number under 2049 (or one divided by a power of two): exact in 16 bits.
#define MP mediump

// The fragment's colour, its alpha byte being what the blend multiplies by (below).
void emit(vec3 c, float a, float ab) {
#ifdef DS_DIRECT
  o_col = vec4(c, a) / 255.0;
#ifdef DS_DUAL
  o_blend = vec4(0.0, 0.0, 0.0, ab / 255.0);
#endif
#else
  o_col = vec4(c, ab) / 255.0;
  o_fog = v_af.y;
#endif
}

// A toon table entry (RGB555) as 6-bit channels: bits 1-5 of each field, +1 when non-zero.
mediump vec3 toon6(uint c) {
  uvec3 v = (uvec3(c << 1, c >> 4, c >> 9)) & 0x3Eu;
  return vec3(v + uvec3(notEqual(v, uvec3(0u))));
}

void main() {
  if (!DS_MODULATE && (pc.f.flags & DS_FF_DEBUG_FLAT) != 0u) { emit(vec3(31.0), 31.0, 248.0); return; }
  // The DS evaluates a pixel at its top-left corner; with vertices on pixel
  // corners that is half a pixel before the centre, so attributes are read
  // there. On an edge pixel the corner can lie outside the polygon and the
  // value is an extrapolation, so colours are clamped to their range and
  // texcoords to the polygon's own (v_stb), never a texel past the polygon.
  MP vec3 rgb = clamp(DS_HALFPX || DS_CENTRE ? v_rgb : interpolateAtOffset(v_rgb, vec2(-0.5)), vec3(0.0), vec3(511.0));
#ifdef DS_CENTROID
  vec2 st = clamp(interpolateAtCentroid(v_st), v_stb.xy, v_stb.zw);
#else
  vec2 st = clamp(DS_HALFPX || DS_CENTRE ? v_st : interpolateAtOffset(v_st, vec2(-0.5)), v_stb.xy, v_stb.zw);
#endif
  MP vec3 v = floor(round(rgb) * 0.125);   // 9-bit colour to 6 bits (>> 3)
  MP float vr = v.r;                 // toon and highlight both index by the vertex red
  int mode = DS_MODULATE ? 0 : v_tm.z;
  MP float pa = DS_MODULATE ? 31.0 : v_af.x;
  bool highlight = (pc.f.dispcnt & 2u) != 0u;
  // Mode 2 = toon or highlight (DISP3DCNT bit 1). Toon replaces the vertex
  // colour from the 32-entry table; highlight greys to its red and ADDS the
  // table entry after the texture combine (below).
  if (mode == 2) v = highlight ? vec3(vr) : toon6(ps.toon[uint(vr) >> 1]);
  MP vec3 c = v;
  MP float a = pa;
  if (v_tm.w != 0) {
    // Texcoords truncate as the DS 12.4 >> 4 does; +0.01 (in 12.4 units) absorbs float error.
    ivec2 s = ivec2(floor(st + 0.01 / 16.0));
    // Non-repeating axes already have their texture limits in v_stb.
    // Mirrored repeats invert the low bits of the coordinate on odd tiles.
    ivec2 tc = (s ^ -ivec2(notEqual(s & v_wrap.xy, ivec2(0)))) & v_wrap.zw;
    MP vec4 t = vec4(texelFetch(texel_atlas, v_tm.xy + tc, 0));
    if ((mode & 1) != 0) {   // decal (and shadow)
      c = t.a == 0.0 ? v : t.a == 31.0 ? t.rgb : floor((t.rgb * t.a + v * (31.0 - t.a)) * (1.0 / 32.0));
    } else {                 // modulate (and toon / highlight)
      // ((t + 1)(v + 1) - 1) >> 6 with t = 2 t5 + 1 or 0, as ((t5 + 1)(v + 1) - 1) >> 5: 2047 at most. A channel at 0
      // comes out below 0 or at 0.
      c = max(floor(((t.rgb * 0.5 + 0.5) * (v + 1.0) - 1.0) * (1.0 / 32.0)), vec3(0.0));
      a = DS_MODULATE ? t.a : floor(((t.a + 1.0) * (pa + 1.0) - 1.0) * (1.0 / 32.0));
    }
  }
  if (mode == 2 && highlight) c = min(c + toon6(ps.toon[uint(vr) >> 1]), vec3(63.0));
#ifndef DS_EARLY
#ifdef DS_NODISCARD
  // Pass B without discard: a fragment the alpha test or the alpha-31 rule
  // would drop leaves the colour as it is (alpha 0 blends nothing in, the
  // MAX alpha keeps the destination's, and fog 1 keeps its flag under MIN).
#ifdef DS_DIRECT
  if (a <= float(pc.f.alpha_ref) || a == 31.0) { emit(vec3(0.0), 0.0, 0.0); return; }
#else
  if (a <= float(pc.f.alpha_ref) || a == 31.0) { o_col = vec4(0.0); o_fog = 1.0; return; }
#endif
#else
  if (a <= float(pc.f.alpha_ref)) discard;
#endif
#endif
  // A translucent polygon's pixels are opaque where their final alpha is 31
  // (written with depth, no translucent flag, so a later polygon of the
  // same id draws over them) and translucent elsewhere. The run is drawn
  // twice: DS_ALPHA_SEL 1 keeps the opaque pixels, 2 the translucent ones.
#if DS_ALPHA_SEL == 1
  if (a != 31.0) discard;
#elif DS_ALPHA_SEL == 2 && !defined(DS_NODISCARD)
  if (a == 31.0) discard;
#endif
  if (DS_FOG && v_af.y != 0.0) {
    float d = DS_WBUF ? v_fogp : v_fogn;
    if (v_af.y > 1.5) { // the polygon spans a bend of the table: read it at the pixel's own depth
      float u = clamp(d, 0.0, 32.0);
      uint i = uint(u), pair = ps.density[i];
      d = float(pair >> 17) + float(bitfieldExtract(int(pair), 0, 16)) * (u - float(i));
    }
    d = d >= 126.99 ? 1.0 : max(floor(d + 0.01), 0.0) * (1.0 / 128.0); // the DS's 7 bits, 127 being all fog
    vec3 fogc = vec3(uvec3(pc.f.fog_rgb, pc.f.fog_rgb >> 8, pc.f.fog_rgb >> 16) & 63u);
    c = floor(mix(vec3(c), fogc, d) + 0.001);
  }
  if (DS_MODULATE) { emit(c, 31.0, 255.0); return; }
  // Alpha byte: 0 stays 0 (undrawn), else (a + 1) * 8: the blend's SRC_ALPHA is (a + 1) / 32 to within 1/256.
  MP float ab = a == 0.0 ? 0.0 : min(255.0, (a + 1.0) * 8.0);
#if defined(DS_DIRECT) && defined(DS_EARLY)
  if (a == 0.0) c = vec3(0.0); // the resolve's rule: an undrawn pixel's word is 0 (only this variant has no alpha test)
#endif
  emit(c, a, ab);
}
