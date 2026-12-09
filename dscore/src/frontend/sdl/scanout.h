// SPDX-License-Identifier: GPL-3.0-or-later
// DSperate - Nintendo DS emulator. Copyright (C) 2026 DSperate contributors.
//
// Interface the scanline path presents through when not writing into SDL's
// window surface (DmabufOut/display_wl.h, DrmOut/display_drm.h): both hand
// out a CMA dma-heap buffer per frame and present it without a copy.
// begin_frame() blocks (buffer release / previous flip); end_frame() does not
// -- so display pacing is felt before emulation, where the loop has slack.
#pragma once

#include "core/types.h"

struct SDL_Window;

namespace ds::sdl {

class ScanoutOut {
public:
  virtual ~ScanoutOut() = default;

  // Re-establish at a new size after a configure/mode change. False: object
  // stays closed and the caller drops the tier.
  virtual bool reopen(SDL_Window* win, int w, int h) = 0;
  virtual void close() = 0;

  virtual int width() const = 0; // the buffers' size: the canvas the scanline path composes
  virtual int height() const = 0;

  // A tier that scales in the display engine (DrmOut on an atomic KMS plane) keeps its buffers at the frame's own
  // size and scans them out onto the whole panel: width()/height() are then the frame's, these the panel's.
  virtual int panel_width() const { return width(); }

  virtual int panel_height() const { return height(); }

  virtual bool scales() const { return panel_width() != width() || panel_height() != height(); }

  // Ask for buffers of this size, scaled onto the panel (0, 0: the panel's own size, no scaling). The tier may
  // reopen; false when it cannot scale, and it stays at the panel's size.
  virtual bool set_source(int w, int h) {
    (void)w;
    (void)h;
    return false;
  }

  virtual int stride() const { return width(); } // pixels; > width if padded (fbdev)

  // Buffer count, and index begin_frame() last handed out (0..bufs()-1, -1
  // outside a frame). Buffers are not round-robin -- lowest free is taken --
  // so a caller touching every buffer once keys off the index, not a frame count.
  virtual int bufs() const = 0;
  virtual int current() const = 0;

  virtual u32* begin_frame() = 0; // free buffer's pixels, or null on protocol/driver error (caller falls back)
  virtual void end_frame() = 0;

  // Block until the last end_frame() is on its way to the panel. Needed by a
  // caller that presents once and stops (pause menu), since a tier may defer
  // its work to the next begin_frame() (DrmOut queues a flip). No-op elsewhere.
  virtual void flush() {}

  // RG DS: a frame queued behind a pending flip goes out at that flip's vblank, from here (the present thread),
  // instead of when the next frame's present happens to look; it is kept, not dropped, as nothing newer exists yet.
  virtual void issue_queued() {}

  // dma-buf behind buffer `buf`, for a GPU present stage that imports and
  // writes the tier's buffers directly (no sync ioctl needed on read). Fd
  // stays owned by the tier; importer dup()s it. False if the tier has no dma-buf (fbdev).
  struct DmabufPlane {
    int fd = -1;
    u32 offset = 0, stride_bytes = 0, width = 0, height = 0;
    u32 fourcc = 0;
  };

  virtual bool dmabuf_plane(int buf, DmabufPlane& out) const {
    (void)buf;
    (void)out;
    return false;
  }

  virtual void set_gpu_writes(bool on) { (void)on; } // skip the CPU-write cache sync once the GPU owns writes

  // Mailbox: a frame end_frame() queues behind the panel's pending flip may
  // be dropped at that flip's vblank instead of flipped for the one after,
  // when it has waited there longer than a margin -- the next frame is then
  // due before that next vblank and goes straight onto it. Dropping once
  // puts the following frames one vblank from their completion; queueing
  // keeps every frame but a whole refresh behind. Set per frame, before
  // end_frame(). No-op on tiers without a queue.
  virtual void set_drop_if_pending(bool on) { (void)on; }

  // The frame's present tag (KmsFlips::Flip::tag: the pacer marks a frame
  // that started late), carried to the flip's record on a tier that keeps
  // one (DrmOut::recent). Set per frame, before end_frame(). No-op elsewhere.
  virtual void set_present_tag(int tag) { (void)tag; }
};

} // namespace ds::sdl
