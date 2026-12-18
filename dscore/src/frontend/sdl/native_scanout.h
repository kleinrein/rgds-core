// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "core/gpu/kernels.h"

#include <cstddef>
#include <cstring>

namespace ds::sdl {

// Full, unrotated native view. Expand each source row once in cached RAM.
// The panel buffer may be write-combined, so never copy back out of it.
// Pitch is in pixels. The scratch row holds xrun[SCREEN_W] pixels.
inline void expand_native(const u32* src, const u16* xrun, u32* row, u32* dst, int pitch, u32 height) {
  const size_t bytes = xrun[SCREEN_W] * sizeof(u32);
  u32 y = 0;
  for (u32 line = 0; line < SCREEN_H; ++line) {
    const u32 end = ((line + 1) * height + SCREEN_H - 1) / SCREEN_H;
    if (y < end) {
      gpu::kern::active::scale_row(src + line * SCREEN_W, xrun, row);
      for (; y < end; ++y) {
        std::memcpy(dst + static_cast<size_t>(y) * pitch, row, bytes);
      }
    }
  }
}

} // namespace ds::sdl
