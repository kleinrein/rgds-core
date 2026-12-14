// SPDX-License-Identifier: GPL-3.0-or-later
// RG DS: screen filters drawn by the CPU, in the direct present's copy into the panel's buffer.
//
// The launcher's screen filters (assets/shaders/*.dsd) are a GLES pass in the SDL renderer's draw. At 3x the GPU is
// what a frame waits on, and that pass, with the renderer path it needs, took Mario Kart DS from 60 to 43-53 fps on
// the RG DS Plus (Desert Hills race, 13 December 2026: 586 late frames in 40 s with DS Classic, none with no filter).
// The filters below are a colour curve times a pattern on the DS's 256x192 pixel grid, so they are worked out here
// instead, in the copy present_frame() makes anyway: the same bytes cross the memory bus, the GPU does nothing more,
// and the frame stays on the direct present. NEON half precision on the handheld, the shader's own mediump.
//
// Each filter follows its .dsd fragment shader: keep the two in step when one changes.
#pragma once

#include <atomic>
#include <vector>

#include "core/types.h"

namespace ds::sdl {

class ScreenFilter {
public:
  // A filter this class draws: its stable ID (assets/shaders/catalog.tsv). 0 (Off) counts.
  static bool supported(int id);

  // The filter every window draws from now on (the launcher's RGDS_SHADER at start, the in-game menu after). False,
  // and no change, for one this class cannot draw.
  static bool select(int id);

  static int selected() { return selected_.load(std::memory_order_relaxed); }

  // Writes rect (x, y, w, h) of src (spitch words a row) to dst (dpitch words a row) through the selected filter;
  // the rect is one screen's view, its own 256x192 grid. False, writing nothing, when no filter is on.
  // `coloured`: the rect's colour is already the filter's (colour_row() on a native screen's source rows, before they
  // were scaled up), so only the pattern is left.
  bool draw(u32* dst, int dpitch, const u32* src, int spitch, int x, int y, int w, int h, bool coloured = false);

  // The selected filter's colour alone, n pixels from src to dst (they may be the same row). False when none is on.
  static bool colour_row(u32* dst, const u32* src, int n);

private:
  void build(int id, int w, int h);
  void mask_row(u32* d, const u32* s, int w, int y);

  inline static std::atomic<int> selected_{0};
  int built_id_ = -1, built_w_ = 0, built_h_ = 0;
  // Per column, per channel: the pattern's multiplier is a[c][x] + b[c][x] * ey[y].
  std::vector<float> a_[3], b_[3], ey_;
  std::vector<u32> row_; // one filtered row before it goes to the panel's buffer

  struct MaskRow {
    float ey;
    std::vector<u8> m; // B, G, R, A multipliers in 1/128ths, per pixel
  };

  std::vector<MaskRow> mask_rows_; // mask_row()'s distinct rows
#if defined(__aarch64__) && defined(__ARM_FEATURE_FP16_VECTOR_ARITHMETIC)
  std::vector<__fp16> ha_[3], hb_[3], hey_;
#endif
};

} // namespace ds::sdl
