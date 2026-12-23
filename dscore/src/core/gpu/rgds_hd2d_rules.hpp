// SPDX-License-Identifier: GPL-3.0-or-later
// HD 2D: the outlines of the DS picture, traced on the CPU per native pixel, for a reconstruction at the panel's own
// resolution (src/platform/hd2d_shader.hpp on the GPU, frontend/sdl/panel_2d.hpp on a direct present). Display only;
// guest pixels are untouched.
//
// Pixel art draws a slope as a staircase: runs of pixels, each one pixel further on. Corner filters (xBR and its
// family) look at 5x5 pixels, so they know 45 degrees and 2:1, and leave anything flatter a staircase. Here every
// outline is followed for as long as it runs. A step of one pixel between two runs is one point of the line the
// artist meant, and that line passes through the middle of each step and of each run. So a run of any length up to
// 12 becomes part of a straight slope, runs of changing length become a curve, and a box's square corner, the end of
// a stroke and a lone dot stay as they were drawn.
//
// Two steps, so that a picture can be done in bands on several threads: `find()` marks the outlines of some lines and
// which neighbours their pixels blend toward, `draw()` then follows the outlines and writes the wedges.
//
// The rules are two planes of 256x192 words (bytes R G B A as an SDL ABGR8888 texture holds them):
//   plane 0: R = 1 where plane 1 has anything; B = 16 where 2D owns the pixel;
//            A = the neighbours the pixel blends toward: right 1, down 2, left 4, up 8, down-right 16, down-left 32,
//            up-right 64, up-left 128.
//   plane 1: one wedge a side, R top, G bottom, B left, A right: the part of this pixel that belongs to the neighbour
//            on that side. 0: none, else 1 + from_far + 2 * (step + 6 * (2 * half - 1)): the wedge is half a pixel
//            deep where its run begins and closes `half` pixels along; this pixel is the `step`th of them. from_far: the
//            run begins at the pixel's right (top and bottom sides) or bottom (left and right sides) end.
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif

namespace rgds {

class Hd2DRules {
public:
  static constexpr unsigned src_w = 256, src_h = 192;
  static constexpr unsigned plane = src_w * src_h, words = 2 * plane;
  // Lines find() reads above and below its own, lattice rows draw() reads around its own, and both together.
  static constexpr unsigned above = 3, below = 2, around = 12, reach = around + above;
  static constexpr int longest = 12, deepest = 6;

  // HD, or HD smooth.
  static const Hd2DRules& get(bool smooth = false) {
    static const Hd2DRules crisp(32, 16), soft(14, 64);
    return smooth ? soft : crisp;
  }

  // `edge`: neighbours this far apart have an outline between them; `near`: pixels closer than this blend.
  Hd2DRules(int edge, int near) : edge_(edge), near_(near) {}

  // The outlines of a picture on its lattice: point (x, y) is the top left corner of pixel (x, y). across: the outline to
  // the point's right, between pixels (x, y-1) and (x, y). down: the one below it, between (x-1, y) and (x, y).
  struct Outlines {
    uint8_t across[src_h + 1][src_w + 8] = {}, down[src_h + 1][src_w + 8] = {}, turn[src_h + 1][src_w + 8] = {};
  };

  // The outlines of native lines l0..l1-1 of `frame` (256x192 0xAARRGGBB), and plane 0 of their rules in `out`. `owner`
  // (256x192 bytes, nonzero where 2D owns the pixel) may be null: all 2D. Reads `above` and `below` lines around.
  void find(const uint32_t* frame, const uint8_t* owner, unsigned l0, unsigned l1, Outlines& o, uint32_t* out) const {
    static thread_local Work w;
    for (unsigned l = l0; l < l1; l += deep) {
      const unsigned end = std::min(l + deep, l1);
      w.top = l ? int(l) - 1 : 0;
      w.rows = int(std::min(end + 1, src_h)) - w.top;
      distances(w, frame, owner, o, int(l), int(end));
      blends(w, frame, owner, int(l), int(end), out);
      turns(w, frame, o, int(l), int(end));
    }
  }

  // The wedges of native lines l0..l1-1, from the outlines of the `around` rows on both sides as well.
  void draw(const Outlines& o, unsigned l0, unsigned l1, uint32_t* out) const {
    for (unsigned i = l0 * src_w; i < l1 * src_w; ++i) {
      out[i] &= ~255u;
    }
    std::memset(out + plane + l0 * src_w, 0, (l1 - l0) * src_w * sizeof(uint32_t));
    trace(o, int(l0), int(l1), out);
  }

  // Both, for lines l0..l1-1 on their own.
  void lines(const uint32_t* frame, const uint8_t* owner, unsigned l0, unsigned l1, uint32_t* out) const {
    static thread_local Outlines o;
    static thread_local uint32_t spare[plane];
    find(frame, owner, l0 > around ? l0 - around : 0, std::min(l1 + around, src_h), o, spare);
    std::memcpy(out + l0 * src_w, spare + l0 * src_w, (l1 - l0) * src_w * sizeof(uint32_t));
    draw(o, l0, l1, out);
  }

  // The picture and its rules as one texture for the GPU (hd2d_shader.hpp), so that a pixel's colour and what happens to
  // it are one read. `native` is 256x192 0xAARRGGBB; `out` gets bytes R G B A: plane 0 the colour, with R's lowest bit 1
  // where the pixel has a wedge, B's where 2D owns it, and the blend flags as A; plane 1 as it is. A DS colour has 6 bits
  // a channel, so the two bits cost nothing that can be seen.
  static void pack(const uint32_t* native, const uint32_t* rules, uint32_t* out) {
    unsigned i = 0;
#if defined(__ARM_NEON)
    const uint8x16_t one = vdupq_n_u8(1);
    for (; i < plane; i += 16) {
      const uint8x16x4_t c = vld4q_u8(reinterpret_cast<const uint8_t*>(native + i));
      const uint8x16x4_t r = vld4q_u8(reinterpret_cast<const uint8_t*>(rules + i));
      uint8x16x4_t t;
      t.val[0] = vbslq_u8(one, r.val[0], c.val[2]);
      t.val[1] = c.val[1];
      t.val[2] = vbslq_u8(one, vshrq_n_u8(r.val[2], 4), c.val[0]);
      t.val[3] = r.val[3];
      vst4q_u8(reinterpret_cast<uint8_t*>(out + i), t);
    }
#endif
    for (; i < plane; ++i) {
      const uint32_t c = native[i], r = rules[i];
      out[i] = ((c >> 16) & 0xfe) | (r & 1) | (c & 0xff00) | ((c & 0xfe) | ((r >> 20) & 1)) << 16 | (r & 0xff000000u);
    }
    std::memcpy(out + plane, rules + plane, plane * sizeof(uint32_t));
  }

  struct Wedge {
    bool any = false, from_far = false;
    float half = 0;
    int step = 0;
  };

  // The wedge in a plane 1 byte.
  static Wedge wedge(unsigned byte) {
    if (!byte) {
      return {};
    }
    const unsigned v = byte - 1, place = v >> 1;
    return {true, (v & 1) != 0, float(place / 6 + 1) * .5f, int(place % 6)};
  }

private:
  const int edge_, near_;

  enum Turn : uint8_t {
    TurnA = 1, // the outline goes round the pixel up-left of the point,
    TurnB = 2, // up-right,
    TurnC = 4, // down-left,
    TurnD = 8  // down-right
  };

  static constexpr unsigned deep = 8; // lines find() takes at a time

  // Distances of up to ten picture lines from `top`: to the left and to the upper neighbour, and to the down-right and
  // down-left ones of the last line done (`slanted` - 1), which are the next line's up-left and up-right.
  struct Work {
    int top = 0, rows = 0, slanted = -1;
    uint8_t first[src_w + 8]; // `down` of the line above l0
    int16_t hz[deep + 2][src_w + 8], vt[deep + 2][src_w + 8], slant[2][src_w + 16];
  };

  // Luma (weights in 128ths, so 16-bit lanes hold it, rounded toward zero so df(a, b) == df(b, a)) plus a quarter
  // of the two chroma differences.
  static int df(uint32_t a, uint32_t b) {
    if (a == b) {
      return 0;
    }
    const int dr = int((a >> 16) & 255) - int((b >> 16) & 255), dg = int((a >> 8) & 255) - int((b >> 8) & 255),
              db = int(a & 255) - int(b & 255);
    const int dy = (27 * dr + 92 * dg + 9 * db) / 128;
    return std::abs(dy) + ((std::abs(db - dy) + std::abs(dr - dy)) >> 2);
  }

  // df of n pixel pairs, n a multiple of 16.
  static void df_row(const uint32_t* a, const uint32_t* b, int16_t* out, int n) {
#if defined(__ARM_NEON)
    for (int x = 0; x < n; x += 16) {
      const uint8x16x4_t pa = vld4q_u8(reinterpret_cast<const uint8_t*>(a + x));
      const uint8x16x4_t pb = vld4q_u8(reinterpret_cast<const uint8_t*>(b + x));
      auto eight = [](uint8x8_t ab, uint8x8_t ag, uint8x8_t ar, uint8x8_t bb, uint8x8_t bg, uint8x8_t br) {
        const int16x8_t db = vreinterpretq_s16_u16(vsubl_u8(ab, bb)), dg = vreinterpretq_s16_u16(vsubl_u8(ag, bg)),
                        dr = vreinterpretq_s16_u16(vsubl_u8(ar, br));
        const int16x8_t sum = vmlaq_n_s16(vmlaq_n_s16(vmulq_n_s16(dr, 27), dg, 92), db, 9);
        const int16x8_t dy = vshrq_n_s16(vaddq_s16(sum, vandq_s16(vshrq_n_s16(sum, 15), vdupq_n_s16(127))), 7);
        return vaddq_s16(vabsq_s16(dy), vshrq_n_s16(vaddq_s16(vabdq_s16(db, dy), vabdq_s16(dr, dy)), 2));
      };
      vst1q_s16(out + x, eight(vget_low_u8(pa.val[0]), vget_low_u8(pa.val[1]), vget_low_u8(pa.val[2]),
                               vget_low_u8(pb.val[0]), vget_low_u8(pb.val[1]), vget_low_u8(pb.val[2])));
      vst1q_s16(out + x + 8, eight(vget_high_u8(pa.val[0]), vget_high_u8(pa.val[1]), vget_high_u8(pa.val[2]),
                                   vget_high_u8(pb.val[0]), vget_high_u8(pb.val[1]), vget_high_u8(pb.val[2])));
    }
#else
    for (int x = 0; x < n; ++x) {
      out[x] = int16_t(df(a[x], b[x]));
    }
#endif
  }

  // The distances of the lines in `w`, and the outlines of lines l0..l1-1.
  void distances(Work& w, const uint32_t* frame, const uint8_t* owner, Outlines& o, int l0, int l1) const {
    for (int i = 0; i < w.rows; ++i) {
      const int y = w.top + i;
      const uint32_t* line = frame + size_t(y) * src_w;
      alignas(16) uint32_t before[src_w];
      before[0] = line[0];
      std::memcpy(before + 1, line, (src_w - 1) * sizeof(uint32_t));
      df_row(before, line, w.hz[i], src_w);
      if (y) {
        df_row(line - src_w, line, w.vt[i], src_w);
      }
      if (y >= l1) {
        continue;
      }
      const bool ours = y >= l0;
      uint8_t* down = ours ? o.down[y] : w.first;
      uint8_t* across = o.across[y];
      const int e = edge_;
      for (unsigned x = 0; x < src_w; ++x) {
        down[x] = w.hz[i][x] >= e;
      }
      down[0] = 0;
      for (unsigned x = 0; ours && y && x < src_w; ++x) {
        across[x] = w.vt[i][x] >= e;
      }
      // An outline between two pixels of the 3D is the 3D's own, which is drawn at a higher resolution already.
      if (owner) {
        const uint8_t* own = owner + size_t(y) * src_w;
        for (unsigned x = 1; x < src_w; ++x) {
          down[x] &= uint8_t((own[x] | own[x - 1]) != 0);
        }
        for (unsigned x = 0; ours && y && x < src_w; ++x) {
          across[x] &= uint8_t((own[x] | (own - src_w)[x]) != 0);
        }
      }
    }
  }

  void blends(Work& w, const uint32_t* frame, const uint8_t* owner, int l0, int l1, uint32_t* out) const {
    w.slanted = -1;
    for (int l = l0; l < l1; ++l) {
      blend(w, frame, owner, l, out + size_t(l) * src_w);
    }
  }

  // Ownership, and the neighbours each pixel of line l blends toward.
  void blend(Work& w, const uint32_t* frame, const uint8_t* owner, int l, uint32_t* out) const {
    const uint32_t* mid = frame + size_t(l) * src_w;
    const uint32_t* above = l > 0 ? mid - src_w : mid;
    const uint32_t* below = l + 1 < int(src_h) ? mid + src_w : mid;
    const uint8_t* o = owner ? owner + size_t(l) * src_w : nullptr;
    // Distances to the down-right and down-left neighbours; the line above's are this line's up-left and up-right.
    alignas(16) int16_t diag[4][src_w + 16] = {};
    df_row16(mid, below + 1, diag[0]);
    df_row16(mid + 1, below, diag[1] + 1);
    if (w.slanted != l) {
      df_row16(above, mid + 1, w.slant[0]);
      df_row16(above + 1, mid, w.slant[1] + 1);
    }
    std::memcpy(diag[2], w.slant[1] + 1, (src_w - 1) * sizeof(int16_t));
    std::memcpy(diag[3] + 1, w.slant[0], (src_w - 1) * sizeof(int16_t));
    std::memcpy(w.slant, diag, sizeof w.slant);
    w.slanted = l + 1;
    const int16_t* hz = w.hz[l - w.top];
    const int16_t* up = l > 0 ? w.vt[l - w.top] : nullptr;
    const int16_t* dn = l + 1 < int(src_h) ? w.vt[l - w.top + 1] : nullptr;
    alignas(16) uint8_t mask[src_w];
    const int16_t n = int16_t(near_);
    static const int16_t none[src_w + 8] = {};
    if (!up) {
      up = none;
    }
    if (!dn) {
      dn = none;
    }
    // A neighbour counts when it differs, but by less than near_: 0 < d < n is d - 1 < n - 1 unsigned.
    unsigned x = 0;
#if defined(__ARM_NEON)
    const uint16x8_t top = vdupq_n_u16(uint16_t(n - 1)), one = vdupq_n_u16(1);
    auto near = [&](const int16_t* d, unsigned bit) {
      auto half = [&](const int16_t* p) {
        return vmovn_u16(vcltq_u16(vsubq_u16(vreinterpretq_u16_s16(vld1q_s16(p)), one), top));
      };
      return vandq_u8(vcombine_u8(half(d + x), half(d + x + 8)), vdupq_n_u8(uint8_t(bit)));
    };
    for (; x < src_w; x += 16) {
      const uint8x16_t sides = vorrq_u8(vorrq_u8(near(dn, 2), near(hz, 4)), near(up, 8));
      const uint8x16_t low = vorrq_u8(near(diag[0], 16), near(diag[1], 32));
      const uint8x16_t high = vorrq_u8(near(diag[2], 64), near(diag[3], 128));
      vst1q_u8(mask + x, vorrq_u8(sides, vorrq_u8(low, high)));
    }
#endif
    for (; x < src_w; ++x) {
      auto in = [n](int16_t d) {
        return unsigned(d > 0) & unsigned(d < n);
      };
      mask[x] = uint8_t(in(dn[x]) << 1 | in(hz[x]) << 2 | in(up[x]) << 3 | in(diag[0][x]) << 4 | in(diag[1][x]) << 5 |
                        in(diag[2][x]) << 6 | in(diag[3][x]) << 7);
    }
    for (x = 0; x + 1 < src_w; ++x) {
      mask[x] |= uint8_t((mask[x + 1] >> 2) & 1);
    }
    if (l == 0 || l + 1 == int(src_h)) { // no diagonals off the picture
      const uint8_t inside = l ? 0xCD : 0x37;
      for (unsigned x = 0; x < src_w; ++x) {
        mask[x] &= inside;
      }
    }
    if (!o) {
      for (unsigned x = 0; x < src_w; ++x) {
        out[x] = 16u << 16 | uint32_t(mask[x]) << 24;
      }
      return;
    }
    const uint8_t* oa = l > 0 ? o - src_w : o;
    const uint8_t* ob = l + 1 < int(src_h) ? o + src_w : o;
    for (int x = 0; x < int(src_w); ++x) {
      if (!o[x]) {
        out[x] = 0;
        continue;
      }
      const int lx = x ? x - 1 : 0, rx = x + 1 < int(src_w) ? x + 1 : x;
      const unsigned own = (o[rx] ? 1 : 0) | (ob[x] ? 2 : 0) | (o[lx] ? 4 : 0) | (oa[x] ? 8 : 0) | (ob[rx] ? 16 : 0) |
                           (ob[lx] ? 32 : 0) | (oa[rx] ? 64 : 0) | (oa[lx] ? 128 : 0);
      out[x] = 16u << 16 | uint32_t(mask[x] & own) << 24;
    }
  }

  // df of the 255 pairs a[x], b[x].
  static void df_row16(const uint32_t* a, const uint32_t* b, int16_t* out) {
    df_row(a, b, out, int(src_w) - 16);
    for (int x = int(src_w) - 16; x < int(src_w) - 1; ++x) {
      out[x] = int16_t(df(a[x], b[x]));
    }
  }

  // Which way the outline turns at every lattice point of rows l0..l1-1. The outlines of row l0 - 1 may be another
  // thread's to write, so the ones above the first row come from the distances.
  void turns(const Work& w, const uint32_t* frame, Outlines& o, int l0, int l1) const {
    // By the outlines that meet at the point (up 1, down 2, left 4, right 8). Two at right angles: a turn. Two in
    // line: none. Three or four: decided below.
    static constexpr uint8_t by[16] = {0, 0, 0, 0, 0, TurnA, TurnC, 0xFE, 0, TurnB, TurnD, 0xFE, 0, 0xFE, 0xFE, 0xFF};
    for (int y = std::max(l0, 1); y < l1; ++y) {
      const uint8_t* up = o.down[y - 1];
      if (y == l0) {
        up = w.first;
      }
      const uint8_t* dn = o.down[y];
      const uint8_t* across = o.across[y];
      uint8_t* turn = o.turn[y];
      for (int x = 1; x < int(src_w);) {
        // Eight points without an outline above, below or to a side: most of any picture.
        if (x + 8 <= int(src_w)) {
          uint64_t a, b;
          std::memcpy(&a, up + x, 8);
          std::memcpy(&b, dn + x, 8);
          if (!(a | b)) {
            std::memset(turn + x, 0, 8);
            x += 8;
            continue;
          }
        }
        const unsigned k = up[x] | dn[x] << 1 | across[x - 1] << 2 | across[x] << 3;
        uint8_t t = by[k];
        if (t == 0xFF) {
          t = saddle(frame, y, x);
          if (t == 0xFE) {
            t = strongest(w, up, dn, across, y - w.top, x);
          }
        } else if (t == 0xFE) {
          t = strongest(w, up, dn, across, y - w.top, x);
        }
        turn[x++] = t;
      }
    }
  }

  // More than two outlines meet: the two with the most contrast are one line and the others end on it. Without two
  // that stand out, the ones in line carry on.
  static uint8_t strongest(const Work& w, const uint8_t* up, const uint8_t* dn, const uint8_t* across, int i, int x) {
    const int arm[4] = {up[x] ? w.hz[i - 1][x] : 0, dn[x] ? w.hz[i][x] : 0, across[x - 1] ? w.vt[i][x - 1] : 0,
                        across[x] ? w.vt[i][x] : 0};
    const int v = arm[1] > arm[0], h = arm[3] > arm[2] ? 3 : 2;
    const int pair = std::min(arm[v], arm[h]), rest = std::max(arm[1 - v], arm[5 - h]);
    if (rest * 4 > pair * 3) {
      return 0;
    }
    return uint8_t(1 << (v * 2 + (h - 2))); // up left A, up right B, down left C, down right D
  }

  // Four pixels a b / c d, all different from their neighbours: which diagonal pair is one line? The closer pair;
  // where both are equally close (a line over plain ground), the colour that is rarer around, which is the line.
  uint8_t saddle(const uint32_t* frame, int y, int x) const {
    const uint32_t* p = frame + size_t(y) * src_w + x;
    const uint32_t a = p[-int(src_w) - 1], b = p[-int(src_w)], c = p[-1], d = p[0];
    const int ad = df(a, d), bc = df(b, c);
    const bool one = ad < edge_, two = bc < edge_;
    constexpr uint8_t round_bc = TurnB | TurnC, round_ad = TurnA | TurnD;
    if (one != two) {
      return one ? round_bc : round_ad;
    }
    if (!one) {
      return ad * 2 < bc ? round_bc : bc * 2 < ad ? round_ad : 0xFE;
    }
    // Close by first, so that a one pixel diagonal next to more of its colour still counts as the line it is.
    for (int size = 2; size <= 3; ++size) {
      int na = 0, nb = 0, woven = 0;
      for (int j = std::max(0, y - size); j < std::min(int(src_h), y + size); ++j) {
        const uint32_t* row = frame + size_t(j) * src_w;
        for (int i = std::max(0, x - size); i < std::min(int(src_w), x + size); ++i) {
          bool is_a = row[i] == a, is_b = row[i] == b;
          if (!is_a && !is_b) {
            const int da = df(row[i], a), db = df(row[i], b);
            is_a = da < db && da < edge_;
            is_b = db < da && db < edge_;
          }
          na += is_a;
          nb += is_b;
          woven += (i + j + x + y) & 1 ? is_b : is_a;
        }
      }
      if (woven * 5 > size * size * 16) {
        return 0; // a dither: left alone
      }
      if (std::abs(na - nb) >= size) {
        return na < nb ? round_bc : round_ad;
      }
    }
    return 0;
  }

  // Follows the outline from point (r, x) along `dx` (or `dy`): its length up to `limit`, and in `end` the turn it
  // ends on, 0 when it just stops.
  static int along(const Outlines& o, int r, int x, int dx, int limit, uint8_t& end) {
    const uint8_t* across = o.across[r];
    const uint8_t* turn = o.turn[r];
    const uint8_t back = dx > 0 ? TurnA | TurnC : TurnB | TurnD;
    int n = 0;
    end = 0;
    while (n < limit && across[dx > 0 ? x : x - 1]) {
      x += dx;
      ++n;
      if (turn[x]) { // turns here, or ends on a line that does
        end = turn[x] & back;
        break;
      }
    }
    return n;
  }

  static int upright(const Outlines& o, int r, int x, int dy, int limit, uint8_t& end) {
    const uint8_t back = dy > 0 ? TurnA | TurnB : TurnC | TurnD;
    int n = 0;
    end = 0;
    while (n < limit && r + dy >= 0 && r + dy <= int(src_h) && o.down[dy > 0 ? r : r - 1][x]) {
      r += dy;
      ++n;
      if (o.turn[r][x]) {
        end = o.turn[r][x] & back;
        break;
      }
    }
    return n;
  }

  static unsigned pack(bool from_far, int half2, int step) {
    return 1u + unsigned(from_far) + 2u * unsigned(step + 6 * (half2 - 1));
  }

  // Twice the distance along a run at which its line meets it: the middle of the run, no further than the run on
  // the other side of the step is long. One step alone, with no other in the same direction near it, is a notch in
  // a straight edge and is only eased.
  static int half2(int run, int other, bool slope) {
    const int m = std::min({run, 2 * std::max(other, 1), 2 * deepest});
    return slope ? m : std::min(m, 2);
  }

  void trace(const Outlines& o, int l0, int l1, uint32_t* out) const {
    for (int r = std::max(1, l0 - deepest); r < std::min(int(src_h), l1 + deepest + 1); ++r) {
      const uint8_t* turn = o.turn[r];
      for (int x = 1; x < int(src_w); ++x) {
        if (!(x & 7) && x + 8 <= int(src_w)) {
          uint64_t v;
          std::memcpy(&v, turn + x, 8);
          if (!v) {
            x += 7;
            continue;
          }
        }
        for (unsigned bits = turn[x]; bits; bits &= bits - 1) {
          corner(o, r, x, __builtin_ctz(bits), l0, l1, out);
        }
      }
    }
  }

  // The outline goes round pixel q of point (r, x): one arm along dx, one along dy.
  static void corner(const Outlines& o, int r, int x, int k, int l0, int l1, uint32_t* out) {
    const int dx = k & 1 ? 1 : -1, dy = k & 2 ? 1 : -1;
    const int qx = dx > 0 ? x : x - 1, qy = dy > 0 ? r : r - 1;
    if (dy > 0 ? r >= l1 : r <= l0) {
      return; // its wedges are on other lines
    }
    uint8_t end_h, end_v;
    // Only a step of one pixel along either axis redraws anything: most corners in busy art end here.
    int run_h = along(o, r, x, dx, 2, end_h), run_v = upright(o, r, x, dy, 2, end_v);
    if (run_h > 1 && run_v > 1) {
      return;
    }
    if (run_h > 1) {
      run_h = along(o, r, x, dx, longest, end_h);
    }
    if (run_v > 1) {
      run_v = upright(o, r, x, dy, longest, end_v);
    }
    // Turns by the arm they have on the other axis.
    const uint8_t go_back_x = dx > 0 ? TurnA | TurnC : TurnB | TurnD, go_on_x = uint8_t(15 ^ go_back_x);
    const uint8_t go_back_y = dy > 0 ? TurnA | TurnB : TurnC | TurnD, go_on_y = uint8_t(15 ^ go_back_y);
    if (run_v == 1 && !(end_v & go_on_x)) {
      // A step of one pixel up or down, and the outline carries on away from the run: a slope nearer horizontal.
      uint8_t far = 0;
      const int other = end_v ? along(o, r + dy, x, -dx, deepest, far) : 1;
      const bool slope = run_h == 1 || (end_h & go_back_y) || (far & go_on_y);
      const int h2 = run_h == 1 ? 1 : half2(run_h, other, slope);
      if (qy >= l0 && qy < l1) {
        put(out, qx, qy, dx, dy > 0 ? 0 : 1, dx < 0, h2);
      }
    }
    if (run_h == 1 && !(end_h & go_on_y)) {
      uint8_t far = 0;
      const int other = end_h ? upright(o, r, x + dx, -dy, deepest, far) : 1;
      const bool slope = run_v == 1 || (end_v & go_back_x) || (far & go_on_x);
      const int h2 = run_v == 1 ? 1 : half2(run_v, other, slope);
      for (int step = 0; 2 * step < h2; ++step) {
        const int py = qy + dy * step;
        if (py >= l0 && py < l1) {
          mark(out, qx, py, dx > 0 ? 2 : 3, pack(dy < 0, h2, step));
        }
      }
    }
  }

  static void put(uint32_t* out, int qx, int qy, int dx, int side, bool from_far, int h2) {
    for (int step = 0; 2 * step < h2; ++step) {
      const int px = qx + dx * step;
      if (px >= 0 && px < int(src_w)) {
        mark(out, px, qy, side, pack(from_far, h2, step));
      }
    }
  }

  // Two runs that meet on one side of a pixel: the deeper wedge stays.
  static void mark(uint32_t* out, int x, int y, int side, unsigned value) {
    const size_t i = size_t(y) * src_w + size_t(x);
    uint32_t& word = out[plane + i];
    const unsigned shift = unsigned(side) * 8, had = (word >> shift) & 255;
    if (had && depth(had) >= depth(value)) {
      return;
    }
    word = (word & ~(255u << shift)) | value << shift;
    out[i] |= 1;
  }

  static float depth(unsigned byte) {
    const Wedge g = wedge(byte);
    return 1.f - float(g.step) / g.half;
  }
};

} // namespace rgds
