#pragma once
// HD 2D on the GPU: the DS picture reconstructed at the output's own resolution, under any screen filter.
//
// DSCore traces the outlines of every frame on the CPU (dscore/src/core/gpu/rgds_hd2d_rules.hpp) and uploads what it
// found as one 256x384 RGBA8 texture. Rows 0-191, one texel per native pixel: R = 1 where the pixel has a wedge, B = 16
// where 2D owns it, A = the neighbours it blends toward (right 1, down 2, left 4, up 8, then down-right, down-left,
// up-right, up-left). Rows 192-383: its wedges, the part of it that belongs to the neighbour above (R), below (G), left
// (B) and right (A), see Hd2DRules. When a frame comes without them (the first after HD is turned on), hd2d_rules below
// finds the blending alone, so the picture is soft for that frame but its outlines are plain.
//
// The reconstruction (one fragment per output pixel): with no wedge and no blending, the pixel itself (two reads).
// Otherwise a bilinear blend toward the flagged neighbours only (gradients turn smooth, detail stays sharp), then the
// wedge that covers most of the fragment, a half-plane whose coverage is measured analytically over the fragment's
// footprint: anti-aliasing exactly one output pixel wide at any output size, so the same pass is as sharp at 640x480 as
// it would be at 4K. Blends are in linear light (gamma 2). Colour arithmetic is mediump (fp16 on Mali), coordinates
// highp.
//
// 3D at 2x-5x: the source is DSCore's 640x480 compose, 2D on its native grid, with the lowest bit of blue 1 where 2D
// alone decides a native pixel and 0 where 3D shows through (invisible to anything else that reads the frame; alpha
// would not be). Native colours are read at block centres; where 3D owns a pixel the fragment keeps the GPU's
// high-resolution 3D, and 2D edges against it use that 3D colour, so 2D outlines over 3D are rebuilt too.

namespace rgds {

// Shared by both passes: the source (one screen's rectangle in an SDL texture, maybe BGRA) read per native pixel.
inline constexpr const char* hd2d_common = R"(
#ifdef GL_FRAGMENT_PRECISION_HIGH
precision highp float;
#else
precision mediump float;
#endif
uniform sampler2D u_hd_src;
uniform vec4 u_hd_rect;  // this screen in the texture, uv: offset, size
uniform vec2 u_hd_px;    // the screen's size in texels (256x192 native or the 640x480 compose)
uniform float u_hd_swap;     // 1: the texture holds BGRA
uniform float u_hd_mask;     // 1: blue's lowest bit marks 2D ownership (the 3D compose)
// The strength (hd2d_strength): HD smooth blends far wider and softer.
uniform mediump float u_hd_smooth; // a pixel blends toward neighbours closer than this
uniform mediump float u_hd_soft;   // anti-aliasing width, in output pixels
const vec2 HD_NATIVE = vec2(256.0, 192.0);
// The bridge's one-draw programs define HD_FIXED with HD_SCALED (the source is not 256x192), HD_MASK and HD_SWAP
// as 0 or 1, the same values the uniforms carry, so the compiler drops what the draw does not need.
mediump vec4 hd_source(vec2 uv) {
  mediump vec4 c = texture2D(u_hd_src, u_hd_rect.xy + uv * u_hd_rect.zw);
#ifdef HD_FIXED
#if HD_SWAP
  return c.bgra;
#else
  return c;
#endif
#else
  return mix(c, c.bgra, u_hd_swap);
#endif
}
// Native pixel p (integral), clamped to the screen; alpha 1 where 2D owns it.
mediump vec4 hd_fetch(vec2 p) {
  p = clamp(p, vec2(0.0), HD_NATIVE - 1.0);
#if defined(HD_FIXED) && !HD_SCALED
  mediump vec4 c = hd_source((p + 0.5) / HD_NATIVE);
#else
  mediump vec4 c = hd_source((floor((p + 0.5) * (u_hd_px / HD_NATIVE)) + 0.5) / u_hd_px);
#endif
#ifdef HD_FIXED
#if HD_MASK
  c.a = mod(floor(c.b * 255.0 + 0.5), 2.0);
#else
  c.a = 1.0;
#endif
#else
  c.a = mix(1.0, mod(floor(c.b * 255.0 + 0.5), 2.0), u_hd_mask);
#endif
  return c;
}
// The perceptual distance of the CPU reference, in 0..255 units: luma plus a quarter of both chroma differences.
mediump float hd_df(mediump vec3 a, mediump vec3 b) {
  mediump vec3 d = floor((a - b) * 255.0 + 0.5); // whole levels, so thresholds decide exactly
  mediump float y = dot(d, vec3(27.0, 92.0, 9.0) / 128.0);
  return abs(y) + 0.25 * (abs(d.b - y) + abs(d.r - y));
}
bool hd_differ(mediump vec3 a, mediump vec3 b) { return any(notEqual(a, b)); }
)";

// u_hd_smooth, u_hd_soft for HD and for HD smooth; dscore's Hd2DRules::get and PanelHD use the same.
inline constexpr float hd2d_strength[2][2] = {{16.f, 1.f}, {64.f, 1.5f}};

inline constexpr const char* hd2d_vertex = R"(
attribute vec2 a_position;
void main() { gl_Position = vec4(a_position, 0.0, 1.0); }
)";

// The blending of the rules texture, for a frame DSCore gave no rules for; no wedges.
inline constexpr const char* hd2d_rules = R"(
mediump float hd_near(mediump vec4 e, vec2 p, mediump float value) {
  mediump vec4 n = hd_fetch(p);
  return n.a > 0.5 && hd_differ(e.rgb, n.rgb) && hd_df(e.rgb, n.rgb) < u_hd_smooth ? value : 0.0;
}
void main() {
  vec2 p = floor(gl_FragCoord.xy);
  if (p.y >= HD_NATIVE.y) {
    gl_FragColor = vec4(0.0);
    return;
  }
  mediump vec4 e = hd_fetch(p);
  if (e.a < 0.5) {
    gl_FragColor = vec4(0.0);
    return;
  }
  mediump float mask = hd_near(e, p + vec2(1.0, 0.0), 1.0) + hd_near(e, p + vec2(0.0, 1.0), 2.0) +
                       hd_near(e, p + vec2(-1.0, 0.0), 4.0) + hd_near(e, p + vec2(0.0, -1.0), 8.0) +
                       hd_near(e, p + vec2(1.0, 1.0), 16.0) + hd_near(e, p + vec2(-1.0, 1.0), 32.0) +
                       hd_near(e, p + vec2(1.0, -1.0), 64.0) + hd_near(e, p + vec2(-1.0, -1.0), 128.0);
  gl_FragColor = vec4(0.0, 0.0, 16.0, mask) / 255.0;
}
)";

// The reconstruction as a function of the screen position uv (0..1, top left), for a pass of its own or inside a
// screen filter's sampling function: one read of the picture per output pixel, no intermediate image.
inline constexpr const char* hd2d_sample = R"(
uniform sampler2D u_hd_rules;
const vec2 HD_RULES = vec2(256.0, 384.0);
uniform vec2 u_hd_out;        // the drawn size in pixels (the footprint of one fragment)
mediump vec3 hd_lin(mediump vec3 c) { return c * c; }   // gamma 2: close to the panel's, and cheap
// The share of a fragment w native pixels wide that each side's wedge covers (Hd2DRules::Wedge, PanelHD::cover), at u
// along the side from its left or top end and v into the pixel.
mediump vec4 hd_wedges(mediump vec4 code, mediump vec4 u, mediump vec4 v, mediump float w) {
  mediump vec4 place = floor((code - 1.0) * 0.5);
  mediump vec4 n = floor(place / 6.0 + 0.05);  // a wedge is (n + 1) / 2 pixels long, this pixel its `along`th
  mediump vec4 along = place - 6.0 * n;
  u = mix(u, 1.0 - u, code - 1.0 - 2.0 * place);
  mediump vec4 slope = 1.0 / (n + 1.0);
  mediump vec4 d = (0.5 - (along + u) * slope - v) * inversesqrt(1.0 + slope * slope);
  return clamp(d / (w * u_hd_soft) + 0.5, 0.0, 1.0) * step(0.5, code);
}
bool hd_has(mediump float mask, mediump float value) { return mod(floor(mask / value), 2.0) > 0.5; }
mediump vec4 hd2d(vec2 uv) {
  // At 2.5x every fifth fragment centre lies exactly on a native pixel edge; the nudge settles those ties the same
  // way whether uv came from gl_FragCoord or from an interpolated texture coordinate.
  vec2 nc = uv * HD_NATIVE + 0.001;
  vec2 ij = floor(nc);
  mediump vec4 rule = floor(texture2D(u_hd_rules, (ij + 0.5) / HD_RULES) * 255.0 + 0.5);
  bool own = rule.b >= 16.0;
  // Nothing happens at this pixel: it is shown as it is (or the 3D under it).
  if (rule.r + rule.a < 0.5) return vec4(own ? hd_fetch(ij).rgb : hd_source(uv).rgb, 1.0);
  mediump vec2 xy = nc - ij - 0.5;
  mediump float w = HD_NATIVE.x / u_hd_out.x;
  mediump vec3 e = own ? hd_fetch(ij).rgb : hd_source(uv).rgb;
  mediump vec3 base = hd_lin(e);
  if (rule.a > 0.5) {
    // Bilinear toward the flagged neighbours on this fragment's side of the pixel centre; the rest count as the pixel.
    mediump float sx = xy.x >= 0.0 ? 1.0 : -1.0, sy = xy.y >= 0.0 ? 1.0 : -1.0;
    mediump float wx = abs(xy.x), wy = abs(xy.y);
    mediump float hb = sx > 0.0 ? 1.0 : 4.0, vb = sy > 0.0 ? 2.0 : 8.0;
    mediump float db = sy > 0.0 ? (sx > 0.0 ? 16.0 : 32.0) : (sx > 0.0 ? 64.0 : 128.0);
    mediump vec3 h = hd_has(rule.a, hb) ? hd_lin(hd_fetch(ij + vec2(sx, 0.0)).rgb) : base;
    mediump vec3 v = hd_has(rule.a, vb) ? hd_lin(hd_fetch(ij + vec2(0.0, sy)).rgb) : base;
    mediump vec3 d = hd_has(rule.a, db) ? hd_lin(hd_fetch(ij + vec2(sx, sy)).rgb) : base;
    base = mix(mix(base, h, wx), mix(v, d, wx), wy);
  }
  if (rule.r > 0.5) {
    mediump vec4 sides = floor(texture2D(u_hd_rules, (ij + vec2(0.5, 192.5)) / HD_RULES) * 255.0 + 0.5);
    mediump vec2 at = xy + 0.5;
    mediump vec4 k = hd_wedges(sides, vec4(at.xx, at.yy), vec4(at.y, 1.0 - at.y, at.x, 1.0 - at.x), w);
    mediump float best = max(max(k.x, k.y), max(k.z, k.w));
    if (best > 0.0) {
      vec2 o = k.x == best ? vec2(0.0, -1.0) : k.y == best ? vec2(0.0, 1.0) : k.z == best ? vec2(-1.0, 0.0) : vec2(1.0, 0.0);
      mediump vec4 n = hd_fetch(ij + o);
      // An outline between two 3D pixels is the 3D's own business; otherwise 3D stands in by its high-res colour.
      if (n.a > 0.5 || own) base = mix(base, hd_lin(n.a > 0.5 ? n.rgb : hd_source(uv).rgb), best);
    }
  }
  return vec4(sqrt(base), 1.0);
}
)";

inline constexpr const char* hd2d_reconstruct = R"(
void main() { gl_FragColor = hd2d(gl_FragCoord.xy / u_hd_out); }
)";

} // namespace rgds
